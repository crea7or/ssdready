// clang-format off
#include "pch.h"
// clang-format on
#include "process_paths_dialog.h"

#include <ShlObj.h>

#include <chrono>
#include <memory>
#include <string_view>

#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ole32.lib")

namespace {
HRESULT RevealRecordedPath(const CString& path) {
  const std::wstring_view text(path.GetString(), path.GetLength());
  const bool drive = text.size() >= 3 && ((text[0] >= L'A' && text[0] <= L'Z') || (text[0] >= L'a' && text[0] <= L'z')) &&
                     text[1] == L':' && text[2] == L'\\';
  if ((!drive && !text.starts_with(L"\\\\")) || text.find(L'\0') != std::wstring_view::npos)
    return E_INVALIDARG;

  struct ComScope {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    ~ComScope() {
      if (SUCCEEDED(result))
        CoUninitialize();
    }
  } com;

  if (FAILED(com.result) && com.result != RPC_E_CHANGED_MODE)
    return com.result;

  struct PidlScope {
    PIDLIST_ABSOLUTE value = nullptr;

    ~PidlScope() {
      ILFree(value);
    }
  } item;

  const HRESULT parsed = SHParseDisplayName(path, nullptr, &item.value, 0, nullptr);
  if (FAILED(parsed))
    return parsed;
  // cidl=0 selects the fully qualified item in its parent, including folders.
  return SHOpenFolderAndSelectItems(item.value, 0, nullptr, 0);
}
}  // namespace

BEGIN_MESSAGE_MAP(ProcessPathsListCtrl, SortableListCtrl)
ON_NOTIFY_REFLECT(LVN_GETDISPINFO, OnGetDisplayInfo)
ON_NOTIFY(HDN_ITEMCLICKA, 0, OnHeaderClick)
ON_NOTIFY(HDN_ITEMCLICKW, 0, OnHeaderClick)
END_MESSAGE_MAP()

void ProcessPathsListCtrl::SetPaths(std::vector<ProcessPathStatistics> paths) {
  SetRedraw(FALSE);
  DeleteAllItems();
  rows_.clear();
  rows_.reserve(paths.size());
  for (auto& path : paths) {
    Row row{std::move(path), {}, {}};
    row.written = string_utils::FormatBytes(row.statistics.written_bytes);
    row.rounded = string_utils::FormatBytes(row.statistics.rounded_written_bytes);
    if (row.statistics.has_legacy_writes)
      row.rounded = L">= " + row.rounded;
    rows_.push_back(std::move(row));
  }
  for (auto& row : rows_) {
    LVITEM item{};
    item.mask = LVIF_PARAM | LVIF_TEXT;
    item.iItem = GetItemCount();
    item.pszText = LPSTR_TEXTCALLBACK;
    item.lParam = reinterpret_cast<LPARAM>(&row);
    InsertItem(&item);
  }
  SortAllItems();
  SetRedraw(TRUE);
  Invalidate(FALSE);
}

void ProcessPathsListCtrl::OnGetDisplayInfo(NMHDR* header, LRESULT* result) {
  auto& item = reinterpret_cast<NMLVDISPINFO*>(header)->item;
  const auto* row = reinterpret_cast<const Row*>(item.lParam);
  if (row && (item.mask & LVIF_TEXT) && item.pszText && item.cchTextMax > 0) {
    const CString& text = item.iSubItem == 0 ? row->statistics.path : item.iSubItem == 1 ? row->written : row->rounded;
    wcsncpy_s(item.pszText, static_cast<std::size_t>(item.cchTextMax), text.GetString(), _TRUNCATE);
  }
  *result = 0;
}

void ProcessPathsListCtrl::SortAllItems() {
  SortItems(
      [](LPARAM left, LPARAM right, LPARAM context) -> int {
        const auto& first = reinterpret_cast<const Row*>(left)->statistics;
        const auto& second = reinterpret_cast<const Row*>(right)->statistics;
        const auto* list = reinterpret_cast<const ProcessPathsListCtrl*>(context);
        int order = 0;
        if (list->sort_column_ != 0) {
          const auto a = list->sort_column_ == 1 ? first.written_bytes : first.rounded_written_bytes;
          const auto b = list->sort_column_ == 1 ? second.written_bytes : second.rounded_written_bytes;
          order = (a > b) - (a < b);
        } else {
          order = first.path.CompareNoCase(second.path);
        }
        if (order)
          return list->ascending_ ? order : -order;
        return first.path.CompareNoCase(second.path);
      },
      reinterpret_cast<LPARAM>(this));
}

void ProcessPathsListCtrl::SortByColumn(int column) {
  if (column < 0 || column > 2)
    return;
  if (column == sort_column_)
    ascending_ = !ascending_;
  else {
    sort_column_ = column;
    ascending_ = column == 0;
  }
  SortAllItems();
}

void ProcessPathsListCtrl::OnHeaderClick(NMHDR* header, LRESULT* result) {
  SortByColumn(reinterpret_cast<NMHEADER*>(header)->iItem);
  *result = 0;
}

const ProcessPathStatistics* ProcessPathsListCtrl::GetPathAt(int row) const {
  if (row < 0 || row >= GetItemCount())
    return nullptr;
  const auto* item = reinterpret_cast<const Row*>(GetItemData(row));
  return item ? &item->statistics : nullptr;
}

