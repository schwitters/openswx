// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace openswx::test {

inline constexpr uint32_t kFree = 0xFFFFFFFF;
inline constexpr uint32_t kEnd = 0xFFFFFFFE;
inline constexpr uint32_t kFat = 0xFFFFFFFD;
inline constexpr uint8_t kStorage = 1;
inline constexpr uint8_t kStream = 2;
inline constexpr uint8_t kRoot = 5;

inline std::vector<uint8_t> Bytes(std::string_view text) {
  return {text.begin(), text.end()};
}

// Builds small compound files. Sector 0 holds the FAT; other sectors are
// appended and linked by the caller.
class CfbBuilder {
 public:
  explicit CfbBuilder(uint16_t sector_shift = 9)
      : sector_size_(std::size_t{1} << sector_shift),
        file_(2 * sector_size_, 0) {
    const std::array<uint8_t, 8> magic = {0xD0, 0xCF, 0x11, 0xE0,
                                          0xA1, 0xB1, 0x1A, 0xE1};
    std::copy(magic.begin(), magic.end(), file_.begin());
    file_[26] = sector_shift == 12 ? 4 : 3;
    file_[30] = static_cast<uint8_t>(sector_shift);
    file_[32] = 6;
    SetHeader(48, kEnd);  // first directory sector
    SetHeader(56, 4096);  // mini-stream cutoff
    SetHeader(60, kEnd);  // first mini-FAT sector
    SetHeader(68, kEnd);  // first DIFAT sector
    for (std::size_t i = 0; i < 109; ++i) SetHeader(76 + i * 4, kFree);
    SetHeader(76, 0);
    for (std::size_t i = 0; i < sector_size_ / 4; ++i)
      Put(sector_size_ + i * 4, kFree);
    Link(0, kFat);
  }

  void SetHeader(std::size_t offset, uint32_t value) { Put(offset, value); }
  void Link(uint32_t sector, uint32_t next) {
    Put(sector_size_ + sector * 4, next);
  }

  // Appends data as a chain of sectors and returns the first sector.
  uint32_t AddChain(std::vector<uint8_t> data) {
    const auto first =
        static_cast<uint32_t>(file_.size() / sector_size_ - 1);
    const std::size_t count =
        std::max<std::size_t>(1, (data.size() + sector_size_ - 1) / sector_size_);
    data.resize(count * sector_size_, 0);
    file_.insert(file_.end(), data.begin(), data.end());
    for (std::size_t i = 0; i < count; ++i) {
      const auto sector = static_cast<uint32_t>(first + i);
      Link(sector, i + 1 == count ? kEnd : sector + 1);
    }
    return first;
  }

  // Adds a directory entry and returns its index.
  uint32_t AddEntry(std::string_view name, uint8_t type, uint32_t start = kEnd,
                    uint64_t size = 0) {
    const std::size_t base = directory_.size();
    directory_.resize(base + 128, 0);
    for (std::size_t i = 0; i < name.size(); ++i)
      directory_[base + i * 2] = static_cast<uint8_t>(name[i]);
    directory_[base + 64] = static_cast<uint8_t>((name.size() + 1) * 2);
    directory_[base + 66] = type;
    const auto index = static_cast<uint32_t>(base / 128);
    SetLinks(index, kFree, kFree, kFree);
    PutTo(directory_, base + 116, start);
    PutTo(directory_, base + 120, static_cast<uint32_t>(size));
    PutTo(directory_, base + 124, static_cast<uint32_t>(size >> 32));
    return index;
  }

  void SetLinks(uint32_t index, uint32_t left, uint32_t right,
                uint32_t child) {
    PutTo(directory_, index * 128u + 68, left);
    PutTo(directory_, index * 128u + 72, right);
    PutTo(directory_, index * 128u + 76, child);
  }

  // Writes the directory and returns its first sector.
  uint32_t WriteDirectory() {
    const uint32_t first = AddChain(directory_);
    SetHeader(48, first);
    return first;
  }

  [[nodiscard]] const std::vector<uint8_t>& file() const { return file_; }

 private:
  static void PutTo(std::vector<uint8_t>& out, std::size_t offset,
                    uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i)
      out[offset + i] = static_cast<uint8_t>(value >> (8 * i));
  }
  void Put(std::size_t offset, uint32_t value) { PutTo(file_, offset, value); }

  std::size_t sector_size_;
  std::vector<uint8_t> file_;
  std::vector<uint8_t> directory_;
};

}  // namespace openswx::test
