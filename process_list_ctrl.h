#pragma once

#include "process_statistics.h"
#include "sortable_list_ctrl.h"

// Owns UI rows so manager updates and cache eviction cannot invalidate lParam.
class ProcessListCtrl : public SortableListCtrl {
 public:

  void SetProcesses(std::vector<ProcessStatistics> processes);
  void SortAllItems() override;
  const ProcessStatistics* GetProcessAt(int row) const;
  void SortByColumn(int column);

 private:

  struct Row {
    ProcessStatistics statistics;
    CString formatted_bytes;
    CString rounded, factor;
    COLORREF factor_color = CLR_DEFAULT;
  };

  std::vector<Row> rows_;
  int sort_column_ = 1;
  bool ascending_ = false;

 protected:

  afx_msg void OnGetdispinfo(NMHDR* header, LRESULT* result);
  afx_msg void OnCustomDraw(NMHDR* header, LRESULT* result);
  afx_msg void OnHeaderClick(NMHDR* header, LRESULT* result);
  DECLARE_MESSAGE_MAP()
};
