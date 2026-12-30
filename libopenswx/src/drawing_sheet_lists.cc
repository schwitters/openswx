// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_sheet_lists.h"

#include <algorithm>
#include <array>
#include <cstddef>

#include "internal/utf16.h"

// The stream has the annotations of each sheet, which end with its name or with
// its name and "-Active". Behind the name of the last sheet:
//
//   9 bytes, place and scale (4 doubles), u8, u32 number of views, lists
//
// The list of a view is u32 1, u16 number of commands, commands, the name of
// its display state and 10 bytes. The first command is always a colour. The
// views have the order of Contents/Definition. The number of views includes
// those without commands, which other documents bring along.

namespace openswx::internal {
namespace {

constexpr std::array<uint8_t, 3> kTextMark{0xFF, 0xFE, 0xFF};
constexpr std::size_t kTextHeaderBytes = 4u;
constexpr std::size_t kViewCountOffset = 42u;  // behind the name of the sheet
constexpr std::array<uint8_t, 4> kListMark{0x01, 0x00, 0x00, 0x00};
constexpr std::array<uint8_t, 8> kColour{0x3C, 0x00, 0x00, 0x00,
                                         0x09, 0x00, 0x00, 0x00};
constexpr std::size_t kColourOffset = 6u;  // behind the start of a list

bool HasBytesAt(std::span<const uint8_t> data, std::size_t at,
                std::span<const uint8_t> bytes) {
  return at <= data.size() && data.size() - at >= bytes.size() &&
         std::equal(bytes.begin(), bytes.end(),
                    data.begin() + static_cast<std::ptrdiff_t>(at));
}

/// The bytes have to exist.
uint32_t U16At(std::span<const uint8_t> data, std::size_t at) {
  return static_cast<uint32_t>(data[at]) | static_cast<uint32_t>(data[at + 1u])
                                               << 8u;
}
uint32_t U32At(std::span<const uint8_t> data, std::size_t at) {
  return U16At(data, at) | U16At(data, at + 2u) << 16u;
}

struct Range {
  std::size_t begin = 0;
  std::size_t end = 0;
};

struct Text {
  std::string value;
  std::size_t end = 0;
};

std::optional<Text> ReadText(std::span<const uint8_t> data, std::size_t at) {
  if (!HasBytesAt(data, at, kTextMark) || data.size() - at < kTextHeaderBytes)
    return std::nullopt;
  const std::size_t begin = at + kTextHeaderBytes;
  const std::size_t bytes = 2u * data[at + kTextMark.size()];
  if (data.size() - begin < bytes) return std::nullopt;
  std::u16string units;
  for (std::size_t unit = begin; unit < begin + bytes; unit += 2u)
    units.push_back(static_cast<char16_t>(U16At(data, unit)));
  return Text{ToUtf8(units), begin + bytes};
}

bool EndsSheet(std::string_view text, std::string_view sheet_name) {
  return text.starts_with(sheet_name) &&
         (text.size() == sheet_name.size() || text[sheet_name.size()] == '-');
}

struct SheetRange {
  std::string_view name;
  Range range;
};

/// Returns nothing if there are object IDs.
std::optional<std::vector<SheetRange>> FindSheets(
    std::span<const uint8_t> data, std::span<const std::string> sheet_names) {
  constexpr std::string_view kObjectId = "<objID=";
  std::vector<SheetRange> sheets;
  for (std::size_t at = 0; at < data.size(); ++at) {
    const auto text = ReadText(data, at);
    if (!text) continue;
    if (text->value.starts_with(kObjectId)) return std::nullopt;
    const auto name = std::find_if(
        sheet_names.begin(), sheet_names.end(),
        [&](const std::string& item) { return EndsSheet(text->value, item); });
    if (name == sheet_names.end()) continue;
    const std::size_t begin = sheets.empty() ? 0u : sheets.back().range.end;
    sheets.push_back({*name, {begin, text->end}});
  }
  return sheets;
}

std::vector<Range> FindViewLists(std::span<const uint8_t> data,
                                 std::size_t begin) {
  std::vector<Range> lists;
  for (std::size_t at = begin; at + kColourOffset < data.size(); ++at) {
    if (!HasBytesAt(data, at, kListMark) ||
        !HasBytesAt(data, at + kColourOffset, kColour) ||
        U16At(data, at + kListMark.size()) == 0u)
      continue;
    if (!lists.empty()) lists.back().end = at;
    lists.push_back({at, data.size()});
  }
  return lists;
}

}  // namespace

std::optional<std::vector<uint8_t>> SelectListsOfSheet(
    std::span<const uint8_t> display_lists,
    std::span<const std::string> sheet_names, std::string_view sheet_name,
    const std::vector<bool>& views_on_sheet) {
  const auto sheets = FindSheets(display_lists, sheet_names);
  if (!sheets || sheets->size() != sheet_names.size()) return std::nullopt;
  const auto sheet = std::find_if(
      sheets->begin(), sheets->end(),
      [&](const SheetRange& item) { return item.name == sheet_name; });
  if (sheet == sheets->end()) return std::nullopt;

  const std::size_t views = sheets->back().range.end + kViewCountOffset;
  if (views > display_lists.size() || display_lists.size() - views < 4u)
    return std::nullopt;
  const std::vector<Range> lists = FindViewLists(display_lists, views);
  if (lists.size() != views_on_sheet.size() ||
      lists.size() > U32At(display_lists, views))
    return std::nullopt;

  std::vector<uint8_t> result;
  const auto append = [&](Range range) {
    const auto bytes =
        display_lists.subspan(range.begin, range.end - range.begin);
    result.insert(result.end(), bytes.begin(), bytes.end());
  };
  append(sheet->range);
  for (std::size_t view = 0; view < lists.size(); ++view) {
    if (views_on_sheet[view]) append(lists[view]);
  }
  return result;
}

}  // namespace openswx::internal
