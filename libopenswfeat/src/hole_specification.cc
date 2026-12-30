// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "hole_specification.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <variant>

#include "object_stream.h"

// Behind the end of a hole are:
//
//   u32 one, two or more names of dimensions, u32 shape, u32 category, u32,
//   texts standard, fastener and size, five f64 parameters, text, two u32,
//   two texts, two u32, text, u32, u32 number of entries, u32 and f64 of each
//   entry, 52 bytes, text, 32 bytes, two texts, u32 one for a slot, f64 length
//   of the slot
//
// The shape tells which dimensions the profile of the hole has. They are always
// in the same order, so their names, which depend on the language, are not
// needed. The category is what the user chooses first in the hole wizard. The
// head clearance is the first parameter of a counterbore and the third one of a
// countersink.

namespace openswfeat::internal {
namespace {

// The categories that are stored.
enum class Category : uint32_t {
  kSimple = 0,
  kCounterbore = 1,
  kCountersink = 2,
  kTap = 3,
  kPipeTap = 4,
  kLegacy = 5,
  kCounterboreSlot = 7,
  kCountersinkSlot = 8,
  kSlot = 9,
};

// Dimensions that belong together, in the order in which they are stored.
enum class Part {
  kNone,
  kCounterbore,     // diameter, depth
  kNear,            // diameter, angle
  kNearAngleFirst,  // angle, diameter
  kMiddle,          // diameter, angle
  kFar,             // diameter, angle
  kThread,          // diameter, depth
  kTaperedThread,   // diameter, angle, depth
  kDrillAngle,      // angle
  kCounterdrill,    // diameter, depth, angle of the drill, angle
  kHeadClearance,   // length
};

constexpr std::size_t kMaxParts = 4;
// Legacy holes have smaller numbers, and no parameters.
constexpr uint32_t kFirstNewShape = 200;

struct Shape {
  uint32_t number = 0;
  // Of a legacy hole, or of one with the category kSimple.
  HoleType type = HoleType::kUnknown;
  // What follows behind the diameter and the depth.
  std::array<Part, kMaxParts> parts{};
};

// The numbers above 200 are in the order of swWzdHoleTypes_e, and those below
// 10 have its values. Shapes that were not seen are missing.
constexpr auto kShapes = std::to_array<Shape>({
    {0, HoleType::kSimple, {}},
    {2, HoleType::kCounterbore, {Part::kCounterbore}},
    {3, HoleType::kCountersink, {Part::kNearAngleFirst}},
    {5, HoleType::kSimple, {Part::kDrillAngle}},
    {7, HoleType::kCounterbore, {Part::kCounterbore, Part::kDrillAngle}},
    {8, HoleType::kCountersink, {Part::kNear, Part::kDrillAngle}},
    {9, HoleType::kCounterdrill, {Part::kCounterdrill}},
    {200, HoleType::kCounterbore, {Part::kCounterbore, Part::kDrillAngle}},
    {201,
     HoleType::kCounterbore,
     {Part::kCounterbore, Part::kMiddle, Part::kDrillAngle}},
    {202,
     HoleType::kCounterbore,
     {Part::kCounterbore, Part::kNear, Part::kDrillAngle}},
    {203,
     HoleType::kCounterbore,
     {Part::kCounterbore, Part::kNear, Part::kMiddle, Part::kDrillAngle}},
    {210, HoleType::kCounterbore, {Part::kCounterbore}},
    {211, HoleType::kCounterbore, {Part::kCounterbore, Part::kFar}},
    {212, HoleType::kCounterbore, {Part::kCounterbore, Part::kMiddle}},
    {213,
     HoleType::kCounterbore,
     {Part::kCounterbore, Part::kMiddle, Part::kFar}},
    {214, HoleType::kCounterbore, {Part::kCounterbore, Part::kNear}},
    {215,
     HoleType::kCounterbore,
     {Part::kCounterbore, Part::kNear, Part::kFar}},
    {216,
     HoleType::kCounterbore,
     {Part::kCounterbore, Part::kNear, Part::kMiddle}},
    {217,
     HoleType::kCounterbore,
     {Part::kCounterbore, Part::kNear, Part::kMiddle, Part::kFar}},
    {220, HoleType::kSimple, {Part::kDrillAngle}},
    {221, HoleType::kSimple, {Part::kNear, Part::kDrillAngle}},
    {223,
     HoleType::kCountersink,
     {Part::kNear, Part::kDrillAngle, Part::kHeadClearance}},
    {224, HoleType::kCountersink, {Part::kNear, Part::kDrillAngle}},
    {230, HoleType::kSimple, {}},
    {231, HoleType::kSimple, {Part::kFar}},
    {232, HoleType::kSimple, {Part::kNear}},
    {233, HoleType::kSimple, {Part::kNear, Part::kFar}},
    {234, HoleType::kCountersink, {Part::kNear}},
    {235, HoleType::kCountersink, {Part::kNear, Part::kFar}},
    {236, HoleType::kCountersink, {Part::kNear, Part::kHeadClearance}},
    {237,
     HoleType::kCountersink,
     {Part::kNear, Part::kFar, Part::kHeadClearance}},
    {240, HoleType::kTap, {Part::kThread, Part::kDrillAngle}},
    {241, HoleType::kTap, {Part::kThread, Part::kNear, Part::kDrillAngle}},
    {243, HoleType::kTap, {Part::kDrillAngle}},
    {244, HoleType::kTap, {Part::kNear, Part::kDrillAngle}},
    {254, HoleType::kTap, {}},
    {255, HoleType::kTap, {Part::kNear}},
    {256, HoleType::kTap, {Part::kFar}},
    {257, HoleType::kTap, {Part::kNear, Part::kFar}},
    {260, HoleType::kPipeTap, {Part::kTaperedThread, Part::kDrillAngle}},
    {270, HoleType::kPipeTap, {Part::kTaperedThread}},
});

// Skips a text.
//
// @return False if there is none.
bool SkipText(std::span<const uint8_t> data, Cursor& in) {
  if (!in.ok() || !HasTextAt(data, in.at())) return false;
  in.Text();
  return in.ok();
}

// Reads the length of a slot. `in` is behind the size of the fastener.
std::optional<double> ReadSlotLength(std::span<const uint8_t> data, Cursor in) {
  constexpr double kMaxLength = 1000;  // metres
  constexpr std::size_t kBeforeText = 5 * 8;
  constexpr std::size_t kTwoNumbers = 8;
  constexpr uint32_t kMaxEntries = 1000;
  constexpr std::size_t kEntrySize = 12;
  constexpr std::size_t kBehindEntries = 52;
  constexpr std::size_t kBehindText = 32;
  in.Skip(kBeforeText);
  if (!SkipText(data, in)) return {};
  in.Skip(kTwoNumbers);
  if (!SkipText(data, in) || !SkipText(data, in)) return {};
  in.Skip(kTwoNumbers);
  if (!SkipText(data, in)) return {};
  in.U32();
  const uint32_t entries = in.U32();
  if (!in.ok() || entries > kMaxEntries) return {};
  in.Skip(entries * kEntrySize + kBehindEntries);
  if (!SkipText(data, in)) return {};
  in.Skip(kBehindText);
  if (!SkipText(data, in) || !SkipText(data, in)) return {};
  const bool is_slot = in.U32() == 1;
  const double length = in.F64();
  if (!in.ok() || !is_slot || !(length > 0) || !(length < kMaxLength))
    return {};
  return length;
}

const Shape* FindShape(uint32_t number) {
  const auto found = std::ranges::find(kShapes, number, &Shape::number);
  return found == kShapes.end() ? nullptr : &*found;
}

bool IsSlot(HoleType type) {
  return type == HoleType::kSlot || type == HoleType::kCounterboreSlot ||
         type == HoleType::kCountersinkSlot;
}

// @return Zero if the hole has no head clearance.
double HeadClearanceOf(const HoleSpecification& specification,
                       const Shape& shape) {
  if (shape.number < kFirstNewShape) return 0;
  if (shape.type == HoleType::kCounterbore) return specification.parameters[0];
  if (shape.type == HoleType::kCountersink) return specification.parameters[2];
  return 0;
}

// Takes the dimensions one after the other.
class DimensionCursor {
 public:
  explicit DimensionCursor(std::span<const Dimension> dimensions)
      : dimensions_(dimensions) {}
  bool ok() const { return ok_; }

