# Changelog

## Unreleased — Xbox 360 conversion reliability

Changes relative to the upstream 1.0.0 codebase:

- Linux build fixes, standard and Enhanced GDF SVOD reading and independent
  file-manifest verification.
- Correct directory-prefix handling, sector/hash/fragment boundaries,
  zero-byte files, empty directories and malformed directory rejection.
- Local title database, offline mode, explicit database update/status,
  optional bounded HTTPS metadata lookup, and disc-aware Xbox 360 filenames.
- Recursive batch discovery, GUI title previews, per-game results and safe
  existing-output skips.
- Private staged output, checked write/close/rename operations, cleanup and
  retry on controlled failures, and cooperative GUI pause/cancel/close.
- Extraction path containment and nonzero CLI exit status on failure.
- Checked queue selection, CSV export and read-only batch verification.
- Linux/Windows build documentation, separate GUI/CLI dependencies,
  checked dependency setup and removal of tracked generated build files.

The first release targets Linux x64 (verified on Linux Mint). Windows
validation and binary distribution are deferred.

No release tag or binary is published by this changelog. Final versioning
and publication are gated by RELEASE.md.
