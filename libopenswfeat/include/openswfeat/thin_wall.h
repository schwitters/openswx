// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_THIN_WALL_H_
#define OPENSWFEAT_THIN_WALL_H_

/// @file
/// @brief Walls of thin extrusions and revolutions.
#include <optional>

namespace openswfeat {

/// Where the wall is, seen from the sketch.
enum class WallType {
  /// Not read for certain.
  kUnknown,
  /// The feature is not thin.
  kNone,
  kOneSide,
  /// On the reverse side.
  kOtherSide,
  /// Half of the thickness on each side.
  kMidPlane,
  /// With a thickness for each side.
  kBothSides,
};

/// Lengths are in metres.
struct ThinWall {
  WallType type = WallType::kUnknown;
  /// The whole thickness, or with kBothSides that of the first side. Absent if
  /// there is no wall, or if its dimension cannot be read for certain.
  std::optional<double> thickness = std::nullopt;
  /// The same for the second side. Only with kBothSides.
  std::optional<double> second_thickness = std::nullopt;
  /// Thickness of the caps that close both ends. Absent if there are none.
  std::optional<double> cap_thickness = std::nullopt;
  bool operator==(const ThinWall&) const = default;
};

[[nodiscard]] const char* ToString(WallType type) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_THIN_WALL_H_
