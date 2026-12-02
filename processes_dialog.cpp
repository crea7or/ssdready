// processes_dialog.cpp : implementation file
//

// clang-format off
#include "pch.h"
// clang-format on
#include "processes_dialog.h"

#include "process_paths_dialog.h"
#include "ssd_ready_app.h"

// ProcessesDialog dialog

ProcessesDialog::ProcessesDialog(TreeItem* tree_item, BOOL all, CWnd* parent /*=nullptr*/)
    : ResizableDialog(ProcessesDialog::kDialogId, parent) {
  tree_item_ = tree_item;
  all_ = all;
}

void ProcessesDialog::DoDataExchange(CDataExchange* exchange) {
  ResizableDialog::DoDataExchange(exchange);
  DDX_Control(exchange, IDC_LIST_PROCESS, list_);
  DDX_Control(exchange, IDOK, ok_);
}

BEGIN_MESSAGE_MAP(ProcessesDialog, ResizableDialog)
ON_NOTIFY(NM_DBLCLK, IDC_LIST_PROCESS, &ProcessesDialog::OnProcessDoubleClick)
END_MESSAGE_MAP()

// ProcessesDialog message handlers
BOOL ProcessesDialog::OnInitDialog() {
  ResizableDialog::OnInitDialog();

  list_.InsertColumn(0, L"Process Name", LVCFMT_LEFT);
  list_.InsertColumn(1, L"Written", LVCFMT_RIGHT);
  list_.InsertColumn(2, L"4 KiB rounded", LVCFMT_RIGHT);
  list_.InsertColumn(3, L"Amplification", LVCFMT_RIGHT);

  list_.SetBkColor(Core()->GetControlBk());
  list_.SetTextColor(Core()->GetTextColor());
  list_.SetTextBkColor(Core()->GetControlBk());

  list_.ApplySettings();

  if (tree_item_ == nullptr)
    all_ = TRUE;
  auto snapshot = Core()->GetManager()->GetProcessStatistics(tree_item_, all_ != FALSE);
  history_generation_ = snapshot.history_generation;
  list_.SetProcesses(std::move(snapshot.processes));

  list_.SetColumnsCallback(&SetColumns);

  list_.AllowAutoResize(TRUE);
  SetColumns(&list_);

  const auto written = string_utils::FormatBytes(snapshot.written_bytes);
  CString summary;
  summary.Format(all_ ? L"Item: %s and its subitems, data written: %s" : L"Item name: %s, data written: %s",
                 snapshot.item_name.GetString(),
                 written.GetString());
  SetDlgItemText(IDC_STATIC_ITEM, summary);

  return TRUE;
}

void ProcessesDialog::SetColumns(SortableListCtrl* list_ctrl) {
  CRect list_rect;
  list_ctrl->GetClientRect(&list_rect);
  const int width = list_rect.Width();
  const int bytes = width / 5, ratio = width / 6;
  list_ctrl->SetColumnWidth(0, width - 2 * bytes - ratio);
  list_ctrl->SetColumnWidth(1, bytes);
  list_ctrl->SetColumnWidth(2, bytes);
  list_ctrl->SetColumnWidth(3, ratio);
}

void ProcessesDialog::RecalculateLayout() {
  int dx, dy;
  GetNewOffset(dx, dy);
  MoveSizeWidth(IDC_STATIC_ITEM, dx);
  MoveSizeSize(IDC_LIST_PROCESS, dx, dy);
  MoveSizePos(IDOK, dx, dy);
}

void ProcessesDialog::OnProcessDoubleClick(NMHDR* header, LRESULT* result) {
  *result = 0;
  const auto* activation = reinterpret_cast<NMITEMACTIVATE*>(header);
  const auto* process = list_.GetProcessAt(activation->iItem);
  if (!process)
    return;
  auto paths = Core()->GetManager()->GetProcessPaths(process->process_index, tree_item_, all_ != FALSE, history_generation_);
  paths.process_name = process->name;
  OpenProcessPaths(std::move(paths));
}

void ProcessesDialog::OpenProcessPaths(ProcessPathsSnapshot snapshot) {
  ProcessPathsDialog dialog(std::move(snapshot), this);
  dialog.DoModal();
}
