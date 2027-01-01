// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_HELIX_H_
#define OPENSWFEAT_HELIX_H_

/// @file
/// @brief Helices and plane spirals. Lengths are in metres and angles in
/// radians.
#include <optional>

namespace openswfeat {

/// Which values the user has given. SolidWorks computes the others.
enum class HelixDefinition {
  kPitchAndRevolutions,
  kHeightAndRevolutions,
  kHeightAndPitch,
  /// A plane spiral with a pitch and revolutions.
  kSpiral,
};

/// Starts at a circle. Feature::sketches has the sketch with it.
struct Helix {
  HelixDefinition definition = HelixDefinition::kPitchAndRevolutions;
  /// Absent for a spiral.
  std::optional<double> height;
  double pitch = 0;
  double revolutions = 0;
  double start_angle = 0;
  /// It goes to the other side of the sketch. A spiral goes inwards.
  bool is_reversed = false;
  bool is_clockwise = false;
  /// Positive if the helix becomes wider and negative if it becomes narrower.
  /// Absent without a taper.
  std::optional<double> taper_angle;
  /// Of the circle.
  double radius = 0;
  /// The pitch or the diameter changes along the helix. Where it does is not
  /// read, so that the values above do not describe it completely.
  bool has_variable_pitch = false;
  bool operator==(const Helix&) const = default;
};

/// @return Whether everything about the feature is known.
[[nodiscard]] bool IsComplete(const Helix& helix);

[[nodiscard]] const char* ToString(HelixDefinition definition) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_HELIX_H_
