// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "internal/message_pack.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <limits>
#include <utility>

namespace openswx::internal {
namespace {

constexpr int kMaxDepth = 32;

// First bytes of the values. See https://github.com/msgpack/msgpack.
constexpr uint8_t kFixMap = 0x80, kFixArray = 0x90, kFixText = 0xa0;
constexpr uint8_t kNull = 0xc0, kFalse = 0xc2, kTrue = 0xc3;
constexpr uint8_t kFloat = 0xca, kDouble = 0xcb;
constexpr uint8_t kUnsigned8 = 0xcc, kUnsigned64 = 0xcf;
constexpr uint8_t kSigned8 = 0xd0, kSigned64 = 0xd3;
constexpr uint8_t kText8 = 0xd9, kText32 = 0xdb;
constexpr uint8_t kArray16 = 0xdc, kArray32 = 0xdd;
constexpr uint8_t kMap16 = 0xde, kMap32 = 0xdf;
constexpr uint8_t kNegative = 0xe0;

class Reader {
 public:
  explicit Reader(std::span<const uint8_t> data) : data_(data) {}

  [[nodiscard]] bool AtEnd() const { return data_.empty(); }

  std::optional<MessageValue> Read(int depth = 0) {
    const auto type = Number(1);
    if (!type || depth > kMaxDepth) return {};
    const auto first = static_cast<uint8_t>(*type);
    if (first < kFixMap) return MessageValue{int64_t{first}};
    if (first < kFixArray) return ReadMap(first - kFixMap, depth);
    if (first < kFixText) return ReadList(first - kFixArray, depth);
    if (first < kNull) return ReadText(first - kFixText);
    if (first >= kNegative) return MessageValue{int64_t{first} - 256};
    if (first == kNull) return MessageValue{};
    if (first == kFalse || first == kTrue) return MessageValue{first == kTrue};
    if (first == kFloat || first == kDouble) return ReadReal(first == kDouble);
    if (first >= kUnsigned8 && first <= kUnsigned64)
      return ReadUnsigned(std::size_t{1} << (first - kUnsigned8));
    if (first >= kSigned8 && first <= kSigned64)
      return ReadSigned(std::size_t{1} << (first - kSigned8));
    if (first >= kText8 && first <= kText32)
      return ReadText(Number(std::size_t{1} << (first - kText8)));
    if (first == kArray16 || first == kArray32)
      return ReadList(Number(first == kArray16 ? 2 : 4), depth);
    if (first == kMap16 || first == kMap32)
      return ReadMap(Number(first == kMap16 ? 2 : 4), depth);
    return {};
  }

 private:
  std::optional<uint64_t> Number(std::size_t size) {
    if (size > data_.size()) return {};
    uint64_t result = 0;
    for (const uint8_t byte : data_.first(size)) result = result << 8 | byte;
    data_ = data_.subspan(size);
    return result;
  }
  std::optional<MessageValue> ReadReal(bool is_double) {
    const auto bits = Number(is_double ? 8 : 4);
    if (!bits) return {};
    return MessageValue{
        is_double ? std::bit_cast<double>(*bits)
                  : double{std::bit_cast<float>(static_cast<uint32_t>(*bits))}};
  }
  std::optional<MessageValue> ReadUnsigned(std::size_t size) {
    const auto value = Number(size);
    if (!value || *value > uint64_t{std::numeric_limits<int64_t>::max()})
      return {};
    return MessageValue{static_cast<int64_t>(*value)};
  }
  std::optional<MessageValue> ReadSigned(std::size_t size) {
    const auto value = Number(size);
    if (!value) return {};
    // Moves the sign to the first bit and back.
    const auto shift = static_cast<int>(64 - 8 * size);
    return MessageValue{static_cast<int64_t>(*value << shift) >> shift};
  }
  std::optional<MessageValue> ReadText(std::optional<uint64_t> size) {
    if (!size || *size > data_.size()) return {};
    const auto text = data_.first(static_cast<std::size_t>(*size));
    data_ = data_.subspan(text.size());
    return MessageValue{std::string(text.begin(), text.end())};
  }
  // Each element has at least one byte, so a wrong count ends soon.
  std::optional<MessageValue> ReadList(std::optional<uint64_t> count,
                                       int depth) {
    if (!count) return {};
    MessageValue::List result;
    for (uint64_t i = 0; i < *count; ++i) {
      auto value = Read(depth + 1);
      if (!value) return {};
      result.push_back(std::move(*value));
    }
    return MessageValue{std::move(result)};
  }
  std::optional<MessageValue> ReadMap(std::optional<uint64_t> count,
                                      int depth) {
    if (!count) return {};
    MessageValue::Map result;
    for (uint64_t i = 0; i < *count; ++i) {
      auto key = Read(depth + 1);
      auto* name = key ? std::get_if<std::string>(&key->data) : nullptr;
      if (name == nullptr) return {};
      auto value = Read(depth + 1);
      if (!value) return {};
      result.push_back({std::move(*name), std::move(*value)});
    }
    return MessageValue{std::move(result)};
  }

  std::span<const uint8_t> data_;
};

}  // namespace

const MessageValue* MessageValue::Find(std::string_view name) const {
  const auto* map = std::get_if<Map>(&data);
  if (map == nullptr) return nullptr;
  const auto found = std::find_if(
      map->rbegin(), map->rend(),
      [&](const MessageMember& member) { return member.name == name; });
  return found != map->rend() ? &found->value : nullptr;
}

std::string_view MessageValue::Text(std::string_view name) const {
  const auto* value = Find(name);
  const auto* text = value ? std::get_if<std::string>(&value->data) : nullptr;
  return text ? std::string_view(*text) : std::string_view();
}

bool MessageValue::IsTrue(std::string_view name) const {
  const auto* value = Find(name);
  const auto* flag = value ? std::get_if<bool>(&value->data) : nullptr;
  return flag && *flag;
}

std::optional<int64_t> MessageValue::Integer(std::string_view name) const {
  const auto* value = Find(name);
  const auto* number = value ? std::get_if<int64_t>(&value->data) : nullptr;
  return number ? std::optional(*number) : std::nullopt;
}

std::optional<double> MessageValue::Real(std::string_view name) const {
  if (const auto number = Integer(name)) return static_cast<double>(*number);
  const auto* value = Find(name);
  const auto* number = value ? std::get_if<double>(&value->data) : nullptr;
  return number ? std::optional(*number) : std::nullopt;
}

std::optional<MessageValue> ReadMessagePack(std::span<const uint8_t> data) {
  Reader reader(data);
  auto result = reader.Read();
  if (!reader.AtEnd()) return {};
  return result;
}

}  // namespace openswx::internal
