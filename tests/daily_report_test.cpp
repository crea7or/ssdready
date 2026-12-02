// clang-format off
#include "pch.h"
// clang-format on
#include "daily_report.h"

#include <cstring>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {
CWinApp test_application;

void Check(bool condition, const char* message) {
  if (!condition)
    throw std::runtime_error(message);
}

WriteTotals Totals(std::uint64_t written, std::uint64_t seconds, std::vector<std::pair<CString, std::uint64_t>> processes) {
  return {written, seconds, std::move(processes)};
}

using Result = DailyReportState::UpdateResult;

void TestDayGrowth() {
  DailyReportState state;
  Check(state.Update(L"2026-11-20", Totals(1000, 50, {{L"chrome.exe", 600}, {L"System", 400}}), L"id") == Result::kStarted,
        "The first snapshot only starts a baseline");
  Check(state.pending().empty() && state.day() == L"2026-11-20", "Baseline day recorded");
  Check(state.Update(L"2026-11-20", Totals(5000, 60, {{L"chrome.exe", 900}}), L"id") == Result::kUnchanged,
        "The same day queues nothing and keeps its baseline");

  // Duplicate slots for one name merge, unchanged processes are omitted, and a
  // new process counts in full. Largest first; equal sizes order by name.
  Check(state.Update(
            L"2026-11-21",
            Totals(2500, 86450, {{L"chrome.exe", 700}, {L"CHROME.EXE", 100}, {L"System", 400}, {L"new\"app.exe", 1300}, {L"b.exe", 200}}),
            L"id") == Result::kReported,
        "A later day queues the previous day's report");
  Check(state.pending().size() == 1 && state.day() == L"2026-11-21", "One report queued and baseline moved");
  Check(state.pending().front() ==
            "{\"uuid\":\"id\",\"date\":\"2026-11-20\",\"total_written_bytes\":1500,\"monitored_seconds\":86400,"
            "\"processes\":{\"new\\\"app.exe\":1300,\"b.exe\":200,\"chrome.exe\":200}}",
        "Report contents, merging, omission, order and escaping");

  // A history that was not saved can roll counters back below the baseline.
  // That is no growth, never the remaining total reported as one day.
  state.Update(L"2026-11-22", Totals(700, 10, {{L"chrome.exe", 300}, {L"new\"app.exe", 1400}}), L"id");
  Check(state.pending().back() ==
            "{\"uuid\":\"id\",\"date\":\"2026-11-21\",\"total_written_bytes\":0,\"monitored_seconds\":0,"
            "\"processes\":{\"new\\\"app.exe\":100}}",
        "Counters below the baseline are clamped per process");

  for (int day = 1; day <= 40; ++day) {
    CString today;
    today.Format(L"2027-01-%02d", day);
    state.Update(today, Totals(700, 10, {}), L"id");
  }
  // 43 reports were queued: 2026-11-20 to 11-22, then 2027-01-01 to 01-39.
  Check(state.pending().size() == DailyReportState::kMaxPendingReports, "Undelivered reports are capped");
  Check(state.pending().front().find("\"date\":\"2027-01-10\"") != std::string::npos &&
            state.pending().back().find("\"date\":\"2027-01-39\"") != std::string::npos,
        "The oldest reports are dropped first");

  const auto unicode = DailyReportState::BuildReport(L"id", L"2026-11-20", Totals(1, 0, {{L"\x0444\x0430\x0439\x043B.exe", 1}}));
  Check(unicode.find("\xD1\x84\xD0\xB0\xD0\xB9\xD0\xBB.exe") != std::string::npos, "Process names are UTF-8");
}

void TestCarryBeforeClear() {
  DailyReportState state;
  state.Update(L"2026-11-20", Totals(1000, 100, {{L"chrome.exe", 600}, {L"System", 400}}), L"id");
  // 300 bytes from chrome.exe and 200 from System before the data is cleared.
  state.CarryBeforeClear(Totals(1500, 160, {{L"chrome.exe", 900}, {L"System", 600}}));
  // Cleared counters restart from zero: 50 more from chrome.exe, 50 from new.exe.
  state.Update(L"2026-11-21", Totals(100, 40, {{L"chrome.exe", 50}, {L"new.exe", 50}}), L"id");
  Check(state.pending().front() ==
            "{\"uuid\":\"id\",\"date\":\"2026-11-20\",\"total_written_bytes\":600,\"monitored_seconds\":100,"
            "\"processes\":{\"chrome.exe\":350,\"System\":200,\"new.exe\":50}}",
        "Writes before and after a clear make up the day");

  DailyReportState empty;
  empty.CarryBeforeClear(Totals(1500, 160, {{L"chrome.exe", 900}}));
  Check(empty.IsEmpty(), "Clearing without a baseline keeps nothing");
}

