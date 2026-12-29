// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_FACE_STEP_H_
#define OPENSWFEAT_FACE_STEP_H_

/// @file
/// @brief A step in the history of a face.
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "openswfeat/feature_id.h"

namespace openswfeat {

/// One feature in the history of a face.
struct FaceStep {
  FeatureId feature_id;
  /// Time of the feature.
  std::chrono::sys_seconds time;
  /// Kind of the step. SolidWorks uses a fixed number for each.
  uint32_t kind = 0;
  /// Tell the faces of the feature apart. Their meaning depends on `kind`.
  std::vector<uint32_t> numbers;
  /// The feature belongs to the part from which this one is derived. Its number
  /// means nothing here, even if the part has a feature with the same one.
  bool in_source_part = false;
  /// Position in the features, or absent if it is not there.
  std::optional<std::size_t> feature_index;

  bool operator==(const FaceStep&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_FACE_STEP_H_
