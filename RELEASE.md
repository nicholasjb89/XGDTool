# Release preparation and validation

This fork is a release candidate, not a published binary release. Keep the
upstream license, notices and history. Choose the final fork version and tag
after the release gates below pass; the embedded upstream version remains
1.0.0 until then. Do not rewrite history or bundle user game images or the
downloaded title database.

## Release scope

The first fork release targets Linux x64 only, with Linux Mint as the
verified environment. Windows build instructions remain available, but
Windows is unverified and Windows binaries will not be published with this
release. Windows validation is deferred, not a release blocker.

## Recorded evidence

- RC1–RC4 automated regression suites were reported passing on Linux Mint
  (5 CTest tests at RC4, plus all synthetic SVOD cases).
- On the subsequent CSV/checked-queue build, ten original SVOD-to-XISO
  comparisons passed. Four previously created ISOs had missing entries;
  reconversion and retest of those four passed with matching paths, file
  sizes, directories and SHA-256 hashes:
  - SplitSecond: 163 files, 57 directories.
  - Dragon's Dogma Dark Arisen: 43,290 files, 1,988 directories.
  - Banjo-Kazooie Nuts & Bolts: 1,981 files, 311 directories.
  - Rainbow Six Vegas: 2,738 files, 120 directories.
- Combined evidence: 14 valid packages passed across the two runs using
  the replacement outputs for the four failures. One empty package left
  after a failed Xbox disc installation was excluded. Ten initial ISOs
  were not all regenerated with the same commit.
- User reported a real disk-full failure followed by successful retry after
  freeing space; the four reconverted images subsequently verified.
- RC5A clean Linux build and regression tests were reported passing by the
  maintainer at `57a49c9bd8d82fb45ad4471cf2c80833be5c4327`. Individual
  test logs and toolchain versions were not supplied.
- GUI queue selection and export were exercised on Linux. This does not
  establish comprehensive GUI coverage, emulator compatibility, Windows
  compatibility or original disc signature equivalence.

### Emulator launch smoke tests

Maintainer reported that seven converted Xbox 360 games reached at least
their title screens: BioShock Infinite, Halo 3, Halo: Reach, Battlefield 3,
Banjo-Kazooie: Nuts & Bolts, Dragon's Dogma and Burnout Paradise.
See README.md. Full gameplay, emulator version/settings and exact
per-game conversion revision were not established by this report.
These results are distinct from the 14-package filesystem integrity tests.

### Final Linux GUI smoke tests

Maintainer-reported results, December 12, 2026, on the RC5A Linux build
(`57a49c9bd8d82fb45ad4471cf2c80833be5c4327`; subsequent changes were
documentation only):

| Test | Result |
| --- | --- |
| Queue selection | PASS |
| CSV export | PASS |
| Pause and resume | PASS |
| Cancel during conversion | PASS |
| Cancel while paused | PASS |
| Close during conversion | PASS |
| Close while paused | PASS |
| Existing output protection | PASS |
| File extraction | PASS |

All nine smoke tests passed. The earlier real-world disk-full recovery
also passed. These are maintainer-reported functional checks, not a claim
of exhaustive coverage or independent reproduction. Toolchain versions
and final packaged artifact validation remain outstanding.

Do not publish private source paths or game data in release notes.

## Required release gates

- [x] Clean Linux x64 CLI build, all seven CTest tests, full synthetic suite
  (maintainer reported all tests passed at RC5A).
- [x] Clean Linux x64 GUI build and smoke tests (maintainer reported 9/9
  passing on December 12, 2026; disk-full recovery previously demonstrated).
- [ ] Record exact tested commit, platform/toolchain, build mode and results.
  Keep real-world filesystem verification separate from emulator launch/play.
- [ ] Review licensing/provenance of inherited code, bundled attach.xbe,
  RepackList and linked dependencies. Confirm corresponding source and
  notices can be distributed; resolve any incompatibilities before binary
  publication. Preliminary findings: [LICENSING_REVIEW.md](LICENSING_REVIEW.md).
  Extract-xiso advertising-clause compatibility and embedded attach-XBE
  provenance remain blockers; separate downloads do not resolve incorporated-code rights.
- [ ] Choose fork version/tag; update embedded version/date consistently.
- [ ] Build final Linux x64 release artifacts from the tested source revision. Include
  license/attribution and dependency notices, verifier and usage instructions,
  corresponding source and pinned submodule references as applicable.
- [ ] Generate SHA-256 checksums and validate packaged binaries before
  publishing a GitHub release. Do not label untested platforms supported.

Build commands are in README.md and detailed regression checks in
tests/README.md. Use fresh directories, not the formerly tracked build-debug
tree. Retain the original backups and compare manifests before discarding
old images. For upstream contribution, separate reader correctness, output
safety, metadata, GUI workflow and build changes into focused PRs; avoid
including local build artifacts.
