// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "reference_geometry_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string_view>
#include <utility>

#include "coordinate_system_stream.h"
#include "face_reader.h"
#include "object_stream.h"
#include "vector.h"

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
//
// Points have their position in place of the size. The fields in front of it
// are the same for all of these features, see SkipFeatureEnd.

namespace openswfeat::internal {
namespace {

// Skips the last fields that all features have:
//
//   u32 one, 6 zeros, u32, 44 zeros
bool SkipFeatureEnd(Cursor& in) {
  constexpr std::size_t kZeros = 6, kUnknown = 4, kMoreZeros = 44;
  if (in.U32() != 1) return false;
  in.Zeros(kZeros);
  in.Skip(kUnknown);
  in.Zeros(kMoreZeros);
  return in.ok();
}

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
                        {x[0], x[1], x[2]},
                        PlaneConstruction::kUnknown};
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
                       {direction[0], direction[1], direction[2]},
                       AxisConstruction::kUnknown};
}

// Goes to the object with the geometry.
bool SkipToObject(Cursor& in) {
  constexpr uint32_t kMaxKind = 5;
  constexpr std::size_t kZeros = 6, kMoreZeros = 4;
  if (in.U32() > kMaxKind) return false;
  in.Zeros(kZeros);
  Cursor newer = in;
  newer.Zeros(kMoreZeros);
  if (newer.ok()) in = newer;
  return in.ok();
}

template <typename Construction>
using ConstructionClass = std::pair<std::string_view, Construction>;

constexpr auto kPlaneClasses =
    std::to_array<ConstructionClass<PlaneConstruction>>({
        {"moDefaultRefPlnData_c", PlaneConstruction::kStandard},
        {"moFaceRefPlnData_c", PlaneConstruction::kOffset},
        {"moRefAtAngleData_c", PlaneConstruction::kAngle},
        {"moConstraintCoincLineAtAnglePlaneRefplaneData_c",
         PlaneConstruction::kAngle},
        {"moRefThreePtsData_c", PlaneConstruction::kThreePoints},
        {"moLinePtRefPlnData_c", PlaneConstruction::kLineAndPoint},
        {"moFacePtRefPlnData_c", PlaneConstruction::kParallelThroughPoint},
        {"moPerLinePtRefPlnData_c", PlaneConstruction::kPerpendicularToCurve},
        {"moConstraintCoincPlaneRefplaneData_c",
         PlaneConstruction::kCoincident},
        {"moConstraintMidPlaneRefplaneData_c", PlaneConstruction::kMidPlane},
        {"moConstraintCoincLinePerpPlaneRefplaneData_c",
         PlaneConstruction::kPerpendicularThroughLine},
        {"moConstraintCoincLineParallelPlaneRefplaneData_c",
         PlaneConstruction::kParallelThroughLine},
        {"moConstraintPrllPlnTanOneCylinderRefplaneData_c",
         PlaneConstruction::kTangentAndParallel},
        {"moConstraintPerpPlnTanOneCylinderRefplaneData_c",
         PlaneConstruction::kTangentAndPerpendicular},
        {"moConstraintTanCylAtAnglePlaneRefplaneData_c",
         PlaneConstruction::kTangentAtAngle},
    });

constexpr auto kAxisClasses =
    std::to_array<ConstructionClass<AxisConstruction>>({
        {"moLineAxisData_c", AxisConstruction::kLine},
        {"moPlaneInterAxisData_c", AxisConstruction::kTwoPlanes},
        {"moTwoPtsAxisData_c", AxisConstruction::kTwoPoints},
        {"moSurfaceAxisData_c", AxisConstruction::kRoundFace},
        {"moPlanePtAxisData_c", AxisConstruction::kPointAndPlane},
    });

constexpr auto kPointClasses =
    std::to_array<ConstructionClass<PointConstruction>>({
        {"moCenterEdgeRefPointData_c", PointConstruction::kCenterOfEdge},
        {"moFaceCenterRefPointData_c", PointConstruction::kCenterOfFace},
        {"moFaceVertexProjectionPointData_c", PointConstruction::kProjection},
        {"moFaceEdgePointData_c", PointConstruction::kIntersection},
        {"moAlongCurveRefPointData_c", PointConstruction::kAlongCurve},
    });

// The names of other classes for planes, axes and points end like this too.
bool CanHaveGeometry(std::string_view class_name) {
  return class_name.ends_with("Data_c");
}

// @param at Where an object with geometry begins.
// @return Its class, or nothing if several are possible.
std::optional<std::string_view> FindClass(std::span<const uint8_t> data,
                                          const StreamClasses& classes,
                                          std::size_t at) {
  Cursor in(data, at);
  if (Cursor declared = in; declared.U16() == kNewClass) {
    declared.Skip(2);
    return declared.Characters(declared.U16());
  }
  const auto number = ReadClassTag(in);
  const auto& ranges = classes.numbers.ranges;
  if (!number || ranges.empty()) return std::nullopt;
  std::set<std::string_view> names;
  for (std::size_t i = 0; i < ranges.size(); ++i) {
    const auto& declaration = classes.declarations[i];
    if (declaration.begin < at && *number >= ranges[i].low &&
        *number <= ranges[i].high && CanHaveGeometry(declaration.name))
      names.insert(declaration.name);
  }
  if (*number < classes.numbers.FirstNumber())
    for (const auto& declaration : classes.earlier_declarations)
      if (CanHaveGeometry(declaration.name)) names.insert(declaration.name);
  if (names.size() != 1) return std::nullopt;
  return *names.begin();
}