void TestPersistence(const std::filesystem::path& folder) {
  const CString path = (folder / L"Daily.Report").c_str();
  DailyReportState missing;
  Check(missing.Load(path) && missing.IsEmpty(), "A missing state file loads empty");

  DailyReportState state;
  state.Update(L"2026-11-20", Totals(1000, 5, {{L"\x0444.exe", 600}}), L"id");
  state.Update(L"2026-11-21", Totals(1600, 9, {{L"\x0444.exe", 900}}), L"id");
  state.CarryBeforeClear(Totals(1700, 12, {{L"\x0444.exe", 950}, {L"Cleared.exe", 50}}));
  Check(state.Save(path), "Save state");
  Check(!std::filesystem::exists(folder / L"Daily.Report.tmp"), "Temporary state file removed");

  DailyReportState loaded;
  Check(loaded.Load(path) && loaded.day() == L"2026-11-21" && loaded.pending() == state.pending(), "Round trip");
  // The loaded baseline and carried writes must produce the same next report.
  state.Update(L"2026-11-22", Totals(10, 1, {{L"\x0444.exe", 10}}), L"id");
  loaded.Update(L"2026-11-22", Totals(10, 1, {{L"\x0444.exe", 10}}), L"id");
  Check(loaded.pending() == state.pending(), "Loaded baseline and carried writes match");
  Check(loaded.pending().back().find("\"Cleared.exe\":50") != std::string::npos, "Carried process names survive a restart");

  for (const char* invalid : {"",
                              "garbage\n",
                              "SsdReadyDailyReport 1\ntotal\tabc\n",
                              "SsdReadyDailyReport 1\nunknown\t1\n",
                              "SsdReadyDailyReport 1\ntotal\t99999999999999999999\n",
                              "SsdReadyDailyReport 1\nr\tnot json\n",
                              "SsdReadyDailyReport 1\nc\t12\n"}) {
    File file(false, false);
    Check(file.Open(path, File::kModeWrite | File::kCreate) && file.Write(invalid, strlen(invalid)) && file.Close(), "Write invalid state");
    DailyReportState rejected;
    rejected.Update(L"2026-11-20", Totals(1, 0, {}), L"id");
    Check(!rejected.Load(path) && rejected.IsEmpty(), "Invalid state is rejected and reset");
  }
}

// --- Reporter tests with the real monitoring model ---------------------------

std::mutex sent_mutex;
std::vector<std::string> sent;
ReportResult next_result = ReportResult::kSent;
CString today;

ReportResult FakeSender(const std::string& body) {
  std::lock_guard<std::mutex> lock(sent_mutex);
  sent.push_back(body);
  return next_result;
}

CString FakeToday() {
  return today;
}

std::size_t SentCount() {
  std::lock_guard<std::mutex> lock(sent_mutex);
  return sent.size();
}

std::string LastSent() {
  std::lock_guard<std::mutex> lock(sent_mutex);
  return sent.back();
}

