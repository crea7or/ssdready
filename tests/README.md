# Native regression tests

Requires Windows, Visual Studio 2022 with MSVC v143 and MFC, and CMake 3.24 or
later. The tests use C++20 and the production application code with a static
MFC/runtime configuration. No third-party test framework is downloaded.

```powershell
cmake -S tests -B build/tests -G "Visual Studio 17 2022" -A x64
cmake --build build/tests --config Release --parallel 4
ctest --test-dir build/tests -C Release --output-on-failure
```

The suite checks history codecs, drive snapshots and enumeration, process-name
resolution, process statistics and path attribution, queue notification, worker
lifecycle, tree/model ownership, registry settings, file utilities, native UI
controls, window placement, installer paths, and the retained daily-report
implementation. Daily reporting remains disabled in the application.

`test_workload` supplies synthetic driver-format records using local process
IDs for correctness checks of production retrieval and processing functions.
These are regression checks, not performance measurements. They exclude live
driver operation and do not claim representative monitoring throughput.

Most tests need neither administrator privileges nor a loaded driver. The
`drive_info_native` check enumerates real filter volumes and is skipped without
an administrator token. It does not attach or install a filter.

The optional `driver_writeback_test` target is excluded from the default build.
It requires an attached rebuilt SsdSpy driver, an elevated terminal, exclusive
use of the driver communication port, and an existing directory on a local,
uncompressed NTFS test volume. See the root README for its capture contract.

```powershell
cmake --build build/tests --config Release --target driver_writeback_test
.\build\tests\Release\driver_writeback_test.exe X:\TestFolder
```

To validate an existing history without modifying the input:

```powershell
.\build\tests\Release\process_statistics_test.exe "C:\path\Monitored.Files"
```

The history-format test checks in-memory codec round trips and corruption cases.
See [history format details](../docs/history-format.md).
