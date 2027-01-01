// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_POINT_CURVE_H_
#define OPENSWFEAT_POINT_CURVE_H_

/// @file
/// @brief Curves through points with given coordinates, which are mostly from
/// a file. Lengths are in metres.
#include <optional>
#include <vector>

#include "openswfeat/extrusion.h"
#include "openswfeat/feature_id.h"

namespace openswfeat {

/// A spline through the points.
struct PointCurve {
  /// In the order of the curve. There are at least two.
  std::vector<Point> points;
  /// The coordinate system that the points are in, which is always one of the
  /// features of the part. Without one, they are in the coordinates of the
  /// part.
  std::optional<FeatureId> coordinate_system;
  bool operator==(const PointCurve&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_POINT_CURVE_H_
