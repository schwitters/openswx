// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// internal/message_pack.h — Reads values in the format MessagePack.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace openswx::internal {

struct MessageMember;

struct MessageValue {
  using List = std::vector<MessageValue>;
  using Map = std::vector<MessageMember>;

  // Null is std::monostate. Unsigned numbers above the range of int64_t are
  // not read.
  std::variant<std::monostate, bool, int64_t, double, std::string, List, Map>
      data;

  // Null if this is not a map or has no such member. The last one counts if a
  // name occurs several times. SolidWorks writes the angle of a chamfer behind
  // a copy of its size, with the same names.
  [[nodiscard]] const MessageValue* Find(std::string_view name) const;
  [[nodiscard]] std::string_view Text(std::string_view name) const;
  [[nodiscard]] bool IsTrue(std::string_view name) const;
  [[nodiscard]] std::optional<int64_t> Integer(std::string_view name) const;
  // Also converts integers.
  [[nodiscard]] std::optional<double> Real(std::string_view name) const;
};

struct MessageMember {
  std::string name;
  MessageValue value;
};

// Returns nothing if the data are not exactly one value, if a key is not a
// text, or if values are nested too deeply. Binary data and extensions are not
// supported.
[[nodiscard]] std::optional<MessageValue> ReadMessagePack(
    std::span<const uint8_t> data);

}  // namespace openswx::internal
