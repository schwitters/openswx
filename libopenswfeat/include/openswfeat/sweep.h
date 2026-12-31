// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SWEEP_H_
#define OPENSWFEAT_SWEEP_H_

/// @file
/// @brief Swept bosses and cuts: how the profile follows the path.
#include <optional>

#include "openswfeat/edge.h"
#include "openswfeat/end_tangency.h"
#include "openswfeat/thin_wall.h"

namespace openswfeat {

/// How the profile turns along the path.
enum class ProfileOrientation {
  /// Not read for certain.
  kUnknown,
  /// Keeps its angle to the path.
  kFollowPath,
  /// Stays parallel to itself.
  kKeepNormal,
  /// Follows the path and the first guide curve.
  kFollowFirstGuide,
  /// Follows the first and the second guide curve.
  kFollowTwoGuides,
  /// Turns evenly around the path by Sweep::twist_angle.
  kTwistAlongPath,
  /// The same, but stays parallel to itself.
  kTwistKeepingNormal,
};

/// What limits the turning around the path with
/// ProfileOrientation::kFollowPath.
enum class PathAlignment {
  /// Not read for certain. This is usual for files that do not store that there
  /// is none. A direction vector and adjacent faces are not recognised.
  kUnknown,
  kNone,
  /// Turns as little as possible.
  kMinimumTwist,
};

/// Which part of the path is swept.
enum class SweepDirection {
  /// Not read for certain.
  kUnknown,
  /// Nothing was chosen, as if the profile is at an end of the path.
  kDefault,
  /// From the profile in one direction.
  kFirst,
  kSecond,
  /// From the profile to both sides.
  kBoth,
};

/// The sketches of the profile, the path and the guide curves are in
/// Feature::sketches.
struct Sweep {
  ProfileOrientation orientation = ProfileOrientation::kUnknown;
  /// In radians. Only for the two orientations with a twist. Absent if it
  /// cannot be read for certain.
  std::optional<double> twist_angle = std::nullopt;
  /// The twist is the reverse of the default direction.
  bool is_twist_reversed = false;
  PathAlignment path_alignment = PathAlignment::kUnknown;
  SweepDirection direction = SweepDirection::kUnknown;
  /// The section is a circle without a sketch.
  bool has_circular_profile = false;
  /// Diameter of this circle in metres. Absent if there is none, or if it
  /// cannot be read for certain.
  std::optional<double> circular_profile_diameter = std::nullopt;
  /// The path, if it is an edge of a body and not a sketch or a curve. Absent
  /// if it cannot be read for certain.
  std::optional<Edge> path_edge = std::nullopt;
  /// The path goes on along the edges that are tangent to it.
  bool propagates_along_tangent_edges = false;
  /// The ends of the sweep are limited by the faces that the path meets.
  bool aligns_with_end_faces = false;
  /// Tangent segments of the profile result in tangent faces.
  bool keeps_tangency = false;
  /// Arcs of the profile are approximated for smoother faces.
  bool uses_advanced_smoothing = false;
  /// Tangent segments of the guide curves result in a single face.
  bool merges_smooth_faces = false;
  EndTangency start_tangency = EndTangency::kUnknown;
  EndTangency end_tangency = EndTangency::kUnknown;
  /// Whether a boss becomes one body with those that it touches. Has no meaning
  /// for a cut.
  bool merges_result = false;
  ThinWall wall = {};
  bool operator==(const Sweep&) const = default;
};

/// Whether everything is known except for `path_alignment` and `path_edge`.
[[nodiscard]] bool IsComplete(const Sweep& sweep) noexcept;

[[nodiscard]] const char* ToString(ProfileOrientation orientation) noexcept;
[[nodiscard]] const char* ToString(PathAlignment alignment) noexcept;
[[nodiscard]] const char* ToString(SweepDirection direction) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_SWEEP_H_