// Ticks until the queued reports are delivered, as the minute timer would.
void Deliver(DailyReporter& reporter, std::size_t expected) {
  for (int attempt = 0; attempt < 500; ++attempt) {
    reporter.Tick();
    if (SentCount() >= expected) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      reporter.Tick();
      return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  throw std::runtime_error("Report was not sent");
}

std::string Processes(const std::string& report) {
  const auto start = report.find("\"processes\":");
  return start == std::string::npos ? std::string() : report.substr(start);
}

std::string Total(const std::string& report) {
  const auto start = report.find("\"total_written_bytes\":");
  const auto end = report.find(',', start);
  return start == std::string::npos ? std::string() : report.substr(start, end - start);
}

class Session {
 public:

  explicit Session(const std::filesystem::path& folder) : previous_(g_application_core), core_(ApplicationCore::StartupMode::kHeadless) {
    g_application_core = &core_;
    core_.GetRuntimeSettings()->user_data_folder_ = folder.c_str();
    core_.GetInterfaceSettings()->daily_report_enabled_ = true;  // Exercise the retained reporting implementation explicitly.
    core_.GetInterfaceSettings()->user_id_ = L"0f8fad5b-d9cb-469f-a165-70867728950e";
    auto volumes = std::make_unique<DriveInfoList>();
    auto& drive = volumes->emplace_back();
    drive.drive_letter[0] = L'C';
    drive.volume_name = L"\\Device\\HarddiskVolume42";
    manager().UpdateVolumes(std::move(volumes));
  }

  ~Session() {
    g_application_core = previous_;
  }

  MiniSpyManager& manager() {
    return *core_.GetManager();
  }

  InterfaceSettings& settings() {
    return *core_.GetInterfaceSettings();
  }

  // Monitoring starts the way the application does, after loading the history.
  void Start() {
    if (!manager().LoadMonitoredItems())
      Check(GetLastError() == ERROR_FILE_NOT_FOUND, "Load the saved history");
    manager().SetLogStatus(true);
  }

  // One write through the driver record path, attributed by process ID.
  void Write(DWORD process_id, ULONG bytes, const wchar_t* file) {
    const std::wstring name = std::wstring(L"\\Device\\HarddiskVolume42\\DailyTest\\") + file;
    const auto size = offsetof(LOG_RECORD, Name) + (name.size() + 1) * sizeof(wchar_t);
    std::vector<ULONG_PTR> storage((size + sizeof(ULONG_PTR) - 1) / sizeof(ULONG_PTR));
    auto* bytes_of = reinterpret_cast<char*>(storage.data());
    const ULONG length = static_cast<ULONG>(storage.size() * sizeof(ULONG_PTR));
    std::memcpy(bytes_of + offsetof(LOG_RECORD, Length), &length, sizeof(length));
    RECORD_DATA data{};
    data.CallbackMajorId = 4;
    data.ProcessId = process_id;
    data.WriteDataLength = bytes;
    std::memcpy(bytes_of + offsetof(LOG_RECORD, Data), &data, sizeof(data));
    std::memcpy(bytes_of + offsetof(LOG_RECORD, Name), name.c_str(), (name.size() + 1) * sizeof(wchar_t));
    Check(manager().RetrieveLogRecordsBatch(storage.data(), length) == 1, "Write record accepted");
    Check(manager().ProcessNextLogRecord(false), "Write record processed");
  }

 private:

  ApplicationCore* previous_;
  ApplicationCore core_;
};

constexpr DWORD kSystem = 4;

void TestDailySlices(const std::filesystem::path& folder) {
  wchar_t module[MAX_PATH];
  GetModuleFileNameW(nullptr, module, MAX_PATH);
  const std::string self = CStringA(std::filesystem::path(module).filename().c_str()).GetString();
  const DWORD me = GetCurrentProcessId();
  const auto history = folder / L"Monitored.Files";

  {
    Session session(folder);
    session.Start();
    DailyReporter reporter(FakeSender, FakeToday);
    today = L"2030-01-01";
    reporter.Tick();
    Check(std::filesystem::exists(folder / L"Daily.Report") && std::filesystem::exists(history),
          "The first baseline is saved together with the history");
    session.Write(me, 100, L"a.dat");
    session.Write(kSystem, 50, L"b.dat");
    reporter.Tick();
    Check(SentCount() == 0, "Nothing is reported during the day");

    today = L"2030-01-02";
    Deliver(reporter, 1);
    Check(LastSent().find("\"date\":\"2030-01-01\"") != std::string::npos && Total(LastSent()) == "\"total_written_bytes\":150",
          "Day one reports its own writes");
    Check(Processes(LastSent()) == "\"processes\":{\"" + self + "\":100,\"System\":50}}", "Day one per-process slice");

    // Written after the daily save; a crash loses these 30 bytes.
    session.Write(me, 30, L"a.dat");
  }

  {
    // After a crash the counters restart from the history saved at the day
    // boundary: equal to the baseline, never below it, and never reported whole.
    Session session(folder);
    session.Start();
    Check(session.manager().GetStatistics().written_bytes == 150, "The daily save holds the totals at the day boundary");
    DailyReporter reporter(FakeSender, FakeToday);
    today = L"2030-01-03";
    Deliver(reporter, 2);
    Check(LastSent().find("\"date\":\"2030-01-02\"") != std::string::npos && Total(LastSent()) == "\"total_written_bytes\":0" &&
              Processes(LastSent()) == "\"processes\":{}}",
          "A crash cannot turn the history into one huge day");
  }
}

void TestOptInLater(const std::filesystem::path& folder) {
  wchar_t module[MAX_PATH];
  GetModuleFileNameW(nullptr, module, MAX_PATH);
  const std::string self = CStringA(std::filesystem::path(module).filename().c_str()).GetString();
  const DWORD me = GetCurrentProcessId();

  Session session(folder);
  session.Start();
  DailyReporter reporter(FakeSender, FakeToday);
  today = L"2030-02-01";
  session.settings().daily_report_enabled_ = false;
  reporter.Tick();
  Check(!std::filesystem::exists(folder / L"Daily.Report"), "Turning reporting off deletes its state");
  session.Write(me, 1000000, L"before.dat");
  today = L"2030-02-05";
  reporter.Tick();
  Check(!std::filesystem::exists(folder / L"Daily.Report"), "No state is kept while reporting is off");

  // Turned on later, the first report covers only writes made after that.
  const auto before = SentCount();
  session.settings().daily_report_enabled_ = true;
  reporter.Tick();
  session.Write(me, 20, L"after.dat");
  today = L"2030-02-06";
  Deliver(reporter, before + 1);
  Check(LastSent().find("\"date\":\"2030-02-05\"") != std::string::npos && Total(LastSent()) == "\"total_written_bytes\":20" &&
            Processes(LastSent()) == "\"processes\":{\"" + self + "\":20}}",
        "The first report after opting in is one day, not the time reporting was off");

  // Days the application did not run produce one report, for the last day it ran.
  session.Write(kSystem, 7, L"later.dat");
  today = L"2030-02-11";
  Deliver(reporter, before + 2);
  Check(LastSent().find("\"date\":\"2030-02-06\"") != std::string::npos && Total(LastSent()) == "\"total_written_bytes\":7" &&
            SentCount() == before + 2,
        "A gap of several days produces a single report");
}

void TestClearSlice(const std::filesystem::path& folder) {
  wchar_t module[MAX_PATH];
  GetModuleFileNameW(nullptr, module, MAX_PATH);
  const std::string self = CStringA(std::filesystem::path(module).filename().c_str()).GetString();
  const DWORD me = GetCurrentProcessId();

  Session session(folder);
  session.Start();
  DailyReporter reporter(FakeSender, FakeToday);
  today = L"2030-03-01";
  reporter.Tick();
  session.Write(me, 70, L"c.dat");
  reporter.ClearCollectedData();
  {
    // The cleared history must not reappear after a crash and count again.
    Session reloaded(folder);
    reloaded.Start();
    Check(reloaded.manager().GetStatistics().written_bytes == 0, "Clearing saves the cleared history at once");
  }
  session.Write(me, 5, L"d.dat");
  session.Write(kSystem, 1, L"e.dat");
  const auto before = SentCount();
  today = L"2030-03-02";
  Deliver(reporter, before + 1);
  Check(Total(LastSent()) == "\"total_written_bytes\":76" && Processes(LastSent()) == "\"processes\":{\"" + self + "\":75,\"System\":1}}",
        "A day with a clear reports writes from both sides of it");
}

void TestDeliveryFailure(const std::filesystem::path& folder) {
  Session session(folder);
  session.Start();
  DailyReportState earlier;
  earlier.Update(L"2000-01-02", Totals(0, 0, {}), session.settings().user_id_);
  Check(earlier.Save((folder / L"Daily.Report").c_str()), "Prepare an earlier day");
  next_result = ReportResult::kFailed;
  const auto before = SentCount();
  DailyReporter reporter(FakeSender, DailyReporter::Today);
  Deliver(reporter, before + 1);
  reporter.Tick();
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  reporter.Tick();
  Check(SentCount() == before + 1, "A failed report is not resent immediately");
  DailyReportState saved;
  Check(saved.Load((folder / L"Daily.Report").c_str()) && saved.pending().size() == 1, "A failed report stays queued");
  next_result = ReportResult::kSent;
}

void TestSettings() {
  InterfaceSettings first;
  InterfaceSettings second;
  // Disabled reporting neither opts in nor generates an installation ID.
  SettingsRegistry registry(HKEY_CURRENT_USER, L"Software\\CEZEO software\\SsdReady\\DailyReportTest-Missing");
  SettingsRegistry* previous = g_settings_registry;
  g_settings_registry = &registry;
  const BOOL loaded = first.LoadSettings() && second.LoadSettings();
  g_settings_registry = previous;
  Check(loaded, "Load default settings");
  Check(!first.daily_report_enabled_ && !first.daily_report_asked_, "Reporting remains disabled without a startup prompt");
  Check(first.user_id_.IsEmpty() && second.user_id_.IsEmpty(), "Disabled reporting does not generate installation IDs");
}

std::filesystem::path FreshFolder(const wchar_t* name) {
  const auto folder = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(folder);
  std::filesystem::create_directories(folder);
  return folder;
}
}  // namespace

int main() {
  try {
    Check(AfxWinInit(GetModuleHandle(nullptr), nullptr, GetCommandLine(), 0) != FALSE, "Initialize MFC");
    TestDayGrowth();
    TestCarryBeforeClear();
    TestPersistence(FreshFolder(L"ssdready-daily-report-state"));
    TestDailySlices(FreshFolder(L"ssdready-daily-report-slices"));
    TestOptInLater(FreshFolder(L"ssdready-daily-report-opt-in"));
    TestClearSlice(FreshFolder(L"ssdready-daily-report-clear"));
    TestDeliveryFailure(FreshFolder(L"ssdready-daily-report-failure"));
    TestSettings();
    for (const auto* name : {L"ssdready-daily-report-state",
                             L"ssdready-daily-report-slices",
                             L"ssdready-daily-report-opt-in",
                             L"ssdready-daily-report-clear",
                             L"ssdready-daily-report-failure"})
      std::filesystem::remove_all(std::filesystem::temp_directory_path() / name);
    std::cout << "Daily slices with real writes, crash restart, clear, opt-in later, gaps, JSON, persistence and delivery passed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
