# XGDTool
<img src="https://github.com/wiredopposite/XGDTool/blob/master/resources/Screenshot.png" alt="App" width="700"/>

XGDTool is an OG Xbox and Xbox 360 disc utility, capable of converting discs to and from any mainstream format. It's available as a GUI or CLI app.

This program is still in initial testing. If you experience an issue, please report it in the Issues tab and help make this program better!

## Features
- Supports convertion between following formats:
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
queue. Process All converts its entries sequentially. Existing primary output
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
By default this compiles as a GUI, configure Cmake with ```-DENABLE_GUI=OFF``` to compile for CLI. To compile for x86 there would need to be several changes made to the CmakeLists.txt and cmake/seutp_vcpkg.cmake files to accound for that.

### Windows
If you have Cmake and MSVC installed, things should be fairly simple. The project has been setup for Windows so that it will automatically download and build all dependancies with vcpkg inside the project directory by configuring with Cmake. This can take a while depending on your internet speeds and PC specs but only has to happen once.

Clone this repo and make a build directory

```
git clone --recursive https://github.com/wiredopposite/XGDTool.git
cd XGDTool
mkdir build
cd build
```

Configure as GUI: 
```
cmake -S .. -B . -G "Visual Studio 17 2022" -A x64
``` 
or as CLI: 
```
cmake -S .. -B . -DENABLE_GUI=OFF -G "Visual Studio 17 2022" -A x64
```

Build
```
cmake --build . --config Release
```

### Linux
This app has not yet been tested extensively for Linux, Linux also has some quirks with wxWidgets so the GUI doesn't look exactly as it should. It's been tested with Clang, in addition to Clang, Make, and Cmake, you'll need to install some other dependancies:
```
sudo apt update
sudo apt-get install pkg-config liblz4-dev libzstd-dev libssl-dev libcurl4-openssl-dev libwxgtk3.0-gtk3-dev
```
Clone this repo and make a build directory
```
git clone --recursive https://github.com/wiredopposite/XGDTool.git
cd XGDTool
mkdir build
cd build
```
Configure as GUI: 
```
cmake ..
``` 
or as CLI: 
```
cmake -DENABLE_GUI=OFF ..
```

Build
```
make
```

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
run Process All. Existing outputs are skipped without rewriting them. Click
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
