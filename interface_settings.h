#pragma once

#include "autostart_task.h"
#include "settings.h"

class InterfaceSettings : public Settings {
 public:

  using AutostartHandler = BOOL (*)(bool, LPCWSTR);

  explicit InterfaceSettings(AutostartHandler handler = ConfigureAutostartTask)
      : Settings(L"Interface Settings"), autostart_handler_(handler) {
  }

  BOOL SaveSettings() override;
  BOOL LoadSettings() override;

  bool autostart_session_ = false;
  bool tray_icon_ = false;
  bool start_minimized_ = false;
  bool auto_expand_folders_ = false;
  bool sort_tree_by_write_size_ = true;
  int selected_disk_size_ = -1;
  CString selected_drives_;
  // Daily reporting is temporarily disabled; retained for later re-enabling.
  bool daily_report_enabled_ = false;
  bool daily_report_asked_ = false;
  // Random per-installation ID sent with each daily report.
  CString user_id_;

  // Saves only the daily report choice, without touching the autostart task.
  BOOL SaveDailyReportSettings();
  // Legacy empty means all drives. A non-letter sentinel means explicitly none.
  static constexpr LPCWSTR kNoSelectedDrives = L"-";

  bool IsDriveSelected(LPCWSTR letter) const {
    return selected_drives_.IsEmpty() || selected_drives_.Find(letter) != -1;
  }

 private:

  AutostartHandler autostart_handler_;
};
