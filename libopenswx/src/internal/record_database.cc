// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "internal/record_database.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace openswx::internal {
namespace {

using Records = std::vector<std::vector<uint8_t>>;
using Return = Result<Records>;

constexpr std::string_view kMark = "unqlite";
constexpr std::size_t kPageSizeAt = 19;
constexpr uint32_t kMinPageSize = 512, kMaxPageSize = 65536;
constexpr uint64_t kHashPage = 1;
constexpr uint32_t kHashMagic = 0xfa782dcb;
constexpr std::size_t kMapAt = 32;  // in the first page of the map
constexpr std::size_t kMapHeadSize = 12, kBucketSize = 16;
constexpr std::size_t kPageHeadSize = 12, kNextBucketAt = 4;
constexpr std::size_t kCellHeadSize = 26;
constexpr std::size_t kOverflowHeadSize = 18, kNextOverflowHeadSize = 8;

class Database {
 public:
  explicit Database(std::span<const uint8_t> data) : data_(data) {}

  Return Read() {
    if (!ReadHeader()) return Return::Err("The record database has no header");
    if (!ReadMap())
      return Return::Err("The buckets of the record database are damaged");
    for (const uint64_t bucket : buckets_)
      if (!ReadBucket(bucket))
        return Return::Err("The records of the record database are damaged");
    return Return::Ok(std::move(records_));
  }

 private:
  // The caller checks the bounds.
  [[nodiscard]] uint64_t Number(std::span<const uint8_t> bytes, std::size_t at,
                                std::size_t size) const {
    uint64_t result = 0;
    for (const uint8_t byte : bytes.subspan(at, size))
      result = result << 8 | byte;
    return result;
  }
  [[nodiscard]] uint16_t U16(std::span<const uint8_t> page,
                             std::size_t at) const {
    return static_cast<uint16_t>(Number(page, at, 2));
  }
  [[nodiscard]] uint32_t U32(std::span<const uint8_t> page,
                             std::size_t at) const {
    return static_cast<uint32_t>(Number(page, at, 4));
  }
  [[nodiscard]] uint64_t U64(std::span<const uint8_t> page,
                             std::size_t at) const {
    return Number(page, at, 8);
  }

  // Each page belongs to one list only, so this also ends circles.
  std::optional<std::span<const uint8_t>> TakePage(uint64_t number) {
    if (number == 0 || number >= data_.size() / page_size_ ||
        !used_.insert(number).second)
      return {};
    return data_.subspan(static_cast<std::size_t>(number) * page_size_,
                         page_size_);
  }

  bool ReadHeader() {
    if (data_.size() < kPageSizeAt + 4 ||
        !std::equal(kMark.begin(), kMark.end(), data_.begin()))
      return false;
    page_size_ = U32(data_, kPageSizeAt);
    return page_size_ >= kMinPageSize && page_size_ <= kMaxPageSize &&
           std::has_single_bit(page_size_);
  }

  bool ReadMap() {
    uint64_t number = kHashPage;
    std::size_t at = kMapAt;
    while (number != 0) {
      const auto page = TakePage(number);
      if (!page || (number == kHashPage && U32(*page, 0) != kHashMagic))
        return false;
      number = U64(*page, at);
      const uint32_t count = U32(*page, at + 8);
      at += kMapHeadSize;
      if (count > (page->size() - at) / kBucketSize) return false;
      for (uint32_t i = 0; i < count; ++i)
        buckets_.push_back(U64(*page, at + i * kBucketSize + 8));
      at = 0;
    }
    return true;
  }

  bool ReadBucket(uint64_t number) {
    while (number != 0) {
      const auto page = TakePage(number);
      if (!page || !ReadCells(*page)) return false;
      number = U64(*page, kNextBucketAt);
    }
    return true;
  }

  bool ReadCells(std::span<const uint8_t> page) {
    std::set<std::size_t> seen;
    for (std::size_t at = U16(page, 0); at != 0;) {
      if (at < kPageHeadSize || at + kCellHeadSize > page.size() ||
          !seen.insert(at).second)
        return false;
      const auto cell = page.subspan(at);
      const uint64_t key_size = U32(cell, 4), size = U64(cell, 8);
      const uint64_t overflow = U64(cell, 18);
      if (size > data_.size() || key_size > data_.size()) return false;
      const auto body = cell.subspan(kCellHeadSize);
      auto record =
          overflow != 0 ? ReadOverflow(overflow, key_size + size)
          : key_size + size <= body.size()
              ? std::optional(std::vector<uint8_t>(
                    body.begin(), body.begin() + static_cast<std::ptrdiff_t>(
                                                     key_size + size)))
              : std::nullopt;
      if (!record) return false;
      record->erase(record->begin(),
                    record->begin() + static_cast<std::ptrdiff_t>(key_size));
      records_.push_back(std::move(*record));
      at = U16(cell, 16);
    }
    return true;
  }

  // Returns the key and the data.
  std::optional<std::vector<uint8_t>> ReadOverflow(uint64_t number,
                                                   uint64_t size) {
    std::vector<uint8_t> result;
    std::size_t head = kOverflowHeadSize;
    while (result.size() < size) {
      const auto page = TakePage(number);
      if (!page) return {};
      const auto body = page->subspan(head);
      const auto part = body.first(static_cast<std::size_t>(
          std::min<uint64_t>(body.size(), size - result.size())));
      result.insert(result.end(), part.begin(), part.end());
      number = U64(*page, 0);
      head = kNextOverflowHeadSize;
    }
    return result;
  }

  std::span<const uint8_t> data_;
  uint32_t page_size_ = 0;
  std::set<uint64_t> used_;
  std::vector<uint64_t> buckets_;
  Records records_;
};

}  // namespace

Return ReadRecordDatabase(std::span<const uint8_t> data) {
  return Database(data).Read();
}

}  // namespace openswx::internal
