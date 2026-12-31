// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "visual_properties.h"

#include <algorithm>
#include <string_view>
#include <utility>

#include "class_numbers.h"

namespace openswfeat::internal {
namespace {

constexpr std::string_view kVisualClass = "moVisualProperties_c";

Colour ReadColour(Cursor& in) {
  Colour colour;
  colour.red = in.U8();
  colour.green = in.U8();
  colour.blue = in.U8();
  in.Zeros(1);
  return colour;
}

bool ReadFlag(Cursor& in) {
  const uint32_t flag = in.U32();
  if (flag > 1) in.Fail();
  return flag == 1;
}

const ClassDeclaration* FindClass(
    const std::vector<ClassDeclaration>& declarations, std::string_view name) {
  const auto found =
      std::ranges::find(declarations, name, &ClassDeclaration::name);
  return found == declarations.end() ? nullptr : &*found;
}

std::optional<std::vector<FeatureColour>> ReadList(
    std::span<const uint8_t> data, std::size_t begin, uint32_t count,
    const VisualLayout& layout) {
  Cursor in(data, begin);
  std::vector<FeatureColour> result;
  uint32_t first_tag = 0;
  for (; count > 0 && in.ok(); --count) {
    const FeatureId id{in.U32()};
    const auto tag = ReadClassTag(in);
    if (!tag || id.value == 0) return std::nullopt;
    if (result.empty()) first_tag = *tag;
    if (*tag != first_tag) return std::nullopt;
    result.push_back({id, ReadVisualProperties(in, layout)});
  }
  ReadFlag(in);
  ReadFlag(in);
  in.Zeros(8);
  if (!in.ok()) return std::nullopt;
  return result;
}

}  // namespace

std::array<VisualLayout, kVisualLayoutCount> VisualLayouts() {
  std::array<VisualLayout, kVisualLayoutCount> result;
  for (std::size_t i = 0; i < result.size(); ++i) {
    const auto has_bit = [i](unsigned bit) { return ((i >> bit) & 1) != 0; };
    result[i] = {has_bit(0), has_bit(1), has_bit(2), has_bit(3), has_bit(4)};
  }
  return result;
}

Colour ReadVisualProperties(Cursor& in, const VisualLayout& layout) {
  constexpr std::size_t kNumbers = 48, kLight = 104, kLightEnd = 42;
  constexpr std::size_t kLongLightEnd = 46, kNoLight = 20;
  const auto skip_with_text = [&in](std::size_t size) {
    in.Skip(size);
    in.Text();
  };
  const Colour colour = ReadColour(in);
  in.Skip(4);
  ReadColour(in);
  in.Text();
  in.Text();
  in.Skip(kNumbers);
  if (ReadFlag(in)) {
    skip_with_text(kLight);
    in.Skip(layout.has_long_light ? kLongLightEnd : kLightEnd);
  } else {
    in.Skip(kNoLight);
  }
  skip_with_text(0);
  in.Skip(4);
  if (ReadFlag(in)) {
    for (const std::size_t size : {8, 81, 12}) skip_with_text(size);
    in.Skip(76);
    if (layout.has_first_addition) {
      skip_with_text(0);
      in.Skip(4);
    }
    if (layout.has_second_addition) {
      for (int i = 0; i < 3; ++i) in.Text();
      in.Skip(92);
    }
  }
  skip_with_text(0);
  skip_with_text(layout.has_second_number ? 8 : 4);
  skip_with_text(8);
  in.Skip(20);
  if (layout.has_end) in.Zeros(4);
  return colour;
}

std::optional<std::vector<FeatureColour>> ReadFeatureColours(
    std::span<const uint8_t> configuration_data) {
  constexpr std::size_t kHead = 24, kSize = 80;
  const auto declarations = FindDeclarations(configuration_data);
  const auto* size = FindClass(declarations, "moTransRefPlaneData_c");
  if (size == nullptr) return std::nullopt;
  Cursor in(configuration_data, size->end);
  in.Skip(kHead);
  const uint8_t has_size = in.U8();
  if (has_size > 1) return std::nullopt;
  if (has_size == 1) in.Skip(kSize);
  in.Skip(4);
  const uint32_t count = in.U32();
  if (!in.ok()) return std::nullopt;
  std::optional<std::vector<FeatureColour>> result;
  for (const auto& layout : VisualLayouts()) {
    auto colours = ReadList(configuration_data, in.at(), count, layout);
    if (!colours) continue;
    if (result && *result != *colours) return std::nullopt;
    result = std::move(colours);
  }
  return result;
}

}  // namespace openswfeat::internal

namespace openswfeat {

std::optional<Colour> ReadPartColour(
    std::span<const uint8_t> configuration_data) {
  using namespace internal;  // NOLINT: the function is the only public one
  const auto declarations = FindDeclarations(configuration_data);
  const auto* part = FindClass(declarations, "moPart_c");
  const auto* colour = FindClass(declarations, kVisualClass);
  // The units follow the colour of the part. What is behind them belongs to
  // features and bodies.
  const auto* units = FindClass(declarations, "moUnitsTable_c");
  if (part == nullptr || colour == nullptr || units == nullptr ||
      colour->begin < part->begin || units->begin < colour->begin)
    return std::nullopt;
  Cursor in(configuration_data, colour->end);
  const Colour result = ReadColour(in);
  if (!in.ok()) return std::nullopt;
  return result;
}

}  // namespace openswfeat