  double TakeLength() {
    const auto* length = Take<Length>();
    return length == nullptr ? 0 : length->metres;
  }
  double TakeAngle() {
    const auto* angle = Take<Angle>();
    return angle == nullptr ? 0 : angle->radians;
  }
  Countersink TakeCountersink() {
    const double diameter = TakeLength();
    return {diameter, TakeAngle()};
  }

 private:
  template <typename Value>
  const Value* Take() {
    const auto* value = at_ < dimensions_.size()
                            ? std::get_if<Value>(&dimensions_[at_++].value)
                            : nullptr;
    if (value == nullptr) ok_ = false;
    return value;
  }

  std::span<const Dimension> dimensions_;
  std::size_t at_ = 0;
  bool ok_ = true;
};

void TakePart(Part part, DimensionCursor& in, HoleDimensions& hole) {
  switch (part) {
    case Part::kNone:
      return;
    case Part::kCounterbore: {
      const double diameter = in.TakeLength();
      hole.counterbore = {diameter, in.TakeLength()};
      return;
    }
    case Part::kNear:
      hole.near_countersink = in.TakeCountersink();
      return;
    case Part::kNearAngleFirst: {
      const double angle = in.TakeAngle();
      hole.near_countersink = {in.TakeLength(), angle};
      return;
    }
    case Part::kMiddle:
      hole.middle_countersink = in.TakeCountersink();
      return;
    case Part::kFar:
      hole.far_countersink = in.TakeCountersink();
      return;
    case Part::kThread: {
      const double diameter = in.TakeLength();
      hole.thread = {diameter, in.TakeLength(), std::nullopt};
      return;
    }
    case Part::kTaperedThread: {
      const double diameter = in.TakeLength();
      const double angle = in.TakeAngle();
      hole.thread = {diameter, in.TakeLength(), angle};
      return;
    }
    case Part::kDrillAngle:
      hole.drill_angle = in.TakeAngle();
      return;
    case Part::kCounterdrill: {
      const double diameter = in.TakeLength();
      const double depth = in.TakeLength();
      hole.drill_angle = in.TakeAngle();
      hole.counterdrill = {diameter, depth, in.TakeAngle()};
      return;
    }
    case Part::kHeadClearance:
      hole.head_clearance = {in.TakeLength(), false};
      return;
  }
}

}  // namespace

std::optional<HoleSpecification> ReadHoleSpecification(
    std::span<const uint8_t> data, std::size_t at) {
  constexpr uint32_t kMaxNumber = 1000;
  Cursor in(data, at);
  if (in.U32() != 1 || !HasTextAt(data, in.at())) return {};
  HoleSpecification result;
  result.diameter_name = in.Text();
  if (!HasTextAt(data, in.at())) return {};
  result.depth_name = in.Text();
  while (SkipText(data, in)) {
  }
  result.shape = in.U32();
  result.category = in.U32();
  if (in.U32() > kMaxNumber) return {};
  for (auto* text : {&result.standard, &result.fastener, &result.size}) {
    if (!in.ok() || !HasTextAt(data, in.at())) return {};
    *text = in.Text();
  }
  const Cursor behind_size = in;
  for (double& parameter : result.parameters) {
    parameter = in.F64();
    if (!in.ok() || !std::isfinite(parameter)) return {};
  }
  result.slot_length = ReadSlotLength(data, behind_size);
  return result;
}

HoleType ToHoleType(const HoleSpecification& specification) {
  const auto* shape = FindShape(specification.shape);
  if (shape == nullptr) return HoleType::kUnknown;
  const auto only = [shape](HoleType shape_type, HoleType type) {
    return shape->type == shape_type ? type : HoleType::kUnknown;
  };
  switch (static_cast<Category>(specification.category)) {
    case Category::kSimple:
      return only(HoleType::kSimple, HoleType::kSimple);
    case Category::kCounterbore:
      return only(HoleType::kCounterbore, HoleType::kCounterbore);
    case Category::kCountersink:
      return only(HoleType::kCountersink, HoleType::kCountersink);
    case Category::kTap:
      // Without a thread it has the shape of a simple hole.
      return shape->type == HoleType::kSimple
                 ? HoleType::kTap
                 : only(HoleType::kTap, HoleType::kTap);
    case Category::kPipeTap:
      return only(HoleType::kPipeTap, HoleType::kPipeTap);
    case Category::kLegacy:
      return shape->type;
    case Category::kCounterboreSlot:
      return only(HoleType::kCounterbore, HoleType::kCounterboreSlot);
    case Category::kCountersinkSlot:
      return only(HoleType::kCountersink, HoleType::kCountersinkSlot);
    case Category::kSlot:
      return only(HoleType::kSimple, HoleType::kSlot);
  }
  return HoleType::kUnknown;
}

std::optional<HoleDimensions> ToHoleDimensions(
    const HoleSpecification& specification, EndCondition end,
    std::span<const Dimension> dimensions) {
  constexpr std::size_t kNamed = 2;
  const auto type = ToHoleType(specification);
  const auto* shape = FindShape(specification.shape);
  if (type == HoleType::kUnknown || shape == nullptr ||
      dimensions.size() < kNamed ||
      dimensions[0].name != specification.diameter_name ||
      dimensions[1].name != specification.depth_name)
    return {};
  DimensionCursor in(dimensions);
  HoleDimensions hole;
  hole.diameter = in.TakeLength();
  // A hole that is not blind has the depth that SolidWorks calculated last.
  const double depth = in.TakeLength();
  if (end == EndCondition::kBlind) hole.depth = depth;
  for (const Part part : shape->parts) TakePart(part, in, hole);
  if (!in.ok()) return {};
  if (const double clearance = HeadClearanceOf(specification, *shape);
      !hole.head_clearance && clearance > 0)
    hole.head_clearance = {clearance, true};
  if (IsSlot(type)) {
    if (!specification.slot_length) return {};
    hole.slot_length = specification.slot_length;
  }
  return hole;
}

}  // namespace openswfeat::internal

namespace openswfeat {

const char* ToString(HoleType type) noexcept {
  switch (type) {
    case HoleType::kUnknown:
      return "unknown";
    case HoleType::kSimple:
      return "simple";
    case HoleType::kCounterbore:
      return "counterbore";
    case HoleType::kCountersink:
      return "countersink";
    case HoleType::kCounterdrill:
      return "counterdrill";
    case HoleType::kTap:
      return "tap";
    case HoleType::kPipeTap:
      return "pipe tap";
    case HoleType::kCounterboreSlot:
      return "counterbore slot";
    case HoleType::kCountersinkSlot:
      return "countersink slot";
    case HoleType::kSlot:
      return "slot";
  }
  return "unknown";
}

}  // namespace openswfeat