template <typename Construction, std::size_t kSize>
Construction FindConstruction(
    std::span<const uint8_t> data, const StreamClasses& classes, std::size_t at,
    const std::array<ConstructionClass<Construction>, kSize>& constructions) {
  const auto name = FindClass(data, classes, at);
  if (!name) return Construction::kUnknown;
  const auto known = std::ranges::find(constructions, *name,
                                       &ConstructionClass<Construction>::first);
  return known == constructions.end() ? Construction::kUnknown : known->second;
}

// Calls `read` with each position. Its results must agree.
template <typename Read>
auto Find(std::size_t begin, std::size_t end, const Read& read) {
  decltype(read(begin)) result;
  for (std::size_t at = begin; at < end; ++at) {
    const auto geometry = read(at);
    if (!geometry) continue;
    if (result && *result != *geometry) return decltype(result){};
    result = geometry;
  }
  return result;
}

}  // namespace

std::optional<ReferencePlane> ReferenceGeometryReader::FindPlane(
    std::size_t begin, std::size_t end) const {
  const auto data = data_.first(std::min(end, data_.size()));
  return Find(begin, data.size(),
              [&](std::size_t at) -> std::optional<ReferencePlane> {
                Cursor in(data, at);
                if (!SkipToObject(in)) return std::nullopt;
                const std::size_t object = in.at();
                if (!SkipClass(in, data)) return std::nullopt;
                auto plane = ReadPlane(in);
                if (plane)
                  plane->construction =
                      FindConstruction(data, classes_, object, kPlaneClasses);
                return plane;
              });
}

std::optional<ReferenceAxis> ReferenceGeometryReader::FindAxis(
    std::size_t begin, std::size_t end) const {
  const auto data = data_.first(std::min(end, data_.size()));
  return Find(begin, data.size(),
              [&](std::size_t at) -> std::optional<ReferenceAxis> {
                Cursor in(data, at);
                if (!SkipToObject(in)) return std::nullopt;
                const std::size_t object = in.at();
                if (!SkipClass(in, data)) return std::nullopt;
                auto axis = ReadAxis(in);
                if (axis)
                  axis->construction =
                      FindConstruction(data, classes_, object, kAxisClasses);
                return axis;
              });
}

std::optional<ReferencePoint> ReferenceGeometryReader::FindPoint(
    std::size_t begin, std::size_t end) const {
  const auto data = data_.first(std::min(end, data_.size()));
  return Find(begin, data.size(),
              [&](std::size_t at) -> std::optional<ReferencePoint> {
                Cursor in(data, at);
                if (!SkipFeatureEnd(in)) return std::nullopt;
                const Vector position = ReadVector(in);
                if (!IsPoint(position) || !SkipToObject(in))
                  return std::nullopt;
                const std::size_t object = in.at();
                if (!SkipClass(in, data)) return std::nullopt;
                return ReferencePoint{
                    ToPoint(position),
                    FindConstruction(data, classes_, object, kPointClasses)};
              });
}

std::optional<CoordinateSystem> ReferenceGeometryReader::FindCoordinateSystem(
    std::size_t begin, std::size_t end) const {
  const auto data = data_.first(std::min(end, data_.size()));
  return Find(begin, data.size(),
              [&](std::size_t at) -> std::optional<CoordinateSystem> {
                Cursor in(data, at);
                if (!SkipFeatureEnd(in)) return std::nullopt;
                const Vector origin = ReadVector(in);
                if (!IsPoint(origin) || !SkipToObject(in)) return std::nullopt;
                return ReadCoordinateSystem(data, in.at(), origin);
              });
}

}  // namespace openswfeat::internal

namespace openswfeat {

const char* ToString(PlaneConstruction construction) noexcept {
  switch (construction) {
    case PlaneConstruction::kUnknown:
      return "unknown";
    case PlaneConstruction::kStandard:
      return "standard";
    case PlaneConstruction::kOffset:
      return "offset";
    case PlaneConstruction::kAngle:
      return "angle";
    case PlaneConstruction::kThreePoints:
      return "three points";
    case PlaneConstruction::kLineAndPoint:
      return "line and point";
    case PlaneConstruction::kParallelThroughPoint:
      return "parallel through point";
    case PlaneConstruction::kPerpendicularToCurve:
      return "perpendicular to curve";
    case PlaneConstruction::kCoincident:
      return "coincident";
    case PlaneConstruction::kMidPlane:
      return "mid plane";
    case PlaneConstruction::kPerpendicularThroughLine:
      return "perpendicular through line";
    case PlaneConstruction::kParallelThroughLine:
      return "parallel through line";
    case PlaneConstruction::kTangentAndParallel:
      return "tangent and parallel";
    case PlaneConstruction::kTangentAndPerpendicular:
      return "tangent and perpendicular";
    case PlaneConstruction::kTangentAtAngle:
      return "tangent at angle";
  }
  return "unknown";
}

const char* ToString(AxisConstruction construction) noexcept {
  switch (construction) {
    case AxisConstruction::kUnknown:
      return "unknown";
    case AxisConstruction::kLine:
      return "line";
    case AxisConstruction::kTwoPlanes:
      return "two planes";
    case AxisConstruction::kTwoPoints:
      return "two points";
    case AxisConstruction::kRoundFace:
      return "round face";
    case AxisConstruction::kPointAndPlane:
      return "point and plane";
  }
  return "unknown";
}

const char* ToString(PointConstruction construction) noexcept {
  switch (construction) {
    case PointConstruction::kUnknown:
      return "unknown";
    case PointConstruction::kCenterOfEdge:
      return "center of edge";
    case PointConstruction::kCenterOfFace:
      return "center of face";
    case PointConstruction::kProjection:
      return "projection";
    case PointConstruction::kIntersection:
      return "intersection";
    case PointConstruction::kAlongCurve:
      return "along curve";
  }
  return "unknown";
}

}  // namespace openswfeat
