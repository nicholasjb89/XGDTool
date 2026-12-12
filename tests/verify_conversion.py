#!/usr/bin/env python3
"""Read-only XDVDFS file manifest comparison, independent of XGDTool.

Supports single-file XISO and multi-fragment standard/Enhanced GDF SVOD.
Does not verify package signatures, executable validity or unused disc sectors.
"""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import sys
from contextlib import ExitStack

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"
PART_SECTORS = 82824
PART_BYTES = 0xA290000


class Image:
    def __init__(self, path, stack):
        self.path = Path(path)
        if not self.path.exists():
            raise ValueError(f"Input path does not exist: {self.path}")
        self.start = 0
        self.fragments = []
        if self.path.is_file():
            self.iso = stack.enter_context(self.path.open("rb"))
            self.descriptor = self.read_at(self.iso, 0x10000, SECTOR)
        else:
            self.iso = None
            dirs = ([self.path] if self.path.suffix == ".data" else
                    sorted(p for p in self.path.rglob("*.data") if p.is_dir()))
            dirs = [p for p in dirs if (p / "Data0000").is_file()]
            if len(dirs) != 1:
                raise ValueError("Expected exactly one SVOD .data directory")
            folder = dirs[0]
            parts = sorted(p for p in folder.iterdir()
                           if p.is_file() and re.fullmatch(r"Data[0-9]{4}", p.name))
            if [p.name for p in parts] != [f"Data{i:04d}" for i in range(len(parts))]:
                raise ValueError("Missing SVOD fragments")
            for i, part in enumerate(parts):
                size = part.stat().st_size
                if size > PART_BYTES or size % SECTOR or (i < len(parts)-1 and size != PART_BYTES):
                    raise ValueError(f"Invalid fragment size: {part}")
                self.fragments.append(stack.enter_context(part.open("rb")))
            header = folder.with_suffix("")
            h = b""
            if header.is_file():
                with header.open("rb") as f:
                    h = f.read(0x3AD)
            valid_header = (len(h) == 0x3AD and h[:4] in (b"CON ", b"LIVE", b"PIRS")
                            and h[0x379] == 36)
            enhanced = valid_header and bool(h[0x391] & 0x40)
            if enhanced:
                if int.from_bytes(h[0x39D:0x3A1], "big") != len(parts):
                    raise ValueError("SVOD fragment count mismatch")
                self.start = 2 * int.from_bytes(h[0x395:0x398], "little") - 2
                physical = 0x2000
            else:
                physical = 0x12000
            self.descriptor = self.read_at(self.fragments[0], physical, SECTOR)
        if self.descriptor[:20] != MAGIC or self.descriptor[-20:] != MAGIC:
            raise ValueError(f"Invalid volume descriptor: {self.path}")
        self.root = struct.unpack_from("<II", self.descriptor, 20)

    @staticmethod
    def read_at(file, offset, size):
        file.seek(offset)
        value = file.read(size)
        if len(value) != size:
            raise ValueError(f"Short read at {offset} in {file.name}")
        return value

    def chunks(self, sector, size, offset=0):
        """Yield contiguous physical runs, stopping at each hash/part boundary."""
        sector += offset // SECTOR
        intra = offset % SECTOR
        while size:
            if self.iso is not None:
                n = min(size, 1024 * 1024)
                file, address = self.iso, sector * SECTOR + intra
            else:
                relative = sector - self.start
                if relative < 0:
                    raise ValueError("Sector before stored SVOD data")
                part, within = divmod(relative, PART_SECTORS)
                if part >= len(self.fragments):
                    raise ValueError("Sector beyond SVOD fragments")
                group, index = divmod(within, 408)
                address = 4096 + group * (4096 + 408 * SECTOR) + 4096 + index * SECTOR + intra
                file = self.fragments[part]
                n = min(size, (408-index)*SECTOR-intra,
                        (PART_SECTORS-within)*SECTOR-intra)
            yield self.read_at(file, address, n)
            size -= n
            advance, intra = divmod(intra+n, SECTOR)
            sector += advance

    def manifest(self):
        files, dirs, seen = {}, set(), set()
        pending = [(self.root[0], self.root[1], "")]
        while pending:
            sector, size, prefix = pending.pop()
            if size == 0:
                continue
            if sector in seen:
                raise ValueError(f"Repeated directory sector {sector}")
            seen.add(sector)
            if size > 16 * 1024 * 1024:
                raise ValueError("Unreasonable directory size")
            table = b"".join(self.chunks(sector, size))
            nodes, visited = [0], set()
            while nodes:
                offset = nodes.pop()
                if offset in visited or offset+14 > len(table):
                    raise ValueError("Invalid or cyclic directory node")
                visited.add(offset)
                left, right, start, length, attributes, namelen = struct.unpack_from("<HHIIBB", table, offset)
                if left == 0xFFFF:
                    continue
                if not namelen or offset+14+namelen > len(table):
                    raise ValueError("Invalid directory name")
                name = table[offset+14:offset+14+namelen].decode("utf-8", errors="surrogateescape")
                if name in (".", "..") or "/" in name or "\\" in name:
                    raise ValueError("Invalid path component")
                path = prefix + name
                if path in files or path in dirs:
                    raise ValueError(f"Duplicate path: {path!r}")
                for node in (left, right):
                    if node:
                        nodes.append(node*4)
                if attributes & 0x10:
                    dirs.add(path)
                    pending.append((start, length, path + "/"))
                else:
                    files[path] = (start, length)
        result = {}
        for i, (path, (sector, size)) in enumerate(sorted(files.items()), 1):
            digest = hashlib.sha256()
            for chunk in self.chunks(sector, size):
                digest.update(chunk)
            result[path] = (size, digest.hexdigest())
            if i % 100 == 0:
                print(f"  {self.path.name}: hashed {i}/{len(files)} files", flush=True)
        return result, dirs


def manifest(path):
    with ExitStack() as stack:
        return Image(path, stack).manifest()


def compare(source, output):
    print(f"Reading source: {source}", flush=True)
    a, ad = manifest(source)
    print(f"Reading output: {output}", flush=True)
    b, bd = manifest(output)
    missing = sorted(a.keys()-b.keys())
    extra = sorted(b.keys()-a.keys())
    changed = sorted(k for k in a.keys() & b.keys() if a[k] != b[k])
    for label, paths in (("Missing file", missing), ("Extra file", extra),
                         ("Content/size mismatch", changed),
                         ("Missing directory", sorted(ad-bd)),
                         ("Extra directory", sorted(bd-ad))):
        for path in paths:
            print(f"{label}: {path!r}")
    ok = a == b and ad == bd
    print(f"{'PASS' if ok else 'FAIL'}: source {len(a)} files, {len(ad)} directories; "
          f"output {len(b)} files, {len(bd)} directories; "
          f"matched {sum(a[k] == b[k] for k in a.keys() & b.keys())} files")
    return ok


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="SVOD directory or single-file XISO")
    parser.add_argument("output", type=Path, help="single-file XISO or SVOD directory")
    args = parser.parse_args()
    try:
        return 0 if compare(args.source, args.output) else 1
    except (OSError, ValueError, struct.error) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
