#!/usr/bin/env python3
"""Deterministic CLI integration tests; uses sparse synthetic SVOD files only."""
import argparse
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


def fixture(base, enhanced, two_parts=True, media_id=1, title_id=0x12345678, disc=1, discs=1):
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
        child = entry("assets", 41, S, 0x10, right=32)
        root[64:64+len(child)] = child
        sibling = entry("assetsLib.dll", 61, len(expected["assetsLib.dll"]))
        root[128:128+len(sibling)] = sibling
        put(40, root)
        table = bytearray(S)
        a = entry("cross_hash.bin", 407, len(expected["assets/cross_hash.bin"]), right=16)
        b = entry("cross_part.bin", part_cross, len(expected["assets/cross_part.bin"]))
        table[:len(a)] = a
        table[64:64+len(b)] = b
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
    # The current CLI can exit 0 even when processing failed.
    if p.returncode < 0:
        raise AssertionError(f"Process killed by signal {-p.returncode}\n{log[-4000:]}")
    if fail:
        if fail not in log or "Failed to process input" not in log:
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
        # This fails after the writer opens its staging file. A retry after
        # restoring the same source must actually convert, not skip.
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
                      fail="GoD byte range out of bounds")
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

        source = root / "bad"
        fixture(source, True, False)
        part = source / "package.data" / "Data0000"
        with part.open("r+b") as f:
            f.seek(0x2000+20)
            f.write(struct.pack("<I", 0xFFFFFFFF))
        run(binary, "--list", "--offline", source, fail="GoD byte range out of bounds")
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
