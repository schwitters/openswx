// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "revolution_stream.h"

#include <set>

#include "extrusion_stream.h"
#include "object_stream.h"

// A revolution stores its ends in one object:
//
//   object moRevEndSpec_c, u32 one if it has a single direction, 8 zeros,
//   u32 end condition, u32 end condition of the second direction, then
//   8 zeros, two f64 greater than zero and 8 zeros, or the object that it
//   reaches
//
// The direction is stored in front of the axis:
//
//   u32 one if it is reversed, 3 zeros, object or none, u16 zero, u32, u32,
//   object moLineRef_w

namespace openswfeat::internal {
namespace {

struct StoredRevolution {
  Revolution revolution;
  /// The fields behind the ends fit too. Other objects do not have them.
  bool is_proved = false;
};

// Fails if the fields do not fit.
std::optional<StoredRevolution> ReadRevolution(std::span<const uint8_t> data,
                                               std::size_t at) {
  constexpr uint32_t kMaxCondition = 32;
  constexpr double kMaxLength = 1000;  // metres
  Cursor in(data, at);
  const uint32_t is_single = in.U32();
  in.Zeros(8);
  const uint32_t end = in.U32();
  const uint32_t second_end = in.U32();
  if (!in.ok() || is_single > 1 || end > kMaxCondition ||
      second_end > kMaxCondition)
    return {};
  StoredRevolution result;
  result.revolution.end = ToEndCondition(end);
  // Only this value has been seen for the second direction.
  if (is_single == 0)
    result.revolution.second_end =
        second_end == 0 ? EndCondition::kBlind : EndCondition::kUnknown;
  in.Zeros(8);
  const double first = in.F64(), second = in.F64();
  in.Zeros(8);
  result.is_proved = in.ok() && first > 0 && first < kMaxLength && second > 0 &&
                     second < kMaxLength;
  return result;
}

// The number of the class, if only one in the range is proved.
std::optional<uint32_t> FindNumber(std::span<const uint8_t> data,
                                   const std::vector<Tag>& tags) {
  std::set<uint32_t> numbers;
  for (const auto& tag : tags) {
    const auto stored = ReadRevolution(data, tag.end);
    if (stored && stored->is_proved) numbers.insert(tag.number);
  }
  if (numbers.size() != 1) return {};
  return *numbers.begin();
}

// Reads the direction in front of the reference to the axis.
std::optional<bool> ReadDirection(std::span<const uint8_t> data,
                                  std::size_t axis_at) {
  constexpr std::size_t kZerosBefore = 16, kFieldsSize = 19;
  constexpr uint32_t kMaxFlag = 3;  // of two fields that are not known
  if (axis_at < kZerosBefore + kFieldsSize) return {};
  Cursor in(data, axis_at - kFieldsSize - kZerosBefore);
  in.Zeros(kZerosBefore);
  const uint32_t reversed = in.U32();
  in.Zeros(3);
  const uint32_t tag = in.U16();
  in.Zeros(2);
  const uint32_t first = in.U32(), second = in.U32();
  if (!in.ok() || reversed > 1 || (tag != 0 && tag <= kClassFlag) ||
      tag == kNewClass || first > kMaxFlag || second > kMaxFlag)
    return {};
  return reversed == 1;
}

// Finds the direction of the revolution that is stored from `begin` to `end`.
std::optional<bool> FindDirection(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, std::size_t begin, std::size_t end) {
  const auto index = FindDeclaration(declarations, "moLineRef_w");
  if (!index) return {};
  std::vector<std::size_t> axes;
  const std::size_t declared_at = declarations[*index].begin;
  if (declared_at >= begin && declared_at < end) axes.push_back(declared_at);
  if (!classes.ranges.empty())
    for (const auto& tag : FindTags(data, begin, end, classes.ranges[*index]))
      axes.push_back(tag.begin);
  std::optional<bool> result;
  for (const std::size_t axis : axes) {
    const auto direction = ReadDirection(data, axis);
    if (!direction) continue;
    if (result) return {};
    result = direction;
  }
  return result;
}

}  // namespace

RevolutionStream ReadRevolutions(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const std::vector<ObjectOwner>& owners,
    std::size_t feature_count) {
  RevolutionStream result;
  result.features.resize(feature_count);
  const auto index = FindDeclaration(declarations, "moRevEndSpec_c");
  if (!index) return result;
  const auto& declaration = declarations[*index];
  std::vector<Tag> objects{{0, declaration.begin, declaration.end}};
  if (!classes.ranges.empty()) {
    const auto tags =
        FindTags(data, declaration.end, data.size(), classes.ranges[*index]);
    if (const auto number = FindNumber(data, tags))
      for (const auto& tag : tags)
        if (tag.number == *number) objects.push_back(tag);
  }

  std::set<std::size_t> contradictory;
  for (const auto& object : objects) {
    const auto stored = ReadRevolution(data, object.end);
    if (!stored) continue;
    const auto* owner = FindOwner(owners, object.begin);
    if (owner == nullptr) {
      ++result.without_feature;
      continue;
    }
    auto revolution = stored->revolution;
    revolution.is_reversed =
        FindDirection(data, declarations, classes, owner->begin, object.begin);
    auto& known = result.features[owner->feature_index];
    if (known && *known != revolution)
      contradictory.insert(owner->feature_index);
    known = revolution;
  }
  for (const std::size_t feature : contradictory)
    result.features[feature].reset();
  return result;
}

}  // namespace openswfeat::internal
