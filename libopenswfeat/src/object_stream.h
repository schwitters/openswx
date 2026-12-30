// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_OBJECT_STREAM_H_
#define OPENSWFEAT_SRC_OBJECT_STREAM_H_

// Reading of streams that hold serialised objects.
//
// An object starts with a tag of 16 bits:
//   0             no object
//   ffff          new class: version (u16), length (u16), name. The object
//                 follows.
//   8000 | index  object of a known class
//   index         object that has already been stored
// For an index from 7fff, 7fff is followed by 32 bits with the flag 80000000.
// Classes and objects are numbered together. Text is ff fe ff, the length (u8,
// or ff and u16) and UTF-16LE.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "internal/utf16.h"

namespace openswfeat::internal {

inline constexpr uint32_t kNewClass = 0xffff;
inline constexpr uint32_t kClassFlag = 0x8000;
inline constexpr uint32_t kLongIndex = 0x7fff;
inline constexpr uint32_t kLongClassFlag = 0x80000000;

/// Whether a text as in Cursor::Text() starts at `at`.
[[nodiscard]] inline bool HasTextAt(std::span<const uint8_t> data,
                                    std::size_t at) {
  constexpr std::size_t kMarkSize = 3;
  return at + kMarkSize < data.size() && data[at] == 0xff &&
         data[at + 1] == 0xfe && data[at + 2] == 0xff;
}

/// Reads forward. After a read beyond the end, `ok` is false and all values are
/// zero.
class Cursor {
 public:
  explicit Cursor(std::span<const uint8_t> data, std::size_t at = 0)
      : data_(data), at_(at) {
    if (at_ > data_.size()) Fail();
  }

  [[nodiscard]] std::size_t at() const { return at_; }
  [[nodiscard]] bool ok() const { return ok_; }
  [[nodiscard]] bool AtEnd() const { return at_ == data_.size(); }
  void Fail() {
    ok_ = false;
    at_ = data_.size();
  }
  void Skip(std::size_t size) {
    if (size > data_.size() - at_)
      Fail();
    else
      at_ += size;
  }
  uint8_t U8() { return static_cast<uint8_t>(Number(1)); }
  uint16_t U16() { return static_cast<uint16_t>(Number(2)); }
  uint32_t U32() { return static_cast<uint32_t>(Number(4)); }
  double F64() { return std::bit_cast<double>(Number(8)); }

  /// Fails if one of the bytes is not zero.
  void Zeros(std::size_t size) {
    for (; size > 0 && ok_; --size)
      if (U8() != 0) Fail();
  }
  std::string_view Characters(std::size_t size) {
    const std::size_t begin = at_;
    Skip(size);
    if (!ok_) return {};
    return {reinterpret_cast<const char*>(data_.data()) + begin, size};
  }
  std::string Text() {
    if (U8() != 0xff || U8() != 0xfe || U8() != 0xff) Fail();
    std::size_t size = U8();
    if (size == 0xff) size = U16();
    if (2 * size > data_.size() - at_) Fail();
    if (!ok_) return {};
    std::u16string text;
    text.reserve(size);
    for (; size > 0; --size) text.push_back(static_cast<char16_t>(U16()));
    return openswx::internal::ToUtf8(text);
  }

 private:
  uint64_t Number(std::size_t size) {
    const std::size_t begin = at_;
    Skip(size);
    if (!ok_) return 0;
    uint64_t value = 0;
    for (std::size_t i = 0; i < size; ++i)
      value |= uint64_t{data_[begin + i]} << (8 * i);
    return value;
  }

  std::span<const uint8_t> data_;
  std::size_t at_;
  bool ok_ = true;
};

/// Reads a reference to an object that is stored already.
///
/// @return Zero if there is no object, and nothing if it is stored here.
[[nodiscard]] inline std::optional<uint32_t> ReadStoredNumber(Cursor& in) {
  uint32_t number = in.U16();
  uint32_t flag = kClassFlag;
  if (number == kLongIndex) {
    number = in.U32();
    flag = kLongClassFlag;
  }
  if (!in.ok() || (number & flag) != 0) return std::nullopt;
  return number;
}

/// Reads the number of an object that is stored already.
[[nodiscard]] inline std::optional<uint32_t> ReadNumber(Cursor& in) {
  const auto number = ReadStoredNumber(in);
  return number == 0U ? std::nullopt : number;
}

/// Reads the fields of a feature from the text behind its object number up to
/// its inputs.
///
/// @return The number of inputs.
[[nodiscard]] inline std::optional<uint32_t> ReadInputCount(Cursor& in) {
  constexpr std::size_t kZeros = 4;
  static_cast<void>(in.Text());
  in.Zeros(kZeros);
  if (!ReadStoredNumber(in)) return std::nullopt;
  const uint32_t count = in.U16();
  if (!in.ok()) return std::nullopt;
  return count;
}

/// Reads the number of the class of an object, if another object declares it.
[[nodiscard]] inline std::optional<uint32_t> ReadClassTag(Cursor& in) {
  uint32_t number = in.U16();
  uint32_t flag = kClassFlag;
  if (number == kLongIndex) {
    number = in.U32();
    flag = kLongClassFlag;
  }
  if (!in.ok() || (number & flag) == 0 || number == kNewClass)
    return std::nullopt;
  return number & ~flag;
}

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_OBJECT_STREAM_H_
