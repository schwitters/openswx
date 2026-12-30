// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_REFERENCE_GEOMETRY_H_
#define OPENSWFEAT_REFERENCE_GEOMETRY_H_

/// @file
/// @brief Reference planes, axes, points and coordinate systems, in the
/// coordinates of the part. All directions have the length one.
#include "openswfeat/extrusion.h"
#include "openswfeat/sketch.h"

namespace openswfeat {

/// How the user has made a reference plane.
enum class PlaneConstruction {
  /// Not certain, or made in a way that has not been seen yet.
  kUnknown,
  /// One of the first three planes of a part.
  kStandard,
  /// At a distance from a plane or a plane face.
  kOffset,
  /// Through a line and at an angle to a plane or a plane face.
  kAngle,
  kThreePoints,
  kLineAndPoint,
  /// Parallel to a plane or a plane face, through a point.
  kParallelThroughPoint,
  /// Perpendicular to a curve, through a point.
  kPerpendicularToCurve,
  /// On a plane or a plane face.
  kCoincident,
  /// In the middle of two planes or plane faces.
  kMidPlane,
  /// Perpendicular to a plane or a plane face, through a line.
  kPerpendicularThroughLine,
  /// Parallel to a plane or a plane face, through a line.
  kParallelThroughLine,
  /// These three touch a cylinder.
  kTangentAndParallel,
  kTangentAndPerpendicular,
  kTangentAtAngle,
};

struct ReferencePlane {
  /// A point on the plane.
  Point origin;
  Direction normal;
  /// Is perpendicular to the normal.
  Direction x_axis;
  PlaneConstruction construction = PlaneConstruction::kUnknown;

  bool operator==(const ReferencePlane&) const = default;
};

/// How the user has made a reference axis.
enum class AxisConstruction {
  /// Not certain, or made in a way that has not been seen yet.
  kUnknown,
  /// Along an edge, a line of a sketch or another axis.
  kLine,
  kTwoPlanes,
  kTwoPoints,
  /// The axis of a cylinder or cone.
  kRoundFace,
  /// Through a point and perpendicular to a plane.
  kPointAndPlane,
};

struct ReferenceAxis {
  /// A point on the axis.
  Point origin;
  Direction direction;
  AxisConstruction construction = AxisConstruction::kUnknown;

  bool operator==(const ReferenceAxis&) const = default;
};

/// How the user has made a reference point.
enum class PointConstruction {
  /// Not certain, or made in a way that has not been seen yet.
  kUnknown,
  /// The centre of a round edge.
  kCenterOfEdge,
  kCenterOfFace,
  /// A point projected onto a face.
  kProjection,
  /// Where an edge meets a face.
  kIntersection,
  kAlongCurve,
};

struct ReferencePoint {
  Point position;
  PointConstruction construction = PointConstruction::kUnknown;

  bool operator==(const ReferencePoint&) const = default;
};

/// The axes are perpendicular to each other. They are right-handed, except in
/// some older files where the user has reversed an axis.
struct CoordinateSystem {
  Point origin;
  Direction x_axis;
  Direction y_axis;
  Direction z_axis;

  bool operator==(const CoordinateSystem&) const = default;
};

[[nodiscard]] const char* ToString(PlaneConstruction construction) noexcept;
[[nodiscard]] const char* ToString(AxisConstruction construction) noexcept;
[[nodiscard]] const char* ToString(PointConstruction construction) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_REFERENCE_GEOMETRY_H_
