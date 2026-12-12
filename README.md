# XGDTool

XGDTool is an OG Xbox and Xbox 360 disc utility for converting and extracting supported game image formats. This fork of [wiredopposite/XGDTool](https://github.com/wiredopposite/XGDTool) focuses on reliable conversion of Xbox 360 dashboard-installed SVOD backups into single-file XISOs, offline title naming, and batch verification. Both GUI and CLI builds are available.

**Platform status:** Linux x64 is the release target, verified on Linux Mint.
Windows build instructions are retained for experimental use; Windows is
untested in this fork and is not included in the first binary release.

See [CHANGELOG.md](CHANGELOG.md) for fork changes and [RELEASE.md](RELEASE.md) for validation status, build checks and release gates. Use your own legitimately obtained game backups. Keep the originals until verification succeeds.

## Emulator launch testing (Linux)

The maintainer tested converted Xbox 360 images in their Linux emulation
setup. Each of the following games reached at least its title screen:

| Game | Minimum observed result |
| --- | --- |
| BioShock Infinite | Title screen reached |
| Halo 3 | Title screen reached |
| Halo: Reach | Title screen reached |
| Battlefield 3 | Title screen reached |
| Banjo-Kazooie: Nuts & Bolts | Title screen reached |
| Dragon's Dogma | Title screen reached |
| Burnout Paradise | Title screen reached |

These are seven successful launch smoke tests, not full gameplay or
compatibility certifications. Emulator version and per-game settings
were not recorded for this test report. Filesystem integrity verification
is a separate test: 14 valid SVOD-to-XISO package comparisons passed
across the earlier verification runs. See [RELEASE.md](RELEASE.md).

## Features
- Supports conversion between following formats:
    - ISO / XISO
    - Extracted files (Xex / Xbe / HDD Ready)
    - GoD / Games on Demand
    - CCI
    - CSO
    - ZAR
- Seamless conversion, e.g. you can directly extract a GoD image, convert an ISO to ZAR archive, or extracted directory to CCI archive, without writing any temporary files. The only format requiring temporary files is ZAR when provided as input.
- Image scrubbing ("Partial Scrub"), gets rid of random padding and trims the output file to the shortest length possible.
- Image reauthoring ("Full Scrub"), completely rewrites the structure of the disc for the smallest possible output file.
- Image authoring, takes your extracted files and creates a new image with them.
- Multithreaded compression for CCI and CSO formats.
- Batch processing, a folder full of different game formats can be batch converted to a single format.
- Automatically finds split files when only one part is provided as an input path, assuming they're named in this format: ```name.1.extension``` ```name.2.extension```.
- Option to select your target app/machine (Xemu, Xenia, OG Xbox, Xbox 360) and let XGDTool decide which settings to use.
- Attach XBE generation for OG Xbox.
- Local Xbox 360 title database for offline naming, with optional online fallback.

## CLI Usage
```XGDTool.exe <output_format> <settings_flags> <input_path> <output_directory>```

or on Linux

```XGDTool <output_format> <settings_flags> <input_path> <output_directory>```

Settings flags and output directory are optional.

### Output format arguments (mutually exclusive)
- ```--extract```   Extracts all files to a directory
- ```--xiso```      Creates an Xiso image
- ```--god```       Creates a Games on Demand image/directory structure
- ```--cci```       Creates a CCI archive (automatically split if too large for Xbox)
- ```--cso```       Creates a CSO archive (automatically split if too large for Xbox)
- ```--zar```       Creates a ZAR archive
- ```--xbe```       Generates an attach XBE file, does not convert the input file
- ```--ogxbox```    Automatically choose format and settings for use with OG Xbox
- ```--xbox360```   Automatically choose format and settings for use with Xbox 360
- ```--xemu```      Automatically choose format and settings for use with Xemu
- ```--xenia```     Automatically choose format and settings for use with Xenia

Information:
- ```--list```      List contents of input file
- ```--version```   Print version information
- ```--help```      Print usage information

### Third-party files and release status

The Xbox 360 title database is not bundled with XGDTool. Obtain it via
**Update Database** in the GUI or `XGDTool --update-db` in the CLI, which
fetches it from the upstream project. Conversion can work without the
database using available fallback identifiers.

Inherited extract-xiso license compatibility and embedded OG Xbox attach-XBE
provenance require further review before new release distribution.
See [LICENSING_REVIEW.md](LICENSING_REVIEW.md) and [ATTRIBUTION.md](ATTRIBUTION.md).
A separately supplied attach template is a proposed alternative, not yet
supported by this build. Separate retrieval of metadata does not resolve
incorporated-code licensing.

### Local Xbox 360 title database

No game paths or conversion flags are required for these standalone CLI commands:

```sh
XGDTool --update-db
XGDTool --db-info
```

`--update-db` downloads the [x360db index](https://github.com/xenia-manager/x360db)
and validates it before replacing the installed database. A failed update
leaves the existing database intact. No database is bundled, and the tool
does not update it automatically. On Linux the database lives in
`$XDG_DATA_HOME/XGDTool/database/games.json` (default
`~/.local/share/XGDTool/database/games.json`); on Windows it lives in
`%LOCALAPPDATA%/XGDTool/database/games.json`.
`--db-info` works offline and reports the path, status, valid record count
and filesystem modification time. It returns nonzero when the database is
missing or invalid. `--update-db --offline` is rejected.

Conversions check the local database first and fall back to online metadata
unless `--offline` is set. Xbox 360 ISOs use flat output filenames, with
disc numbers where known and Title IDs when no title is available.

The GUI exposes the same installed database through the Title Database row,
with Update Database and Details controls. Offline Mode disables network
lookups and database updates, but retains local naming. The file list shows
actual output filenames or conversion errors; double-click a row for details.
Add Files and Add Directory append to the queue; game titles are previewed from
local metadata before conversion. Remove Selected and Clear All only change the
queue. Process Checked converts checked entries sequentially. Existing primary output
paths and numbered split images are skipped, not overwritten or given alternate
names. Both CLI and GUI report converted, skipped and failed counts. Skipping
is based on destination existence, not an integrity check; different releases
with identical destination names also skip. Move an existing file out of the
destination if a fresh conversion is required.

### Settings flags
These arguments can be stacked, though not all output formats will use them, in that case the option is ignored. If any conflicting settings are provided (e.g. full/partial scrub), the last one will be used. 
- ```--partial-scrub```  Scrubs and trims the output image, random padding data is removed.
- ```--full-scrub```     Completely reauthor the resulting image, this will produce the smallest file possible.
- ```--split```          Splits the resulting XISO file if it's too large for OG Xbox.
- ```--rename```         Patches the title field of resulting XBE files to one found in the database.
- ```--attach-xbe```     Generates an attach XBE file along with the output file.
- ```--am-patch```       Patches the "Allowed Media" field in resulting XBE files.
- ```--offline```        Disables online functionality.
- ```--debug```          Enable debug logging.
- ```--quiet```          Disable all logging except for warnings and errors.

## Build

Requires a 64-bit C++20 compiler, CMake 3.15 or later, Git and the pinned
submodules. Python 3 is required for independent verification and regression
tests. First-time dependency setup requires network access.

```sh
git clone --recursive https://github.com/nicholasjb89/XGDTool.git
cd XGDTool
git checkout fix/god-reader-safety
git submodule update --init --recursive
```

### Linux (Mint / Ubuntu / Debian)

Install CLI build dependencies:

```sh
sudo apt update
sudo apt install build-essential cmake git pkg-config python3 liblz4-dev libzstd-dev libssl-dev libcurl4-openssl-dev
```

For GUI builds, additionally install the wxWidgets development package
available for your distribution (e.g. `libwxgtk3.0-gtk3-dev` on older Mint
or `libwxgtk3.2-dev` on newer distributions).

```sh
cmake -S . -B build-cli -DENABLE_GUI=OFF -DCMAKE_BUILD_TYPE=Release -DXGDTOOL_BUILD_TESTS=ON
cmake --build build-cli -j"$(nproc)"
ctest --test-dir build-cli --output-on-failure
python3 tests/test_svod.py ./build-cli/XGDTool

cmake -S . -B build-gui -DENABLE_GUI=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-gui -j"$(nproc)"
./build-gui/XGDTool
```

Linux configuration downloads pinned nlohmann/json and (for CLI) CLI11
single headers if absent. A failed download stops configuration. The CLI
does not require wxWidgets. Existing build directories are disposable;
use a new build directory when changing toolchains or build modes.

### Windows (x64)

Install Visual Studio 2022 with Desktop development with C++, CMake, Git
and Python 3. From a developer PowerShell, configure separate build trees.
Configuration bootstraps the pinned vcpkg submodule and installs the needed
x64-windows-static dependencies; no global Visual Studio integration is needed.

```powershell
cmake -S . -B build-cli -G "Visual Studio 17 2022" -A x64 -DENABLE_GUI=OFF -DXGDTOOL_BUILD_TESTS=ON
cmake --build build-cli --config Release --parallel
ctest --test-dir build-cli -C Release --output-on-failure
py -3 tests/test_svod.py build-cli/Release/XGDTool.exe

cmake -S . -B build-gui -G "Visual Studio 17 2022" -A x64 -DENABLE_GUI=ON
cmake --build build-gui --config Release --parallel
.\build-gui\Release\XGDTool.exe
```

Windows is not a validation requirement for the first Linux-only release.
These instructions are experimental and Windows builds are unverified.
See [RELEASE.md](RELEASE.md).

### Conversion output safety

Conversions are staged in private .xgd-stage-* directories before completed
outputs are published. Controlled failures clean their own temporary data.
Existing output names still skip. If the program is forcibly terminated,
inspect any leftover staging directory before manually removing it. Split-file
publication is not atomic across the whole set, and existing images are not
integrity-checked automatically.

Filesystem validation preserves zero-byte files and empty directories, checks
SVOD fragment numbering for both layouts, and rejects malformed directory
structures before creating new images. Partial-scrub sector selection uses the
same validated directory entries as listing and reauthoring.

Pause and cancellation are cooperative batch-level requests. Cancel wakes a
paused conversion and stops the remaining queue; cancelled rows are reported
separately from failures. Closing the GUI waits for processing cleanup. A
blocking operation or metadata request can delay cancellation acknowledgement.

### Extraction and CLI status

Extraction rejects unsafe or colliding paths instead of silently dropping
files. For conversion and listing, exit status 0 means all inputs succeeded or
were skipped; 1 indicates a processing failure or cancellation. Batches
continue processing later entries after an individual failure.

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

### Select games to process or export

Every newly added game is checked by default. Uncheck a row to leave it in the
queue without processing it. Check All and Uncheck All provide bulk selection.
Process Checked processes only checked rows, preserving unchecked rows' previous
results and output mappings. Export Game List exports only checked rows, using
the existing CSV schema. Check all games to export the complete queue. No checked
rows disables processing and export. Selection is locked while processing or
updating the database, and preserved when refreshing titles or adding/removing
other games. The Use column uses wxDataViewListCtrl toggle cells, available in wxWidgets 3.0 and later.
