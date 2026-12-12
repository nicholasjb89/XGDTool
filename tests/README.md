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

## Local Xbox 360 title database (stage 1)

The local reader consumes the [x360db index](https://github.com/xenia-manager/x360db)
from disk, without network requests. Stage 2 now uses it for Xbox 360 naming
before optional online lookup, including when --offline is specified.
No third-party database is committed;
redistribution terms must be clarified before bundling.

```sh
cmake -S . -B build-debug -DENABLE_GUI=OFF -DCMAKE_BUILD_TYPE=Debug -DXGDTOOL_BUILD_TESTS=ON
cmake --build build-debug -j2
ctest --test-dir build-debug --output-on-failure
./build-debug/test_title_database --database "$HOME/.local/share/XGDTool/database/games.json"
```

The deterministic test uses invented records, validates exact/alternative Title ID
matching and Media ID disambiguation, rejects malformed and empty databases, and
checks that an unsuccessful reload does not discard the previously loaded index.
The optional real-index command prints the record count and three sample lookups;
it is diagnostic, not a required network-dependent test.

The synthetic SVOD integration tests also isolate the user's database via temporary
XDG_DATA_HOME/LOCALAPPDATA directories, exercise missing, malformed and unknown
metadata fallbacks, and verify Media ID disambiguation, safe path components and
complete output file integrity after local naming.

Stage 3 writes Xbox 360 XISOs directly into the chosen output directory.
Unknown titles use their eight-digit Title ID; valid multi-disc metadata adds
a (Disc N) suffix. The Stage 6 extension supersedes alternate release names:
existing primary output paths (including numbered split-image names) are
skipped, without automatic suffixes or overwriting. Other formats retain
their existing layouts. Auxiliary-file conflicts remain errors; private temporary workspaces are never reused. This preflight protects ordinary sequential conversions,
not concurrent external writers. Existence is not an integrity check.
Tests exercise disc numbering, same-name releases, existing file preservation,
case-insensitive split collisions, Windows reserved names and UTF-8 truncation.

The metadata fixture also exercises fragment discovery under a parent directory
containing "data", ignoring unrelated files and the companion header, and uses
an intentionally byte-reversed competing Media ID to detect host-endian lookup errors.

## Optional online metadata (stage 4)

XboxUnity and Repackinator are optional fallbacks. The local Xbox 360 database
is checked first even when online lookup is permitted. Requests use HTTPS,
HTTPS-only redirects (maximum five), a three-second connection timeout and
10-second total timeout per request, and bounded response buffers (32 MiB for
metadata, 1 MiB for icons). Failure or invalid metadata falls back to offline
naming. Icons are optional, checked for a PNG signature and attempted at most
once per title helper. No unrelated connectivity probe is made. Auto presets
preserve --offline. The unity_response unit test uses synthetic JSON; the SVOD
suite uses a loopback-only rejecting proxy to check offline, local-first and
outage behavior without contacting XboxUnity.

## Database maintenance (stage 5)

The title_database unit test covers initial installation, invalid replacement
preservation, valid replacement, invalid destination and staging cleanup.
The CLI integration suite checks --db-info, missing databases, --offline,
mutually exclusive commands and preservation of the installed file after
a synthetic network outage. Updates use a 30-second request timeout and the
same HTTPS and bounded response rules as other metadata. The staging file
is validated using TitleDatabase and renamed over the existing file without
removing it first. This is ordinary same-filesystem replacement, not a
power-loss durability guarantee. Concurrent successful updates are last-writer-wins.
A successful real download is an optional manual check:

```sh
./build-debug/XGDTool --db-info
./build-debug/XGDTool --update-db
./build-debug/XGDTool --db-info
```

## GUI integration (stage 6)

Build with ENABLE_GUI=ON separately from the CLI. Manual smoke checks:

1. Launch with the installed index: the Title Database row shows the count; Details shows the path and status. With an isolated empty XDG_DATA_HOME (or LOCALAPPDATA), it shows missing/invalid without preventing conversion.
2. Update Database downloads through the shared validated updater; the UI remains responsive and competing processing controls are disabled until completion. Check success, and test an unavailable network/proxy while retaining the prior database.
3. Enable Offline Mode: update is disabled; both XISO and Xenia presets still use the local index. Convert a known SVOD into a fresh output directory and check the actual flat filename in Output / Result. Double-click the row to see the full path.
4. Convert the same input again: it reports Skipped - already exists, not a failure. Double-click the row for the existing path. Verify that the prior file is unchanged and no suffix-named image is created. Add a new game and rerun to verify a mixed converted/skipped summary.
5. Check resizing, control clipping, pause/resume/cancel behavior, and that cancelled batches do not start remaining inputs. Repeat on Windows before release.

The list reports actual output paths after conversion rather than speculative previews. No GUI automation or cross-platform UI verification is claimed.

### Stage 6 extension: conversion queue

Add Files and Add Directory append independently; selecting a parent scans up to
ten directory levels without following nested symlinks. Each SVOD .data package
is its own input. Split-image sets and canonical-path duplicates are queued once.
Remove Selected (supports multiple rows) and Clear All affect the queue only,
never source files. Process Checked uses the exact visible queue, in its insertion
order, with one output directory and the selected settings.

Previews read executable metadata with no network requests: the local database
provides Xbox 360 titles and valid disc numbers; an XBE certificate provides OG
Xbox titles. Missing/ambiguous titles show Unknown Game [Title ID]. ZAR preview
uses its filename without extracting the archive. Invalid inputs show an error
and do not block other rows. Adding a large tree reads metadata on the UI thread
with a busy cursor. Double-click for source paths, IDs and conversion results.
After an explicit database update the queue titles are refreshed.

Manual GUI checks: append two independent game directories, add one again,
add a parent containing multiple SVOD packages, remove one selected row, and
verify Process Checked produces only the remaining outputs. Add a corrupt image
and verify it is marked invalid and other games still convert. Cancel a picker
and verify that the existing queue and results remain intact. Clear All must
leave source and output files unchanged. The CLI synthetic suite also checks
that nested dashboard packages become separate conversions.

## RC1 — Transactional output creation

Conversion writes into a uniquely created .xgd-stage-* directory beside the
intended output, not into the final filename. Explicit writer close and rename
errors fail the conversion. After successful finalization the completed file(s)
or directory tree are renamed to the requested destination. Existing output
names are checked again before publication, including split families. Controlled
publication failures roll back already moved members of a split set where
possible. Controlled failures, skips and cancellation clean only the current
run's staging directories. Archive-to-image temporary extraction uses its own
private staging directory. A leftover workspace from a killed process is ignored
by discovery and is not automatically deleted; inspect/remove it manually.

This is not a filesystem durability guarantee, a concurrent-writer lock or
an atomic commit of multiple split files. Abrupt termination during multi-file
publication can leave a partial set, and existing output files from older versions
are not retroactively validated. GUI cancellation synchronization and extraction
path validation remain separate RC3/RC4 tasks.

The output_stage CTest exercises exception unwinding, explicit close failure,
retry, destination conflicts, small split parts and directory publication.
The SVOD suite exercises invalid payload extents, stage cleanup, successful
retry, ZAR round-trip and stale staging directory exclusion. Manual GUI check:
cancel an in-progress large XISO conversion, ensure no final output exists, then
retry to completion and check that a third attempt skips the completed image.

## RC2 — Filesystem integrity

Both SVOD layouts require a consecutive case-insensitive Data0000..DataNNNN
sequence in a single fragment directory; symlinked fragments are not followed.
Enhanced GDF still requires its existing validated companion metadata. Legacy
standard SVOD may omit the companion header; the fragment sequence alone
cannot prove a missing final fragment if the remaining files are structurally
valid.

Directory listing and partial-scrub sector collection share the same checked
traversal. Newly created images also validate the full directory tree before
writing, including raw-sector conversion. The parser rejects repeated nodes or
tables, invalid links, truncated headers/names, duplicate paths and out-of-range
nonempty extents. Empty files need no payload sectors; both zero-sized and padded
empty directory tables are retained. Reauthoring calculates output size from all
allocated extents; sequential writers omit zero-length payload writes.

Synthetic tests exercise both layouts, empty file hashes, empty directory paths,
multi-sector tables, raw/partial/full scrub, extraction, fragment numbering and
package mixing, and malformed directory links and names. RC1's corrupt-payload
fixture now fails earlier during extent validation; the output_stage CTest still
exercises interruption after an actual write. These checks are structural, not
SVOD hash/signature verification or a complete untrusted-input security audit.

## RC3 — GUI processing safety

Each Process Checked creates one ProcessingControl session. GUI pause/resume/cancel
commands change only this synchronized state; readers, writers and extractors
are owned exclusively by the coordinator worker. Cancel is sticky for the batch
and wakes a paused worker. Checkpoints cover input preparation, directory/AVL
traversal, payload writing, archive operations and GoD hash-table generation.
Compression workers finish the current submitted work before the coordinator
can unwind. A checkpoint immediately before staged publication prevents a
cancelled item from being published if cancellation has reached that boundary.
Once publication begins, it is allowed to finish so a multi-file set is not
abandoned halfway through. Cancel is cooperative, not an asynchronous thread
kill; a blocking I/O call or online metadata request can delay acknowledgement.

Cancelled rows are separate from failed rows; later rows remain pending. A new
batch has fresh control state. Window close requests cancel active conversion
and wait for worker completion without destroying the frame/event target. A
non-vetoable close joins synchronously. Database update is not cancellable; a
close during it waits for its existing bounded request and finalization.

CTest processing_control covers cancellation before processing, pause/resume,
cancel while paused, scoped session isolation, cancellation before publication,
and successful retry with a new session. It is a headless state-machine test,
not an automated wxWidgets event test.

Manual GUI smoke checks (use a fresh output directory and large source):
1. Pause during conversion, resume, and verify the resulting image.
2. Pause and cancel without resuming; verify the active row says Cancelled,
   no final output or private stage remains, and later rows remain pending.
3. Cancel immediately after Process Checked, including during preparation.
4. Retry and verify completed images skip while unfinished games convert.
5. Close the frame during running and paused conversions and confirm it exits
   after cleanup. Repeat during a database update (wait for completion).
6. Repeat several batches and rapid pause/resume/cancel sequences. Check that
   no previous-batch results or progress updates are applied to a new batch.

## RC4 — Extraction and CLI correctness

Disc extraction no longer changes the working directory. Both disc and ZAR
extraction (including temporary unpacking for conversion) validate raw names
and destination paths, reject reserved device names, separators, dot components,
control characters, stream syntax and trailing dots/spaces, and retain benign
names containing adjacent dots. New directories and files must remain inside
an empty staging tree. Existing leaves, aliases, case-colliding names and
redirected parents are rejected rather than silently skipped or overwritten.
RC1 removes the stage on controlled failure. This assumes other processes are
not concurrently modifying the stage; it is not a hardened OS sandbox.

CLI conversion and listing return 0 if all entries succeed or skip, and 1 if
any fail or processing is cancelled. Later inputs are still attempted after
individual failures. Parser and database command statuses are unchanged.

CTest extraction_paths tests filename policy, nesting, collisions, existing
leaves and symlink containment (when the platform permits creating symlinks).
The SVOD suite tests actual extraction, unsafe-name cleanup, valid dotted
names, unsafe ZAR unpacking on Linux, and mixed batch exit status. Controlled
regression failures must now return 1. Existing ZAR round-trip and transactional
output tests remain in the suite.

### Export and verify a game list

In the GUI, add the original Xbox 360 backup directory, select the directory
containing the converted XISOs, choose XISO (with splitting disabled), and
run Process Checked. Existing outputs are skipped without rewriting them. Click
**Export Game List** and save `game_list.csv`. The CSV records game titles,
Title IDs, Media IDs, disc information, absolute source paths, actual output
paths, and queue results. Each SVOD package has its own row; the source path
points to its individual `.data` directory.

Run the independent, read-only verifier from the repository root:

```bash
python3 tests/verify_conversion.py --csv /path/to/game_list.csv
```

Every mapped created/skipped row is compared by file names, directories,
sizes and SHA-256 hashes. No output filename is guessed from the game title.
The verifier continues after mismatches or per-game read errors and prints a
batch summary. Exit codes: 0 = every row passed; 1 = mismatched contents;
2 = read error, unsupported/unprocessed row, invalid CSV or empty list.
Errors/unverified rows take precedence over content mismatches for exit status.
Single-pair verification with two positional paths remains supported.

You can export the queue before processing for identification purposes, but
pending/failed/cancelled rows and multi-output conversions have no verified
output mapping. CSV verification supports SVOD and single-file XISO sources
with single-file XISO output; split images and other formats are unverified.
An existing-name skip is only a candidate mapping, not proof of integrity.
Keep the original `.data` directory and its companion package header available.
If files are moved, re-export or correct the paths in the CSV. Relative paths
are resolved against the CSV's directory. CSV text is UTF-8 and fields are
quoted; titles/details are data, not spreadsheet formulas.

## Game list CSV regression

The `game_list_csv` CTest checks the GUI's CSV quoting and field schema.
The synthetic SVOD suite invokes the verifier with CSVs containing valid
created/skipped mappings, quoted Unicode titles, mismatched images, missing
outputs, pending rows and an empty list. Manual GUI smoke test: add two
original packages (including separate discs if available), select an existing
ISO directory, process/skip, export, and run the command above. Confirm the
CSV contains the exact `.data` and `.iso` paths and both rows pass. Also export
before processing to check that pending rows have blank output paths.

### Select games to process or export

Every newly added game is checked by default. Uncheck a row to leave it in the
queue without processing it. Check All and Uncheck All provide bulk selection.
Process Checked processes only checked rows, preserving unchecked rows' previous
results and output mappings. Export Game List exports only checked rows, using
the existing CSV schema. Check all games to export the complete queue. No checked
rows disables processing and export. Selection is locked while processing or
updating the database, and preserved when refreshing titles or adding/removing
other games. The Use column uses wxDataViewListCtrl toggle cells, available in wxWidgets 3.0 and later.

## Checked queue regression

`queue_selection` tests default selection, sparse selected indices, independent
batch snapshots, no selection, added rows and removal. Manual GUI checks: add
three games, uncheck the first and third, process the middle game, confirm only
its row changes, and export the CSV (only the middle row). Uncheck All disables
Process Checked and Export Game List; Check All restores them. Add another game
and refresh titles while a subset is checked; prior selection is retained and
new rows are checked. Verify selection cannot change during processing/pause.
