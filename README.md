# SsdReady

**Free, open-source disk-write monitoring for Windows.**

SsdReady measures disk activity under your everyday workload to help you
understand SSD endurance and find applications that write frequently. It shows
where writes go, which processes generate them, and how much data your workload
writes per day. The project is now available free of charge under the
[MIT license](LICENSE).

The [SsdReady website](https://www.ssdready.com/) describes the application's
background and original workflow. Its older free/paid edition descriptions do
not describe the licensing of this open-source repository.

## Features

- Monitor selected drives with the SsdSpy filesystem minifilter.
- View written and read bytes, write operations, file counts, and monitoring time.
- Compare actual write sizes with a per-operation 4 KiB rounded estimate.
- Inspect write activity by process, file, or folder. Double-click a process to
  see the paths it wrote within the current scope, with actual and 4 KiB-rounded
  byte totals. Double-click a path to select the item in Explorer.
- Sort Processes and Written Paths by any column, in either direction.
- Resize the main, Processes, Written Paths, and App Log windows. Remember window
  positions and sizes between runs, with recovery for changed display layouts.
- Estimate daily writes and approximate SSD lifetime from the observed workload.
- Display current and peak event-processing throughput for the current run.
- Save monitoring history between runs using a compact, checksummed version 3
  format; existing version 1 and 2 histories remain readable.
- Use the system tray and application log to follow monitoring and driver status.
- Optionally start monitoring at sign-in using a per-user, elevated scheduled
  task. Enable this in Options while running as administrator.

The lifetime figure is an estimate based on workload and assumed endurance.
Filesystem write totals and the 4 KiB approximation do not measure physical NAND
wear or controller write amplification.

The driver under `driver/` counts **completed noncached filesystem writes** on
attached volumes. This includes direct I/O and paging writes that flush dirty
cached or memory-mapped data. Copying data into the Windows file cache does not
count as another write. Several application writes can become one flush, and
the requestor at flush time can be System rather than the original process.
This behavior requires rebuilding the driver and the app; the prebuilt drivers
use the older write-counting heuristic.

For filenames, the filter asks Filter Manager for the normalized path, then
the opened path. Paging writes use only cached names. If neither is available
(for example, for some filesystem metadata), the app still counts the bytes.
Writes without a resolved name appear under `#:\unknown.file`. A saturated record queue can drop writes.

To check write capture on a test machine, build the optional
`driver_writeback_test` target in `benchmarks`. With the rebuilt driver attached
to an uncompressed local NTFS test volume and the GUI disconnected, run
`driver_writeback_test.exe X:\TestFolder` elevated, using an existing directory.
It checks that direct, buffered-and-flushed, and mapped-and-flushed overwrites
each report 65,536 bytes under the correct long Unicode filename.

## Requirements

### Build

- Visual Studio 2022 with **Desktop development with C++**.
- MSVC v143 x64 build tools and the matching **C++ MFC** component.
- Windows SDK **10.0.26100.0**, as selected by `SsdReady.vcxproj`, or retarget the
  project to your installed SDK.
- C++20 support. CMake 3.24 or later and Git are additionally needed for the optional tests
  and benchmarks.

`SsdReady.sln` provides **Debug x64** and **Release x64** configurations and
builds only the monitoring app. It does not build or sign the kernel driver.
The [optional driver installer](#optional-driver-installer) is a separate project.

### Monitoring

- 64-bit Windows with a compatible, loadable SsdSpy driver.
- Administrator privileges to install, start, and attach the filesystem filter.

The x64 prebuilt driver is in `drivers/x64/ssdspy.sys`. Whether Windows accepts
that binary depends on its driver-signing and security policies; a successful
application build does not validate driver compatibility on a particular system.

## Build the application

Open `SsdReady.sln` in Visual Studio 2022, select **x64**, and build **Debug** or
**Release**. Alternatively, run these commands from the repository root in a
Visual Studio Developer Command Prompt:

```bat
msbuild SsdReady.sln /m /p:Configuration=Debug /p:Platform=x64
msbuild SsdReady.sln /m /p:Configuration=Release /p:Platform=x64
```

Each configuration produces `x64/<Configuration>/SsdReady.exe`.

Release uses static MFC and the static C++ runtime. Debug uses the matching
Visual Studio debug runtime and dynamic MFC libraries.

### Versioning

The version is `MAJOR.MINOR.BUILD+HASH`, for example `1.40.370+e1ee1f9`:

- `MAJOR` and `MINOR` are set in [`cmake/version.cmake`](cmake/version.cmake);
  change them there for a release.
- `BUILD` is `SSDREADY_BUILD_OFFSET` (367, the last build number from the old
  counter) plus the number of commits on `HEAD`.
- `HASH` is the short commit hash, with `-dirty` added when tracked files have
  uncommitted changes.

Before every build, `cmake/GenerateVersion.cmake` regenerates `build_version.h`
in the intermediate directory. The file is never committed, and it is rewritten
only when the version changes. `res/SsdReady.rc2` uses it for `VERSIONINFO`
(`FILEVERSION` is `MAJOR,MINOR,BUILD,0`), and the About dialog shows it. The
Visual Studio project runs the script with the CMake bundled with Visual Studio
(the **C++ CMake tools for Windows** component), falling back to `cmake` on
`PATH`. CI must clone the full history, not a shallow clone, or the commit count
is wrong.

## Run and monitor

After building Release, place a compatible `ssdspy.sys` beside `SsdReady.exe`
and launch the app. For example, from an **elevated PowerShell** at the
repository root:

```powershell
Copy-Item .\drivers\x64\ssdspy.sys .\x64\Release\ssdspy.sys
& .\x64\Release\SsdReady.exe
```

No separate installer is required. SsdReady starts the existing `SsdSpy`
service or, if none exists, registers the driver beside the app as a demand-start
service, configures its minifilter instances, and starts it. On normal shutdown,
SsdReady stops and removes the service registration, but leaves the `.sys` file
in place.

1. Use **Menu > Select Drives To Monitor** to select drives.
2. Click **Start** and run your normal workload. Longer, representative sessions
   give more useful daily-write estimates.
3. Open **Processes** to inspect writers. Double-click a process row to open a
   resizable list of its written paths, actual bytes and 4 KiB-rounded bytes.
   In both process and path lists, click a column header to sort and click it
   again to reverse the order. Double-click a path to open its parent folder in
   Explorer and select the item. Deleted or unavailable items report an error.
   The list respects the current file/folder scope, including the "this item only" choice.
   Process names combine executable instances; these are historical totals,
   not separate PID sessions. Processes also sorts by numeric **Est. factor**;
   unavailable factors stay at the bottom in either direction.
4. Use **Menu > Show App Log** to investigate monitoring errors. Its resizable
   list follows new messages while you are at the bottom and preserves your
   position when you scroll back to older messages.

Shadow copies and volumes without a resolved drive letter are excluded from
drive selection. Monitoring data is stored locally in
`%APPDATA%\CEZEO software\SsdReady\Monitored.Files`; settings use
`HKCU\Software\CEZEO software\SsdReady`.

In **Processes**, **4 KiB rounded** rounds each write up separately and **Est. factor**
divides that total by actual bytes written. Two one-byte writes therefore show
8 KiB rounded, not 4 KiB. This estimates the effect of write size; it does not
measure SSD controller write amplification. Process totals are always collected while monitoring.

New saves use version 3. Loading an older history does not change the file until
the next successful save; older builds cannot read the upgraded file. For
processes with legacy writes, `>=` shows the measured rounded bytes since migration
and `N/A` means the lifetime factor cannot be reconstructed.
See [history format details](docs/history-format.md).

An explicit empty drive selection is preserved across restarts; legacy defaults
still select all eligible drives. The application log keeps its latest 4,096
messages. Previously saved file details remain available until you clear collected data.

### Optional driver installer

Build [`driver_installer/DriverInstaller.vcxproj`](driver_installer/DriverInstaller.vcxproj)
separately if you need to deploy the driver to the Windows drivers directory
without launching the GUI, or clean up an older installation.

- `driver_installer.exe install` copies `ssdspy.sys` from beside the installer to
  `%SystemRoot%\System32\drivers`, configures the `SsdSpy` service to use that
  copy, and starts it.
- `driver_installer.exe uninstall` stops and removes the service if present and
  deletes the copy in the Windows drivers directory.

Run these commands elevated, with SsdReady closed. If you later run SsdReady
with the installer-created service, the app still removes the service
registration on normal shutdown. Use the standalone `uninstall` command to
remove the system-directory copy even if the app has already removed the service.

## NTFS system files and special names

SsdReady can show NTFS metadata activity alongside application files. Paths
below start at the monitored volume's root: `\$Mft` means `C:\$Mft` on `C:`.
The table covers Microsoft's documented reserved names, additional documented
metadata paths, and the internal conversion name discussed below. Optional
entries depend on the Windows version and enabled features; this is not a
fixed list of files that must exist on every volume.

Core and reserved names are described in Microsoft's
[NTFS reserved file names](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fscc/b04c3bd0-79dc-4e58-b8ed-74f19fc2ea0a).
The root directory and record layout are covered by the
[Master File Table documentation](https://learn.microsoft.com/en-us/windows/win32/devnotes/master-file-table).
The nested repair and TxF paths are listed in Microsoft's
[system files and streams reference](https://learn.microsoft.com/en-us/windows/win32/fileio/defragmenting-files#files-streams-and-stream-types-supported-for-defragmentation).

| Path or name | Kind | Description |
| --- | --- | --- |
| `\$Mft` | Metadata | File and directory records, attributes, and data-location mappings. |
| `\$MftMirr` | Metadata | Recovery copy of the first MFT records. |
| `\$LogFile` | Metadata | Journal for recovering filesystem metadata consistency. |
| `\$Volume` | Metadata | Volume label, NTFS version, and status flags. |
| `\$AttrDef` | Metadata | Definitions of supported attribute types. |
| `\` (also represented as `.`) | Directory | The volume's root directory. |
| `\$Bitmap` | Metadata | Tracks allocated and free volume clusters. |
| `\$Boot` | Metadata | Volume boot information and bootstrap data. |
| `\$BadClus` | Metadata | Records clusters marked unusable. |
| `\$Secure` | Metadata | Shared file and directory security descriptors. |
| `\$UpCase` | Metadata | Uppercase mapping for filename comparisons. |
| `\$Extend` | Directory | Holds additional NTFS metadata. |
| `\$Extend\$ObjId` | Optional metadata | Index of assigned object identifiers. |
| `\$Extend\$Quota` | Optional metadata | Disk quota accounting and limits. |
| `\$Extend\$Reparse` | Optional metadata | Index of reparse points. |
| `\$Extend\$UsnJrnl` | Optional metadata | USN journal recording file and directory changes; see [change journals](https://learn.microsoft.com/en-us/windows/win32/fileio/change-journals). |
| `\$Extend\$Config` | Reserved | Internal repair activity. |
| `\$Extend\$Delete` | Reserved | Internal deletion-related name. |
| `\$Extend\$Repair` | Reserved | Repair-related name. |
| `\$Extend\$Repair.log` | Reserved | Repair log name. |
| `\$Extend\$RmMetadata` | Optional directory | Transactional NTFS resource-manager metadata. |
| `\$Extend\$Tops` | Reserved | Transactional old-page data name. |
| `\$Extend\$Txf` | Reserved | Transactional NTFS name. |
| `\$Extend\$TxfLog` | Reserved | Transactional NTFS log name. |
| `\$Extend\$RmMetadata\$Repair` | Optional metadata | Repair data within resource-manager metadata. |
| `\$Extend\$RmMetadata\$Txf` | Optional directory | Transactional NTFS working metadata. |
| `\$Extend\$RmMetadata\$TxfLog` | Optional directory | Transactional NTFS logging files. |
| `\$Extend\$RmMetadata\$TxfLog\$Tops` | Optional metadata | Stores overwritten data needed by active transactions. |
| `\$Extend\$RmMetadata\$TxfLog\$TxfLog.blf` | Optional metadata | Base log file for transactional NTFS. |
| `$ConvertToNonresident` | Internal placeholder | File-object name used while NTFS moves resident data out of an MFT record into separately allocated clusters; it is not an ordinary directory entry. |

`$ConvertToNonresident` is explained in this
[NTFS developer discussion](https://community.osr.com/t/converttononresident/49039).
Different files can produce activity under that same name, so the displayed
path does not identify one underlying user file. Explorer generally cannot
select it. Its recorded bytes are not automatically additional metadata
overhead; the name alone does not establish the purpose of every write.

NTFS also uses **streams and attributes within files**. A colon suffix such as
`:$J:$DATA` identifies a stream, not another child file. Microsoft's
[NTFS stream names](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fscc/6b5e7e75-c2ad-4769-ad96-37077ee69702),
[attribute definitions](https://learn.microsoft.com/en-us/windows/win32/devnotes/attribute-record-header),
and [system stream examples](https://learn.microsoft.com/en-us/windows/win32/fileio/defragmenting-files#files-streams-and-stream-types-supported-for-defragmentation)
describe the following names:

| Stream or attribute example | Description |
| --- | --- |
| `\$Mft::$DATA` | MFT record contents. |
| `\$Mft::$BITMAP` | Bitmap of MFT records currently in use. |
| `\$BadClus:$Bad:$DATA` | Named data stream describing bad clusters. |
| `\$Secure:$SDS:$DATA` | Security-descriptor data stream. |
| `\$Secure:$SDH:$INDEX_ALLOCATION`, `\$Secure:$SII:$INDEX_ALLOCATION` | Security-descriptor indexes. |
| `\$Extend:$I30:$INDEX_ALLOCATION` | Directory-entry index; `$I30` also appears on ordinary directories. |
| `\$Extend\$ObjId:$O:$INDEX_ALLOCATION` | Object-identifier index. |
| `\$Extend\$Quota:$Q:$INDEX_ALLOCATION`, `\$Extend\$Quota:$O:$INDEX_ALLOCATION` | Quota indexes. |
| `\$Extend\$Reparse:$R:$INDEX_ALLOCATION` | Reparse-point index. |
| `\$Extend\$UsnJrnl:$J:$DATA`, `\$Extend\$UsnJrnl:$Max:$DATA` | Change-journal data and control streams. |
| `\$Extend\$RmMetadata\$Repair:$Config:$DATA` | Repair configuration stream. |
| `\$Extend\$RmMetadata\$Txf:$TXF_DATA:$LOGGED_UTILITY_STREAM` | Logged transactional NTFS metadata. |
| `\$Extend\$RmMetadata\$TxfLog\$Tops:$T:$DATA` | Transactional old-page data stream. |
| `::$ATTRIBUTE_LIST` | Locates attributes stored in additional MFT records. |
| `:$I30:$INDEX_ROOT`, `:$I30:$INDEX_ALLOCATION`, `:$I30:$BITMAP` | Directory index root, external storage, and allocation bitmap. |
| `::$REPARSE_POINT`, `::$EA`, `::$LOGGED_UTILITY_STREAM` | Reparse data, extended attributes, and logged utility data. |

Not every metadata update reaches the minifilter as a separately named write,
so this reference is not a promise that every entry will appear in SsdReady.
A leading `$` alone does not prove that an arbitrary file is NTFS metadata:
applications can also create names beginning with `$`.

## Window layout

The main window, Processes, Written Paths, and App Log remember their normal
size and position when closed and restore them the next time they open,
including after restarting SsdReady. All windows of the same dialog type share
one saved placement; Processes and Written Paths have separate placements.
The fixed-size Options, drive-selection, and About dialogs remember their
positions while keeping their template sizes.

Saved windows are fitted to the nearest available monitor's usable area,
excluding the taskbar. If a monitor is removed or the resolution is reduced,
the window is moved and, when necessary, shrunk so it remains on screen. The
application also rechecks open windows when the display layout or work area
changes, and when restoring a minimized window. Resizable windows keep their
minimum usable size whenever the display has enough room.

Closing a minimized or maximized window saves its last normal bounds, rather
than the minimized icon or maximized screen size. Placement restoration does
not change the **Start minimized** preference. Placements are stored in the
`Window Placement` section of the application's registry settings.

## Daily write report

SsdReady can send one anonymous report a day to
`https://www.ssdready.com/report/` (`kDailyReportUrl` in `daily_report.h`).
At the first start it asks whether to send reports; the choice can be changed
later with **Send a daily anonymous write report** in Options. It is on by
default.

Each report is an HTTPS `POST` of JSON:

```json
{"uuid":"0f8fad5b-d9cb-469f-a165-70867728950e","date":"2026-11-21",
 "total_written_bytes":5368709120,"monitored_seconds":61200,
 "processes":{"chrome.exe":2147483648,"System":1073741824}}
```

- `uuid` is created randomly once per installation and stored in the registry
  as `m_csUserId`. With `date`, the local calendar day reported, it lets the
  server ignore duplicates.
- `total_written_bytes` and `processes` are the bytes written that day, in total
  and per process name, largest first. Processes with no writes that day are
  omitted. File and folder names are never sent.
- `monitored_seconds` is how long monitoring ran that day. Writes are recorded
  only while SsdReady monitors, so it identifies partial days, such as the day
  reporting was turned on.
- Each day is the growth from a baseline taken when the day began. A day that
  ended while SsdReady was closed is reported at the next start. Days it did
  not run produce no report. Turning reporting on later starts a new baseline,
  so the first report covers only that day.
- The monitoring history is saved at every date change and whenever a baseline
  is taken, even with reporting off. A crash therefore loses at most part of
  one day, and the saved counters are never below the baseline. Counters that
  are lower anyway, for example after a failed save, count as no growth rather
  than as one huge day.
- **Clear collected data** keeps the day's writes made so far for its report,
  then saves the cleared history immediately.
- Unsent reports are kept in `Daily.Report` next to the history, at most 30.
  Network and server errors are retried hourly; a 4xx response other than 408
  or 429 discards the report. Turning the option off deletes the file and any
  undelivered reports.

## Tests and performance tuning

The Google Benchmark executables exercise the same retrieval and processing
functions as the application, using real local process names and synthetic
driver-format records. Build and run the regression suite from the repository
root with CMake and Git available:

```powershell
cmake -S benchmarks -B build/google-benchmark -G "Visual Studio 17 2022" -A x64
cmake --build build/google-benchmark --config Release --parallel 4
ctest --test-dir build/google-benchmark -C Release --output-on-failure
```

Initial configuration downloads the pinned Google Benchmark dependency. See
[benchmark instructions](benchmarks/README.md) for workload sizes, repetitions,
cache modes, history-format measurements, and test coverage. Simulated worker
tests do not install the driver or validate live kernel-driver operation.
See the [October code audit](docs/code-audit-2026-10.md) for confirmed findings,
implemented fixes, and the remaining startup/retention and driver-contract work.

## Export history to JSON

`tools/history_export` reads a saved history (version 1 or 2) with the
application's own codec and writes JSON keyed by process name:

```json
{
  "chrome.exe": {"total_written_bytes": 121541658068, "files": {
    "C:\\Users\\me\\AppData\\Local\\Google\\Chrome\\User Data\\Default\\": ["History", "Cookies"],
    "...": ["..."]
  }}
}
```

`total_written_bytes` is the process's total from the history. `files` maps each
folder path to the names the process wrote in it, each once, in tree order;
folder path plus name is the full path. History slots with the same executable
name, ignoring case, are merged. Processes are sorted by total, largest first.

- `--include-folders` also lists folders that received writes directly. Their
  names end with `\`; `""` stands for a write to the folder itself.
- `--folders-only` replaces `files` with `folders`: a list of each folder where
  the process wrote, once. That means folders containing a written file, plus
  folders written directly. It cannot be combined with `--include-folders`.
- `--flat` writes `files` as a list of full paths instead of grouping by folder.

The driver truncates paths longer than about 219 characters, so such entries
appear cut off.

```powershell
cmake -S tools/history_export -B build/history-export -G "Visual Studio 17 2022" -A x64
cmake --build build/history-export --config Release
.\build\history-export\Release\history_export.exe history.json
.\build\history-export\Release\history_export.exe "D:\backup\Monitored.Files" history.json
.\build\history-export\Release\history_export.exe --folders-only folders.json
```

With one argument the tool reads
`%APPDATA%\CEZEO software\SsdReady\Monitored.Files`. The history file is opened
read-only. For a 105 MB history with 16 million items, the default output is
262 MB (about 13 seconds), `--flat` is 1.15 GB (about 30 seconds) and
`--folders-only` is 46 MB (about 8 seconds).

## Repository layout

| Location | Contents |
| --- | --- |
| Root C++ sources | MFC interface, monitoring workers, statistics, settings, and history codec |
| `driver_installer/` | Optional standalone driver deployment and cleanup tool |
| `drivers/` | Prebuilt driver binaries; use `drivers/x64/` with current builds |
| `benchmarks/` | Shared-production-code benchmarks and regression tests |
| `cmake/` | Version definition and `build_version.h` generator |
| `tools/history_export/` | Command-line export of a saved history to JSON |
| `docs/` | History format and measured performance details |
| `res/` | Application icons and other resources |

## License and acknowledgements

Original SsdReady code is released under the [MIT license](LICENSE), copyright
CEZEO software Ltd. Existing third-party notices remain applicable and are
retained in the source:

- `minispy.h` contains Microsoft Corporation's MiniSpy copyright notice.
- `buffered_device_context.h` retains Keith Rule's copyright and permission notice.
- Google Benchmark is a separate test dependency with its own license.
