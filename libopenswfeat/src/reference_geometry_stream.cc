// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "reference_geometry_stream.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "face_reader.h"
#include "object_stream.h"

// Behind the name of a plane or an axis are other fields and then:
//
//   three f64 for the size that is shown, u32 up to 5, 10 zeros or 6 in
//   older files, an object with the geometry
//
// The class of the object depends on how the user has made the plane or axis,
// but all of them begin in the same way. Those of planes:
//
//   three f64 origin, three f64 normal, u8 one if a rotation follows, then 9
//   f64 rotation, three f64 translation, f64 scale
//
// A point p of the part is p * R + t in the plane, with rows as vectors. The
// columns of R are the axes of the plane, and the origin becomes zero. Those of
// axes:
//
//   three f64 start, three f64 end, f64 distance to the start against the
//   direction, f64 distance to the end, three f64 direction, three f64 origin
//
// The distances are those from the origin.

namespace openswfeat::internal {
namespace {

using Vector = std::array<double, 3>;

constexpr double kMaxCoordinate = 1e4;  // metres
constexpr double kMaxDeviation = 1e-9;

Vector ReadVector(Cursor& in) { return {in.F64(), in.F64(), in.F64()}; }

double Dot(const Vector& a, const Vector& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// The comparisons in these functions fail for values that are not numbers.
bool IsNear(double a, double b) { return std::abs(a - b) <= kMaxDeviation; }

bool IsNear(const Vector& a, const Vector& b) {
  return IsNear(a[0], b[0]) && IsNear(a[1], b[1]) && IsNear(a[2], b[2]);
}

bool IsPoint(const Vector& point) {
  return std::ranges::all_of(
      point, [](double value) { return std::abs(value) <= kMaxCoordinate; });
}

bool IsUnit(const Vector& vector) { return IsNear(Dot(vector, vector), 1.0); }

std::optional<ReferencePlane> ReadPlane(Cursor in) {
  const Vector origin = ReadVector(in), normal = ReadVector(in);
  const uint8_t has_rotation = in.U8();
  if (!in.ok() || has_rotation > 1) return std::nullopt;
  std::array<Vector, 3> axes = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
  if (has_rotation == 1)
    for (std::size_t row = 0; row < 3; ++row)
      for (auto& axis : axes) axis[row] = in.F64();
  const Vector translation = ReadVector(in);
  const double scale = in.F64();
  const auto& [x, y, z] = axes;
  if (!in.ok() || !IsNear(scale, 1.0) || !IsPoint(origin) || !IsUnit(x) ||
      !IsUnit(y) || !IsUnit(z) || !IsNear(Dot(x, y), 0) ||
      !IsNear(Dot(x, z), 0) || !IsNear(Dot(y, z), 0) || !IsNear(normal, z) ||
      !IsNear(translation, {-Dot(origin, x), -Dot(origin, y), -Dot(origin, z)}))
    return std::nullopt;
  return ReferencePlane{{origin[0], origin[1], origin[2]},
                        {normal[0], normal[1], normal[2]},
                        {x[0], x[1], x[2]}};
}

std::optional<ReferenceAxis> ReadAxis(Cursor in) {
  const Vector start = ReadVector(in), end = ReadVector(in);
  const double to_start = in.F64(), to_end = in.F64();
  const Vector direction = ReadVector(in), origin = ReadVector(in);
  if (!in.ok() || !IsPoint(start) || !IsPoint(end) || !IsPoint(origin) ||
      !IsUnit(direction))
    return std::nullopt;
  const auto along = [&](double distance) -> Vector {
    return {origin[0] + distance * direction[0],
            origin[1] + distance * direction[1],
            origin[2] + distance * direction[2]};
  };
  if (!IsNear(start, along(-to_start)) || !IsNear(end, along(to_end)) ||
      IsNear(start, end))
    return std::nullopt;
  return ReferenceAxis{{origin[0], origin[1], origin[2]},
                       {direction[0], direction[1], direction[2]}};
}

// Goes behind the tag of the object with the geometry.
bool SkipToGeometry(Cursor& in, std::span<const uint8_t> data) {
  constexpr uint32_t kMaxKind = 5;
  constexpr std::size_t kZeros = 6, kMoreZeros = 4;
  if (in.U32() > kMaxKind) return false;
  in.Zeros(kZeros);
  Cursor newer = in;
  newer.Zeros(kMoreZeros);
  if (newer.ok()) in = newer;
  return in.ok() && SkipClass(in, data) && in.ok();
}

template <typename Geometry>
std::optional<Geometry> Find(std::span<const uint8_t> data, std::size_t begin,
                             std::size_t end,
                             std::optional<Geometry> (*read)(Cursor)) {
  data = data.first(std::min(end, data.size()));
  std::optional<Geometry> result;
  for (std::size_t at = begin; at < data.size(); ++at) {
    Cursor in(data, at);
    if (!SkipToGeometry(in, data)) continue;
    const auto geometry = read(in);
    if (!geometry) continue;
    if (result && *result != *geometry) return std::nullopt;
    result = geometry;
  }
  return result;
}

}  // namespace

std::optional<ReferencePlane> FindPlane(std::span<const uint8_t> data,
                                        std::size_t begin, std::size_t end) {
  return Find(data, begin, end, ReadPlane);
}

std::optional<ReferenceAxis> FindAxis(std::span<const uint8_t> data,
                                      std::size_t begin, std::size_t end) {
  return Find(data, begin, end, ReadAxis);
}

}  // namespace openswfeat::internal
