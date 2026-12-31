// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "sweep_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

#include "object_stream.h"
#include "thin_wall_stream.h"

// The options are behind the last reference of the feature, which ends with
// three times the i32 -12345. The size of the fields between them differs, so
// that the options are found by their own fields.
//
// Sweep:
//
//   u8 propagates along tangent edges, u8 aligns with end faces,
//   u32 orientation, f64 one, u8 keeps tangency, u8 advanced smoothing,
//   u32 tangency at the start, u32 at the end, 4 zeros, u32,
//   u8 two if smooth faces are not merged, u8 thin, two f64,
//   u32 type of the wall, u32 merges the result, u32 direction,
//   f64 twist angle, f64, 4 zeros, u8 twist reversed, u8 minimum twist,
//   u32 circular profile, f64 its diameter, object for a direction or none,
//   2 bytes, u8 no path alignment
//
// Loft:
//
//   4 zeros, u8 closed, u8 keeps tangency, u8 smoothing and influence,
//   f64 one, u8 tangency at the start, u8 reversed, u16 zero,
//   the same for the end, 4 zeros, u32 zero, f64 length at the start,
//   f64 at the end, u8 thin, two f64, u32 type of the wall,
//   u32 merges the result
//
// The two f64 of a wall are not its thicknesses. These are the dimensions D1
// and D2. The diameter of a circular profile is D3 and the twist angle D4.

