// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "coordinate_system_stream.h"

#include <array>
#include <cmath>
#include <string_view>
#include <vector>

#include "face_reader.h"
#include "object_stream.h"

// Behind the origin of a coordinate system and other fields are:
//
//   object for the point of the origin or none, which ends with the origin,
//   u16 and u16 for two axes: 1 is x, 2 is y and 3 is z,
//   an object for the direction of each of both or none, first x, then y, then
//   z,
//   three u8 0xff if x, y and z are reversed, or zero. Older files have one in
//   place of 0xff,
//   three f64 origin, u32 one if it is moved by numbers,
//   u32 one if it is turned by numbers, three f64 angles,
//   often 4 bytes that belong to the next feature
//
// An object for a direction begins with its tag, a u16 one and the tag of
// another object, and ends with three f64 for the direction. The size of the
// fields between them differs.
//
// The directions do not have to be perpendicular. This was compared with the
// API of SolidWorks 2025:
//
//   x and y: y is kept and x is made perpendicular to it
//   y and z: z is kept and y is made perpendicular to it
//   x and z: x is kept and z is made perpendicular to it
//   only x or only z: it is kept, and the y axis of the part is made
//   perpendicular to it
//
// The third axis follows from the other two. That it is reversed has no effect.
// Older files, with one for a reversed axis, use the directions before they are
// reversed. So their axes can be left-handed. This was compared with the axes
// in Contents/DisplayLists of files with two directions.
//
// Older files can also have z in front of x. What this means is not known: The
// axes that SolidWorks stored for one of them are not perpendicular.

