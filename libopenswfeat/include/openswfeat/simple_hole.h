// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SIMPLE_HOLE_H_
#define OPENSWFEAT_SIMPLE_HOLE_H_

/// @file
/// @brief The simple holes, which are not from the hole wizard. Lengths are in
/// metres.
#include <optional>

#include "openswfeat/extrusion.h"

namespace openswfeat {

/// A hole along the normal of its sketch. The centre is that of the circle in
/// the sketch with SketchRole::kProfile.
struct SimpleHole {
  /// Absent if it cannot be read for certain.
  std::optional<double> diameter = std::nullopt;
  EndCondition end = EndCondition::kUnknown;
  /// Only for EndCondition::kBlind and kMidPlane, where it is the whole length.
  /// Absent if it cannot be read for certain.
  std::optional<double> depth = std::nullopt;
  /// Absent if there is none, or if it cannot be read for certain.
  std::optional<LimitReference> end_reference = std::nullopt;
  /// The distance from `end_reference` and how it is applied. Only for
  /// EndCondition::kOffsetFromSurface. Absent if it cannot be read for certain.
  std::optional<double> offset_distance = std::nullopt;
  std::optional<SurfaceOffset> offset = std::nullopt;
  /// The direction is the reverse of the default one.
  bool is_reversed = false;
  Draft draft = {};
  bool operator==(const SimpleHole&) const = default;
};

/// @return Whether everything about the hole is known.
[[nodiscard]] bool IsComplete(const SimpleHole& hole);

}  // namespace openswfeat
#endif  // OPENSWFEAT_SIMPLE_HOLE_H_
