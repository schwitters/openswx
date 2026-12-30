// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_REVOLUTION_H_
#define OPENSWFEAT_REVOLUTION_H_

/// @file
/// @brief Revolved bosses and cuts: how far they reach, their axis and their
/// walls.
#include <optional>

#include "openswfeat/extrusion.h"
#include "openswfeat/feature_id.h"
#include "openswfeat/sketch.h"
#include "openswfeat/thin_wall.h"

namespace openswfeat {

/// In the coordinates of the part.
struct RevolutionAxis {
  /// The start of the line that was selected as the axis.
  Point origin;
  Direction direction;
  /// The sketch with the line, or the reference axis. Absent for an edge of a
  /// body, and if it cannot be read for certain.
  std::optional<FeatureId> feature_id = std::nullopt;
  bool operator==(const RevolutionAxis&) const = default;
};

/// The angles are dimensions of the feature.
struct Revolution {
  /// A full revolution is blind, with an angle of 360 degrees.
  EndCondition end = EndCondition::kUnknown;
  /// Present if the feature is revolved to both sides of its sketch.
  std::optional<EndCondition> second_end;
  /// The first direction is the reverse of the default one. Absent if it cannot
  /// be read for certain.
  std::optional<bool> is_reversed;
  /// Absent if there is none, or if it cannot be read for certain.
  std::optional<LimitReference> end_reference = std::nullopt;
  /// Absent if it cannot be read for certain.
  std::optional<RevolutionAxis> axis = std::nullopt;
  /// Whether a boss becomes one body with those that it touches. Has no meaning
  /// for a cut. Absent if it cannot be read for certain.
  std::optional<bool> merges_result = std::nullopt;
  ThinWall wall = {};
  bool operator==(const Revolution&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_REVOLUTION_H_
