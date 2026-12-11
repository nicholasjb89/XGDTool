# SVOD regression and integrity tests

Requires Python 3 and a compiled XGDTool CLI. No third-party Python packages or copyrighted game data are needed for synthetic tests.

```sh
python3 tests/test_svod.py ./build/XGDTool
```

The tests create temporary sparse fragments for both standard and Enhanced GDF layouts, list and reauthor each fixture, and compare every file against deterministic expected hashes. Payloads cross hash-table and fragment boundaries. Invalid root sectors, missing headers and mismatched fragment counts must fail gracefully. Each CLI invocation has a 120-second timeout. Sparse files need a filesystem supporting sparse allocation; outputs are small. The fixture XEX is not executable.

To verify a real conversion (read-only, no extracted duplicate needed):

```sh
python3 tests/verify_conversion.py /path/to/installed/game /path/to/converted.iso
```

This independently reads both filesystems, comparing case-sensitive paths, directory names, sizes and SHA-256 hashes of every file, including empty files. Exit codes: 0 match, 1 mismatch, 2 read/format error. Only standard multi-fragment SVOD, Enhanced GDF multi-fragment SVOD and single-file XISO with a volume descriptor at 0x10000 are covered. Hash-table signatures, padding, metadata timestamps and executable functionality are not verified. A playable-game smoke test in an emulator remains necessary. Report any mismatches; do not delete the original backup based on conversion success alone.

The independent parser is intentionally small and designed for local, trusted backups, not arbitrary untrusted packages.
