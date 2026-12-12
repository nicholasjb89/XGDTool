# Preliminary third-party licensing review

Reviewed December 12, 2026 against RC5A source and upstream licenses.
This is an engineering review, not legal advice or clearance to distribute.
The inherited GPL-3.0 LICENSE remains unchanged.

## Blocking inherited source issue: extract-xiso

The [original license](https://github.com/XboxDev/extract-xiso/blob/master/LICENSE.TXT)
permits redistribution under modified four-clause BSD terms, including an
advertising requirement. It is not proprietary. The [FSF license list](https://www.gnu.org/licenses/license-list.html#OriginalBSD)
identifies original BSD advertising-clause licenses as GPL-incompatible.

Direct comparison with [extract-xiso.c](https://github.com/XboxDev/extract-xiso/blob/master/extract-xiso.c)
found closely matching implementations in `src/Formats/Xiso.cpp` (FileTime)
and `src/AvlTree/AvlTree.cpp` (left/right growth and rotations).
The inherited attribution acknowledges extract-xiso. Other affected code
may exist. No alternative grant or advertising-clause waiver was verified.

Retain the [original notice](licenses/extract-xiso.txt), copyright and
acknowledgement. These alone do not resolve the conflict. Seek clarification
from upstream XGDTool and the relevant rights holders, including a GPL-compatible
grant or removal of the advertising requirement. Otherwise a properly scoped
independent replacement and renewed validation may be needed. Separate downloads,
source-only releases and unilateral relicensing do not automatically resolve
incorporated-code rights. Hold new release distribution pending resolution;
consult qualified licensing counsel if needed.

## Embedded and data assets

| Asset | Finding | Proposed treatment |
| --- | --- | --- |
| Repackinator attach.xbe | Repository GPL-3.0; exact binary source/build provenance and rights not verified. | Hold embedded redistribution; consider disabling OG Xbox attach generation or using a separately lawfully obtained runtime template. |
| RepackList.json | Legacy tracked copy; TitleHelper downloads online rather than reading it. Data rights not verified. | Exclude from new release packages; consider removing unused tracked copy after reference check. |
| x360db games.json | Upstream reserves ownership to respective owners; no blanket redistribution license verified. | Keep explicit GUI Update Database / CLI --update-db workflow, no bundling. |
| GoDLiveHeader.h, icons, other inherited resources | Provenance not fully audited. | Review before publication. |

Sources: [Repackinator](https://github.com/Team-Resurgent/Repackinator),
[current resources](https://github.com/Team-Resurgent/Repackinator/tree/main/Repackinator.Core/Resources),
[x360db](https://github.com/xenia-manager/x360db).

The existing attach binary is embedded via cmake/embed_resources.cmake
and src/Executable/AttachXbeTool.cpp. Excluding the loose file from a zip
does not remove its bytes from the executable. Current upstream Repackinator
contains different XBE resources; an exact separately downloadable matching
template has not been verified. Do not invent a download location.

The current RepackList URL in TitleHelper.h points to the old repository root;
the current upstream tree locates it under Repackinator.Core/Resources.
This is an observed path difference, not a live download test. Verify the
schema before changing it.

## Ordinary dependencies

| Dependency | Identified license | Source |
| --- | --- | --- |
| ZArchive | MIT No Attribution | [Pinned license](https://github.com/Exzap/ZArchive/blob/4b0defbee817d5087c732e57dbfc13ee01e3adfa/LICENSE) |
| cmake-bin2h | MIT | [Pinned license](https://github.com/sivachandran/cmake-bin2h/blob/3777f8887589c783b7053dc7a09a532a280bc6fd/LICENSE) |
| xbox_shrinker | MIT | [Upstream](https://github.com/Qubits01/xbox_shrinker/blob/main/LICENSE) |
| nlohmann/json 3.11.2 | MIT | [Version license](https://github.com/nlohmann/json/blob/v3.11.2/LICENSE.MIT) |
| CLI11 2.4.2 | BSD-3-Clause | [Version license](https://github.com/CLIUtils/CLI11/blob/v2.4.2/LICENSE) |
| liblz4 | BSD-2-Clause (library) | [License](https://github.com/lz4/lz4/blob/dev/lib/LICENSE) |
| libzstd | BSD-3-Clause OR GPL-2.0 | [BSD option](https://github.com/facebook/zstd/blob/dev/LICENSE) |
| libcurl | curl MIT-style license | [Notice](https://curl.se/docs/copyright.html) |
| OpenSSL | Apache-2.0 for 3.x; older terms differ | [Version policy](https://www.openssl-library.org/source/license/) |
| wxWidgets | wxWindows / LGPL with exception | [License](https://wxwidgets.org/about/licence/) |

These look manageable with GPL-3.0 using the compatible options, subject
to actual versions and linkage. Prefer system libraries. Record exact
package versions, ldd output, transitive dependencies, notices and
corresponding source obligations before shipping. Historical xbox_shrinker
revision and other inherited source/assets remain to be checked.
This inventory is not a complete notice package.

No code, version or release changes made. Licensing gate remains open.
Resolve extract-xiso provenance first, then decide how to handle optional
OG Xbox attach generation and inherited assets. Regression-test any code
or build changes.
