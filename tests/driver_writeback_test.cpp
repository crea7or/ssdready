// Opt-in live test. Run against an attached, uncompressed local NTFS test volume.
#include <windows.h>
#include <fltUser.h>
#include "../driver/inc/minispy.h"

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace {
constexpr DWORD size = 64 * 1024;

void Check(bool ok, const char* message) {
  if (!ok)
    throw std::runtime_error(message);
}

struct Handle {
  HANDLE value;
  ~Handle() {
    if (value && value != INVALID_HANDLE_VALUE)
      CloseHandle(value);
  }
};

struct Directory {
  fs::path path;
  ~Directory() {
    std::error_code ignored;
    fs::remove_all(path, ignored);
  }
};

void Write(const fs::path& path, bool create, DWORD flags, void* data, bool mapped) {
  Handle file{CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                          create ? CREATE_NEW : OPEN_EXISTING, flags, nullptr)};
  Check(file.value != INVALID_HANDLE_VALUE, "open test file");
  if (mapped) {
    Handle map{CreateFileMappingW(file.value, nullptr, PAGE_READWRITE, 0, 0, nullptr)};
    Check(map.value != nullptr, "map test file");
    void* view = MapViewOfFile(map.value, FILE_MAP_WRITE, 0, 0, size);
    Check(view != nullptr, "map test view");
    std::memcpy(view, data, size);
    const BOOL flushed = FlushViewOfFile(view, size);
    UnmapViewOfFile(view);
    Check(flushed != FALSE, "flush mapped write");
  } else {
    DWORD written = 0;
    Check(WriteFile(file.value, data, size, &written, nullptr) && written == size, "write full test payload");
  }
  Check(FlushFileBuffers(file.value) != FALSE, "flush test file");
}

void Test(const fs::path& parent) {
  const auto absolute = fs::absolute(parent).wstring();
  Check(absolute.size() >= 3 && absolute[1] == L':' && fs::is_directory(parent), "supply an existing local test directory");
  const fs::path dir = fs::path(L"\\\\?\\" + absolute) /
      (L"SsdReady-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
  Check(fs::create_directory(dir), "create unique test directory");
  Directory cleanup{dir};
  const auto subdir = dir / std::wstring(112, L'a') / std::wstring(112, L'b');
  fs::create_directories(subdir);
  const std::array<fs::path, 3> files = {subdir / L"direct-\u03a9.dat", subdir / L"cached-\u03a9.dat", subdir / L"mapped-\u03a9.dat"};
  std::array<std::wstring, 3> suffix;
  struct Buffer {
    void* data = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    ~Buffer() { if (data) VirtualFree(data, 0, MEM_RELEASE); }
  } buffer;
  Check(buffer.data != nullptr, "allocate sector-aligned buffer");
  std::memset(buffer.data, 0x5a, size);
  for (size_t i = 0; i < files.size(); ++i) {
    // Compare the complete path below the volume, not just the basename.
    suffix[i] = files[i].wstring().substr(6); // strip "\\?\" and drive letter + colon
    Write(files[i], true, FILE_FLAG_NO_BUFFERING, buffer.data, false);
  }

  Handle port{nullptr};
  Check(SUCCEEDED(FilterConnectCommunicationPort(MINISPY_PORT_NAME, 0, nullptr, 0, nullptr, &port.value)),
        "connect to SsdSpy (close the GUI/console client and ensure the rebuilt filter is loaded)");
  std::memset(buffer.data, 0xa5, size);
  Write(files[0], false, FILE_FLAG_NO_BUFFERING, buffer.data, false);
  Write(files[1], false, FILE_ATTRIBUTE_NORMAL, buffer.data, false);
  Write(files[2], false, FILE_ATTRIBUTE_NORMAL, buffer.data, true);

  std::array<unsigned long long, 3> totals{};
  std::vector<ULONG_PTR> storage(256 * 1024 / sizeof(ULONG_PTR));
  struct { MINISPY_COMMAND command; ULONG reserved; } command{GetMiniSpyLog, 0};
  static_assert(sizeof(command) == offsetof(COMMAND_MESSAGE, Data));
  const auto deadline = GetTickCount64() + 10000;
  while (GetTickCount64() < deadline) {
    DWORD bytes = 0;
    auto hr = FilterSendMessage(port.value, &command, sizeof(command), storage.data(),
                                static_cast<DWORD>(storage.size() * sizeof(ULONG_PTR)), &bytes);
    if (hr == HRESULT_FROM_WIN32(ERROR_NO_MORE_ITEMS)) {
      if (totals[0] >= size && totals[1] >= size && totals[2] >= size)
        break;
      Sleep(20);
      continue;
    }
    Check(SUCCEEDED(hr) && bytes <= storage.size() * sizeof(ULONG_PTR), "receive driver records");
    for (DWORD offset = 0; offset < bytes;) {
      constexpr auto header = offsetof(LOG_RECORD, Name);
      Check(bytes - offset >= header + sizeof(WCHAR), "short driver record");
      auto* rec = reinterpret_cast<const LOG_RECORD*>(reinterpret_cast<const char*>(storage.data()) + offset);
      Check(rec->Length >= header + sizeof(WCHAR) && rec->Length <= bytes - offset && rec->Length % sizeof(ULONG_PTR) == 0,
            "invalid record length");
      const auto* end = std::wmemchr(rec->Name, L'\0', (rec->Length - header) / sizeof(WCHAR));
      Check(end != nullptr, "unterminated filename");
      const std::wstring_view name(rec->Name, end - rec->Name);
      for (size_t i = 0; i < files.size(); ++i) {
        if (name.ends_with(suffix[i])) {
          Check((rec->RecordType & RECORD_TYPE_NONCACHED_WRITE) && rec->Data.CallbackMajorId == 4 &&
                rec->Data.Status == 0 && (rec->Data.IrpFlags & 0x3), "expected completed noncached or paging write");
          totals[i] += rec->Data.WriteDataLength;
        }
      }
      offset += rec->Length;
    }
  }
  std::printf("Completed bytes: direct=%llu buffered+flush=%llu mapped+flush=%llu; expected %lu each\n",
              totals[0], totals[1], totals[2], size);
  Check(totals[0] == size && totals[1] == size && totals[2] == size, "missing, misnamed, or duplicate writes");
}
}

int wmain(int argc, wchar_t** argv) {
  try {
    Check(argc == 2, "usage: driver_writeback_test.exe <existing directory on attached local NTFS test volume>");
    Test(argv[1]);
    return 0;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
  }
}
