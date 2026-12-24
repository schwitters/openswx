// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "test_helpers.h"

namespace openswx::test {

// Builds a property set stream with a single section.
class OlepsBuilder {
 public:
  explicit OlepsBuilder(std::optional<uint16_t> code_page) {
    if (code_page) Add(1, 2, {static_cast<uint8_t>(*code_page),
                              static_cast<uint8_t>(*code_page >> 8)});
  }

  void Add(uint32_t id, uint16_t type, const std::vector<uint8_t>& value) {
    std::vector<uint8_t> data;
    AppendU32Le(&data, type);
    data.insert(data.end(), value.begin(), value.end());
    AddRaw(id, std::move(data));
  }

  // Adds a VT_LPSTR value.
  void AddText(uint32_t id, std::string_view text) {
    std::vector<uint8_t> value;
    AppendU32Le(&value, static_cast<uint32_t>(text.size() + 1));
    value.insert(value.end(), text.begin(), text.end());
    value.push_back(0);
    Add(id, 30, value);
  }

  // Adds the dictionary for single-byte code pages.
  void AddNames(
      const std::vector<std::pair<uint32_t, std::string_view>>& names) {
    std::vector<uint8_t> data;
    AppendU32Le(&data, static_cast<uint32_t>(names.size()));
    for (const auto& [id, name] : names) {
      AppendU32Le(&data, id);
      AppendU32Le(&data, static_cast<uint32_t>(name.size() + 1));
      data.insert(data.end(), name.begin(), name.end());
      data.push_back(0);
    }
    AddRaw(0, std::move(data));
  }

  void AddRaw(uint32_t id, std::vector<uint8_t> data) {
    data.resize((data.size() + 3) / 4 * 4, 0);
    entries_.emplace_back(id, std::move(data));
  }

  // Writes a UserDefinedProperties or a SummaryInformation section.
  [[nodiscard]] std::vector<uint8_t> Build(bool summary = false) const {
    std::vector<uint8_t> out = {0xFE, 0xFF, 0, 0};
    out.resize(24, 0);
    AppendU32Le(&out, 1);
    if (summary) {
      out.insert(out.end(), {0xE0, 0x85, 0x9F, 0xF2, 0xF9, 0x4F, 0x68, 0x10,
                             0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9});
    } else {
      out.insert(out.end(), {0x05, 0xD5, 0xCD, 0xD5, 0x9C, 0x2E, 0x1B, 0x10,
                             0x93, 0x97, 0x08, 0x00, 0x2B, 0x2C, 0xF9, 0xAE});
    }
    AppendU32Le(&out, 48);
    std::vector<uint8_t> values;
    std::vector<uint8_t> index;
    const std::size_t base = 8 + entries_.size() * 8;
    for (const auto& [id, data] : entries_) {
      AppendU32Le(&index, id);
      AppendU32Le(&index, static_cast<uint32_t>(base + values.size()));
      values.insert(values.end(), data.begin(), data.end());
    }
    AppendU32Le(&out, static_cast<uint32_t>(base + values.size()));
    AppendU32Le(&out, static_cast<uint32_t>(entries_.size()));
    out.insert(out.end(), index.begin(), index.end());
    out.insert(out.end(), values.begin(), values.end());
    return out;
  }

 private:
  std::vector<std::pair<uint32_t, std::vector<uint8_t>>> entries_;
};

}  // namespace openswx::test
