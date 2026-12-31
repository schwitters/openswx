// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWX_SRC_MATE_BYTES_H_
#define OPENSWX_SRC_MATE_BYTES_H_

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

namespace openswx::internal {

/// Reads numbers at any place of a stream. Reads behind the end are zero.
class MateBytes {
 public:
  explicit MateBytes(std::span<const uint8_t> data) : data_(data) {}
  [[nodiscard]] std::size_t size() const { return data_.size(); }
  [[nodiscard]] uint8_t U8(std::size_t at) const {
    return at < data_.size() ? data_[at] : uint8_t{0};
  }
  [[nodiscard]] uint32_t U16(std::size_t at) const {
    return U8(at) | static_cast<uint32_t>(U8(at + 1)) << 8;
  }
  [[nodiscard]] uint32_t U32(std::size_t at) const {
    return U16(at) | U16(at + 2) << 16;
  }
  [[nodiscard]] double F64(std::size_t at) const {
    const uint64_t bits = U32(at) | static_cast<uint64_t>(U32(at + 4)) << 32;
    double value = 0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
  }
  /// Empty if a part of it is behind the end.
  [[nodiscard]] std::string_view Text(std::size_t at, std::size_t size) const {
    if (at > data_.size() || size > data_.size() - at) return {};
    return {reinterpret_cast<const char*>(data_.data()) + at, size};
  }

 private:
  std::span<const uint8_t> data_;
};

}  // namespace openswx::internal
#endif  // OPENSWX_SRC_MATE_BYTES_H_
