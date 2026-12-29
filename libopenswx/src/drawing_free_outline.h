// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// drawing_free_outline.h — outlines that are neither a circle nor a rectangle.
//
// The outline of a cropped or detail view can be a closed chain of lines or a
// closed spline. Contents/Definition stores its sketch before it, and then the
// numbers of the sketch entities, the center of the rectangle around them and
// the middle of one side of that rectangle.

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "openswx/drawing_geometry.h"

namespace openswx::internal {

/// Returns the corners of the closed chain of the lines `entities` in the last
/// sketch whose chain has the rectangle, or nothing.
[[nodiscard]] std::vector<Vec2> FindLineLoop(std::span<const uint8_t> sketch,
                                             std::span<const uint16_t> entities,
                                             Vec2 center, Vec2 side);

/// Returns points of the last closed cubic spline that has the rectangle, or
/// nothing. SolidWorks measures the rectangle of a spline only roughly, or
/// takes the one around its poles.
[[nodiscard]] std::vector<Vec2> FindClosedSpline(
    std::span<const uint8_t> sketch, Vec2 center, Vec2 side);

[[nodiscard]] bool IsInPolygon(std::span<const Vec2> polygon, Vec2 point);

/// Returns the pieces of the line within the polygon or on its border.
[[nodiscard]] std::vector<std::pair<Vec2, Vec2>> ClipLineToPolygon(
    std::span<const Vec2> polygon, Vec2 start, Vec2 end);

[[nodiscard]] double DistanceToSegment(Vec2 point, Vec2 a, Vec2 b);

/// Returns the rectangle around the points, of which there is at least one.
[[nodiscard]] Rect2 BoundsOf(std::span<const Vec2> points);

}  // namespace openswx::internal
