// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SKETCH_H_
#define OPENSWFEAT_SKETCH_H_

/// @file
/// @brief Geometry of plane sketches.

#include <optional>
#include <variant>
#include <vector>

#include "openswfeat/extrusion.h"

namespace openswfeat {

/// In metres, in the coordinates of the sketch.
struct SketchPoint {
  double x = 0.0;
  double y = 0.0;

  bool operator==(const SketchPoint&) const = default;
};

struct SketchLine {
  SketchPoint start;
  SketchPoint end;

  bool operator==(const SketchLine&) const = default;
};

struct SketchCircle {
  SketchPoint center;
  double radius = 0.0;

  bool operator==(const SketchCircle&) const = default;
};

struct SketchArc {
  SketchPoint center;
  SketchPoint start;
  SketchPoint end;
  /// From the start to the end, seen from the side to which the normal of the
  /// sketch points.
  bool is_clockwise = false;

  bool operator==(const SketchArc&) const = default;
};

struct SketchEllipse {
  SketchPoint center;
  /// Ends of the two semi-axes. Either of them can be the longer one.
  SketchPoint first_axis_end;
  SketchPoint second_axis_end;
  /// Only for a part of an ellipse.
  std::optional<SketchArc> arc;

  bool operator==(const SketchEllipse&) const = default;
};

/// A curve that exists, but is not read.
enum class UnreadCurve {
  /// Such as a text, or a curve that is not known.
  kOther,
  kParabola,
  kSpline,
};

struct SketchCurve {
  std::variant<UnreadCurve, SketchLine, SketchCircle, SketchArc, SketchEllipse>
      geometry;
  /// Does not belong to the profile, such as a centre line.
  bool is_construction = false;

  bool operator==(const SketchCurve&) const = default;
};

/// A direction with the length one, in the coordinates of the part.
struct Direction {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;

  bool operator==(const Direction&) const = default;
};

/// Where the sketch lies in the part. The normal is the cross product of the
/// axes.
struct SketchPlacement {
  Point origin;
  Direction x_axis;
  Direction y_axis;

  bool operator==(const SketchPlacement&) const = default;
};

/// What the user has drawn. Geometry of a body or of another sketch that this
/// sketch only refers to is left out.
struct Sketch {
  std::vector<SketchCurve> curves;
  /// Points that the user has placed as such, not the ends and centres of
  /// curves.
  std::vector<SketchPoint> points;
  /// Absent if it cannot be read for certain.
  std::optional<SketchPlacement> placement;

  bool operator==(const Sketch&) const = default;
};

/// @return A point in the coordinates of the part.
[[nodiscard]] Point ToPart(const SketchPlacement& placement,
                           SketchPoint point) noexcept;
[[nodiscard]] const char* ToString(UnreadCurve curve) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_SKETCH_H_
