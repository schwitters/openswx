// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SKETCH_CURVE_STREAM_H_
#define OPENSWFEAT_SRC_SKETCH_CURVE_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "openswfeat/sketch.h"

namespace openswfeat::internal {

/// What some fields of a curve contain instead of a position.
inline constexpr uint32_t kNone = 0xfffffffe;

struct StoredPoint {
  SketchPoint position;
  uint32_t kind = 0;
  /// Curves can also refer to copies and to deleted points.
  bool is_known = false;
};

using Points = std::vector<StoredPoint>;

/// @return Nothing if it is not one of the points.
[[nodiscard]] std::optional<SketchPoint> PointAt(const Points& points,
                                                 uint32_t index);
[[nodiscard]] double Distance(const SketchPoint& a, const SketchPoint& b);

// The following functions read what comes behind the fields that all curves
// have. They return nothing if there is no such curve or if its fields
// contradict each other. `start` and `end` are positions of points.

/// Whether the curve is a parabola or a conic, even if it cannot be read.
[[nodiscard]] bool IsConic(std::span<const uint8_t> data, std::size_t at);
[[nodiscard]] std::optional<decltype(SketchCurve::geometry)> ReadConic(
    std::span<const uint8_t> data, std::size_t at, const Points& points,
    uint32_t start, uint32_t end);
[[nodiscard]] std::optional<SketchSpline> ReadSpline(
    std::span<const uint8_t> data, std::size_t at, const Points& points,
    uint32_t start, uint32_t end, SketchKind sketch);
[[nodiscard]] std::optional<SketchText> ReadText(std::span<const uint8_t> data,
                                                 std::size_t at);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SKETCH_CURVE_STREAM_H_
