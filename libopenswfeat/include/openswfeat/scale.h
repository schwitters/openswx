// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SCALE_H_
#define OPENSWFEAT_SCALE_H_

/// @file
/// @brief Features that make bodies larger or smaller.
#include <optional>

namespace openswfeat {

/// The point that stays where it is.
enum class ScaleCenter {
  /// Not certain.
  kUnknown,
  /// The centre of mass of the bodies.
  kCentroid,
};

struct Scale {
  /// The same in all directions. Absent if it is not certain, as for different
  /// factors.
  std::optional<double> factor;
  ScaleCenter center = ScaleCenter::kUnknown;
  bool operator==(const Scale&) const = default;
};

/// @return Whether everything about the feature is known.
[[nodiscard]] bool IsComplete(const Scale& scale);

[[nodiscard]] const char* ToString(ScaleCenter center) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_SCALE_H_
