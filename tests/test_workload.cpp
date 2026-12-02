#include "test_workload.h"

#include <TlHelp32.h>

#include <algorithm>
#include <cstring>
#include <random>
#include <set>
#include <stdexcept>

namespace ssdready_test {

Workload::Workload(const Options& options) : options_(options) {
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE)
    throw std::runtime_error("Cannot enumerate this machine's processes.");
  PROCESSENTRY32 entry{};
  entry.dwSize = sizeof(entry);
  if (Process32First(snapshot, &entry)) {
    do {
      if (entry.th32ProcessID != 0)
        process_ids_.push_back(entry.th32ProcessID);
    } while (Process32Next(snapshot, &entry));
  }
  CloseHandle(snapshot);
  if (process_ids_.empty())
    throw std::runtime_error("The process snapshot was empty.");
  std::sort(process_ids_.begin(), process_ids_.end());
  std::mt19937 random(options.seed);
  std::mt19937 selection_random(options.seed);
  std::shuffle(process_ids_.begin(), process_ids_.end(), selection_random);
  if (options.processes != 0 && options.processes < process_ids_.size())
    process_ids_.resize(options.processes);

  std::set<std::size_t> used_paths;
  for (std::size_t index = 0; index < options.items; ++index) {
    const auto path_index = index < (std::min)(options.items, options.unique_paths) ? index : random() % options.unique_paths;
    used_paths.insert(path_index);
    const std::wstring path = L"\\Device\\HarddiskVolume42\\SsdReadyTest\\bucket_" + std::to_wstring(path_index / 128) + L"\\file_" +
                              std::to_wstring(path_index) + L".dat";
    const std::size_t record_bytes =
        ((offsetof(LOG_RECORD, Name) + (path.size() + 1) * sizeof(WCHAR) + sizeof(ULONG_PTR) - 1) / sizeof(ULONG_PTR)) * sizeof(ULONG_PTR);
    if (record_bytes > MAX_LOG_RECORD_LENGTH)
      throw std::runtime_error("Generated path exceeds the driver record limit.");
    if (batches_.empty() || batches_.back().bytes + record_bytes > MiniSpyManager::kBufferSize) {
      batches_.emplace_back();
      batches_.back().storage.resize(MiniSpyManager::kBufferSize / sizeof(ULONG_PTR));
    }
    auto& batch = batches_.back();
    auto* record = reinterpret_cast<PLOG_RECORD>(reinterpret_cast<char*>(batch.storage.data()) + batch.bytes);
    std::memset(record, 0, record_bytes);
    record->Length = static_cast<ULONG>(record_bytes);
    record->SequenceNumber = random();
    record->RecordType = RECORD_TYPE_NORMAL;
    record->Data.ProcessId = process_ids_[random() % process_ids_.size()];
    record->Data.Status = static_cast<LONG>(random());
    record->Data.IrpFlags = random() & ~MiniSpyManager::kInputOperation;
    record->Data.Flags = random();
    record->Data.CallbackMajorId = 4;  // IRP_MJ_WRITE: each generated record must be accepted.
    record->Data.CallbackMinorId = 0;
    record->Data.WriteDataLength = 1 + random() % (1024 * 1024);
    record->Data.ReadDataLength = random() % (1024 * 1024);
    std::memcpy(record->Name, path.c_str(), (path.size() + 1) * sizeof(WCHAR));
    batch.bytes += static_cast<DWORD>(record_bytes);
    written_bytes_ += record->Data.WriteDataLength;
    rounded_bytes_ += ((static_cast<DWORD64>(record->Data.WriteDataLength) + 4095) / 4096) * 4096;
    read_bytes_ += record->Data.ReadDataLength;
  }
  path_count_ = used_paths.size();

  g_application_core = new ApplicationCore(ApplicationCore::StartupMode::kHeadless);
  wchar_t windows_directory[MAX_PATH]{};
  if (!GetWindowsDirectory(windows_directory, MAX_PATH)) {
    delete g_application_core;
    g_application_core = nullptr;
    throw std::runtime_error("Cannot determine the Windows drive.");
  }
  auto volumes = std::make_unique<DriveInfoList>();
  auto& drive = volumes->emplace_back();
  drive.drive_letter[0] = windows_directory[0];
  drive.volume_name = L"\\Device\\HarddiskVolume42";
  manager().UpdateVolumes(std::move(volumes));
  manager().SetLogStatus(TRUE);
}

Workload::~Workload() {
  Reset();
  delete g_application_core;
  g_application_core = nullptr;
}

void Workload::ClearQueue() {
  while (manager().GetNextBatchToProcess()) {}
}

void Workload::Reset() {
  ClearQueue();
  manager().ClearData(FALSE);
  // Apply the producer-owned reset before the next test workload.
  manager().MaintainProcessNameCache();
}

std::size_t Workload::Retrieve() {
  std::size_t accepted = 0;
  for (auto& batch : batches_)
    accepted += manager().RetrieveLogRecordsBatch(batch.storage.data(), batch.bytes);
  return accepted;
}

std::size_t Workload::Process() {
  const auto initial_operations = manager().GetTotalOperations();
  while (manager().ProcessNextLogRecord()) {}
  return static_cast<std::size_t>(manager().GetTotalOperations() - initial_operations);
}

bool Workload::CheckRetrieval(std::size_t count, DWORD64 initial_reads) const {
  return count == options_.items && manager().GetUnprocessedItemsCount() == options_.items &&
         manager().GetTotalRead() - initial_reads == read_bytes_;
}

bool Workload::CheckProcessing(std::size_t count, DWORD64 initial_writes, DWORD64 initial_rounded, DWORD64 initial_operations) const {
  const auto globals = manager().GetProcessStatistics();
  const auto snapshot = manager().GetProcessStatistics(manager().GetRootFolder(), true);
  DWORD64 linked_writes = 0;
  for (const auto& process : snapshot.processes) {
    if (process.process_index >= globals.size() || globals[process.process_index].written_bytes != process.written_bytes)
      return false;
    linked_writes += process.written_bytes;
  }
  return manager().GetRootFolder()->GetWriteSizeTotal() == manager().GetTotalWritten() && linked_writes == manager().GetTotalWritten() &&
         manager().GetItemCount() == path_count_ && count == options_.items && manager().GetUnprocessedItemsCount() == 0 &&
         manager().GetTotalWritten() - initial_writes == written_bytes_ &&
         manager().GetRoundedWritten() - initial_rounded == rounded_bytes_ &&
         manager().GetTotalOperations() - initial_operations == options_.items;
}

}  // namespace ssdready_test
