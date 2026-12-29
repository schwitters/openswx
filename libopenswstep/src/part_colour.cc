// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "part_colour.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <string_view>

#include "hidden_bodies.h"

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
std::optional<openparasolid::Colour> PartAppearance::ColourOf(
    uint32_t configuration) const {
  const auto found = colours.find(configuration);
  if (found == colours.end()) return std::nullopt;
  return found->second;
}
PartAppearance ReadPartAppearance(const openswx::ContainerInspection& part) {
  PartAppearance result;
  for (const auto& stream : part.streams) {
    if (!stream.selected_as_primary ||
        stream.status != openswx::StreamDecodeStatus::kDecoded)
      continue;
    if (stream.name == "Contents/DisplayLists") {
      result.displayed_faces = ReadDisplayedFaces(stream.decoded_data);
      result.displayed_bodies = ReadDisplayedBodies(stream.decoded_data);
      result.displayed_colours = ReadDisplayedColours(stream.decoded_data);
      continue;
    }
    std::string_view name = stream.name;
    if (name.starts_with("Contents/")) name.remove_prefix(9);
    if (!name.starts_with("Config-")) continue;
    name.remove_prefix(7);
    uint32_t index = 0;
    const auto* const end = name.data() + name.size();
    const auto parsed = std::from_chars(name.data(), end, index);
    if (parsed.ec != std::errc{} || parsed.ptr != end) continue;
    if (const auto colour = ReadPartColour(stream.decoded_data))
      result.colours.emplace(index, *colour);
  }
  return result;
}
void DropUnusedColours(const PartAppearance& appearance, BodyShape& body) {
  const auto& displayed = appearance.displayed_colours;
  if (displayed.empty()) return;
  const auto same = [](double a, double b) {
    return std::abs(a - b) < 0.5 / 255;
  };
  for (std::size_t i = 0; i < body.faces.size(); ++i) {
    auto& colour = body.faces[i].second;
    const auto& key = body.face_keys[i];
    if (!colour || !key ||
        !std::binary_search(appearance.displayed_faces.begin(),
                            appearance.displayed_faces.end(), *key))
      continue;
    if (std::none_of(displayed.begin(), displayed.end(),
                     [&](const auto& other) {
                       return same(colour->red, other.red) &&
                              same(colour->green, other.green) &&
                              same(colour->blue, other.blue);
                     }))
      colour.reset();
  }
}
}  // namespace openswstep::internal
