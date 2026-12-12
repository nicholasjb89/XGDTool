#!/usr/bin/env python3
"""Deterministic CLI integration tests; uses sparse synthetic SVOD files only."""
import argparse
import csv
import sys
import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
from threading import Thread
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
from contextlib import ExitStack

from verify_conversion import manifest, compare

S = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"


def payload(n, salt):
    return bytes((i*37+salt) % 251 for i in range(n))


def fixture(base, enhanced, two_parts=True, media_id=1, title_id=0x12345678, disc=1, discs=1, empty_entries=False):
    base.mkdir()
    partdir = base / "package.data"
    partdir.mkdir()
    origin = 1000 if enhanced else 0
    shift = origin-2 if enhanced else 0
    count = 2 if two_parts else 1
    if enhanced:
        header = bytearray(0x400)
        header[:4] = b"CON "
        header[0x379] = 36
        header[0x391] = 0x40
        header[0x395:0x398] = (origin//2).to_bytes(3, "little")
        header[0x39D:0x3A1] = count.to_bytes(4, "big")
        (base / "package").write_bytes(header)
    # Synthetic XEX header sufficient for metadata extraction, not playable.
    exe = struct.pack(">4s5I", b"XEX2", 0, 56, 0, 0, 1)
    exe += struct.pack(">II", 0x40006, 32)
    exe += struct.pack(">4I4BI", media_id, 0, 0, title_id, 2, 0, disc, discs, 0)
    expected = {"default.xex": exe, "assets/cross_hash.bin": payload(5001, 7),
                "assets/cross_part.bin": payload(7001, 19),
                "assetsLib.dll": payload(91, 23)}
    if empty_entries:
        expected.update({"zero.bin": b"", "assets/empty.bin": b""})
    part_cross = 82823 if two_parts else 600
    def entry(name, sector, data_size, attrs=0x20, left=0, right=0):
        name = name.encode("ascii")
        return struct.pack("<HHIIBB", left, right, sector+shift, data_size, attrs, len(name)) + name
    with ExitStack() as stack:
        parts = [stack.enter_context((partdir / f"Data{i:04d}").open("w+b")) for i in range(count)]
        if two_parts:
            parts[0].truncate(0xA290000)
        def put(relative_sector, data):
            # Fixture packing uses a literal physical layout: 2 initial hash
            # blocks, then a 4 KiB hash block after every 408 data sectors.
            for pos in range(0, len(data), S):
                part, local = divmod(relative_sector+pos//S, 82824)
                physical = 8192 + local*S + local//408*4096
                parts[part].seek(physical)
                block = data[pos:pos+S]
                parts[part].write(block.ljust(S, b"\0"))
        volume = bytearray(S)
        volume[:20] = volume[-20:] = MAGIC
        struct.pack_into("<II", volume, 20, 40+shift, S)
        put(0 if enhanced else 32, volume)
        root = bytearray(S)
        first = entry("default.xex", 60, len(exe), left=16)
        root[:len(first)] = first
        # Root-level file shares the directory's name prefix.
        # It must remain a sibling, not be moved into assets/.
        child = entry("assets", 41, 2*S if empty_entries else S, 0x10, right=32)
        root[64:64+len(child)] = child
        sibling = entry("assetsLib.dll", 61, len(expected["assetsLib.dll"]),
                        right=48 if empty_entries else 0)
        root[128:128+len(sibling)] = sibling
        if empty_entries:
            for offset, item in [
                (192, entry("zero.bin", 0, 0, right=64)),
                (256, entry("empty-dir", 0, 0, 0x10, right=80)),
                (320, entry("padded-empty-dir", 43, S, 0x10)),
            ]:
                root[offset:offset+len(item)] = item
            put(43, b"\xff" * S)
        put(40, root)
        table = bytearray(2*S if empty_entries else S)
        a = entry("cross_hash.bin", 407, len(expected["assets/cross_hash.bin"]), right=16)
        b = entry("cross_part.bin", part_cross, len(expected["assets/cross_part.bin"]),
                  right=512 if empty_entries else 0)
        table[:len(a)] = a
        table[64:64+len(b)] = b
        if empty_entries:
            c = entry("empty.bin", 0, 0, right=528)
            d = entry("nested-empty", 0, 0, 0x10)
            table[S:S+len(c)] = c
            table[S+64:S+64+len(d)] = d
        put(41, table)
        put(60, exe)
        put(61, expected["assetsLib.dll"])
        put(407, expected["assets/cross_hash.bin"])
        put(part_cross, expected["assets/cross_part.bin"])
    return {k:(len(v), hashlib.sha256(v).hexdigest()) for k,v in expected.items()}


def run(binary, *args, fail=None, env=None):
    p = subprocess.run([str(binary), *map(str,args)], stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, errors="replace", timeout=120, env=env)
    log = p.stdout
    if p.returncode < 0:
        raise AssertionError(f"Process killed by signal {-p.returncode}\n{log[-4000:]}")
    if fail:
        if p.returncode != 1 or fail not in log or "Failed to process input" not in log:
            raise AssertionError(f"Expected controlled failure: {fail}\n{log[-4000:]}")
    elif p.returncode or "Failed to process input" in log:
        raise AssertionError(f"Unexpected CLI failure\n{log[-4000:]}")
    return log


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="xgd-regression-") as temp:
        root = Path(temp)
        # Isolate tests from the user's installed database on either platform.
        data_home = root / "local-data"
        env = dict(os.environ, XDG_DATA_HOME=str(data_home), LOCALAPPDATA=str(data_home))
        for enhanced in (False, True):
            name = "enhanced" if enhanced else "standard"
            source = root / name
            expected = fixture(source, enhanced)
            assert manifest(source) == (expected, {"assets"}), "Fixture manifest mismatch"
            listing = run(binary, "--list", "--offline", source)
            for path, (size, _) in expected.items():
                assert f"{path} ({size} bytes)" in listing, listing
            out = root / (name+"-output")
            out.mkdir()
            # Standard full scrub and Enhanced GDF automatic reauthoring.
            flags = ["--xiso", "--offline"] + ([] if enhanced else ["--full-scrub"])
            log = run(binary, *flags, source, out, env=env)
            assert "Successfully created:" in log, log
            images = list(out.rglob("*.iso"))
            assert len(images) == 1, images
            assert compare(source, images[0])
            assert manifest(images[0]) == (expected, {"assets"})
            print(f"PASS: {name} listing, conversion, directory-prefix collision, sector/hash/fragment boundaries", flush=True)
        # Exercise real TitleHelper integration without internet or real games.
        # The parent intentionally contains "data". The companion header
        # and unrelated files must not be mistaken for DataNNNN fragments.
        source = root / "metadata-source"
        expected = fixture(source, True, False)
        (source / "Data-not-a-fragment.txt").write_text("not an SVOD fragment", encoding="utf-8")
        assert manifest(source) == (expected, {"assets"})
        db = data_home / "XGDTool" / "database" / "games.json"
        db.parent.mkdir(parents=True)
        cases = [
            ("missing", None, "12345678", False),
            ("corrupt", "<html>bad response</html>", "12345678", False),
            ("unknown", json.dumps([{"id": "99999999", "title": "Other"}]), "12345678", False),
            ("local", json.dumps([
                {"id": "12345678", "title": "Wrong Media", "media_id": ["01000000"]},
                {"id": "12345678", "title": "Synthetic / Game", "media_id": ["00000001"]},
            ]), "Synthetic _ Game", True),
        ]
        for case, content, name, matched in cases:
            if content is not None:
                db.write_text(content, encoding="utf-8")
            out = root / ("metadata-" + case)
            out.mkdir()
            log = run(binary, "--xiso", "--offline", source, out, env=env)
            assert ("Local title database: 12345678 ->" in log) == matched, log
            image = out / (name + ".iso")
            assert image.is_file(), (image, log)
            assert manifest(image) == (expected, {"assets"})
            print(f"PASS: metadata {case}, offline naming and file integrity", flush=True)
        # Distinct discs, different releases, and occupied split-file names.
        db.write_text(json.dumps([
            {"id": "12345678", "title": "Synthetic Game"},
            {"id": "12345679", "title": "CON.txt"},
            {"id": "12345680", "title": "é" * 60},
            {"id": "12345681", "title": " .. "},
        ]), encoding="utf-8")
        out = root / "naming-output"
        out.mkdir()
        for disc in (1, 2):
            disc_source = root / ("disc-" + str(disc))
            expected_disc = fixture(disc_source, True, False, disc=disc, discs=2)
            run(binary, "--xiso", "--offline", disc_source, out, env=env)
            image = out / f"Synthetic Game (Disc {disc}).iso"
            assert manifest(image) == (expected_disc, {"assets"})
        original = out / "Synthetic Game.iso"
        original.write_bytes(b"do not overwrite")
        release = root / "different-release"
        expected_release = fixture(release, True, False, media_id=0xABCDEF01)
        before = {p.name: hashlib.sha256(p.read_bytes()).digest() for p in out.iterdir()}
        log = run(binary, "--xiso", "--offline", release, out, env=env)
        assert "Skipped - already exists:" in log and "Skipped: 1" in log and "Failed: 0" in log, log
        assert "Converted: 0" in log, log
        assert {p.name: hashlib.sha256(p.read_bytes()).digest() for p in out.iterdir()} == before
        assert original.read_bytes() == b"do not overwrite"

        split_out = root / "split-conflict"
        split_out.mkdir()
        split = split_out / "synthetic game.01.ISO"
        split.write_bytes(b"split sentinel")
        log = run(binary, "--xiso", "--offline", release, split_out, env=env)
        assert "Skipped - already exists:" in log and split.name in log, log
        assert "Skipped: 1" in log and "Failed: 0" in log, log
        assert list(split_out.iterdir()) == [split]
        assert split.read_bytes() == b"split sentinel"

        # Repeat an existing real converted output and verify its payload.
        log = run(binary, "--xiso", "--offline", root / "disc-2", out, env=env)
        assert "Converted: 0" in log and "Skipped: 1" in log, log
        assert manifest(out / "Synthetic Game (Disc 2).iso") == (expected_disc, {"assets"})

        for tid, filename in [(0x12345679, "_CON.txt"), (0x12345680, "é" * 18),
                              (0x12345681, "12345681")]:
            item = root / f"title-{tid:08X}"
            expected_item = fixture(item, True, False, title_id=tid)
            run(binary, "--xiso", "--offline", item, out, env=env)
            assert manifest(out / (filename + ".iso")) == (expected_item, {"assets"})
        print("PASS: disc numbering, existing-output skips, split-family protection, reserved names, UTF-8 and fallback", flush=True)

        # A loopback-only proxy rejects HTTPS CONNECT. No public server is
        # needed to exercise the real transport failure and offline presets.
        class RejectProxy(BaseHTTPRequestHandler):
            requests = 0
            def do_CONNECT(self):
                type(self).requests += 1
                self.send_error(503, "Synthetic outage")
            def log_message(self, *args):
                pass

        with HTTPServer(("127.0.0.1", 0), RejectProxy) as proxy:
            worker = Thread(target=proxy.serve_forever, daemon=True)
            worker.start()
            try:
                url = f"http://127.0.0.1:{proxy.server_port}"
                proxy_env = {k: v for k, v in env.items()
                             if k.lower() not in ("http_proxy", "https_proxy", "all_proxy", "no_proxy")}
                proxy_env.update(https_proxy=url, HTTPS_PROXY=url, all_proxy=url,
                                 ALL_PROXY=url, no_proxy="", NO_PROXY="")
                db.unlink()
                for preset in ("--xiso", "--xenia"):
                    destination = root / ("offline-" + preset[2:])
                    destination.mkdir()
                    run(binary, preset, "--offline", release, destination, env=proxy_env)
                    assert manifest(destination / "12345678.iso") == (expected_release, {"assets"})
                assert RejectProxy.requests == 0, "Offline conversion contacted proxy"

                db.write_text(json.dumps([{"id": "12345678", "title": "Local First"}]), encoding="utf-8")
                destination = root / "local-first-online"
                destination.mkdir()
                run(binary, "--xiso", release, destination, env=proxy_env)
                assert manifest(destination / "Local First.iso") == (expected_release, {"assets"})
                assert RejectProxy.requests == 0, "Local title contacted proxy"

                def cli(*args):
                    return subprocess.run([str(binary), *args], stdout=subprocess.PIPE,
                                          stderr=subprocess.STDOUT, text=True,
                                          errors="replace", timeout=40, env=proxy_env)
                saved = db.read_bytes()
                info = cli("--db-info")
                assert info.returncode == 0 and "Records: 1" in info.stdout, info.stdout
                assert "Last modified (UTC):" in info.stdout, info.stdout
                assert cli("--db-info", "--offline").returncode == 0
                assert cli("--update-db", "--offline").returncode != 0
                assert cli("--db-info", str(release)).returncode != 0
                assert cli("--db-info", "--xiso").returncode != 0
                assert cli("--xiso").returncode != 0
                assert RejectProxy.requests == 0, RejectProxy.requests
                update = cli("--update-db")
                assert update.returncode != 0 and "Database update failed:" in update.stdout, update.stdout
                assert db.read_bytes() == saved, "Failed update changed database"
                assert RejectProxy.requests == 1, RejectProxy.requests
                db.unlink()
                missing_info = cli("--db-info")
                assert missing_info.returncode != 0 and "Status: unavailable" in missing_info.stdout
                assert RejectProxy.requests == 1, RejectProxy.requests
                destination = root / "online-outage"
                destination.mkdir()
                log = run(binary, "--xiso", release, destination, env=proxy_env)
                assert "Online title lookup unavailable; using offline naming." in log, log
                assert manifest(destination / "12345678.iso") == (expected_release, {"assets"})
                assert RejectProxy.requests == 2, RejectProxy.requests
            finally:
                proxy.shutdown()
                worker.join()
        print("PASS: offline presets, local-first network suppression, HTTPS outage fallback", flush=True)
        print("PASS: database CLI status, argument validation and failed-update preservation", flush=True)

        # Two dashboard packages in one content folder must be separate
        # inputs, even when the selected parent is several levels above.
        batch = root / "dashboard-batch"
        title = batch / "Content" / "0000000000000000" / "12345678" / "00004000"
        title.mkdir(parents=True)
        expected_one = fixture(title / "one", True, False, disc=1, discs=2)
        expected_two = fixture(title / "two", True, False, disc=2, discs=2)
        # Move both packages beside their matching headers, as on a real
        # dashboard content directory, rather than using wrapper folders.
        for name in ("one", "two"):
            (title / name / "package.data").rename(title / (name + ".data"))
            (title / name / "package").rename(title / name / (name + "-header"))
            (title / name / (name + "-header")).rename(title / (name + ".header"))
            (title / name).rmdir()
            (title / (name + ".header")).rename(title / name)
        db.parent.mkdir(parents=True, exist_ok=True)
        db.write_text(json.dumps([{"id": "12345678", "title": "Batch Game"}]), encoding="utf-8")
        batch_out = root / "batch-output"
        batch_out.mkdir()
        log = run(binary, "--xiso", "--offline", batch, batch_out, env=env)
        assert log.count("Successfully created:") == 2, log
        assert manifest(batch_out / "Batch Game (Disc 1).iso") == (expected_one, {"assets"})
        assert manifest(batch_out / "Batch Game (Disc 2).iso") == (expected_two, {"assets"})
        single_out = root / "single-package-output"
        single_out.mkdir()
        run(binary, "--xiso", "--offline", str(title / "one.data") + "/", single_out, env=env)
        assert manifest(single_out / "Batch Game (Disc 1).iso") == (expected_one, {"assets"})
        # Re-run the batch with only one destination present: exactly one
        # creation and one skip, with no suffix-named duplicate.
        existing = batch_out / "Batch Game (Disc 1).iso"
        before = hashlib.sha256(existing.read_bytes()).digest()
        (batch_out / "Batch Game (Disc 2).iso").unlink()
        log = run(binary, "--xiso", "--offline", batch, batch_out, env=env)
        assert "Converted: 1" in log and "Skipped: 1" in log and "Failed: 0" in log, log
        assert hashlib.sha256(existing.read_bytes()).digest() == before
        assert manifest(batch_out / "Batch Game (Disc 2).iso") == (expected_two, {"assets"})
        assert len(list(batch_out.iterdir())) == 2
        print("PASS: recursive batch discovery separates dashboard packages; mixed create/skip summary", flush=True)

        # Corrupt a payload sector (not the executable or directory header).
        # RC2 rejects the bad extent before writing. A retry after restoring
        # the same source must actually convert, not skip. The RC1 CTest
        # separately exercises exception unwinding after writing begins.
        interrupted = root / "interrupted"
        expected_interrupted = fixture(interrupted, True, False)
        fragment = interrupted / "package.data" / "Data0000"
        entry_sector_field = 8192 + 41*S + 4
        with fragment.open("r+b") as fp:
            fp.seek(entry_sector_field)
            saved_sector = fp.read(4)
            fp.seek(entry_sector_field)
            fp.write(struct.pack("<I", 0xFFFFFFFE))
        retry_out = root / "retry-output"
        retry_out.mkdir()
        for fmt in ("--xiso", "--extract", "--zar"):
            log = run(binary, fmt, "--offline", interrupted, retry_out, env=env,
                      fail="Filesystem extent out of bounds")
            assert "Converted: 0" in log and "Failed: 1" in log, log
            assert not list(retry_out.iterdir()), list(retry_out.iterdir())
        with fragment.open("r+b") as fp:
            fp.seek(entry_sector_field)
            fp.write(saved_sector)
        log = run(binary, "--xiso", "--offline", interrupted, retry_out, env=env)
        assert "Converted: 1" in log and "Skipped: 0" in log, log
        assert manifest(retry_out / "Batch Game.iso") == (expected_interrupted, {"assets"})
        assert len(list(retry_out.iterdir())) == 1

        # ZAR round trip tests the archive callbacks and temporary extraction.
        archive_out = root / "archive-output"
        archive_out.mkdir()
        run(binary, "--zar", "--offline", interrupted, archive_out, env=env)
        archive = archive_out / "Batch Game.zar"
        assert archive.is_file() and len(list(archive_out.iterdir())) == 1
        extract_out = root / "archive-extracted"
        extract_out.mkdir()
        run(binary, "--extract", "--offline", archive, extract_out, env=env)
        extracted = extract_out / "Batch Game"
        for name, (size, digest) in expected_interrupted.items():
            data = (extracted / name).read_bytes()
            assert len(data) == size and hashlib.sha256(data).hexdigest() == digest
        assert len(list(extract_out.iterdir())) == 1
        roundtrip = root / "archive-roundtrip"
        roundtrip.mkdir()
        run(binary, "--xiso", "--offline", archive, roundtrip, env=env)
        assert manifest(roundtrip / "Batch Game.iso") == (expected_interrupted, {"assets"})
        run(binary, "--xiso", "--offline", archive, roundtrip, env=env)
        assert len(list(roundtrip.iterdir())) == 1

        # A crash before publication may leave a hidden workspace. It must
        # never be discovered as a game or removed by another conversion.
        abandoned = batch / ".xgd-stage-abandoned"
        abandoned.mkdir()
        (abandoned / "incomplete.iso").write_bytes(b"unfinished")
        log = run(binary, "--xiso", "--offline", batch, batch_out, env=env)
        assert "Converted: 0" in log and "Skipped: 2" in log and "Failed: 0" in log, log
        assert (abandoned / "incomplete.iso").read_bytes() == b"unfinished"
        print("PASS: failed output cleanup, retry, ZAR round trip and stale stage exclusion", flush=True)

        # Empty files, both encodings of empty directories, and a child
        # directory table whose linked nodes cross a sector boundary.
        expected_dirs = {"assets", "empty-dir", "padded-empty-dir", "assets/nested-empty"}
        for enhanced in (False, True):
            label = "enhanced" if enhanced else "standard"
            src = root / ("empty-" + label)
            expected_empty = fixture(src, enhanced, False, empty_entries=True)
            assert manifest(src) == (expected_empty, expected_dirs)
            listing = run(binary, "--list", "--offline", src, env=env)
            assert "zero.bin (0 bytes)" in listing and "empty.bin (0 bytes)" in listing, listing
            modes = [("full", ["--xiso", "--full-scrub"])]
            if not enhanced:
                modes.extend([("partial", ["--xiso", "--partial-scrub"]),
                              ("raw", ["--xiso"])])
            for mode, flags in modes:
                dest = root / ("empty-" + label + "-" + mode)
                dest.mkdir()
                run(binary, *flags, "--offline", src, dest, env=env)
                assert manifest(dest / "Batch Game.iso") == (expected_empty, expected_dirs)
            dest = root / ("empty-" + label + "-extract")
            dest.mkdir()
            run(binary, "--extract", "--offline", src, dest, env=env)
            extracted = dest / "Batch Game"
            files = {p.relative_to(extracted).as_posix(): (p.stat().st_size,
                        hashlib.sha256(p.read_bytes()).hexdigest())
                     for p in extracted.rglob("*") if p.is_file()}
            dirs = {p.relative_to(extracted).as_posix()
                    for p in extracted.rglob("*") if p.is_dir()}
            assert (files, dirs) == (expected_empty, expected_dirs)
        print("PASS: empty files, empty directories, multi-sector table and scrub modes", flush=True)

        # Both layouts require Data0000..DataNNNN in a single directory.
        for enhanced in (False, True):
            label = "enhanced" if enhanced else "standard"
            for defect in ("gap", "mixed", "missing-first"):
                src = root / (label + "-" + defect)
                fixture(src, enhanced)
                package = src / "package.data"
                if defect == "gap":
                    (package / "Data0001").rename(package / "Data0002")
                elif defect == "mixed":
                    (package / "other").mkdir()
                    (package / "Data0001").rename(package / "other" / "Data0001")
                else:
                    (package / "Data0000").unlink()
                run(binary, "--list", "--offline", src, env=env,
                    fail="Missing, unexpected or mixed SVOD data fragment")
        # Case differences must not change the fragment order.
        src = root / "mixed-case-fragments"
        expected_case = fixture(src, False)
        (src / "package.data" / "Data0000").rename(src / "package.data" / "data0000")
        dest = root / "mixed-case-output"
        dest.mkdir()
        run(binary, "--xiso", "--full-scrub", "--offline", src, dest, env=env)
        assert manifest(dest / "Batch Game.iso") == (expected_case, {"assets"})
        print("PASS: standard/enhanced fragment sequence and package containment", flush=True)

        # Corruption below the executable search path must be rejected by
        # the full directory traversal, including raw and partial-scrub modes.
        for enhanced in (False, True):
            label = "enhanced" if enhanced else "standard"
            shift = 998 if enhanced else 0
            for defect, offset, data, error in [
                ("cycle", 64+2, struct.pack("<H", 16), "Cyclic or repeated directory node"),
                ("link", 2, struct.pack("<H", 512), "Directory link out of bounds"),
                ("short-header", 2, struct.pack("<H", 511), "Directory link out of bounds"),
                ("name", 64+13, b"\xff", "Directory entry name out of bounds"),
                ("directory-cycle", 64+4, struct.pack("<II", 40+shift, S),
                 "Cyclic or repeated directory table"),
            ]:
                src = root / (label + "-malformed-" + defect)
                fixture(src, enhanced, False)
                part = src / "package.data" / "Data0000"
                # The cycle/link cases mutate the assets table. The last
                # case turns the assets root entry into a link to its parent.
                sector = 40 if defect == "directory-cycle" else 41
                # Force the name case to reach a valid header close to EOF.
                if defect == "name":
                    with part.open("r+b") as fp:
                        fp.seek(8192 + 41*S + 2)
                        fp.write(struct.pack("<H", 500))
                        fp.seek(8192 + 41*S + 2000)
                        fp.write(struct.pack("<HHIIBB", 0, 0, 60+shift, 1, 0x20, 255))
                else:
                    with part.open("r+b") as fp:
                        fp.seek(8192 + sector*S + offset)
                        fp.write(data)
                dest = root / (label + "-rejected-" + defect)
                dest.mkdir()
                run(binary, "--list", "--offline", src, env=env, fail=error)
                for flags in (["--xiso"], ["--xiso", "--full-scrub"], ["--xiso", "--partial-scrub"]):
                    run(binary, *flags, "--offline", src, dest, env=env, fail=error)
                    assert not list(dest.iterdir()), list(dest.iterdir())
        print("PASS: directory cycles, links, truncated headers and names rejected across traversal modes", flush=True)

        # Exercise names rejected by the common extraction policy.
        def replace_sibling_name(src, name):
            with (src / "package.data" / "Data0000").open("r+b") as fp:
                fp.seek(8192 + 40*S + 128 + 13)
                fp.write(bytes([len(name)]) + name)

        for i, name in enumerate([b"assets/extra.bin", b"file:stream",
                                   b"NuL.txt", b"trailing.", b"ASSETS"]):
            src = root / f"unsafe-name-{i}"
            fixture(src, True, False)
            replace_sibling_name(src, name)
            dest = root / f"unsafe-extract-{i}"
            dest.mkdir()
            error = "Extraction path collision" if name == b"ASSETS" else "Unsafe extraction path"
            run(binary, "--extract", "--offline", src, dest, env=env, fail=error)
            assert not list(dest.iterdir()), list(dest.iterdir())

        src = root / "safe-dotted-name"
        expected_safe = fixture(src, True, False)
        replace_sibling_name(src, b"release..notes")
        expected_safe["release..notes"] = expected_safe.pop("assetsLib.dll")
        dest = root / "safe-dotted-output"
        dest.mkdir()
        run(binary, "--extract", "--offline", src, dest, env=env)
        for name, (size, digest) in expected_safe.items():
            data = (dest / "Batch Game" / name).read_bytes()
            assert len(data) == size and hashlib.sha256(data).hexdigest() == digest
        print("PASS: unsafe extraction paths rejected and safe dotted names preserved", flush=True)

        # On Linux the writer can represent a Windows-reserved filename
        # inside a synthetic ZAR. Both extraction and unpack-to-image
        # must reject it, without leaving the private staging tree.
        if os.name != "nt":
            src = root / "unsafe-zar-source"
            fixture(src, True, False)
            replace_sibling_name(src, b"NUL.txt")
            zar_out = root / "unsafe-zar-output"
            zar_out.mkdir()
            run(binary, "--zar", "--offline", src, zar_out, env=env)
            archive = zar_out / "Batch Game.zar"
            for fmt in ("--extract", "--xiso"):
                dest = root / ("unsafe-zar-" + fmt[2:])
                dest.mkdir()
                run(binary, fmt, "--offline", archive, dest, env=env,
                    fail="Unsafe extraction path")
                assert not list(dest.iterdir()), list(dest.iterdir())
            print("PASS: unsafe ZAR extraction and temporary unpacking rejected", flush=True)

        mixed = root / "rc4-mixed"
        mixed.mkdir()
        bad = mixed / "a-invalid"
        fixture(bad, True, False)
        with (bad / "package.data" / "Data0000").open("r+b") as fp:
            fp.seek(0x2000+20)
            fp.write(struct.pack("<I", 0xFFFFFFFF))
        fixture(mixed / "m-skipped", True, False, disc=2, discs=2)
        expected_good = fixture(mixed / "z-good", True, False)
        dest = root / "rc4-mixed-output"
        dest.mkdir()
        existing = dest / "Batch Game (Disc 2).iso"
        existing.write_bytes(b"existing output")
        log = run(binary, "--xiso", "--offline", mixed, dest, env=env,
                  fail="Filesystem extent out of bounds")
        assert "Converted: 1" in log and "Skipped: 1" in log and "Failed: 1" in log, log
        assert existing.read_bytes() == b"existing output"
        assert manifest(dest / "Batch Game.iso") == (expected_good, {"assets"})
        assert len(list(dest.iterdir())) == 2
        log = run(binary, "--xiso", "--offline", mixed / "z-good", dest, env=env)
        assert "Converted: 0" in log and "Skipped: 1" in log and "Failed: 0" in log, log
        print("PASS: CLI exit status and continued processing after individual failure", flush=True)

        # The same GUI CSV schema must work with original .data package
        # paths and exact output filenames, including already existing ISOs.
        verifier = Path(__file__).resolve().with_name("verify_conversion.py")
        game_list = root / "game_list.csv"
        columns = ["game_title", "title_id", "media_id", "disc_number", "disc_count",
                   "source_format", "source_path", "source_parts", "output_path", "status", "details"]
        good = ['Game, "quoted" \u00e9', "12345678", "00000001", "1", "1",
                "SVOD/GoD", str(mixed / "z-good" / "package.data"), "1",
                str(dest / "Batch Game.iso"), "created", "Created:\nexample"]
        skipped = good.copy()
        skipped[9] = "skipped"

        def verify_rows(rows, expected_exit, summary):
            with game_list.open("w", encoding="utf-8", newline="") as stream:
                writer = csv.writer(stream)
                writer.writerow(columns)
                writer.writerows(rows)
            proc = subprocess.run([sys.executable, str(verifier), "--csv", str(game_list)],
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                  text=True, encoding="utf-8", errors="replace", timeout=120)
            assert proc.returncode == expected_exit and summary in proc.stdout, proc.stdout
            return proc.stdout

        assert 'Game, "quoted" \u00e9' in verify_rows(
            [good, skipped], 0, "Passed: 2 | Failed: 0 | Errors: 0 | Unverified: 0")
        pending = good.copy()
        pending[8], pending[9] = "", "pending"
        missing = good.copy()
        missing[8] = str(root / "missing.iso")
        verify_rows([missing, pending, good], 2, "Passed: 1 | Failed: 0 | Errors: 1 | Unverified: 1")
        verify_rows([], 2, "0 game(s)")
        # A different valid disc is not a successful match, even when
        # conversion marked the destination as an existing-file skip.
        mismatch = good.copy()
        mismatch[6] = str(mixed / "m-skipped" / "package.data")
        mismatch[9] = "skipped"
        verify_rows([mismatch, good], 1, "Passed: 1 | Failed: 1 | Errors: 0 | Unverified: 0")
        verify_rows([good], 0, "Passed: 1 | Failed: 0 | Errors: 0 | Unverified: 0")
        print("PASS: GUI CSV batch verification, quoting, skips, mismatch and incomplete rows", flush=True)

        source = root / "bad"
        fixture(source, True, False)
        part = source / "package.data" / "Data0000"
        with part.open("r+b") as f:
            f.seek(0x2000+20)
            f.write(struct.pack("<I", 0xFFFFFFFF))
        run(binary, "--list", "--offline", source, fail="Filesystem extent out of bounds")
        print("PASS: invalid root sector rejected")
        fixture(root / "missing", True, False)
        (root / "missing" / "package").unlink()
        run(binary, "--list", "--offline", root / "missing", fail="valid companion SVOD metadata is missing")
        print("PASS: missing Enhanced GDF header rejected")
        fixture(root / "count", True, False)
        h = root / "count" / "package"
        with h.open("r+b") as f:
            f.seek(0x39D)
            f.write((2).to_bytes(4,"big"))
        run(binary, "--list", "--offline", root / "count", fail="fragment count does not match")
        print("PASS: fragment count mismatch rejected")
    print("All synthetic regression tests passed.")


if __name__ == "__main__":
    main()
