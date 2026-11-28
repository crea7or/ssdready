// clang-format off
#include "pch.h"
// clang-format on

#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>

#include "benchmark_workload.h"
#include "buffered_device_context.h"
#include "dialog_base.h"
#include "drive_list_ctrl.h"
#include "drive_size_combo_box.h"
#include "file_tree_item.h"
#include "folder_tree_item.h"
#include "log_viewer_dialog.h"
#include "monitoring_tree_ctrl.h"
#include "process_paths_dialog.h"
#include "processes_dialog.h"
#include "resizable_dialog.h"
#include "settings_registry.h"
#include "styled_button.h"
#include "ui_statistics.h"

#pragma comment(linker,                                                                                          \
                "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' " \
                "processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {
CWinApp application;

void Check(bool condition, const char* message) {
  if (!condition)
    throw std::runtime_error(message);
}

class CompletingDialog : public DialogBase {
 public:

  CompletingDialog() : DialogBase(IDD_ABOUTBOX) {
  }

  BOOL OnInitDialog() override {
    EndDialog(IDOK);
    return FALSE;
  }
};

class LayoutDialog : public ResizableDialog {
 public:

  LayoutDialog() : ResizableDialog(IDD_ABOUTBOX) {
  }

 protected:

  void RecalculateLayout() override {
    int dx = 0, dy = 0;
    GetNewOffset(dx, dy);
    MoveSizeControl(IDOK, dx, dy, 0, 0);
  }
};

class PlacementGeometry : public DialogBase {
 public:

  using DialogBase::FitWindowToWorkArea;
};

class PlacementRegistry {
 public:

  PlacementRegistry()
      : path_(std::format(L"Software\\SsdReadyWindowTest-{}-{}", GetCurrentProcessId(), GetTickCount64()).c_str()),
        registry_(HKEY_CURRENT_USER, path_),
        previous_(std::exchange(g_settings_registry, &registry_)) {
  }

  ~PlacementRegistry() {
    g_settings_registry = previous_;
    RegDeleteTreeW(HKEY_CURRENT_USER, path_);
  }

 private:

  CString path_;
  SettingsRegistry registry_;
  SettingsRegistry* previous_;
};

