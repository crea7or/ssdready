#pragma once

#include "process_list_ctrl.h"
#include "resizable_dialog.h"
#include "styled_button.h"

// ProcessesDialog dialog

class ProcessesDialog : public ResizableDialog {
 public:

  ProcessesDialog(TreeItem* tree_item, BOOL all, CWnd* parent = nullptr);  // standard constructor
  ~ProcessesDialog() override = default;

  enum { kDialogId = IDD_DIALOG_PROCESSES };

 protected:

  void DoDataExchange(CDataExchange* exchange) override;  // DDX/DDV support
  static void SetColumns(SortableListCtrl* list_ctrl);

  TreeItem* tree_item_;
  BOOL all_;
  std::uint64_t history_generation_ = 0;

  StyledButton ok_;

  DECLARE_MESSAGE_MAP()

 protected:

  BOOL OnInitDialog() override;
  void RecalculateLayout() override;

  ProcessListCtrl list_;
  afx_msg void OnProcessDoubleClick(NMHDR* header, LRESULT* result);
  virtual void OpenProcessPaths(ProcessPathsSnapshot snapshot);
};
