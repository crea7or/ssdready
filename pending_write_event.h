#pragma once

// Own both names after the driver's receive buffer is reused.
struct PendingWriteEvent {
  CString file_name;
  CString process_name;
  DWORD64 written_bytes = 0;
};