BEGIN_MESSAGE_MAP(ProcessPathsDialog, ResizableDialog)
ON_NOTIFY(NM_DBLCLK, IDC_LIST_PROCESS_PATHS, &ProcessPathsDialog::OnPathDoubleClick)
ON_WM_TIMER()
ON_WM_DESTROY()
END_MESSAGE_MAP()

ProcessPathsDialog::ProcessPathsDialog(ProcessPathsSnapshot snapshot, CWnd* parent)
    : ResizableDialog(kDialogId, parent), snapshot_(std::move(snapshot)) {
}

void ProcessPathsDialog::DoDataExchange(CDataExchange* exchange) {
  ResizableDialog::DoDataExchange(exchange);
  DDX_Control(exchange, IDC_LIST_PROCESS_PATHS, list_);
  DDX_Control(exchange, IDOK, ok_);
}

BOOL ProcessPathsDialog::OnInitDialog() {
  ResizableDialog::OnInitDialog();
  CString title = L"Written paths - " + snapshot_.process_name;
  SetWindowText(title);
  list_.InsertColumn(0, L"Path", LVCFMT_LEFT);
  list_.InsertColumn(1, L"Written", LVCFMT_RIGHT);
  list_.InsertColumn(2, L"4 KiB rounded", LVCFMT_RIGHT);
  list_.SetBkColor(Core()->GetControlBk());
  list_.SetTextColor(Core()->GetTextColor());
  list_.SetTextBkColor(Core()->GetControlBk());
  list_.ApplySettings();
  list_.SetExtendedStyle(list_.GetExtendedStyle() | LVS_EX_LABELTIP | LVS_EX_DOUBLEBUFFER);
  CString summary;
  if (snapshot_.stale)
    summary = L"History was cleared or reloaded. Reopen the Processes window.";
  else if (snapshot_.paths.empty())
    summary = L"No attributed paths in this scope: " + snapshot_.scope_name;
  else
    summary.Format(
        L"Scope: %s | %zu paths | >= means rounded history is incomplete", snapshot_.scope_name.GetString(), snapshot_.paths.size());
  SetDlgItemText(IDC_STATIC_ITEM, summary);
  list_.SetPaths(std::move(snapshot_.paths));
  list_.SetColumnsCallback(&SetColumns);
  list_.AllowAutoResize(TRUE);
  SetColumns(&list_);
  return TRUE;
}

void ProcessPathsDialog::SetColumns(SortableListCtrl* control) {
  CRect client;
  control->GetClientRect(client);
  const int bytes = client.Width() / 5;
  control->SetColumnWidth(0, client.Width() - 2 * bytes);
  control->SetColumnWidth(1, bytes);
  control->SetColumnWidth(2, bytes);
}

void ProcessPathsDialog::RecalculateLayout() {
  int dx, dy;
  GetNewOffset(dx, dy);
  MoveSizeWidth(IDC_STATIC_ITEM, dx);
  MoveSizeSize(IDC_LIST_PROCESS_PATHS, dx, dy);
  MoveSizePos(IDOK, dx, dy);
}

void ProcessPathsDialog::OnPathDoubleClick(NMHDR* header, LRESULT* result) {
  *result = 0;
  const auto* activation = reinterpret_cast<NMITEMACTIVATE*>(header);
  if (const auto* path = list_.GetPathAt(activation->iItem))
    RevealPath(path->path);
}

void ProcessPathsDialog::RevealPath(CString path) {
  if (reveal_job_.valid())
    return;
  reveal_timer_ = SetTimer(1, 100, nullptr);
  if (!reveal_timer_) {
    AfxMessageBox(L"Could not start Explorer. Please try again.", MB_OK | MB_ICONERROR);
    return;
  }
  // Shell parsing may access an unavailable disk/share. Keep it off the UI
  // thread and capture owned text, never this dialog or its row pointers.
  try {
    reveal_job_ = std::async(std::launch::async, [path = std::move(path)] {
      try {
        const HRESULT result = RevealRecordedPath(path);
        if (FAILED(result))
          AppLog::Get().Add(L"Could not reveal recorded path {} (HRESULT {:08x}). It may have been deleted or be unavailable.",
                            path,
                            static_cast<ULONG>(result));
        return result;
      } catch (CException* error) {
        error->Delete();
        return E_OUTOFMEMORY;
      } catch (...) {
        return E_FAIL;
      }
    });
  } catch (const std::exception&) {
    KillTimer(reveal_timer_);
    reveal_timer_ = 0;
    AfxMessageBox(L"Could not start Explorer. Please try again.", MB_OK | MB_ICONERROR);
  }
}

void ProcessPathsDialog::OnTimer(UINT_PTR timer) {
  if (timer == reveal_timer_ && reveal_job_.valid() && reveal_job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    KillTimer(reveal_timer_);
    reveal_timer_ = 0;
    HRESULT result = E_FAIL;
    try {
      result = reveal_job_.get();
    } catch (CException* error) {
      error->Delete();
    } catch (...) {}
    if (FAILED(result))
      AfxMessageBox(
          L"The recorded item could not be located or shown in Explorer. It may have been deleted or be unavailable. See App Log.",
          MB_OK | MB_ICONINFORMATION);
  }
  ResizableDialog::OnTimer(timer);
}

void ProcessPathsDialog::OnDestroy() {
  if (reveal_timer_)
    KillTimer(reveal_timer_);
  ResizableDialog::OnDestroy();
}
