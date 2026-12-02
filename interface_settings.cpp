// clang-format off
#include "pch.h"
// clang-format on
#include "interface_settings.h"

#include "runtime_settings.h"
#include "settings_registry.h"

BOOL InterfaceSettings::SaveSettings() {
  const auto section = Registry()->OpenSection(section_, true);
  if (!section)
    return FALSE;
  // Retain the original value names so installed settings remain compatible.
  bool saved = true;
  saved = section.WriteInt(L"m_intSelectedDiskSize", static_cast<DWORD>(selected_disk_size_)) && saved;
  // Capture behavior is fixed; discard preferences written by older versions.
  saved = section.DeleteValue(L"m_boolCollectProcessesInformation") && saved;
  saved = section.DeleteValue(L"m_boolDoNotLogFiles") && saved;
  saved = section.WriteInt(L"m_boolAutostartSession", autostart_session_) && saved;
  saved = section.WriteInt(L"m_boolTrayIcon", tray_icon_) && saved;
  saved = section.WriteInt(L"m_boolStartMinimized", start_minimized_) && saved;
  saved = section.WriteInt(L"m_boolAutoExpandFolders", auto_expand_folders_) && saved;
  saved = section.WriteInt(L"m_boolSortTreeByWriteSize", sort_tree_by_write_size_) && saved;
  saved = section.WriteString(L"m_csSelectedDrives", selected_drives_) && saved;
  // SaveDailyReportSettings();  // Daily reporting is temporarily disabled.
  if (!saved)
    return FALSE;

  const auto run = RegistrySection::Open(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", true);
  if (!run)
    return FALSE;
  const CString executable = RuntimeSettings::GetExecutablePath();
  if (executable.IsEmpty())
    return FALSE;
  if (!autostart_handler_(autostart_session_, executable))
    return FALSE;
  // Migrate away from the Run entry, which cannot launch requireAdministrator.
  return run.DeleteValue(L"SsdReady");
}

BOOL InterfaceSettings::LoadSettings() {
  const auto section = Registry()->OpenSection(section_);
  if (!section && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND)
    return FALSE;
  selected_disk_size_ = static_cast<int>(section.GetInt(L"m_intSelectedDiskSize", static_cast<DWORD>(-1)));
  autostart_session_ = section.GetInt(L"m_boolAutostartSession", FALSE) != 0;
  tray_icon_ = section.GetInt(L"m_boolTrayIcon", FALSE) != 0;
  start_minimized_ = section.GetInt(L"m_boolStartMinimized", FALSE) != 0;
  auto_expand_folders_ = section.GetInt(L"m_boolAutoExpandFolders", FALSE) != 0;
  sort_tree_by_write_size_ = section.GetInt(L"m_boolSortTreeByWriteSize", TRUE) != 0;
  selected_drives_ = section.GetString(L"m_csSelectedDrives");
  daily_report_enabled_ = false;
  daily_report_asked_ = false;
  user_id_.Empty();
#if 0  // Daily reporting settings and installation IDs are temporarily disabled.
  daily_report_enabled_ = section.GetInt(L"m_boolDailyReport", TRUE) != 0;
  daily_report_asked_ = section.GetInt(L"m_boolDailyReportAsked", FALSE) != 0;
  user_id_ = section.GetString(L"m_csUserId");
  if (user_id_.IsEmpty()) {
    GUID id;
    wchar_t text[40];
    if (SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, text, _countof(text)) == 39) {
      // "{XXXXXXXX-…}" becomes the conventional lowercase form without braces.
      user_id_ = CString(text + 1, 36);
      user_id_.MakeLower();
    }
  }
#endif
  return TRUE;
}

BOOL InterfaceSettings::SaveDailyReportSettings() {
  return TRUE;  // Daily reporting is temporarily disabled; do not persist report settings.
#if 0
  const auto section = Registry()->OpenSection(section_, true);
  if (!section)
    return FALSE;
  bool saved = section.WriteInt(L"m_boolDailyReport", daily_report_enabled_);
  saved = section.WriteInt(L"m_boolDailyReportAsked", daily_report_asked_) && saved;
  saved = section.WriteString(L"m_csUserId", user_id_) && saved;
  return saved;
#endif
}
