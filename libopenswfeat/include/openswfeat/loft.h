// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_LOFT_H_
#define OPENSWFEAT_LOFT_H_

/// @file
/// @brief Lofted bosses and cuts: how they connect their profiles.
#include <optional>

#include "openswfeat/end_tangency.h"
#include "openswfeat/thin_wall.h"

namespace openswfeat {

/// How a loft leaves its first or last profile.
struct LoftEnd {
  EndTangency tangency = EndTangency::kUnknown;
  /// How far the tangency reaches, as a factor. Has no meaning without one.
  double length = 1;
  /// The tangency is the reverse of the default direction.
  bool is_reversed = false;
  bool operator==(const LoftEnd&) const = default;
};

/// How far a guide curve shapes the loft.
enum class GuideInfluence {
  /// Up to the next guide curve.
  kNextGuide,
  /// Up to the next sharp corner of the profile.
  kNextSharp,
  /// Up to the next edge of the profile.
  kNextEdge,
  /// The whole loft.
  kGlobal,
};

/// The sketches of the profiles, in their order, of the guide curves and of the
/// centre line are in Feature::sketches.
struct Loft {
  /// Both are absent if they cannot be read for certain.
  std::optional<LoftEnd> start = std::nullopt;
  std::optional<LoftEnd> end = std::nullopt;
  /// Has no meaning without guide curves.
  GuideInfluence guide_influence = GuideInfluence::kNextGuide;
  /// The last profile is connected to the first one.
  bool is_closed = false;
  /// Tangent segments of the profiles result in tangent faces.
  bool keeps_tangency = false;
  /// Arcs of the profiles are approximated for smoother faces.
  bool uses_advanced_smoothing = false;
  /// Whether a boss becomes one body with those that it touches. Has no meaning
  /// for a cut.
  bool merges_result = false;
  ThinWall wall = {};
  bool operator==(const Loft&) const = default;
};

/// Whether both ends and the wall are known.
[[nodiscard]] bool IsComplete(const Loft& loft) noexcept;

[[nodiscard]] const char* ToString(GuideInfluence influence) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_LOFT_H_
