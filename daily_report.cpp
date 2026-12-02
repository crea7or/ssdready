// clang-format off
#include "pch.h"
// clang-format on
#include "daily_report.h"

#include <algorithm>
#include <cstdio>

// #include "build_version.h"  // Only needed by the disabled HTTP sender.

// #pragma comment(lib, "wininet.lib")

namespace {
constexpr char kStateHeader[] = "SsdReadyDailyReport 1";

std::string Utf8(const CString& text) {
  if (text.IsEmpty())
    return {};
  const int size = WideCharToMultiByte(CP_UTF8, 0, text, text.GetLength(), nullptr, 0, nullptr, nullptr);
  std::string result(static_cast<std::size_t>((std::max)(size, 0)), '\0');
  if (size > 0)
    WideCharToMultiByte(CP_UTF8, 0, text, text.GetLength(), result.data(), size, nullptr, nullptr);
  return result;
}

CString Wide(const std::string& text) {
  if (text.empty())
    return {};
  const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  CString result;
  if (size > 0) {
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.GetBufferSetLength(size), size);
    result.ReleaseBuffer(size);
  }
  return result;
}

void AppendJsonString(std::string& json, const CString& text) {
  json += '"';
  for (const char character : Utf8(text)) {
    const auto value = static_cast<unsigned char>(character);
    if (character == '"' || character == '\\') {
      json += '\\';
      json += character;
    } else if (value < 0x20) {
      char escaped[8];
      std::snprintf(escaped, sizeof(escaped), "\\u%04x", value);
      json += escaped;
    } else {
      json += character;
    }
  }
  json += '"';
}

bool ParseNumber(const std::string& text, std::uint64_t& value) {
  if (text.empty() || text.size() > 20)
    return false;
  value = 0;
  for (const char digit : text) {
    if (digit < '0' || digit > '9')
      return false;
    const std::uint64_t next = value * 10 + static_cast<std::uint64_t>(digit - '0');
    if (next / 10 != value)
      return false;
    value = next;
  }
  return true;
}
}  // namespace

std::wstring DailyReportState::NameKey(const CString& name) {
  std::wstring key(name.GetString(), name.GetLength());
  _wcslwr_s(key.data(), key.size() + 1);
  return key;
}

DailyReportState::Counters DailyReportState::ToCounters(const WriteTotals& totals) {
  Counters counters;
  counters.written_bytes = totals.written_bytes;
  counters.monitored_seconds = totals.monitored_seconds;
  for (const auto& [name, bytes] : totals.processes) {
    auto& entry = counters.processes[NameKey(name)];
    if (entry.first.IsEmpty())
      entry.first = name;
    entry.second += bytes;
  }
  return counters;
}

DailyReportState::Counters DailyReportState::DayGrowth(const WriteTotals& totals) const {
  const auto growth_of = [](std::uint64_t now, std::uint64_t before) { return now > before ? now - before : 0; };
  Counters growth = carried_;
  const Counters current = ToCounters(totals);
  growth.written_bytes += growth_of(current.written_bytes, baseline_.written_bytes);
  growth.monitored_seconds += growth_of(current.monitored_seconds, baseline_.monitored_seconds);
  for (const auto& [key, process] : current.processes) {
    const auto baseline = baseline_.processes.find(key);
    const auto bytes = growth_of(process.second, baseline == baseline_.processes.end() ? 0 : baseline->second.second);
    if (!bytes)
      continue;
    auto& entry = growth.processes[key];
    entry.first = process.first;
    entry.second += bytes;
  }
  return growth;
}

void DailyReportState::Reset() {
  day_.Empty();
  baseline_ = {};
  carried_ = {};
  pending_.clear();
}

