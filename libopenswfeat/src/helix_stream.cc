// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "helix_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>

#include "object_search.h"
#include "object_stream.h"

// A helix has its values in front of its dimensions:
//
//   f64 start angle, u32 is not reversed, u32 is clockwise, f64 height, f64
//   pitch, f64 revolutions, f64 taper, f64 radius, 40 zeros, u8 has a variable
//   pitch
//
// The dimensions are D3 height, D4 pitch, D5 revolutions, D6 taper and D7 start
// angle. D3 is missing for a spiral, D6 without a taper, and all but D7 with a
// variable pitch. Directly in front of D7 is
//
//   u32 definition

namespace openswfeat::internal {
namespace {

struct HelixDimensions {
  const Parameter* height = nullptr;       // D3
  const Parameter* pitch = nullptr;        // D4
  const Parameter* revolutions = nullptr;  // D5
  const Parameter* taper = nullptr;        // D6
  const Parameter* start = nullptr;        // D7
};

HelixDimensions FindDimensions(const std::vector<Parameter>& parameters,
                               std::size_t begin, std::size_t end) {
  constexpr std::array<
      std::pair<std::string_view, const Parameter * HelixDimensions::*>, 5>
      kNames{{{"D3", &HelixDimensions::height},
              {"D4", &HelixDimensions::pitch},
              {"D5", &HelixDimensions::revolutions},
              {"D6", &HelixDimensions::taper},
              {"D7", &HelixDimensions::start}}};
  HelixDimensions result;
  for (const auto& parameter : parameters) {
    if (parameter.object.begin < begin || parameter.object.begin >= end ||
        !parameter.dimension)
      continue;
    for (const auto& [name, member] : kNames)
      if (parameter.name == name) result.*member = &parameter;
  }
  return result;
}

std::optional<HelixDefinition> ToDefinition(uint32_t value) {
  switch (value) {
    case 0:
      return HelixDefinition::kPitchAndRevolutions;
    case 1:
      return HelixDefinition::kHeightAndRevolutions;
    case 2:
      return HelixDefinition::kHeightAndPitch;
    case 3:
      return HelixDefinition::kSpiral;
    default:
      return std::nullopt;
  }
}

// Helices that were changed with the API can have -1 instead of one.
std::optional<bool> ToFlag(uint32_t value) {
  constexpr uint32_t kMinusOne = 0xffffffff;
  if (value == 0) return false;
  if (value == 1 || value == kMinusOne) return true;
  return std::nullopt;
}

bool IsPositive(double value) {
  constexpr double kMax = 1e6;
  return value > 0 && value < kMax;
}

// @return Nothing if this cannot be the values of a helix.
std::optional<Helix> ReadValues(Cursor in) {
  constexpr std::size_t kZeros = 40;
  constexpr double kMaxStart = 100;
  Helix helix;
  helix.start_angle = in.F64();
  if (!(std::abs(helix.start_angle) < kMaxStart)) return std::nullopt;
  const auto is_forward = ToFlag(in.U32());
  const auto is_clockwise = ToFlag(in.U32());
  if (!is_forward || !is_clockwise) return std::nullopt;
  const double height = in.F64();
  helix.pitch = in.F64();
  helix.revolutions = in.F64();
  const double taper = in.F64();
  helix.radius = in.F64();
  in.Zeros(kZeros);
  const auto has_variable_pitch = ToFlag(in.U8());
  if (!in.ok() || !has_variable_pitch || (height != 0 && !IsPositive(height)) ||
      !IsPositive(helix.pitch) || !IsPositive(helix.revolutions) ||
      !IsPositive(helix.radius) || !(std::abs(taper) < std::numbers::pi / 2))
    return std::nullopt;
  if (height != 0) helix.height = height;
  if (taper != 0) helix.taper_angle = taper;
  helix.is_reversed = !*is_forward;
  helix.is_clockwise = *is_clockwise;
  helix.has_variable_pitch = *has_variable_pitch;
  return helix;
}

bool AreSame(std::span<const uint8_t> data, const Parameter& parameter,
             double value) {
  constexpr double kTolerance = 1e-9;
  Cursor in(data, parameter.value_at);
  return std::abs(in.F64() - value) < kTolerance && in.ok();
}

// Whether the dimensions are there and have the same values.
bool Agree(std::span<const uint8_t> data, const HelixDimensions& dimensions,
           const Helix& helix) {
  const auto agrees = [&](const Parameter* parameter,
                          const std::optional<double>& value) {
    if (!value || parameter == nullptr) return !value && parameter == nullptr;
    return AreSame(data, *parameter, *value);
  };
  if (!agrees(dimensions.start, helix.start_angle)) return false;
  if (helix.has_variable_pitch) return true;
  const auto taper = helix.taper_angle
                         ? std::optional(std::abs(*helix.taper_angle))
                         : std::nullopt;
  return agrees(dimensions.height, helix.height) &&
         agrees(dimensions.pitch, helix.pitch) &&
         agrees(dimensions.revolutions, helix.revolutions) &&
         agrees(dimensions.taper, taper);
}

}  // namespace

std::optional<Helix> ReadHelix(std::span<const uint8_t> data,
                               const TagFinder& tags,
                               const std::vector<Parameter>& parameters,
                               std::size_t begin, std::size_t end) {
  constexpr std::size_t kDefinitionSize = 4;
  const auto dimensions = FindDimensions(parameters, begin, end);
  if (dimensions.start == nullptr) return std::nullopt;
  const std::size_t start_at = dimensions.start->object.begin;
  const auto shown = FindShownDimension(data, tags, begin, start_at);
  if (!shown || *shown < begin + kDefinitionSize) return std::nullopt;
  const auto definition = ToDefinition(U32At(data, *shown - kDefinitionSize));
  if (!definition) return std::nullopt;

  std::optional<Helix> found;
  for (std::size_t at = begin; at < start_at; ++at) {
    auto helix = ReadValues(Cursor(data.first(start_at), at));
    if (!helix) continue;
    helix->definition = *definition;
    if (!Agree(data, dimensions, *helix)) continue;
    if (found) return std::nullopt;
    found = helix;
  }
  if (found &&
      found->height.has_value() == (*definition == HelixDefinition::kSpiral))
    return std::nullopt;
  return found;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const Helix& helix) { return !helix.has_variable_pitch; }

const char* ToString(HelixDefinition definition) noexcept {
  switch (definition) {
    case HelixDefinition::kPitchAndRevolutions:
      return "pitch and revolutions";
    case HelixDefinition::kHeightAndRevolutions:
      return "height and revolutions";
    case HelixDefinition::kHeightAndPitch:
      return "height and pitch";
    case HelixDefinition::kSpiral:
      return "spiral";
  }
  return "unknown";
}

}  // namespace openswfeat
