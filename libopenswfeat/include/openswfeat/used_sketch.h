// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_USED_SKETCH_H_
#define OPENSWFEAT_USED_SKETCH_H_

/// @file
/// @brief The sketches that features start from.
#include <cstddef>

#include "openswfeat/feature_id.h"

namespace openswfeat {

enum class SketchRole {
  /// The shape that is extruded, revolved or swept, and each section of a loft
  /// in their order. For a hole the section that is revolved, or the circle of
  /// a simple hole. For an edge flange or a hem the outline of each bend.
  kProfile,
  /// The points where the hole wizard has placed holes, or where a sketch
  /// pattern repeats features, or where form tools are.
  kPosition,
  /// What a sweep follows. This can also be a curve such as a helix.
  kPath,
  /// What the outline of a sweep or loft follows, in their order. This can
  /// also be a curve.
  kGuide,
  /// The centre line of a loft. This can also be a curve.
  kCenterLine,
  /// The lines at which a sketched bend is.
  kBendLines,
  /// How a form tool is turned. Without a sketch for the position, it is also
  /// where the tool is.
  kOrientation,
};

[[nodiscard]] const char* ToString(SketchRole role) noexcept;

struct UsedSketch {
  SketchRole role = SketchRole::kProfile;
  FeatureId id;
  /// Position in ConfigurationFeatures::features. The sketches of
  /// holes, form tools, edge flanges and hems are behind the feature, others in
  /// front.
  std::size_t index = 0;
  bool operator==(const UsedSketch&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_USED_SKETCH_H_
