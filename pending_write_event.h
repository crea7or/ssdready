#pragma once

// The PID is resolved by the producer; the consumer needs only the process name and size.
struct PendingWriteEvent {
  CString process_name;
  DWORD64 written_bytes = 0;
};