DailyReportState::UpdateResult DailyReportState::Update(const CString& today, const WriteTotals& totals, const CString& user_id) {
  if (day_ == today)
    return UpdateResult::kUnchanged;
  UpdateResult result = UpdateResult::kStarted;
  if (!day_.IsEmpty()) {
    const Counters growth = DayGrowth(totals);
    WriteTotals day_totals;
    day_totals.written_bytes = growth.written_bytes;
    day_totals.monitored_seconds = growth.monitored_seconds;
    for (const auto& [key, process] : growth.processes)
      if (process.second)
        day_totals.processes.push_back(process);
    std::sort(day_totals.processes.begin(), day_totals.processes.end(), [](const auto& left, const auto& right) {
      return left.second != right.second ? left.second > right.second : left.first.Compare(right.first) < 0;
    });
    pending_.push_back(BuildReport(user_id, day_, day_totals));
    while (pending_.size() > kMaxPendingReports)
      pending_.pop_front();
    result = UpdateResult::kReported;
  }
  day_ = today;
  baseline_ = ToCounters(totals);
  carried_ = {};
  return result;
}

void DailyReportState::CarryBeforeClear(const WriteTotals& totals) {
  if (day_.IsEmpty())
    return;
  carried_ = DayGrowth(totals);
  baseline_ = {};
}

std::string DailyReportState::BuildReport(const CString& user_id, const CString& day, const WriteTotals& day_totals) {
  std::string json = "{\"uuid\":";
  AppendJsonString(json, user_id);
  json += ",\"date\":";
  AppendJsonString(json, day);
  json += ",\"total_written_bytes\":" + std::to_string(day_totals.written_bytes);
  json += ",\"monitored_seconds\":" + std::to_string(day_totals.monitored_seconds) + ",\"processes\":{";
  for (std::size_t index = 0; index < day_totals.processes.size(); ++index) {
    if (index)
      json += ',';
    AppendJsonString(json, day_totals.processes[index].first);
    json += ':' + std::to_string(day_totals.processes[index].second);
  }
  json += "}}";
  return json;
}

