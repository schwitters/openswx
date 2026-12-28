// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_FACE_HISTORY_H_
#define OPENSWFEAT_FACE_HISTORY_H_

/// @file
/// @brief Finds the features that made a face.
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "openswfeat/feature_tree.h"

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
};

enum class FaceHistoryStatus {
  kComplete,
  /// The last step is of an unknown kind, and more can follow it.
  kUnknownKind,
  /// The list ends too early or too late. The steps in front are valid.
  kMalformed,
};

struct FaceHistory {
  /// The first step is the feature that SolidWorks shows for the face. If it is
  /// a pattern, a mirror, a shell or the like, the feature that it repeats or
  /// changes follows. The last step made the original face.
  std::vector<FaceStep> steps;
  FaceHistoryStatus status = FaceHistoryStatus::kMalformed;
};

/// Reads where a face comes from.
///
/// @param face_id One list of openparasolid::ModelNode::face_ids. A face that
/// was merged from several ones has a list for each. SolidWorks only shows one
/// of their features.
/// @param features ConfigurationFeatures::features of the same configuration.
[[nodiscard]] FaceHistory ReadFaceHistory(std::span<const uint32_t> face_id,
                                          std::span<const Feature> features);

[[nodiscard]] const char* ToString(FaceHistoryStatus status) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_FACE_HISTORY_H_
