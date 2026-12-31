// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "revolution_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

#include "extrusion_stream.h"
#include "object_stream.h"
#include "reference_stream.h"
#include "thin_wall_stream.h"

// A revolution stores its ends in one object:
//
//   object moRevEndSpec_c, u32 one if it has a single direction, 8 zeros,
//   u32 end condition, u32 end condition of the second direction, then
//   8 zeros, two f64 greater than zero and 8 zeros, or the object that it
//   reaches
//
// The direction is stored in front of the axis:
//
//   u32 one if it is reversed, 3 zeros, object or none, u16 zero, u32,
//   u32 one if the result is merged, object moLineRef_w
//
// The line of the axis is directly in front of the moRevEndSpec_c:
//
//   three times the i32 -12345, u32 zero, u16 version or zero, 14 zeros,
//   u32 0xffffffff in newer files, f64 start on the line, f64 end on the line,
//   three f64 origin, three f64 direction, u8 zero

namespace openswfeat::internal {
namespace {

constexpr std::size_t kEndsSize = 20;  // up to the second end condition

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

struct FieldsOfAxis {
  bool is_reversed = false;
  std::optional<bool> merges_result;
};

// Reads the fields in front of the reference to the axis.
std::optional<FieldsOfAxis> ReadFieldsOfAxis(std::span<const uint8_t> data,
                                             std::size_t axis_at) {
  constexpr std::size_t kZerosBefore = 16, kFieldsSize = 19;
  constexpr std::array<uint8_t, 5> kTextBefore{0xff, 0xfe, 0xff, 0, 0};
  constexpr uint32_t kMaxType = 32, kMaxFlag = 3;
  if (axis_at < kZerosBefore + kFieldsSize) return {};
  const std::size_t at = axis_at - kFieldsSize;
  // In older files, an empty text can be in front of the fields.
  const bool has_text = std::ranges::equal(
      data.subspan(at - kTextBefore.size(), kTextBefore.size()), kTextBefore);
  Cursor in(data, has_text ? at : at - kZerosBefore);
  if (!has_text) in.Zeros(kZerosBefore);
  const uint32_t reversed = in.U32();
  in.Zeros(3);
  const uint32_t tag = in.U16();
  in.Zeros(2);
  const uint32_t type = in.U32(), merges_result = in.U32();
  if (!in.ok() || reversed > 1 || (tag != 0 && tag <= kClassFlag) ||
      tag == kNewClass || type > kMaxType || merges_result > kMaxFlag)
    return {};
  FieldsOfAxis result{reversed == 1, std::nullopt};
  if (merges_result <= 1) result.merges_result = merges_result == 1;
  return result;
}

// Finds the fields in front of the axis of the revolution that is stored from
// `begin` to `end`.
std::optional<FieldsOfAxis> FindFieldsOfAxis(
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
  std::optional<FieldsOfAxis> result;
  for (const std::size_t axis : axes) {
    const auto fields = ReadFieldsOfAxis(data, axis);
    if (!fields) continue;
    if (result) return {};
    result = fields;
  }
  return result;
}

// Reads the line that ends in front of the moRevEndSpec_c at `end`.
std::optional<RevolutionAxis> ReadAxisLine(std::span<const uint8_t> data,
                                           std::size_t end) {
  constexpr std::size_t kLineSize = 65, kOnesSize = 4, kHeadSize = 32;
  constexpr uint32_t kOnes = 0xffffffff, kMark = 0xffffcfc7;  // i32 -12345
  constexpr double kMaxCoordinate = 1e4, kMaxDeviation = 1e-9;
  if (end < kLineSize + kOnesSize + kHeadSize) return std::nullopt;
  const std::size_t line = end - kLineSize;
  // In older files, this is a part of the zeros.
  const bool has_ones = U32At(data, line - kOnesSize) == kOnes;
  Cursor in(data, line - (has_ones ? kOnesSize : 0) - kHeadSize);
  for (int i = 0; i < 3; ++i)
    if (in.U32() != kMark) return std::nullopt;
  in.Zeros(4);
  in.Skip(2);
  in.Zeros(14);
  if (has_ones) in.Skip(kOnesSize);
  const double line_begin = in.F64(), line_end = in.F64();
  RevolutionAxis axis;
  axis.origin = {in.F64(), in.F64(), in.F64()};
  axis.direction = {in.F64(), in.F64(), in.F64()};
  in.Zeros(1);
  if (!in.ok() || !(line_begin < line_end)) return std::nullopt;
  for (const double value : {axis.origin.x, axis.origin.y, axis.origin.z})
    if (!(std::abs(value) <= kMaxCoordinate)) return std::nullopt;
  const auto& direction = axis.direction;
  const double length = std::hypot(direction.x, direction.y, direction.z);
  if (!(std::abs(length - 1.0) <= kMaxDeviation)) return std::nullopt;
  return axis;
}

// Reads the number of the feature with the line of an axis. The last reference
// in the range is the one to the axis. If it is a line of a sketch, these
// fields follow:
//
//   u16 version and u16 zero in newer files, u32 number of the sketch,
//   u32 time, u16 tag, u16 index of the line, u32 0xffffffff
std::optional<FeatureId> ReadFeatureOfAxis(std::span<const uint8_t> data,
                                           const FaceReader& faces,
                                           std::size_t begin, std::size_t end) {
  constexpr std::size_t kVersionSize = 4;
  const auto ends = FindReferenceEnds(data.first(end).subspan(begin));
  if (ends.empty()) return std::nullopt;
  for (const std::size_t skipped : {std::size_t{0}, kVersionSize}) {
    Cursor in(data.first(end), begin + ends.back());
    in.Skip(skipped);
    const uint32_t number = in.U32();
    in.Skip(8);
    if (in.U32() == 0xffffffff && in.ok()) return FeatureId{number};
  }
  const auto references = FindReferences(data, faces, begin, end);
  if (references.empty() || references.back().is_on_body ||
      !references.back().feature_number)
    return std::nullopt;
  return FeatureId{*references.back().feature_number};
}

// Finds what the revolution reaches. The reference is directly behind the ends.
//
// @param at Where the fields of the moRevEndSpec_c begin.
// @param next Where the next feature begins.
std::optional<LimitReference> FindEndReference(std::span<const uint8_t> data,
                                               const FaceReader& faces,
                                               std::size_t at, std::size_t next,
                                               EndCondition end) {
  // The tags of a reference can declare their classes.
  constexpr std::size_t kMaxTagsSize = 100;
  if (!HasReference(end)) return {};
  const auto references = FindReferences(data, faces, at + kEndsSize, next);
  if (references.empty() ||
      references.front().fields_end >
          at + kEndsSize + kMaxTagsSize + kReferenceFieldsSize)
    return {};
  return ToReference(references.front(), end);
}

// Finds the objects with the ends.
std::vector<Tag> FindEndObjects(std::span<const uint8_t> data,
                                const StreamClasses& stream_classes) {
  const auto& declarations = stream_classes.declarations;
  const auto& classes = stream_classes.numbers;
  const auto index = FindDeclaration(declarations, "moRevEndSpec_c");
  if (!index) return {};
  const auto& declaration = declarations[*index];
  std::vector<Tag> objects{{0, declaration.begin, declaration.end}};
  if (!classes.ranges.empty()) {
    const auto tags =
        FindTags(data, declaration.end, data.size(), classes.ranges[*index]);
    if (const auto number = FindNumber(data, tags))
      for (const auto& tag : tags)
        if (tag.number == *number) objects.push_back(tag);
  }
  std::erase_if(objects, [data](const Tag& object) {
    return !ReadRevolution(data, object.end);
  });
  return objects;
}

}  // namespace

std::vector<std::size_t> FindRevolutionEnds(
    std::span<const uint8_t> data, const StreamClasses& stream_classes) {
  std::vector<std::size_t> positions;
  for (const auto& object : FindEndObjects(data, stream_classes))
    positions.push_back(object.end);
  return positions;
}

RevolutionStream ReadRevolutions(std::span<const uint8_t> data,
                                 const StreamClasses& stream_classes,
                                 const FaceReader& faces,
                                 const std::vector<ObjectOwner>& owners,
                                 std::size_t feature_count) {
  const auto& declarations = stream_classes.declarations;
  const auto& classes = stream_classes.numbers;
  RevolutionStream result;
  result.features.resize(feature_count);
  std::set<std::size_t> contradictory;
  for (const auto& object : FindEndObjects(data, stream_classes)) {
    const auto stored = ReadRevolution(data, object.end);
    if (!stored) continue;
    const auto* owner = FindOwner(owners, object.begin);
    if (owner == nullptr) {
      ++result.without_feature;
      continue;
    }
    auto revolution = stored->revolution;
    const std::size_t next = FindNextFeature(data, owners, object.end);
    if (const auto fields = FindFieldsOfAxis(data, declarations, classes,
                                             owner->begin, object.begin)) {
      revolution.is_reversed = fields->is_reversed;
      revolution.merges_result = fields->merges_result;
    }
    revolution.axis = ReadAxisLine(data, object.begin);
    if (auto& axis = revolution.axis)
      axis->feature_id =
          ReadFeatureOfAxis(data, faces, owner->begin, object.begin);
    revolution.wall = ReadThinWall(data, stream_classes, object.end, next);
    revolution.end_reference =
        FindEndReference(data, faces, object.end, next, revolution.end);
    auto& known = result.features[owner->feature_index];
    if (!known) {
      known = revolution;
      continue;
    }
    if (known->end != revolution.end ||
        known->second_end != revolution.second_end ||
        known->is_reversed != revolution.is_reversed)
      contradictory.insert(owner->feature_index);
    const auto keep_same = [](auto& first, const auto& second) {
      if (first != second) first = {};
    };
    keep_same(known->end_reference, revolution.end_reference);
    keep_same(known->axis, revolution.axis);
    keep_same(known->merges_result, revolution.merges_result);
    keep_same(known->wall, revolution.wall);
  }
  for (const std::size_t feature : contradictory)
    result.features[feature].reset();
  return result;
}

void SetSizes(const std::vector<Dimension>& dimensions,
              Revolution& revolution) {
  SetThicknesses(dimensions, "D3", "D4", revolution.wall);
}

}  // namespace openswfeat::internal
