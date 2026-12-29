// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "extrusion_stream.h"

#include <set>

#include "object_stream.h"

// An extrusion stores its ends in one object:
//
//   object moEndSpec_c, u16 zero, u32 one if it has a single direction,
//   u32 one if a cut removes the outside, u32 one if the direction is reversed,
//   u16 zero, u32 end condition, u32 end condition of the second direction
//
// The object has no name. Once its class is declared, it is only recognised by
// its class number.

namespace openswfeat::internal {

EndCondition ToEndCondition(uint32_t value) {
  switch (value) {
    case 0:
      return EndCondition::kBlind;
    case 1:
      return EndCondition::kThroughAll;
    case 2:
      return EndCondition::kThroughNext;
    case 3:
      return EndCondition::kUpToVertex;
    case 4:
      return EndCondition::kUpToSurface;
    case 5:
      return EndCondition::kOffsetFromSurface;
    case 6:
      return EndCondition::kMidPlane;
    case 9:
      return EndCondition::kThroughAllBoth;
    case 11:
      return EndCondition::kUpToNext;
    default:
      return EndCondition::kUnknown;
  }
}

namespace {

// Fails if the fields do not fit.
std::optional<Extrusion> ReadExtrusion(std::span<const uint8_t> data,
                                       std::size_t at) {
  constexpr uint32_t kMaxCondition = 32;
  Cursor in(data, at);
  const auto flag = [&in] {
    const uint32_t value = in.U32();
    if (value > 1) in.Fail();
    return value == 1;
  };
  in.Zeros(2);
  const bool is_single = flag();
  Extrusion result;
  result.cuts_outside = flag();
  result.is_reversed = flag();
  in.Zeros(2);
  const uint32_t end = in.U32();
  const uint32_t second_end = in.U32();
  if (!in.ok() || end > kMaxCondition || second_end > kMaxCondition) return {};
  result.end = ToEndCondition(end);
  if (!is_single) result.second_end = ToEndCondition(second_end);
  return result;
}

// The number of the class, if only one in the range is followed by an
// extrusion. Those with a single direction are the better proof. Two directions
// can look like other objects, and two blind ones can even consist of zeros.
std::optional<uint32_t> FindNumber(std::span<const uint8_t> data,
                                   const std::vector<Tag>& tags) {
  constexpr Extrusion kTwoBlindDirections{EndCondition::kBlind,
                                          EndCondition::kBlind};
  std::set<uint32_t> with_one_direction, with_two_directions;
  for (const auto& tag : tags) {
    const auto extrusion = ReadExtrusion(data, tag.end);
    if (!extrusion) continue;
    if (!extrusion->second_end)
      with_one_direction.insert(tag.number);
    else if (*extrusion != kTwoBlindDirections)
      with_two_directions.insert(tag.number);
  }
  const auto& numbers =
      with_one_direction.empty() ? with_two_directions : with_one_direction;
  if (numbers.size() != 1) return {};
  return *numbers.begin();
}

}  // namespace

ExtrusionStream ReadExtrusions(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const std::vector<ObjectOwner>& owners,
    std::size_t feature_count) {
  ExtrusionStream result;
  result.features.resize(feature_count);
  const auto index = FindDeclaration(declarations, "moEndSpec_c");
  if (!index) return result;
  const auto& declaration = declarations[*index];
  std::vector<std::size_t> positions{declaration.end};
  if (!classes.ranges.empty()) {
    const auto tags =
        FindTags(data, declaration.end, data.size(), classes.ranges[*index]);
    if (const auto number = FindNumber(data, tags))
      for (const auto& tag : tags)
        if (tag.number == *number) positions.push_back(tag.end);
  }

  std::set<std::size_t> contradictory;
  for (const std::size_t position : positions) {
    const auto extrusion = ReadExtrusion(data, position);
    if (!extrusion) continue;
    const auto* owner = FindOwner(owners, position);
    if (owner == nullptr) {
      ++result.without_feature;
      continue;
    }
    auto& known = result.features[owner->feature_index];
    if (known && *known != *extrusion)
      contradictory.insert(owner->feature_index);
    known = extrusion;
  }
  for (const std::size_t feature : contradictory)
    result.features[feature].reset();
  return result;
}

}  // namespace openswfeat::internal

namespace openswfeat {

const char* ToString(EndCondition condition) noexcept {
  switch (condition) {
    case EndCondition::kUnknown:
      return "unknown";
    case EndCondition::kBlind:
      return "blind";
    case EndCondition::kThroughAll:
      return "through all";
    case EndCondition::kThroughNext:
      return "through next";
    case EndCondition::kUpToVertex:
      return "up to vertex";
    case EndCondition::kUpToSurface:
      return "up to surface";
    case EndCondition::kOffsetFromSurface:
      return "offset from surface";
    case EndCondition::kMidPlane:
      return "mid plane";
    case EndCondition::kThroughAllBoth:
      return "through all both";
    case EndCondition::kUpToNext:
      return "up to next";
  }
  return "invalid";
}

}  // namespace openswfeat