void TestWindowPlacement(CWnd& parent) {
  const auto fit = &PlacementGeometry::FitWindowToWorkArea;
  const CRect work(0, 40, 1280, 720);
  const CSize minimum(400, 300);
  Check(fit(CRect(10, 50, 610, 450), work, minimum, true) == CRect(10, 50, 610, 450), "Valid placement is unchanged");
  Check(fit(CRect(3000, 1500, 3600, 1900), work, minimum, true) == CRect(680, 320, 1280, 720),
        "Removed monitor moves the whole window into the work area");
  Check(fit(CRect(-100, -100, 1900, 1100), work, minimum, true) == work, "Lower resolution shrinks oversized windows");
  Check(fit(CRect(0, 0, 10, 10), work, minimum, true) == CRect(0, 40, 400, 340), "Current minimum size overrides an old small size");
  Check(fit(CRect(-1800, 80, -1200, 480), CRect(-1920, 40, 0, 1040), minimum, true) == CRect(-1800, 80, -1200, 480),
        "Negative screen coordinates on a secondary monitor remain valid");
  Check(fit(CRect(0, 0, 1000, 900), work, minimum, false) == CRect(0, 40, 400, 340), "Fixed dialogs keep their template size");
  Check(fit(CRect(0, 0, 1000, 900), CRect(0, 0, 320, 200), minimum, true) == CRect(0, 0, 320, 200),
        "Even a display smaller than the template keeps the title and window reachable");
  Check(fit(CRect(LONG_MIN, LONG_MIN, LONG_MAX, LONG_MAX), work, minimum, true) == work,
        "Extreme saved coordinates do not overflow geometry calculations");

  PlacementRegistry isolated;
  CRect original, initial_list, saved;
  ProcessesDialog first(nullptr, TRUE, &parent);
  Check(first.Create(IDD_DIALOG_PROCESSES, &parent), "Create first process window for persistence");
  first.GetWindowRect(original);
  first.GetDlgItem(IDC_LIST_PROCESS)->GetWindowRect(initial_list);
  MONITORINFO monitor{sizeof(monitor)};
  Check(GetMonitorInfo(MonitorFromWindow(first.GetSafeHwnd(), MONITOR_DEFAULTTONEAREST), &monitor), "Read current monitor work area");
  const CRect area(monitor.rcWork);
  const int width = (std::min)(original.Width() + 120, area.Width());
  const int height = (std::min)(original.Height() + 80, area.Height());
  saved = fit(CRect(area.left + 25, area.top + 35, area.left + 25 + width, area.top + 35 + height), area, original.Size(), true);
  Check(first.SetWindowPos(nullptr, saved.left, saved.top, saved.Width(), saved.Height(), SWP_NOZORDER | SWP_NOACTIVATE),
        "Move and resize the first process window");
  first.ShowWindow(SW_SHOWMAXIMIZED);
  first.ShowWindow(SW_MINIMIZE);
  first.DestroyWindow();

  ProcessesDialog reopened(nullptr, TRUE, &parent);
  Check(reopened.Create(IDD_DIALOG_PROCESSES, &parent), "Recreate process window using persisted settings");
  CRect actual, restored_list;
  reopened.GetWindowRect(actual);
  Check(actual == saved && !reopened.IsIconic() && !reopened.IsZoomed(), "Minimize/maximize never overwrites the normal saved bounds");
  reopened.GetDlgItem(IDC_LIST_PROCESS)->GetWindowRect(restored_list);
  Check(restored_list.Width() - initial_list.Width() == saved.Width() - original.Width() &&
            restored_list.Height() - initial_list.Height() == saved.Height() - original.Height(),
        "Restored size lays out child controls after full dialog initialization");

  const auto section = Registry()->OpenSection(L"Window Placement", true);
  CString process_name;
  process_name.Format(L"Dialog%u", IDD_DIALOG_PROCESSES);
  CString path_name;
  path_name.Format(L"Dialog%u", IDD_DIALOG_PROCESS_PATHS);
  const CString process_saved = section.GetString(process_name);
  ProcessPathsDialog paths(ProcessPathsSnapshot{}, &reopened);
  Check(paths.Create(IDD_DIALOG_PROCESS_PATHS, &reopened), "Create independently sized path window");
  paths.DestroyWindow();
  Check(!section.GetString(path_name).IsEmpty() && section.GetString(process_name) == process_saved,
        "Each dialog type has an independent registry placement");

  reopened.SetWindowPos(nullptr, area.right + 5000, area.bottom + 5000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  reopened.SendMessage(WM_DISPLAYCHANGE, 32, MAKELPARAM(area.Width(), area.Height()));
  reopened.GetWindowRect(actual);
  CRect intersection;
  MONITORINFO recovered{sizeof(recovered)};
  Check(GetMonitorInfo(MonitorFromWindow(reopened.GetSafeHwnd(), MONITOR_DEFAULTTONEAREST), &recovered), "Find recovered display");
  Check(intersection.IntersectRect(actual, &recovered.rcWork) && intersection == actual, "Display change recovers a live offscreen window");
  reopened.SetWindowPos(nullptr, area.left - 5000, area.top - 5000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  reopened.SendMessage(WM_SETTINGCHANGE, SPI_SETWORKAREA);
  reopened.GetWindowRect(actual);
  Check(GetMonitorInfo(MonitorFromWindow(reopened.GetSafeHwnd(), MONITOR_DEFAULTTONEAREST), &recovered), "Find recovered display");
  Check(intersection.IntersectRect(actual, &recovered.rcWork) && intersection == actual, "Work-area changes recover an offscreen window");
  reopened.SetWindowPos(nullptr, area.right + 5000, area.bottom + 5000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  reopened.ShowWindow(SW_MINIMIZE);
  reopened.SendMessage(WM_DISPLAYCHANGE, 32, MAKELPARAM(area.Width(), area.Height()));
  reopened.SendMessage(WM_SYSCOMMAND, SC_RESTORE);
  reopened.GetWindowRect(actual);
  Check(GetMonitorInfo(MonitorFromWindow(reopened.GetSafeHwnd(), MONITOR_DEFAULTTONEAREST), &recovered), "Find unminimized display");
  Check(!reopened.IsIconic() && intersection.IntersectRect(actual, &recovered.rcWork) && intersection == actual,
        "A window minimized during a display change is reachable when restored");
  reopened.DestroyWindow();

  Check(section.WriteString(process_name, L"30000 20000 50000 40000"), "Seed oversized bounds from an absent monitor");
  ProcessesDialog recovered_dialog(nullptr, TRUE, &parent);
  Check(recovered_dialog.Create(IDD_DIALOG_PROCESSES, &parent), "Load placement after simulated monitor removal");
  recovered_dialog.GetWindowRect(actual);
  Check(GetMonitorInfo(MonitorFromWindow(recovered_dialog.GetSafeHwnd(), MONITOR_DEFAULTTONEAREST), &recovered), "Find restore monitor");
  Check(intersection.IntersectRect(actual, &recovered.rcWork) && intersection == actual,
        "Oversized persisted window fits an existing display");
  recovered_dialog.DestroyWindow();

  for (LPCWSTR invalid :
       {L"garbage", L"2147483648 0 2147483649 400", L"-2147483648 0 2147483647 400", L"0 0 -1 400", L"0 0 500 400 trailing"}) {
    Check(section.WriteString(process_name, invalid), "Seed invalid saved bounds");
    ProcessesDialog fallback(nullptr, TRUE, &parent);
    Check(fallback.Create(IDD_DIALOG_PROCESSES, &parent), "Invalid saved bounds do not prevent window creation");
    fallback.GetWindowRect(actual);
    Check(actual.Size() == original.Size(), "Malformed registry placement falls back to the template size");
    fallback.DestroyWindow();
  }

  DialogBase hidden(IDD_SSDREADY_DIALOG, &parent);
  Check(hidden.Create(IDD_SSDREADY_DIALOG, &parent) && !hidden.IsWindowVisible(),
        "Placement restoration never shows a start-hidden window");
  hidden.DestroyWindow();
  DialogBase hidden_again(IDD_SSDREADY_DIALOG, &parent);
  Check(hidden_again.Create(IDD_SSDREADY_DIALOG, &parent) && !hidden_again.IsWindowVisible(),
        "Saved placement preserves start-hidden behavior");
  hidden_again.DestroyWindow();
}

void TestTree(CWnd& parent) {
  MonitoringTreeCtrl tree;
  Check(tree.Create(WS_CHILD | TVS_HASLINES | TVS_HASBUTTONS | TVS_LINESATROOT, CRect(0, 0, 300, 200), &parent, 201), "Create tree");
  FileTreeItem first, second;
  first.SetAlias(L"first");
  second.SetAlias(L"second");
  Check(tree.AddModelItem(&first) && tree.AddModelItem(&second), "Insert model items");
  tree.SelectItem(first.GetTreeItem());
  Check(tree.GetSelectedModelItem() == &first, "Programmatic/keyboard selection follows native caret");
  CRect second_label;
  Check(tree.GetItemRect(second.GetTreeItem(), second_label, TRUE), "Get unselected label bounds");
  Check(tree.GetModelItemAt(second_label.CenterPoint()) == &second, "Activation uses the clicked item rather than the selected item");
  Check(tree.GetModelItemAt(CPoint(second_label.right + 10, second_label.CenterPoint().y)) == nullptr,
        "Row whitespace does not activate the selected item");
  Check(tree.GetModelItemAt(CPoint(150, 190)) == nullptr, "Empty tree space does not activate an item");
  tree.SelectItem(second.GetTreeItem());
  Check(tree.GetSelectedModelItem() == &second, "Selection follows changed native caret");
  tree.DeleteItem(second.GetTreeItem());
  Check(second.GetTreeItem() == nullptr, "Delete notification clears borrowed model handle");
  Check(tree.GetSelectedModelItem() != &second, "Deleted selection is not retained");
  FolderTreeItem folder;
  folder.SetAlias(L"folder");
  first.AddWrite(std::uint64_t{1} << 63);
  Core()->GetInterfaceSettings()->sort_tree_by_write_size_ = true;
  Check(MonitoringTreeCtrl::CompareProc(reinterpret_cast<LPARAM>(&folder), reinterpret_cast<LPARAM>(&first), 0) < 0,
        "Folder priority holds above 2^63 bytes");
  Check(tree.GetExtendedStyle() & TVS_EX_DOUBLEBUFFER, "Tree enables native double buffering");
  FileTreeItem child;
  child.SetAlias(L"child");
  child.SetParent(&folder);
  Check(tree.AddModelItem(&folder) && tree.AddModelItem(&child), "Add folder with native child");
  TVITEM state{};
  state.mask = TVIF_CHILDREN;
  state.hItem = folder.GetTreeItem();
  state.cChildren = 1;
  Check(tree.SetItem(&state), "Enable folder expansion button");
  for (int repeat = 0; repeat < 3; ++repeat) {
    for (UINT action : {TVE_EXPAND, TVE_COLLAPSE}) {
      Check(tree.Expand(folder.GetTreeItem(), action), "Expand/collapse folder");
      CRect label;
      Check(tree.GetItemRect(folder.GetTreeItem(), label, TRUE), "Get folder label bounds");
      Check(tree.GetModelItemAt(label.CenterPoint()) == &folder, "Folder label activates in either expansion state");
      bool found_button = false;
      for (int x = 0; x < label.left; ++x) {
        const CPoint point(x, label.CenterPoint().y);
        UINT flags = 0;
        if (tree.HitTest(point, &flags) == folder.GetTreeItem() && (flags & TVHT_ONITEMBUTTON)) {
          Check(tree.GetModelItemAt(point) == nullptr, "Expand/collapse button never activates the process dialog");
          found_button = true;
          break;
        }
      }
      Check(found_button, "Test exercised a real native expansion button");
    }
  }
  tree.DeleteAllItems();
  tree.DestroyWindow();
}

void TestCombo(CWnd& parent) {
  DriveSizeComboBox combo;
  Check(combo.Create(WS_CHILD | CBS_DROPDOWNLIST | CBS_OWNERDRAWVARIABLE, CRect(0, 0, 120, 150), &parent, 202), "Create owner-drawn combo");
  std::array<DriveSizeOption, 3> sizes{{{L"32Gb", 32}, {L"1Tb", 1024}, {L"4Tb", 4096}}};
  for (auto& size : sizes)
    Check(combo.AddOption(&size), "Insert drive option");
  for (std::size_t index = 0; index < sizes.size(); ++index) {
    Check(combo.GetItemDataPtr(static_cast<int>(index)) == &sizes[index], "Combo borrows stable value address");
    Check(combo.GetItemHeight(static_cast<int>(index)) > 0, "Measurement receives valid item data");
  }
  Check(!combo.AddOption(nullptr), "Null option rejected without adding a row");
  Check(static_cast<std::size_t>(combo.GetCount()) == sizes.size(), "Insertion count unchanged after failure");
  combo.ResetContent();
  Check(sizes.back().GetSize() == (std::uint64_t{4} << 40), "Clearing control does not delete borrowed values");
  combo.DestroyWindow();
}

void TestDriveList(CWnd& parent) {
  DriveListCtrl list;
  Check(list.Create(WS_CHILD | LVS_REPORT, CRect(0, 0, 200, 100), &parent, 204), "Create drive list");
  list.InsertColumn(0, L"Drive", LVCFMT_LEFT, 180);
  DriveInfo drive;
  drive.drive_letter[0] = L'C';
  Check(list.AddDrive(drive), "Add borrowed drive record");
  Check(list.GetItemText(0, 0) == L"C:", "Drive callbacks expose real text to native control");
  Check(list.GetItemData(0) == reinterpret_cast<DWORD_PTR>(&drive), "Drive row preserves full pointer width");
  list.DeleteAllItems();
  Check(drive.drive_letter[0] == L'C', "Removing rows preserves borrowed snapshot");
  list.DestroyWindow();
}

void TestIcons(CWnd& parent) {
  {
    StyledButton warm;
    warm.SetIcon(IDI_ICON_START);
    warm.SetIcon(IDI_ICON_STOP);
  }
  const DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
  for (int index = 0; index < 100; ++index) {
    StyledButton button;
    Check(button.Create(L"Test", WS_CHILD | BS_OWNERDRAW, CRect(0, 0, 100, 80), &parent, 203), "Create button");
    button.SetFont(CFont::FromHandle(static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT))));
    button.SetIcon(IDI_ICON_START);
    button.SetIcon(IDI_ICON_STOP);
    button.SetIcon(IDI_ICON_STOP);
    button.SetIcon(65000);  // Missing resources take the null-icon path.
    button.SetIcon(IDI_ICON_START);
    button.DestroyWindow();
  }
  Check(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) <= before + 2, "Repeated icons do not leak GDI handles");
  BufferedDeviceContext no_target(nullptr);  // Destruction is safe on the failure path.
  CDC target;
  Check(target.CreateCompatibleDC(nullptr), "Create target DC");
  CBitmap bitmap;
  CWindowDC screen(nullptr);
  Check(bitmap.CreateCompatibleBitmap(&screen, 32, 32), "Create target bitmap");
  CBitmap* previous = target.SelectObject(&bitmap);
  {
    BufferedDeviceContext buffered(&target);
    buffered.FillSolidRect(0, 0, 32, 32, RGB(10, 20, 30));
  }
  Check(target.GetPixel(0, 0) == RGB(10, 20, 30), "Buffered draw flushes to target");
  target.SelectObject(previous);
}

