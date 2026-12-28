// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "part_colour.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string_view>

namespace openswstep::internal {
namespace {
// Offset behind the first definition of a class in an MFC archive: 0xFFFF, a
// schema number, the length of the name and the name.
std::optional<std::size_t> FindClass(std::span<const uint8_t> data,
                                     std::string_view name) {
  constexpr std::size_t kPrefix = 6;
  auto at = data.begin();
  while (true) {
    at = std::search(at, data.end(), name.begin(), name.end());
    if (at == data.end()) return std::nullopt;
    const auto offset = static_cast<std::size_t>(at - data.begin());
    if (offset >= kPrefix && data[offset - 6] == 0xff &&
        data[offset - 5] == 0xff && data[offset - 2] == name.size() &&
        data[offset - 1] == 0)
      return offset + name.size();
    ++at;
  }
}
}  // namespace
std::optional<openparasolid::Colour> ReadPartColour(
    std::span<const uint8_t> data) {
  const auto part = FindClass(data, "moPart_c");
  if (!part) return std::nullopt;
  // The units follow the colour of the part. Records behind them belong to
  // features and bodies.
  const auto units = FindClass(data, "moUnitsTable_c");
  if (!units || *units < *part) return std::nullopt;
  const auto header = data.subspan(*part, *units - *part);
  const auto colour = FindClass(header, "moVisualProperties_c");
  if (!colour || header.size() - *colour < 4) return std::nullopt;
  const auto rgb = header.subspan(*colour, 4);  // 0x00BBGGRR
  if (rgb[3] != 0) return std::nullopt;
  return openparasolid::Colour{rgb[0] / 255.0, rgb[1] / 255.0, rgb[2] / 255.0};
}
std::vector<openparasolid::Colour> ReadDisplayedColours(
    std::span<const uint8_t> data) {
  // An appearance starts with its class: the definition or a 16-bit reference
  // with the highest bit set. The colour, a number, a second colour and a
  // string (FF FE FF) follow. A renderer record further behind repeats the
  // colour, or has another one that is displayed instead. It follows a string
  // and starts with a number of one byte; the float 1 is behind its colour.
  // Colours are 0x00BBGGRR.
  constexpr std::size_t kSize = 15;
  constexpr uint8_t kText[] = {0xff, 0xfe, 0xff};
  constexpr uint8_t kOne[] = {0, 0, 0x80, 0x3f};
  const auto definition = FindClass(data, "moVisualProperties_c");
  if (!definition) return {};
  std::vector<openparasolid::Colour> colours;
  for (std::size_t at = *definition; at + kSize <= data.size(); ++at) {
    if (data[at + 3] != 0) continue;
    const bool appearance =
        (at == *definition || data[at - 1] == 0x80) && data[at + 11] == 0 &&
        std::equal(std::begin(kText), std::end(kText), data.begin() + at + 12);
    const bool renderer =
        (data[at - 1] == 2 || data[at - 1] == 3) &&
        (data[at - 2] == 0 || data[at - 2] == 0xff) &&
        std::equal(std::begin(kOne), std::end(kOne), data.begin() + at + 4);
    if (appearance || renderer)
      colours.push_back(
          {data[at] / 255.0, data[at + 1] / 255.0, data[at + 2] / 255.0});
  }
  std::sort(colours.begin(), colours.end());
  colours.erase(std::unique(colours.begin(), colours.end()), colours.end());
  return colours;
}
}  // namespace openswstep::internal
