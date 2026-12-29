// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_FACE_HISTORY_H_
#define OPENSWFEAT_FACE_HISTORY_H_

/// @file
/// @brief Finds the features that made a face.
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "openswfeat/face_step.h"
#include "openswfeat/feature_tree.h"
#include "openswx/mates.h"

namespace openswfeat {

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

/// Whether the steps are those of the same face, such as the ones of an
/// ExtrusionReference and of a face of the body. If a later feature has split a
/// face, all of its parts have the same steps. False without steps.
[[nodiscard]] bool IsSameFace(std::span<const FaceStep> first,
                              std::span<const FaceStep> second) noexcept;

/// Whether the steps are those of a face that a mate refers to. The history has
/// to be from the part that the mate names. A mate does not store the time of
/// the features. If the part was changed without its assembly, the answer can
/// thus be wrong. False if the class of a step is not known.
[[nodiscard]] bool IsMatedFace(std::span<const FaceStep> history,
                               const openswx::MateFace& mated) noexcept;

[[nodiscard]] const char* ToString(FaceHistoryStatus status) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_FACE_HISTORY_H_
