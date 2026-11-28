// clang-format off
#include "pch.h"
// clang-format on

#include "process_list_ctrl.h"


BEGIN_MESSAGE_MAP(ProcessListCtrl, SortableListCtrl)
ON_NOTIFY_REFLECT(LVN_GETDISPINFO, OnGetdispinfo)
ON_NOTIFY_REFLECT(NM_CUSTOMDRAW, OnCustomDraw)
ON_NOTIFY(HDN_ITEMCLICKA, 0, OnHeaderClick)
ON_NOTIFY(HDN_ITEMCLICKW, 0, OnHeaderClick)
END_MESSAGE_MAP()

void ProcessListCtrl::SetProcesses(std::vector<ProcessStatistics> processes) {
  SetRedraw(FALSE);
  DeleteAllItems();
  rows_.clear();
  rows_.reserve(processes.size());
  for (auto& process : processes) {
    Row row{std::move(process), {}, {}, {}};
    row.formatted_bytes = string_utils::FormatBytes(row.statistics.written_bytes);
    row.rounded = string_utils::FormatBytes(row.statistics.rounded_written_bytes);
    if (row.statistics.has_legacy_writes)
      row.rounded = L">= " + row.rounded;
    if (row.statistics.written_bytes && !row.statistics.has_legacy_writes) {
      const double ratio = static_cast<double>(row.statistics.rounded_written_bytes) / row.statistics.written_bytes;
      row.factor.Format(L"%.2fx", ratio);
      if (ratio > 5)
        row.factor_color = RGB(255, 128, 128);
      else if (ratio >= 2)
        row.factor_color = RGB(255, 220, 80);
    } else
      row.factor = L"N/A";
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
  Invalidate();
}

void ProcessListCtrl::OnCustomDraw(NMHDR* header, LRESULT* result) {
  auto* draw = reinterpret_cast<NMLVCUSTOMDRAW*>(header);
  *result = CDRF_DODEFAULT;
  switch (draw->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
      *result = CDRF_NOTIFYITEMDRAW;
      break;
    case CDDS_ITEMPREPAINT:
      *result = CDRF_NOTIFYSUBITEMDRAW;
      break;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM:
      if (draw->iSubItem == 3) {
        const auto* row = reinterpret_cast<const Row*>(draw->nmcd.lItemlParam);
        if (row && row->factor_color != CLR_DEFAULT)
          draw->clrText = row->factor_color;
      }
      break;
  }
}

void ProcessListCtrl::OnGetdispinfo(NMHDR* header, LRESULT* result) {
  auto& item = reinterpret_cast<NMLVDISPINFO*>(header)->item;
  const auto* row = reinterpret_cast<const Row*>(item.lParam);
  if (row && (item.mask & LVIF_TEXT)) {
    const CString& text = item.iSubItem == 0   ? row->statistics.name
                          : item.iSubItem == 1 ? row->formatted_bytes
                          : item.iSubItem == 2 ? row->rounded
                                               : row->factor;
    // Let the list copy the text; the statistics strings remain read-only.
    if (item.pszText && item.cchTextMax > 0)
      wcsncpy_s(item.pszText, static_cast<std::size_t>(item.cchTextMax), text.GetString(), _TRUNCATE);
  }
  *result = 0;
}

void ProcessListCtrl::SortAllItems() {
  SortItems(
      [](LPARAM left, LPARAM right, LPARAM context) -> int {
        const auto& first = reinterpret_cast<const Row*>(left)->statistics;
        const auto& second = reinterpret_cast<const Row*>(right)->statistics;
        const auto* list = reinterpret_cast<const ProcessListCtrl*>(context);
        int order = 0;
        if (list->sort_column_ == 0) {
          order = first.name.CompareNoCase(second.name);
        } else if (list->sort_column_ == 3) {
          const bool known_a = first.written_bytes != 0 && !first.has_legacy_writes;
          const bool known_b = second.written_bytes != 0 && !second.has_legacy_writes;
          if (known_a != known_b)
            return known_a ? -1 : 1;  // N/A stays last in either direction.
          if (known_a) {
            const auto a = static_cast<long double>(first.rounded_written_bytes) / first.written_bytes;
            const auto b = static_cast<long double>(second.rounded_written_bytes) / second.written_bytes;
            order = (a > b) - (a < b);
          }
        } else {
          const auto a = list->sort_column_ == 1 ? first.written_bytes : first.rounded_written_bytes;
          const auto b = list->sort_column_ == 1 ? second.written_bytes : second.rounded_written_bytes;
          order = (a > b) - (a < b);
        }
        if (order)
          return list->ascending_ ? order : -order;
        return first.name.CompareNoCase(second.name);
      },
      reinterpret_cast<LPARAM>(this));
}

void ProcessListCtrl::SortByColumn(int column) {
  if (column < 0 || column > 3)
    return;
  if (column == sort_column_)
    ascending_ = !ascending_;
  else {
    sort_column_ = column;
    ascending_ = column == 0;
  }
  SortAllItems();
}

void ProcessListCtrl::OnHeaderClick(NMHDR* header, LRESULT* result) {
  SortByColumn(reinterpret_cast<NMHEADER*>(header)->iItem);
  *result = 0;
}

const ProcessStatistics* ProcessListCtrl::GetProcessAt(int row) const {
  if (row < 0 || row >= GetItemCount())
    return nullptr;
  const auto* item = reinterpret_cast<const Row*>(GetItemData(row));
  return item ? &item->statistics : nullptr;
}