void TestDialogs(CWnd& parent) {
  CompletingDialog completing;
  Check(completing.DoModal() == IDOK, "Completed modal dialog retains result and releases its window");
  Check(completing.GetSafeHwnd() == nullptr, "Completed modal window is destroyed");
  DialogBase missing(65000);
  Check(missing.DoModal() == -1, "Missing dialog template fails deterministically");
  LayoutDialog dialog;
  Check(dialog.Create(IDD_ABOUTBOX, &parent), "Create layout dialog");
  CRect before, window, after;
  dialog.GetDlgItem(IDOK)->GetWindowRect(before);
  dialog.GetWindowRect(window);
  Check(dialog.SetWindowPos(nullptr, 0, 0, window.Width() + 60, window.Height() + 40, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE),
        "Resize dialog");
  dialog.GetDlgItem(IDOK)->GetWindowRect(after);
  Check(after.left - before.left == 60 && after.top - before.top == 40, "Deferred relative layout applied once");
  Check(after.Size() == before.Size(), "Moving controls preserves their sizes");
  dialog.DestroyWindow();

  ProcessesDialog processes(nullptr, TRUE, &parent);
  Check(processes.Create(IDD_DIALOG_PROCESSES, &parent) && (processes.GetStyle() & WS_THICKFRAME), "Processes dialog allows resizing");
  CRect list_before, list_after;
  processes.GetDlgItem(IDC_LIST_PROCESS)->GetWindowRect(list_before);
  processes.GetDlgItem(IDOK)->GetWindowRect(before);
  processes.GetWindowRect(window);
  processes.SetWindowPos(nullptr, 0, 0, window.Width() + 100, window.Height() + 50, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  processes.GetDlgItem(IDC_LIST_PROCESS)->GetWindowRect(list_after);
  processes.GetDlgItem(IDOK)->GetWindowRect(after);
  Check(list_after.Width() == list_before.Width() + 100 && list_after.Height() == list_before.Height() + 50 &&
            after.left == before.left + 100 && after.top == before.top + 50,
        "Process rows grow and OK stays anchored");
  processes.DestroyWindow();
}

class ProcessDialogProbe : public ProcessesDialog {
 public:

  using ProcessesDialog::ProcessesDialog;
  ProcessPathsSnapshot opened;
  int opens = 0;

 protected:

  void OpenProcessPaths(ProcessPathsSnapshot snapshot) override {
    opened = std::move(snapshot);
    ++opens;
  }
};

class PathDialogProbe : public ProcessPathsDialog {
 public:

  using ProcessPathsDialog::ProcessPathsDialog;
  CString revealed;
  int reveals = 0;

 protected:

  void RevealPath(CString path) override {
    revealed = std::move(path);
    ++reveals;
  }
};

void TestProcessPaths(CWnd& parent) {
  struct RestoreCore {
    ApplicationCore* previous = g_application_core;

    ~RestoreCore() {
      g_application_core = previous;
    }
  } restore;

  ssdready_benchmark::Options options;
  options.items = 32;
  options.unique_paths = 8;
  options.processes = 2;
  ssdready_benchmark::Workload workload(options);
  Check(workload.Retrieve() == options.items && workload.Process() == options.items, "Prepare attributed path data");
  auto& manager = workload.manager();
  auto* scope = const_cast<TreeItem*>(manager.GetRootFolder()->GetChild(0));
  ProcessDialogProbe processes(scope, TRUE, &parent);
  Check(processes.Create(IDD_DIALOG_PROCESSES, &parent), "Create scoped process dialog");
  auto* process_list = static_cast<ProcessListCtrl*>(processes.GetDlgItem(IDC_LIST_PROCESS));
  Check(process_list->GetItemCount() > 0, "Process rows exist");
  const int row = process_list->GetItemCount() - 1;
  const auto expected_name = process_list->GetProcessAt(row)->name;
  NMITEMACTIVATE activation{};
  activation.hdr.hwndFrom = process_list->GetSafeHwnd();
  activation.hdr.idFrom = IDC_LIST_PROCESS;
  activation.hdr.code = NM_DBLCLK;
  activation.iItem = row;
  processes.SendMessage(WM_NOTIFY, IDC_LIST_PROCESS, reinterpret_cast<LPARAM>(&activation));
  Check(processes.opens == 1 && processes.opened.process_name == expected_name && !processes.opened.paths.empty(),
        "Double-click opens the clicked process's scoped path snapshot");
  activation.iItem = -1;
  processes.SendMessage(WM_NOTIFY, IDC_LIST_PROCESS, reinterpret_cast<LPARAM>(&activation));
  Check(processes.opens == 1, "Whitespace does not open a path window");

  ProcessPathsSnapshot snapshot;
  snapshot.process_name = L"writer.exe";
  snapshot.scope_name = L"C:\\scope\\";
  snapshot.paths = {{CString(L"C:\\scope\\a"), 9, 8192, true},
                    {CString(L"C:\\scope\\b"), 1ULL << 40, 1ULL << 40, false},
                    {CString(L"C:\\scope\\c"), 10, 4096, false}};
  PathDialogProbe paths(std::move(snapshot), &processes);
  Check(paths.Create(IDD_DIALOG_PROCESS_PATHS, &processes), "Create path dialog with matching parent style");
  Check((paths.GetStyle() & (WS_THICKFRAME | WS_MAXIMIZEBOX)) == (WS_THICKFRAME | WS_MAXIMIZEBOX), "Path dialog resizes and maximizes");
  auto* list = static_cast<ProcessPathsListCtrl*>(paths.GetDlgItem(IDC_LIST_PROCESS_PATHS));
  Check(list->GetItemText(0, 0) == L"C:\\scope\\b", "Default sorting uses full 64-bit write counts");
  NMHEADER column{};
  column.hdr.hwndFrom = list->GetHeaderCtrl()->GetSafeHwnd();
  column.hdr.code = HDN_ITEMCLICKW;
  column.iItem = 0;
  list->SendMessage(WM_NOTIFY, 0, reinterpret_cast<LPARAM>(&column));
  Check(list->GetItemText(0, 0) == L"C:\\scope\\a" && list->GetItemText(0, 2).Find(L">= ") == 0, "Path sorting and legacy rounded marker");
  list->SendMessage(WM_NOTIFY, 0, reinterpret_cast<LPARAM>(&column));
  Check(list->GetItemText(0, 0) == L"C:\\scope\\c", "Repeated column click reverses sorting");
  list->SortByColumn(2);
  Check(list->GetItemText(0, 0) == L"C:\\scope\\b", "Rounded sorting is numeric");
  NMITEMACTIVATE path_activation{};
  path_activation.hdr.hwndFrom = list->GetSafeHwnd();
  path_activation.hdr.idFrom = IDC_LIST_PROCESS_PATHS;
  path_activation.hdr.code = NM_DBLCLK;
  path_activation.iItem = 1;
  const CString clicked_path = list->GetItemText(1, 0);
  paths.SendMessage(WM_NOTIFY, IDC_LIST_PROCESS_PATHS, reinterpret_cast<LPARAM>(&path_activation));
  Check(paths.reveals == 1 && paths.revealed == clicked_path, "Double-click reveals the clicked sorted row, not its old vector position");
  path_activation.iItem = -1;
  paths.SendMessage(WM_NOTIFY, IDC_LIST_PROCESS_PATHS, reinterpret_cast<LPARAM>(&path_activation));
  Check(paths.reveals == 1 && !list->GetPathAt(-1), "Blank path-list space does not launch Explorer");
  CRect window, before, after, button, resized;
  paths.GetWindowRect(window);
  list->GetWindowRect(before);
  paths.GetDlgItem(IDOK)->GetWindowRect(button);
  paths.SetWindowPos(nullptr, 0, 0, window.Width() + 120, window.Height() + 60, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  list->GetWindowRect(after);
  paths.GetDlgItem(IDOK)->GetWindowRect(resized);
  Check(after.Width() == before.Width() + 120 && after.Height() == before.Height() + 60 && resized.left == button.left + 120 &&
            resized.top == button.top + 60,
        "Path list fills resized window and OK stays anchored");
  MINMAXINFO limits{};
  paths.SendMessage(WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&limits));
  Check(limits.ptMinTrackSize.x == window.Width() && limits.ptMinTrackSize.y == window.Height(), "Path window preserves minimum size");
  manager.ClearData(FALSE);
  Check(list->GetItemText(0, 0) == L"C:\\scope\\b", "Path window owns its rows across history reset");
  activation.iItem = row;
  processes.SendMessage(WM_NOTIFY, IDC_LIST_PROCESS, reinterpret_cast<LPARAM>(&activation));
  Check(processes.opens == 2 && processes.opened.stale, "An old process window cannot use a deleted scope or reused ID");
  paths.DestroyWindow();
  processes.DestroyWindow();
}

void TestProcessingRateControls(CWnd& parent) {
  DialogBase dialog(IDD_SSDREADY_DIALOG);
  Check(dialog.Create(IDD_SSDREADY_DIALOG, &parent), "Create hidden main dialog resource without starting the driver");
  const std::array<UINT, 5> controls = {IDC_STATIC_LEFT_STATUSBAR,
                                        IDC_STATIC_PROCESSING_RATE_LABEL,
                                        IDC_STATIC_RIGHT_STATUSBAR,
                                        IDC_STATIC_MAX_PROCESSING_RATE_LABEL,
                                        IDC_STATIC_MAX_PROCESSING_RATE};
  std::array<CRect, 5> bounds;
  for (std::size_t index = 0; index < controls.size(); ++index) {
    auto* control = dialog.GetDlgItem(controls[index]);
    Check(control != nullptr, "Separate current and peak rate controls exist");
    control->GetWindowRect(bounds[index]);
    if (index > 0)
      Check(bounds[index - 1].right <= bounds[index].left && bounds[index - 1].top == bounds[index].top,
            "Status and throughput controls share a row without overlapping");
  }
  CString text;
  dialog.GetDlgItemText(IDC_STATIC_MAX_PROCESSING_RATE_LABEL, text);
  Check(text == L"Max:", "Peak rate label identifies the maximum");
  dialog.GetDlgItemText(IDC_STATIC_MAX_PROCESSING_RATE, text);
  Check(text == L"0 items/s", "Peak rate starts at zero before the first sample");
  for (LPCWSTR value : {L"1 items/s", L"10 items/s", L"100 items/s", L"1000000 items/s"}) {
    dialog.SetDlgItemText(IDC_STATIC_RIGHT_STATUSBAR, value);
    dialog.SetDlgItemText(IDC_STATIC_MAX_PROCESSING_RATE, value);
    for (std::size_t index = 0; index < controls.size(); ++index) {
      CRect current;
      dialog.GetDlgItem(controls[index])->GetWindowRect(current);
      Check(current == bounds[index], "Changing rate digit count keeps labels and values in fixed controls");
    }
  }
  dialog.DestroyWindow();
}

void TestLogViewer(CWnd& parent) {
  // Make a hidden copy of the real template; modal viewers retain WS_VISIBLE.
  const HINSTANCE instance = AfxGetResourceHandle();
  const HRSRC resource = FindResource(instance, MAKEINTRESOURCE(IDD_DIALOG_LOG), RT_DIALOG);
  Check(resource != nullptr, "Find real log dialog template");
  const DWORD bytes = SizeofResource(instance, resource);
  const auto* source = static_cast<const char*>(LockResource(LoadResource(instance, resource)));
  Check(source && bytes >= 16 && reinterpret_cast<const WORD*>(source)[1] == 0xffff, "Extended dialog template");
  std::vector<ULONG_PTR> buffer((bytes + sizeof(ULONG_PTR) - 1) / sizeof(ULONG_PTR));
  std::memcpy(buffer.data(), source, bytes);
  DWORD style = 0;
  auto* data = reinterpret_cast<char*>(buffer.data());
  std::memcpy(&style, data + 12, sizeof(style));
  style &= ~WS_VISIBLE;
  std::memcpy(data + 12, &style, sizeof(style));
  LogViewerDialog dialog;
  Check(dialog.CreateIndirect(reinterpret_cast<const DLGTEMPLATE*>(buffer.data()), &parent), "Create real hidden log viewer");
  Check((dialog.GetStyle() & (WS_THICKFRAME | WS_MAXIMIZEBOX)) == (WS_THICKFRAME | WS_MAXIMIZEBOX), "Viewer can resize and maximize");
  auto* list = static_cast<CListBox*>(dialog.GetDlgItem(IDC_LIST_LOG));
  const auto refresh = [&] {
    MSG message;
    while (PeekMessage(&message, dialog.GetSafeHwnd(), AppLog::kLogUpdatedMessage, AppLog::kLogUpdatedMessage, PM_REMOVE))
      DispatchMessage(&message);
  };
  for (int index = 0; index < 100; ++index)
    AppLog::Get().Add(L"Log viewer regression message");
  refresh();
  Check(list->GetCount() >= 100 && list->GetTopIndex() > 0, "New entries follow the log tail");
  list->SetTopIndex(0);
  AppLog::Get().Add(L"New message while reading older entries");
  refresh();
  Check(list->GetTopIndex() == 0, "New entries preserve the position when browsing older logs");
  CRect window, before, after, button, client;
  dialog.GetWindowRect(window);
  list->GetWindowRect(before);
  dialog.GetDlgItem(IDOK)->GetWindowRect(button);
  Check(dialog.SetWindowPos(nullptr, 0, 0, window.Width() + 121, window.Height() + 81, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE),
        "Resize log viewer in both dimensions");
  list->GetWindowRect(after);
  Check(after.Width() == before.Width() + 121 && after.Height() == before.Height() + 81 && after.TopLeft() == before.TopLeft(),
        "Log list fills the additional dialog space");
  CRect resized_button;
  dialog.GetDlgItem(IDOK)->GetWindowRect(resized_button);
  Check(resized_button.top == button.top + 81 && resized_button.Size() == button.Size(), "OK button follows the bottom edge");
  dialog.ScreenToClient(resized_button);
  dialog.GetClientRect(client);
  Check(resized_button.left == (client.Width() - resized_button.Width()) / 2, "OK button stays centered after odd-width resizing");
  Check(dialog.SetWindowPos(nullptr, 0, 0, window.Width(), window.Height(), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE),
        "Restore viewer size");
  list->GetWindowRect(after);
  Check(after == before, "Repeated resizing restores the original log bounds");
  MINMAXINFO limits{};
  dialog.SendMessage(WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&limits));
  Check(limits.ptMinTrackSize.x == window.Width() && limits.ptMinTrackSize.y == window.Height(), "Viewer has a usable minimum size");
  for (std::size_t index = 0; index < AppLog::kMaxMessages + 100; ++index)
    AppLog::Get().Add(L"Rotation item {}", index);
  refresh();
  Check(list->GetCount() == AppLog::kMaxMessages, "Viewer drops evicted rows instead of growing without limit");
  dialog.DestroyWindow();
  AppLog::Get().Add(L"Log viewer closed; further logging remains safe");
}
}  // namespace

