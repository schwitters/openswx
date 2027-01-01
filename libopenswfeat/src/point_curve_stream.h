// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_POINT_CURVE_STREAM_H_
#define OPENSWFEAT_SRC_POINT_CURVE_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "openswfeat/extrusion.h"

namespace openswfeat::internal {

struct StoredPointCurve {
  std::vector<Point> points;
  /// Behind the points.
  std::size_t end = 0;
  /// Whether an object with a reference to a coordinate system follows.
  bool has_coordinate_system = false;
};

/// Reads the points of a curve.
///
/// @param begin Where the text with the name of the feature is.
/// @param end Where the next feature begins.
/// @return Nothing if they are not there exactly once.
[[nodiscard]] std::optional<StoredPointCurve> ReadPointCurve(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_POINT_CURVE_STREAM_H_
