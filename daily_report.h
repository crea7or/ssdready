#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <future>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

inline constexpr wchar_t kDailyReportUrl[] = L"https://www.ssdready.com/report/";

// Cumulative totals at one moment. A day's report is the growth between the
// snapshot taken when the day began and the one taken when it ended.
struct WriteTotals {
  std::uint64_t written_bytes = 0;
  std::uint64_t monitored_seconds = 0;
  std::vector<std::pair<CString, std::uint64_t>> processes;
};

// The day's baseline and the reports not yet delivered. Days are local
// calendar dates, "YYYY-MM-DD". SsdReady records writes only while it runs, so
// a day that ended while it was closed is reported, complete, at the next start.
class DailyReportState {
 public:

  static constexpr std::size_t kMaxPendingReports = 30;

  enum class UpdateResult {
    kUnchanged,  // Same day; nothing to do.
    kStarted,    // First snapshot: a baseline only, earlier history is not a day.
    kReported,   // A later day: the previous day's report was queued.
  };

  UpdateResult Update(const CString& today, const WriteTotals& totals, const CString& user_id);

  // Before collected data is cleared: keeps the day's writes so far for its
  // report, and restarts the baseline from zero for the cleared counters.
  void CarryBeforeClear(const WriteTotals& totals);

  void Reset();

  bool IsEmpty() const {
    return day_.IsEmpty() && pending_.empty();
  }

  const CString& day() const {
    return day_;
  }

  const std::deque<std::string>& pending() const {
    return pending_;
  }

  void RemoveFirstPending() {
    if (!pending_.empty())
      pending_.pop_front();
  }

  // A missing file loads as an empty state. Invalid content fails and resets.
  BOOL Load(const CString& path);
  BOOL Save(const CString& path) const;

  // {"uuid":…,"date":…,"total_written_bytes":N,"monitored_seconds":N,"processes":{"name.exe":N,…}}
  static std::string BuildReport(const CString& user_id, const CString& day, const WriteTotals& day_totals);

 private:

  struct Counters {
    std::uint64_t written_bytes = 0;
    std::uint64_t monitored_seconds = 0;
    // Lowercase name -> display name and bytes.
    std::unordered_map<std::wstring, std::pair<CString, std::uint64_t>> processes;
  };

  static std::wstring NameKey(const CString& name);
  static Counters ToCounters(const WriteTotals& totals);
  // Growth since the baseline plus carried writes. Counters below the baseline
  // (a history that was not saved) count as no growth, never as a full total.
  Counters DayGrowth(const WriteTotals& totals) const;

  CString day_;
  Counters baseline_;
  Counters carried_;
  std::deque<std::string> pending_;
};

enum class ReportResult {
  kSent,      // Accepted by the server.
  kRejected,  // Permanently refused (4xx); retrying would not help.
  kFailed,    // Network or server error; retry later.
};

// POSTs one JSON report to kDailyReportUrl. Blocks; call off the UI thread.
// ReportResult SendDailyReport(const std::string& body);  // Server posting is disabled.

// Drives daily reporting and the daily history save from the UI thread.
// Tick about once a minute, and once after the history is loaded.
class DailyReporter {
 public:

  using Sender = ReportResult (*)(const std::string&);
  using TodayProvider = CString (*)();

  // Require an explicit sender for the retained tests; no default network sender.
  explicit DailyReporter(Sender sender, TodayProvider today = Today) : sender_(sender), today_(today) {
  }

  DailyReporter(const DailyReporter&) = delete;
  DailyReporter& operator=(const DailyReporter&) = delete;

  void Tick();

  // Clears collected data without losing the day's writes from its report.
  void ClearCollectedData();

  // Local date in the report format.
  static CString Today();

 private:

  static constexpr std::chrono::hours kRetryInterval{1};

  bool EnsureLoaded();
  bool ReportingEnabled() const;
  static WriteTotals CollectTotals();
  void SaveState();
  void FinishSend();

  Sender sender_;
  TodayProvider today_;
  DailyReportState state_;
  CString path_;
  bool loaded_ = false;
  // The day of the last history save, or of the history loaded at startup.
  CString history_day_;
  std::chrono::steady_clock::time_point next_attempt_{};
  // Declared last: destruction waits for a send in progress.
  std::future<ReportResult> sending_;
};