int main() {
  try {
    Check(AfxWinInit(GetModuleHandle(nullptr), nullptr, GetCommandLine(), 0), "MFC startup");
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES};
    Check(InitCommonControlsEx(&controls), "Common controls startup");
    ApplicationCore core(ApplicationCore::StartupMode::kHeadless);
    g_application_core = &core;
    CWnd parent;
    Check(parent.CreateEx(0, AfxRegisterWndClass(0), L"UI regression host", WS_OVERLAPPED, CRect(0, 0, 500, 500), nullptr, 0),
          "Create hidden host");
    TestTree(parent);
    TestCombo(parent);
    TestDriveList(parent);
    TestIcons(parent);
    TestDialogs(parent);
    TestProcessPaths(parent);
    TestProcessingRateControls(parent);
    TestLogViewer(parent);
    TestWindowPlacement(parent);
    const auto lifetime = ui_statistics::LifetimeText(150ULL * 365 * 4096, 4096, 86400);
    Check(lifetime == L"150.00 years" && lifetime.Find(L"e+") == -1, "Long lifetime remains readable and uses aligned daily bytes");
    Check(ui_statistics::LifetimeText(1000, 0, 86400) == L"Calculating", "No division by zero in lifetime estimate");
    Check(ui_statistics::DailyBytes(1, 2) == 43200, "Fractional bytes/second preserved");
    Check(ui_statistics::DailyBytes(123, 0) == 0, "Zero monitoring time handled");
    Check(ui_statistics::DailyBytes(123, 86400) == 123, "One-day values unchanged");
    Check(ui_statistics::DailyBytes(UINT64_MAX - 1, UINT64_MAX) == 86399, "Fractional day rate never rounds up");
    Check(ui_statistics::LifetimeText(365, 1, 172800) == L"2.00 years", "Lifetime retains sub-byte daily rates");
    Check(ui_statistics::DailyBytes((std::numeric_limits<std::uint64_t>::max)(), 1) == (std::numeric_limits<std::uint64_t>::max)(),
          "Daily estimate saturates on overflow");
    parent.DestroyWindow();
    std::cout << "UI ownership, selection, GDI, dialog-failure, resize and estimate checks passed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  } catch (CException* error) {
    error->Delete();
    std::cerr << "Unexpected MFC exception\n";
    return 1;
  }
}
