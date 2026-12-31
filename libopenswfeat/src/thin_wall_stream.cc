// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "thin_wall_stream.h"

#include <algorithm>
#include <array>
#include <variant>

#include "object_search.h"
#include "object_stream.h"

// A thin extrusion or revolution stores its wall in one object:
//
//   object moThinSpec_c, two objects that show the thicknesses,
//   u32 one if it has caps, f64 thickness of the caps, f64, u32 type of the
//   wall, u32 one for a revolution, object that shows a radius or none
//
// The size of the objects in front of the fields differs. So the fields are
// found by the object behind them. If there is none, eight zeros follow, and
// the feature ends.
//
// An object that shows a dimension begins with:
//
//   tag, 16 bytes, u16 0xffff, u16 zero, u8 one or three, u32 0xffffffff

namespace openswfeat::internal {
namespace {

constexpr std::size_t kFieldsSize = 28;

// Skips the tag of an object that is not stored already.
bool SkipObjectTag(Cursor& in) {
  constexpr std::size_t kMaxName = 64;
  Cursor declared = in;
  if (declared.U16() == kNewClass) {
    declared.Skip(2);
    const std::size_t size = declared.U16();
    if (size > kMaxName) return false;
    declared.Skip(size);
    in = declared;
    return in.ok();
  }
  return ReadClassTag(in).has_value();
}

// Fails if the fields do not fit.
std::optional<ThinWall> ReadFields(std::span<const uint8_t> data,
                                   std::size_t at) {
  constexpr double kMinThickness = 1e-9, kMaxThickness = 10;  // metres
  Cursor in(data, at);
  const uint32_t has_caps = in.U32();
  const double cap_thickness = in.F64();
  in.Skip(sizeof(double));
  const uint32_t type = in.U32();
  const uint32_t is_revolution = in.U32();
  // Files store a thickness even if there are no caps.
  if (!in.ok() || has_caps > 1 || is_revolution > 1 ||
      !(cap_thickness >= kMinThickness && cap_thickness <= kMaxThickness))
    return std::nullopt;
  ThinWall result;
  const auto wall_type = ToWallType(type);
  if (!wall_type) return std::nullopt;
  result.type = *wall_type;
  if (has_caps == 1) result.cap_thickness = cap_thickness;
  return result;
}

// Whether nothing but the end of the feature is behind the fields.
bool IsLast(std::span<const uint8_t> data, std::size_t at, std::size_t end) {
  constexpr std::size_t kZeros = 10;
  Cursor in(data, at);
  in.Zeros(kZeros);
  return in.ok() && in.at() == end;
}

// Finds the objects for walls. A dimension follows the tag directly.
std::vector<std::size_t> FindWalls(std::span<const uint8_t> data,
                                   const StreamClasses& stream_classes,
                                   std::size_t begin, std::size_t end) {
  std::vector<std::size_t> result;
  const auto& declarations = stream_classes.declarations;
  const auto index = FindDeclaration(declarations, "moThinSpec_c");
  if (!index) return result;
  const auto& declaration = declarations[*index];
  if (declaration.begin >= begin && declaration.end <= end)
    result.push_back(declaration.end);
  const auto& ranges = stream_classes.numbers.ranges;
  if (ranges.empty()) return result;
  for (const auto& tag : FindTags(data, begin, end, ranges[*index]))
    if (StartsDimension(data, tag.end)) result.push_back(tag.end);
  return result;
}

}  // namespace

std::optional<WallType> ToWallType(uint32_t value) {
  switch (value) {
    case 0:
      return WallType::kOneSide;
    case 1:
      return WallType::kOtherSide;
    case 2:
      return WallType::kMidPlane;
    case 3:
      return WallType::kBothSides;
    default:
      return std::nullopt;
  }
}

bool StartsDimension(std::span<const uint8_t> data, std::size_t at) {
  constexpr std::size_t kUnknownSize = 16;
  constexpr uint8_t kOlder = 1, kNewer = 3;
  Cursor in(data, at);
  if (!SkipObjectTag(in)) return false;
  in.Skip(kUnknownSize);
  const uint32_t mark = in.U16();
  in.Zeros(2);
  const uint8_t version = in.U8();
  const uint32_t ones = in.U32();
  return in.ok() && mark == 0xffff && ones == 0xffffffff &&
         (version == kOlder || version == kNewer);
}

ThinWall ReadThinWall(std::span<const uint8_t> data,
                      const StreamClasses& stream_classes, std::size_t begin,
                      std::size_t end) {
  end = std::min(end, data.size());
  const auto walls = FindWalls(data, stream_classes, begin, end);
  if (walls.empty()) return {WallType::kNone};
  if (walls.size() > 1) return {};
  std::optional<ThinWall> result;
  for (std::size_t at = walls.front(); at + kFieldsSize < end; ++at) {
    const auto fields = ReadFields(data, at);
    const std::size_t behind = at + kFieldsSize;
    if (!fields ||
        (!StartsDimension(data, behind) && !IsLast(data, behind, end)))
      continue;
    if (result) return {};
    result = fields;
  }
  return result.value_or(ThinWall{});
}

void SetThicknesses(const std::vector<Dimension>& dimensions,
                    std::string_view first, std::string_view second,
                    ThinWall& wall) {
  if (wall.type == WallType::kUnknown || wall.type == WallType::kNone) return;
  if (const auto length = FindValue<Length>(dimensions, first))
    wall.thickness = length->metres;
  if (wall.type != WallType::kBothSides) return;
  if (const auto length = FindValue<Length>(dimensions, second))
    wall.second_thickness = length->metres;
}

}  // namespace openswfeat::internal

namespace openswfeat {

const char* ToString(WallType type) noexcept {
  switch (type) {
    case WallType::kUnknown:
      return "unknown";
    case WallType::kNone:
      return "none";
    case WallType::kOneSide:
      return "one side";
    case WallType::kOtherSide:
      return "other side";
    case WallType::kMidPlane:
      return "mid plane";
    case WallType::kBothSides:
      return "both sides";
  }
  return "invalid";
}

}  // namespace openswfeat