namespace openswfeat::internal {
namespace {

constexpr double kTolerance = 1e-6;

// Finds the end of the last reference.
std::optional<std::size_t> FindReferencesEnd(std::span<const uint8_t> feature) {
  constexpr std::array<uint8_t, 12> kMark{0xc7, 0xcf, 0xff, 0xff, 0xc7, 0xcf,
                                          0xff, 0xff, 0xc7, 0xcf, 0xff, 0xff};
  const auto found = std::ranges::find_end(feature, kMark);
  if (found.empty()) return std::nullopt;
  return static_cast<std::size_t>(found.end() - feature.begin());
}

// Makes `in` fail if the value that was read from it is neither zero nor one.
bool ToFlag(Cursor& in, uint32_t value) {
  if (value > 1) in.Fail();
  return value == 1;
}

EndTangency ToEndTangency(uint32_t value) {
  switch (value) {
    case 0:
      return EndTangency::kNone;
    case 1:
      return EndTangency::kNormalToProfile;
    case 2:
      return EndTangency::kDirectionVector;
    case 3:
      return EndTangency::kAdjacentFaces;
    default:
      return EndTangency::kUnknown;
  }
}

ProfileOrientation ToOrientation(uint32_t value) {
  switch (value) {
    case 0:
      return ProfileOrientation::kFollowPath;
    case 1:
      return ProfileOrientation::kKeepNormal;
    case 2:
      return ProfileOrientation::kFollowFirstGuide;
    case 3:
      return ProfileOrientation::kFollowTwoGuides;
    case 8:
      return ProfileOrientation::kTwistAlongPath;
    case 9:
      return ProfileOrientation::kTwistKeepingNormal;
    default:
      return ProfileOrientation::kUnknown;
  }
}

SweepDirection ToDirection(uint32_t value) {
  switch (value) {
    case 0:
    case 1:
      return SweepDirection::kDefault;
    case 2:
      return SweepDirection::kFirst;
    case 3:
      return SweepDirection::kSecond;
    case 4:
      return SweepDirection::kBoth;
    default:
      return SweepDirection::kUnknown;
  }
}

bool HasTwist(ProfileOrientation orientation) {
  return orientation == ProfileOrientation::kTwistAlongPath ||
         orientation == ProfileOrientation::kTwistKeepingNormal;
}

// Reads the wall from the flag up to its type.
ThinWall ReadWall(Cursor& in) {
  const bool is_thin = ToFlag(in, in.U8());
  in.Skip(2 * sizeof(double));
  const auto type = ToWallType(in.U32());
  if (!type) in.Fail();
  if (!is_thin) return {WallType::kNone};
  return {type.value_or(WallType::kUnknown)};
}

// The value of the options, unless the dimension contradicts it.
std::optional<double> Confirm(double stored,
                              const std::optional<double>& dimension) {
  if (!std::isfinite(stored) || stored <= 0) return std::nullopt;
  if (dimension && std::abs(*dimension - stored) > kTolerance)
    return std::nullopt;
  return stored;
}

// Fails if the fields do not fit.
std::optional<Sweep> ReadSweepAt(std::span<const uint8_t> feature,
                                 std::size_t at,
                                 const std::vector<Dimension>& dimensions) {
  constexpr uint8_t kSeparateFaces = 2;
  Cursor in(feature, at);
  Sweep result;
  result.propagates_along_tangent_edges = ToFlag(in, in.U8());
  result.aligns_with_end_faces = ToFlag(in, in.U8());
  result.orientation = ToOrientation(in.U32());
  if (in.F64() != 1) return std::nullopt;
  result.keeps_tangency = ToFlag(in, in.U8());
  result.uses_advanced_smoothing = ToFlag(in, in.U8());
  result.start_tangency = ToEndTangency(in.U32());
  result.end_tangency = ToEndTangency(in.U32());
  in.Zeros(4);
  in.Skip(4);
  const uint8_t faces = in.U8();
  if (faces != 0 && faces != kSeparateFaces) return std::nullopt;
  result.merges_smooth_faces = faces == 0;
  result.wall = ReadWall(in);
  result.merges_result = ToFlag(in, in.U32());
  result.direction = ToDirection(in.U32());
  const double twist = in.F64();
  in.Skip(sizeof(double));
  in.Zeros(4);
  result.is_twist_reversed = ToFlag(in, in.U8());
  const bool has_minimum_twist = ToFlag(in, in.U8());
  result.has_circular_profile = ToFlag(in, in.U32());
  const double diameter = in.F64();
  const bool has_object = in.U16() != 0;
  in.Skip(2);
  const bool has_no_alignment = in.U8() == 1 && !has_object;
  if (!in.ok()) return std::nullopt;
  if (has_minimum_twist != has_no_alignment)
    result.path_alignment =
        has_minimum_twist ? PathAlignment::kMinimumTwist : PathAlignment::kNone;
  if (HasTwist(result.orientation)) {
    const auto angle = FindValue<Angle>(dimensions, "D4");
    result.twist_angle =
        Confirm(twist, angle ? std::optional(angle->radians) : std::nullopt);
  }
  if (result.has_circular_profile) {
    const auto length = FindValue<Length>(dimensions, "D3");
    result.circular_profile_diameter = Confirm(
        diameter, length ? std::optional(length->metres) : std::nullopt);
  }
  return result;
}

std::optional<GuideInfluence> ToInfluence(uint8_t value) {
  switch (value) {
    case 0:
      return GuideInfluence::kNextGuide;
    case 0x10:
      return GuideInfluence::kNextSharp;
    case 0x20:
      return GuideInfluence::kGlobal;
    case 0x40:
      return GuideInfluence::kNextEdge;
    default:
      return std::nullopt;
  }
}

LoftEnd ReadLoftEnd(Cursor& in) {
  LoftEnd result;
  result.tangency = ToEndTangency(in.U8());
  result.is_reversed = ToFlag(in, in.U8());
  in.Zeros(2);
  return result;
}

// Fails if the fields do not fit.
std::optional<Loft> ReadLoftAt(std::span<const uint8_t> feature,
                               std::size_t at) {
  constexpr uint8_t kSmoothing = 1;
  constexpr double kMinLength = 1e-3, kMaxLength = 1e3;
  Cursor in(feature, at);
  in.Zeros(4);
  Loft result;
  result.is_closed = ToFlag(in, in.U8());
  result.keeps_tangency = ToFlag(in, in.U8());
  const uint8_t flags = in.U8();
  result.uses_advanced_smoothing = (flags & kSmoothing) != 0;
  const auto influence =
      ToInfluence(static_cast<uint8_t>(flags & ~unsigned{kSmoothing}));
  if (!influence || in.F64() != 1) return std::nullopt;
  result.guide_influence = *influence;
  LoftEnd start = ReadLoftEnd(in), end = ReadLoftEnd(in);
  in.Zeros(4);
  // Some older files have other values, whose meaning is not known.
  const bool is_known = in.U32() == 0;
  start.length = in.F64();
  end.length = in.F64();
  const auto fits = [&](double length) {
    return std::abs(length) >= kMinLength && std::abs(length) <= kMaxLength;
  };
  if (!fits(start.length) || !fits(end.length)) return std::nullopt;
  result.wall = ReadWall(in);
  result.merges_result = ToFlag(in, in.U32());
  if (!in.ok()) return std::nullopt;
  if (is_known) {
    result.start = start;
    result.end = end;
  }
  return result;
}

bool HasThickness(const ThinWall& wall) {
  switch (wall.type) {
    case WallType::kUnknown:
      return false;
    case WallType::kNone:
      return true;
    case WallType::kBothSides:
      return wall.thickness && wall.second_thickness;
    default:
      return wall.thickness.has_value();
  }
}

// Finds the first options behind the last reference. Older files can have
// references without its end. They must have a single place with options.
//
// @param read_at Reads the options at a position, if they are there.
template <typename Options, typename Reader>
std::optional<Options> FindOptions(std::span<const uint8_t> feature,
                                   const Reader& read_at) {
  const auto begin = FindReferencesEnd(feature);
  std::optional<Options> result;
  for (std::size_t at = begin.value_or(0); at < feature.size(); ++at) {
    std::optional<Options> found = read_at(at);
    if (!found) continue;
    if (begin) return found;
    if (result) return std::nullopt;
    result = std::move(found);
  }
  return result;
}

}  // namespace

std::optional<Sweep> ReadSweepOptions(
    std::span<const uint8_t> feature,
    const std::vector<Dimension>& dimensions) {
  auto sweep = FindOptions<Sweep>(feature, [&](std::size_t at) {
    return ReadSweepAt(feature, at, dimensions);
  });
  if (sweep) SetThicknesses(dimensions, "D1", "D2", sweep->wall);
  return sweep;
}

std::optional<Loft> ReadLoftOptions(std::span<const uint8_t> feature,
                                    const std::vector<Dimension>& dimensions) {
  auto loft = FindOptions<Loft>(
      feature, [&](std::size_t at) { return ReadLoftAt(feature, at); });
  if (loft) SetThicknesses(dimensions, "D1", "D2", loft->wall);
  return loft;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const Sweep& sweep) noexcept {
  return sweep.orientation != ProfileOrientation::kUnknown &&
         (!internal::HasTwist(sweep.orientation) || sweep.twist_angle) &&
         sweep.direction != SweepDirection::kUnknown &&
         (!sweep.has_circular_profile || sweep.circular_profile_diameter) &&
         sweep.start_tangency != EndTangency::kUnknown &&
         sweep.end_tangency != EndTangency::kUnknown &&
         internal::HasThickness(sweep.wall);
}

bool IsComplete(const Loft& loft) noexcept {
  const auto is_known = [](const std::optional<LoftEnd>& end) {
    return end && end->tangency != EndTangency::kUnknown;
  };
  return is_known(loft.start) && is_known(loft.end) &&
         internal::HasThickness(loft.wall);
}

const char* ToString(EndTangency tangency) noexcept {
  switch (tangency) {
    case EndTangency::kUnknown:
      return "unknown";
    case EndTangency::kNone:
      return "none";
    case EndTangency::kNormalToProfile:
      return "normal to profile";
    case EndTangency::kDirectionVector:
      return "direction vector";
    case EndTangency::kAdjacentFaces:
      return "adjacent faces";
  }
  return "unknown";
}

const char* ToString(ProfileOrientation orientation) noexcept {
  switch (orientation) {
    case ProfileOrientation::kUnknown:
      return "unknown";
    case ProfileOrientation::kFollowPath:
      return "follow path";
    case ProfileOrientation::kKeepNormal:
      return "keep normal";
    case ProfileOrientation::kFollowFirstGuide:
      return "follow first guide";
    case ProfileOrientation::kFollowTwoGuides:
      return "follow two guides";
    case ProfileOrientation::kTwistAlongPath:
      return "twist along path";
    case ProfileOrientation::kTwistKeepingNormal:
      return "twist keeping normal";
  }
  return "unknown";
}

const char* ToString(PathAlignment alignment) noexcept {
  switch (alignment) {
    case PathAlignment::kUnknown:
      return "unknown";
    case PathAlignment::kNone:
      return "none";
    case PathAlignment::kMinimumTwist:
      return "minimum twist";
  }
  return "unknown";
}

const char* ToString(SweepDirection direction) noexcept {
  switch (direction) {
    case SweepDirection::kUnknown:
      return "unknown";
    case SweepDirection::kDefault:
      return "default";
    case SweepDirection::kFirst:
      return "first";
    case SweepDirection::kSecond:
      return "second";
    case SweepDirection::kBoth:
      return "both";
  }
  return "unknown";
}

const char* ToString(GuideInfluence influence) noexcept {
  switch (influence) {
    case GuideInfluence::kNextGuide:
      return "next guide";
    case GuideInfluence::kNextSharp:
      return "next sharp";
    case GuideInfluence::kNextEdge:
      return "next edge";
    case GuideInfluence::kGlobal:
      return "global";
  }
  return "unknown";
}

}  // namespace openswfeat
