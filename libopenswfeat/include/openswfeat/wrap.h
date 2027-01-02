// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_WRAP_H_
#define OPENSWFEAT_WRAP_H_

/// @file
/// @brief Sketches that are wrapped onto faces. Lengths are in metres.
#include <optional>
#include <vector>

#include "openswfeat/parent_reference.h"

namespace openswfeat {

enum class WrapType {
  /// Raises the closed contours of the sketch.
  kEmboss,
  /// Lowers them. The API calls it engrave.
  kDeboss,
  /// Only divides the face at the curves of the sketch.
  kScribe,
};

enum class WrapMethod { kAnalytical, kSplineSurface };

/// The sketch is in Feature::sketches.
struct Wrap {
  WrapType type = WrapType::kEmboss;
  /// Height or depth. SolidWorks also stores it for kScribe, where it has no
  /// effect.
  double thickness = 0;
  /// Absent if it is not certain.
  std::optional<bool> is_reversed;
  std::optional<WrapMethod> method;
  /// Empty if their number is not certain.
  std::vector<ParentReference> faces;
  /// Absent if the sketch is wrapped along its normal.
  std::optional<ParentReference> pull_direction;
  bool operator==(const Wrap&) const = default;
};

/// @return Whether everything about the feature is known.
[[nodiscard]] bool IsComplete(const Wrap& wrap);

[[nodiscard]] const char* ToString(WrapType type) noexcept;
[[nodiscard]] const char* ToString(WrapMethod method) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_WRAP_H_