namespace openswfeat::internal {
namespace {

constexpr std::size_t kVectorSize = 3 * sizeof(double);
constexpr std::size_t kFlagsSize = 3;
constexpr std::size_t kNoObjectSize = 2;
constexpr std::size_t kClosingSize =
    kFlagsSize + 2 * kVectorSize + 2 * sizeof(uint32_t);
/// What can belong to the next feature.
constexpr std::size_t kNextFeatureSize = 4;

enum Axis : std::size_t { kX, kY, kZ };

using Axes = std::array<Vector, 3>;

/// The fields behind the directions.
struct Closing {
  std::array<bool, 3> is_reversed{};
  /// Whether an axis is reversed as in older files.
  bool is_older = false;
  bool is_turned = false;
  Vector angles{};
  bool operator==(const Closing&) const = default;
};

/// Each can be absent.
struct Directions {
  std::optional<Vector> first;
  std::optional<Vector> second;
};

std::optional<Closing> ReadClosing(Cursor in, const Vector& origin) {
  constexpr uint8_t kReversed = 0xff, kReversedInOlderFiles = 1;
  Closing result;
  for (bool& is_reversed : result.is_reversed) {
    const uint8_t flag = in.U8();
    if (flag != 0 && flag != kReversed && flag != kReversedInOlderFiles)
      return std::nullopt;
    is_reversed = flag != 0;
    if (flag == kReversedInOlderFiles) result.is_older = true;
  }
  if (ReadVector(in) != origin) return std::nullopt;
  const uint32_t is_moved = in.U32(), is_turned = in.U32();
  result.angles = ReadVector(in);
  if (!in.ok() || is_moved > 1 || is_turned > 1) return std::nullopt;
  result.is_turned = is_turned == 1;
  return result;
}

// Whether the object for a direction can begin here.
bool IsDirectionObject(std::span<const uint8_t> data, std::size_t at) {
  constexpr std::string_view kNameEnd = "CSysAxisData_c";
  Cursor in(data, at);
  if (Cursor declared = in; declared.U16() == kNewClass) {
    declared.Skip(2);
    if (!declared.Characters(declared.U16()).ends_with(kNameEnd)) return false;
  }
  return SkipClass(in, data) && in.U16() == 1 && SkipClass(in, data) && in.ok();
}

bool IsNoObject(std::span<const uint8_t> data, std::size_t at) {
  Cursor in(data, at);
  in.Zeros(kNoObjectSize);
  return in.ok();
}

// Reads the direction at the end of an object.
std::optional<Vector> ReadDirectionBefore(std::span<const uint8_t> data,
                                          std::size_t end) {
  if (end < kVectorSize) return std::nullopt;
  Cursor in(data, end - kVectorSize);
  const Vector direction = ReadVector(in);
  if (!in.ok() || !IsUnit(direction)) return std::nullopt;
  return direction;
}

// Reads both objects for directions. Nothing unless this is possible in exactly
// one way.
std::optional<Directions> ReadDirections(std::span<const uint8_t> data,
                                         std::size_t begin, std::size_t end) {
  if (IsNoObject(data, begin)) {
    const std::size_t second = begin + kNoObjectSize;
    if (second + kNoObjectSize == end && IsNoObject(data, second))
      return Directions{};
    if (!IsDirectionObject(data, second)) return std::nullopt;
    const auto direction = ReadDirectionBefore(data, end);
    if (!direction) return std::nullopt;
    return Directions{std::nullopt, direction};
  }
  if (!IsDirectionObject(data, begin)) return std::nullopt;
  std::vector<Directions> possible;
  if (end >= begin + kNoObjectSize && IsNoObject(data, end - kNoObjectSize))
    if (const auto first = ReadDirectionBefore(data, end - kNoObjectSize))
      possible.push_back({first, std::nullopt});
  if (const auto second = ReadDirectionBefore(data, end))
    for (std::size_t at = begin + kVectorSize; at + kVectorSize < end; ++at)
      if (const auto first = ReadDirectionBefore(data, at);
          first && IsDirectionObject(data, at))
        possible.push_back({first, second});
  if (possible.size() != 1) return std::nullopt;
  return possible.front();
}

// The part of a vector that is perpendicular to a direction, with the length
// one. Nothing if both are parallel.
std::optional<Vector> MakePerpendicular(const Vector& vector,
                                        const Vector& direction) {
  constexpr double kMinLength = 1e-6;
  const double along = Dot(vector, direction);
  Vector result{};
  for (std::size_t i = 0; i < result.size(); ++i)
    result[i] = vector[i] - along * direction[i];
  const double length = std::sqrt(Dot(result, result));
  if (!(length > kMinLength)) return std::nullopt;
  for (double& value : result) value /= length;
  return result;
}

Axes TurnedAxes(const Vector& angles) {
  const auto& [x, y, z] = angles;
  const double cos_x = std::cos(x), sin_x = std::sin(x);
  const double cos_y = std::cos(y), sin_y = std::sin(y);
  const double cos_z = std::cos(z), sin_z = std::sin(z);
  // The turns around x, y and z after each other, each around the new axis.
  return {{{cos_y * cos_z, cos_x * sin_z + sin_x * sin_y * cos_z,
            sin_x * sin_z - cos_x * sin_y * cos_z},
           {-cos_y * sin_z, cos_x * cos_z - sin_x * sin_y * sin_z,
            sin_x * cos_z + cos_x * sin_y * sin_z},
           {sin_y, -sin_x * cos_y, cos_x * cos_y}}};
}

Vector Reversed(Vector vector, bool is_reversed) {
  if (is_reversed)
    for (double& value : vector) value = -value;
  return vector;
}

std::size_t ThirdAxis(Axis first, Axis second) {
  return kX + kY + kZ - first - second;
}

// Sets the third axis from the other two.
Axes CompleteAxes(Axis kept, const Vector& kept_direction, Axis other,
                  const Vector& other_direction) {
  Axes axes{};
  axes[kept] = kept_direction;
  axes[other] = other_direction;
  const std::size_t third = ThirdAxis(kept, other);
  axes[third] = Cross(axes[(third + 1) % 3], axes[(third + 2) % 3]);
  return axes;
}

/// The two axes in the order in which they are stored.
struct AxisPair {
  uint32_t first = 0;
  uint32_t second = 0;
  bool operator==(const AxisPair&) const = default;
};

std::optional<Axes> FindAxes(const AxisPair& pair, const Directions& directions,
                             const Closing& closing) {
  const auto& is_reversed = closing.is_reversed;
  if (!directions.first && !directions.second) {
    if (is_reversed != std::array<bool, 3>{}) return std::nullopt;
    return TurnedAxes(closing.is_turned ? closing.angles : Vector{});
  }
  if (closing.is_turned) return std::nullopt;
  const bool has_both = directions.first && directions.second;
  if (closing.is_older && !has_both) return std::nullopt;
  Axis kept = kX, other = kY;
  Vector kept_direction{}, other_direction = {0, 1, 0};
  if (has_both) {
    kept_direction = *directions.second;
    other_direction = *directions.first;
    if (pair == AxisPair{1, 2}) {
      kept = kY;
      other = kX;
    } else if (pair == AxisPair{2, 3}) {
      kept = kZ;
    } else if (pair == AxisPair{1, 3}) {
      other = kZ;
      std::swap(kept_direction, other_direction);
    } else {
      return std::nullopt;
    }
  } else if (directions.first && pair == AxisPair{2, 1}) {
    // It is not known what a reversed y axis means here.
    if (is_reversed[kY]) return std::nullopt;
    kept_direction = *directions.first;
  } else if (directions.second && pair == AxisPair{2, 3}) {
    kept = kZ;
    kept_direction = *directions.second;
  } else {
    return std::nullopt;
  }
  const auto perpendicular = MakePerpendicular(other_direction, kept_direction);
  if (!perpendicular) return std::nullopt;
  const Vector reversed_kept = Reversed(kept_direction, is_reversed[kept]);
  const Vector reversed_other = Reversed(*perpendicular, is_reversed[other]);
  Axes axes = CompleteAxes(kept, reversed_kept, other, reversed_other);
  if (closing.is_older) {
    const std::size_t third = ThirdAxis(kept, other);
    axes[third] =
        CompleteAxes(kept, kept_direction, other, *perpendicular)[third];
  }
  return axes;
}

// Reads what follows the object for the origin.
std::optional<Axes> ReadAxes(std::span<const uint8_t> data, std::size_t at,
                             const Vector& origin) {
  constexpr uint32_t kAxisCount = 3;
  Cursor in(data, at);
  const AxisPair pair{in.U16(), in.U16()};
  if (!in.ok() || pair.first == 0 || pair.first > kAxisCount ||
      pair.second == 0 || pair.second > kAxisCount || pair.first == pair.second)
    return std::nullopt;
  std::optional<Axes> result;
  for (const std::size_t behind : {std::size_t{0}, kNextFeatureSize}) {
    if (data.size() < in.at() + 2 * kNoObjectSize + kClosingSize + behind)
      continue;
    const std::size_t end = data.size() - behind - kClosingSize;
    const auto closing = ReadClosing(Cursor(data, end), origin);
    if (!closing) continue;
    const auto directions = ReadDirections(data, in.at(), end);
    if (!directions) continue;
    const auto axes = FindAxes(pair, *directions, *closing);
    if (!axes || (result && result != axes)) return std::nullopt;
    result = axes;
  }
  return result;
}

}  // namespace

std::optional<CoordinateSystem> ReadCoordinateSystem(
    std::span<const uint8_t> data, std::size_t at, const Vector& origin) {
  std::optional<Axes> axes;
  if (IsNoObject(data, at)) {
    axes = ReadAxes(data, at + kNoObjectSize, origin);
  } else {
    Cursor in(data, at);
    if (!SkipClass(in, data)) return std::nullopt;
    for (; !in.AtEnd(); in.Skip(1)) {
      Cursor end = in;
      if (ReadVector(end) != origin || !end.ok()) continue;
      const auto found = ReadAxes(data, end.at(), origin);
      if (!found) continue;
      if (axes && axes != found) return std::nullopt;
      axes = found;
    }
  }
  if (!axes) return std::nullopt;
  const auto& [x, y, z] = *axes;
  return CoordinateSystem{ToPoint(origin), ToDirection(x), ToDirection(y),
                          ToDirection(z)};
}

}  // namespace openswfeat::internal
