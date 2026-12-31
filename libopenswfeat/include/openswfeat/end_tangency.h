// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_END_TANGENCY_H_
#define OPENSWFEAT_END_TANGENCY_H_

/// @file
/// @brief The direction in which sweeps and lofts leave their ends.

namespace openswfeat {

enum class EndTangency {
  /// Not read for certain.
  kUnknown,
  /// Nothing is prescribed.
  kNone,
  /// Normal to the profile of a loft, or along the path of a sweep.
  kNormalToProfile,
  /// Along a selected direction.
  kDirectionVector,
  /// Tangent to the faces of the body that meet at the profile.
  kAdjacentFaces,
};

[[nodiscard]] const char* ToString(EndTangency tangency) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_END_TANGENCY_H_
