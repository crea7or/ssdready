#pragma once

#include <cstddef>
#include <cstdint>

class File;

// Round each completed write separately (driver lengths are 32-bit).
constexpr std::uint64_t RoundWriteTo4KiB(std::uint64_t bytes) {
  return (bytes + 4095) & ~std::uint64_t(4095);
}

// Stored by value in a tree node. The disk index remains 32 bits on both platforms.
struct ProcessWriteStatistics {
  std::uint64_t written_bytes = 0;
  std::size_t process_index = 0;
  std::uint64_t rounded_written_bytes = 0;
  bool has_legacy_writes = false;
  BOOL Save(File* file) const;
  BOOL Load(File* file);
};
