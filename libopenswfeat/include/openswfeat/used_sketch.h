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
  /// The shape that is extruded or revolved. For a hole the section that is
  /// revolved, or the circle of a simple hole.
  kProfile,
  /// The points where the hole wizard has placed holes.
  kPosition,
};

[[nodiscard]] const char* ToString(SketchRole role) noexcept;

struct UsedSketch {
  SketchRole role = SketchRole::kProfile;
  FeatureId id;
  /// Position in ConfigurationFeatures::features. The sketches of holes are
  /// behind the hole, others in front of the feature.
  std::size_t index = 0;
  bool operator==(const UsedSketch&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_USED_SKETCH_H_
