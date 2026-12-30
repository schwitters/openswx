// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_REFERENCE_GEOMETRY_H_
#define OPENSWFEAT_REFERENCE_GEOMETRY_H_

/// @file
/// @brief Where reference planes and axes are, in the coordinates of the part.
#include "openswfeat/extrusion.h"
#include "openswfeat/sketch.h"

namespace openswfeat {

struct ReferencePlane {
  /// A point on the plane.
  Point origin;
  /// These two have the length one and are perpendicular.
  Direction normal;
  Direction x_axis;

  bool operator==(const ReferencePlane&) const = default;
};

struct ReferenceAxis {
  /// A point on the axis.
  Point origin;
  /// Has the length one.
  Direction direction;

  bool operator==(const ReferenceAxis&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_REFERENCE_GEOMETRY_H_