// One record per line: "day\t…", baseline "total", "seconds" and "p\t<bytes>\t<name>",
// carried "ctotal", "cseconds" and "c\t<bytes>\t<name>", queued "r\t<report>".
// Executable names and the JSON reports contain no tabs or line breaks.
BOOL DailyReportState::Save(const CString& path) const {
  std::string text = kStateHeader;
  text += "\nday\t" + Utf8(day_) + '\n';
  const auto append = [&text](const Counters& counters, const char* total, const char* seconds, const char* process) {
    text += std::string(total) + '\t' + std::to_string(counters.written_bytes) + '\n';
    text += std::string(seconds) + '\t' + std::to_string(counters.monitored_seconds) + '\n';
    for (const auto& [key, entry] : counters.processes)
      text += std::string(process) + '\t' + std::to_string(entry.second) + '\t' + Utf8(entry.first) + '\n';
  };
  append(baseline_, "total", "seconds", "p");
  append(carried_, "ctotal", "cseconds", "c");
  for (const auto& report : pending_)
    text += "r\t" + report + '\n';
  const CString temporary = path + L".tmp";
  File file(false, false);
  if (!file.Open(temporary, File::kModeWrite | File::kCreate))
    return FALSE;
  const BOOL written = file.Write(text.data(), text.size()) && file.Flush();
  if (!file.Close() || !written || !MoveFileExW(temporary, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const DWORD error = GetLastError();
    DeleteFileW(temporary);
    SetLastError(error);
    return FALSE;
  }
  return TRUE;
}

BOOL DailyReportState::Load(const CString& path) {
  Reset();
  File file(false, false);
  if (!file.Open(path, File::kModeRead)) {
    const DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
  }
  const auto length = file.GetLength();
  if (length > 16 * 1024 * 1024)
    return FALSE;
  std::string text(static_cast<std::size_t>(length), '\0');
  if (!file.Read(text.data(), text.size()))
    return FALSE;
  file.Close();

  DailyReportState loaded;
  const auto add_process = [](Counters& counters, const std::string& value) {
    const auto tab = value.find('\t');
    std::uint64_t bytes;
    if (tab == std::string::npos || !ParseNumber(value.substr(0, tab), bytes))
      return false;
    const CString name = Wide(value.substr(tab + 1));
    counters.processes[NameKey(name)] = {name, bytes};
    return true;
  };
  std::size_t position = 0;
  bool header = false;
  while (position < text.size()) {
    auto end = text.find('\n', position);
    if (end == std::string::npos)
      end = text.size();
    const std::string line = text.substr(position, end - position);
    position = end + 1;
    if (!header) {
      if (line != kStateHeader)
        return FALSE;
      header = true;
      continue;
    }
    const auto tab = line.find('\t');
    if (tab == std::string::npos)
      return FALSE;
    const std::string kind = line.substr(0, tab);
    const std::string value = line.substr(tab + 1);
    bool valid = true;
    if (kind == "day")
      loaded.day_ = Wide(value);
    else if (kind == "total")
      valid = ParseNumber(value, loaded.baseline_.written_bytes);
    else if (kind == "seconds")
      valid = ParseNumber(value, loaded.baseline_.monitored_seconds);
    else if (kind == "p")
      valid = add_process(loaded.baseline_, value);
    else if (kind == "ctotal")
      valid = ParseNumber(value, loaded.carried_.written_bytes);
    else if (kind == "cseconds")
      valid = ParseNumber(value, loaded.carried_.monitored_seconds);
    else if (kind == "c")
      valid = add_process(loaded.carried_, value);
    else if (kind == "r" && !value.empty() && value.front() == '{')
      loaded.pending_.push_back(value);
    else
      valid = false;
    if (!valid)
      return FALSE;
  }
  if (!header)
    return FALSE;
  *this = std::move(loaded);
  return TRUE;
}

#if 0  // Server posting is temporarily disabled; retain the implementation for later.
ReportResult SendDailyReport(const std::string& body) {
  struct Handle {
    HINTERNET value = nullptr;

    ~Handle() {
      if (value)
        InternetCloseHandle(value);
    }
  };

  wchar_t host[256]{};
  wchar_t path[1024]{};
  URL_COMPONENTSW url{};
  url.dwStructSize = sizeof(url);
  url.lpszHostName = host;
  url.dwHostNameLength = _countof(host);
  url.lpszUrlPath = path;
  url.dwUrlPathLength = _countof(path);
  if (!InternetCrackUrlW(kDailyReportUrl, 0, 0, &url))
    return ReportResult::kRejected;

  const CString agent = CString(L"SsdReady/") + kVersionString;
  Handle session{InternetOpenW(agent, INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0)};
  if (!session.value)
    return ReportResult::kFailed;
  DWORD timeout = 15000;
  InternetSetOptionW(session.value, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
  InternetSetOptionW(session.value, INTERNET_OPTION_SEND_TIMEOUT, &timeout, sizeof(timeout));
  InternetSetOptionW(session.value, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));
  Handle connection{InternetConnectW(session.value, host, url.nPort, nullptr, nullptr, INTERNET_SERVICE_HTTP, 0, 0)};
  if (!connection.value)
    return ReportResult::kFailed;
  const DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_UI |
                      (url.nScheme == INTERNET_SCHEME_HTTPS ? INTERNET_FLAG_SECURE : 0);
  Handle request{HttpOpenRequestW(connection.value, L"POST", path, nullptr, nullptr, nullptr, flags, 0)};
  if (!request.value)
    return ReportResult::kFailed;
  constexpr wchar_t headers[] = L"Content-Type: application/json; charset=utf-8\r\n";
  if (!HttpSendRequestW(request.value, headers, static_cast<DWORD>(-1L), const_cast<char*>(body.data()), static_cast<DWORD>(body.size())))
    return ReportResult::kFailed;
  DWORD status = 0;
  DWORD size = sizeof(status);
  if (!HttpQueryInfoW(request.value, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &size, nullptr))
    return ReportResult::kFailed;
  if (status >= 200 && status < 300)
    return ReportResult::kSent;
  return status >= 400 && status < 500 && status != 408 && status != 429 ? ReportResult::kRejected : ReportResult::kFailed;
}

#endif

CString DailyReporter::Today() {
  SYSTEMTIME now;
  GetLocalTime(&now);
  CString day;
  day.Format(L"%04u-%02u-%02u", now.wYear, now.wMonth, now.wDay);
  return day;
}

bool DailyReporter::EnsureLoaded() {
  if (loaded_)
    return true;
  const CString folder = Core()->GetRuntimeSettings()->user_data_folder_;
  if (folder.IsEmpty())
    return false;
  path_ = folder;
  string_utils::EnsureTrailingSlash(path_);
  path_ += L"Daily.Report";
  if (!state_.Load(path_))
    AppLog::Get().Add(L"Daily report state was unreadable and has been reset.");
  loaded_ = true;
  return true;
}

bool DailyReporter::ReportingEnabled() const {
  const auto* settings = Core()->GetInterfaceSettings();
  return settings->daily_report_enabled_ && !settings->user_id_.IsEmpty();
}

WriteTotals DailyReporter::CollectTotals() {
  auto* manager = Core()->GetManager();
  const auto statistics = manager->GetStatistics();
  WriteTotals totals;
  totals.written_bytes = statistics.written_bytes;
  totals.monitored_seconds = statistics.monitored_seconds;
  for (const auto& process : manager->GetProcessStatistics())
    totals.processes.emplace_back(process.name, process.written_bytes);
  return totals;
}

void DailyReporter::SaveState() {
  if (!state_.Save(path_))
    AppLog::Get().Add(L"Could not save the daily report state.");
}

void DailyReporter::FinishSend() {
  const auto result = sending_.get();
  const auto now = std::chrono::steady_clock::now();
  if (result == ReportResult::kSent) {
    AppLog::Get().Add(L"Daily write report delivered.");
    state_.RemoveFirstPending();
    next_attempt_ = now;
  } else if (result == ReportResult::kRejected) {
    AppLog::Get().Add(L"Daily write report was refused by the server and discarded.");
    state_.RemoveFirstPending();
    next_attempt_ = now;
  } else {
    AppLog::Get().Add(L"Daily write report could not be delivered; retrying in one hour.");
    next_attempt_ = now + kRetryInterval;
  }
  SaveState();
}

void DailyReporter::Tick() {
  if (sending_.valid()) {
    // State changes wait for the send, which owns a copy of the first report.
    if (sending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      return;
    FinishSend();
  }
  if (!EnsureLoaded())
    return;
  // Saving the history at each date change means a crash loses at most part
  // of one day, whether or not reports are sent.
  const CString today = today_();
  bool save_history = !history_day_.IsEmpty() && history_day_ != today;
  history_day_ = today;

  bool state_changed = false;
  if (ReportingEnabled()) {
    // Saved after the baseline is taken, the history is never behind it, so a
    // crash cannot roll the counters back below the baseline.
    if (state_.day() != today &&
        state_.Update(today, CollectTotals(), Core()->GetInterfaceSettings()->user_id_) != DailyReportState::UpdateResult::kUnchanged)
      save_history = state_changed = true;
  } else if (!state_.IsEmpty()) {
    // Opting out discards the baseline and anything not yet delivered.
    state_.Reset();
    DeleteFileW(path_);
  }
  if (save_history && !Core()->GetManager()->SaveMonitoredItems())
    AppLog::Get().Add(L"Daily history save failed; the previous saved history was kept.");
  if (state_changed)
    SaveState();

  if (!state_.pending().empty() && std::chrono::steady_clock::now() >= next_attempt_) {
    try {
      sending_ = std::async(std::launch::async, sender_, state_.pending().front());
    } catch (const std::system_error&) {
      next_attempt_ = std::chrono::steady_clock::now() + kRetryInterval;
    }
  }
}

void DailyReporter::ClearCollectedData() {
  const bool reporting = EnsureLoaded() && ReportingEnabled() && !state_.day().IsEmpty();
  if (reporting)
    state_.CarryBeforeClear(CollectTotals());
  auto* manager = Core()->GetManager();
  manager->ClearData();
  // The cleared history must not come back after a crash and count again.
  if (!manager->SaveMonitoredItems())
    AppLog::Get().Add(L"Could not save the cleared history; the previous saved history was kept.");
  if (reporting)
    SaveState();
}
