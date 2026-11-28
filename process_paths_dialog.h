#pragma once

#include <future>

#include "process_statistics.h"
#include "resizable_dialog.h"
#include "sortable_list_ctrl.h"
#include "styled_button.h"

class ProcessPathsListCtrl : public SortableListCtrl {
 public:

  void SetPaths(std::vector<ProcessPathStatistics> paths);
  void SortAllItems() override;
  void SortByColumn(int column);
  const ProcessPathStatistics* GetPathAt(int row) const;

 private:

  struct Row {
    ProcessPathStatistics statistics;
    CString written, rounded;
  };

  std::vector<Row> rows_;
  int sort_column_ = 1;
  bool ascending_ = false;
  afx_msg void OnGetDisplayInfo(NMHDR* header, LRESULT* result);
  afx_msg void OnHeaderClick(NMHDR* header, LRESULT* result);
  DECLARE_MESSAGE_MAP()
};

class ProcessPathsDialog : public ResizableDialog {
 public:

  explicit ProcessPathsDialog(ProcessPathsSnapshot snapshot, CWnd* parent = nullptr);

  enum { kDialogId = IDD_DIALOG_PROCESS_PATHS };

 protected:

  void DoDataExchange(CDataExchange* exchange) override;
  BOOL OnInitDialog() override;
  void RecalculateLayout() override;
  static void SetColumns(SortableListCtrl* control);
  ProcessPathsSnapshot snapshot_;
  ProcessPathsListCtrl list_;
  StyledButton ok_;
  virtual void RevealPath(CString path);
  afx_msg void OnPathDoubleClick(NMHDR* header, LRESULT* result);
  afx_msg void OnTimer(UINT_PTR timer);
  afx_msg void OnDestroy();
  std::future<HRESULT> reveal_job_;
  UINT_PTR reveal_timer_ = 0;
  DECLARE_MESSAGE_MAP()
};
