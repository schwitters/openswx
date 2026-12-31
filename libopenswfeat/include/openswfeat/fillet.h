// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_FILLET_H_
#define OPENSWFEAT_FILLET_H_

/// @file
/// @brief The types and sizes of fillets and chamfers.
#include <cstddef>
#include <optional>
#include <vector>

#include "openswfeat/extrusion.h"
#include "openswfeat/parent_reference.h"

namespace openswfeat {

enum class FilletType {
  /// Each edge has the same radius from end to end.
  kConstantRadius,
  kVariableRadius,
  /// Between two sets of faces.
  kFace,
  /// Replaces the faces between two others.
  kFullRound,
};

enum class FilletProfile {
  /// Not certain. Always the case for a variable radius.
  kUnknown,
  /// A circle, or an ellipse if there is a second radius.
  kCircular,
  /// FilletSize::conic is the rho value.
  kConicRho,
  /// FilletSize::conic is the radius of curvature in metres.
  kConicRadius,
  kCurvatureContinuous,
  /// A chamfer that SolidWorks makes in the same way as a fillet. The radii are
  /// then the offsets of the faces.
  kChamfer,
};

/// What fillets and chamfers start from. An edge belongs to a selection even if
/// SolidWorks has only added it, because it continues the selected one smoothly
/// or is at the selected face.
struct EdgeSelection {
  /// Index in ReplacedEdges::edges. Absent for a face, and if it is not
  /// certain.
  std::optional<std::size_t> edge;
  /// The selected face, if it is one.
  std::optional<ParentReference> face;
  bool operator==(const EdgeSelection&) const = default;
};

struct FilletSize {
  double radius = 0;  // metres
  /// On the second side of an asymmetric fillet.
  std::optional<double> second_radius;
  /// See FilletProfile.
  std::optional<double> conic;
  bool operator==(const FilletSize&) const = default;
};

struct FilletRadius {
  FilletSize size;
  /// Absent if the size is that of the whole fillet.
  std::optional<EdgeSelection> selection;
  bool operator==(const FilletRadius&) const = default;
};

/// The radius at the end of an edge with a variable radius.
struct FilletVertex {
  FilletSize size;
  Point point;
  bool operator==(const FilletVertex&) const = default;
};

/// The radius somewhere on an edge with a variable radius.
struct FilletControlPoint {
  FilletSize size;
  EdgeSelection selection;
  /// The end from which `position` is measured.
  Point start;
  /// Part of the length of the edge, between 0 and 1.
  double position = 0;
  bool operator==(const FilletControlPoint&) const = default;
};

struct Fillet {
  FilletType type = FilletType::kConstantRadius;
  FilletProfile profile = FilletProfile::kUnknown;
  /// Whether it continues along smooth edges. Absent for a variable radius.
  std::optional<bool> propagates;
  /// One for the whole fillet, or one for each selection. Empty for a variable
  /// radius and a full round fillet, and if they are not certain.
  std::vector<FilletRadius> radii;
  /// Only for a variable radius. Empty if they are not certain.
  std::vector<FilletVertex> vertices;
  std::vector<FilletControlPoint> control_points;
  /// The two sets of a face fillet. Those of a full round fillet are the first
  /// side, the second side and the faces between them. Empty if they are not
  /// certain.
  std::vector<std::vector<ParentReference>> face_sets;
  bool operator==(const Fillet&) const = default;
};

enum class ChamferMode {
  kDistanceAngle,
  /// Two distances, which can have the same value.
  kDistanceDistance,
  /// One distance for both sides.
  kEqualDistance,
  /// Three distances from a vertex.
  kVertex,
};

struct ChamferSelection {
  EdgeSelection selection;
  /// The user has exchanged the sides of the distance and the angle.
  bool is_flipped = false;
  bool operator==(const ChamferSelection&) const = default;
};

struct Chamfer {
  ChamferMode mode = ChamferMode::kDistanceAngle;
  /// In metres. As many as the mode needs.
  std::vector<double> distances;
  /// In radians. Only for ChamferMode::kDistanceAngle.
  std::optional<double> angle;
  /// Whether it continues along smooth edges. Absent if it is not certain.
  std::optional<bool> propagates;
  /// Empty for a vertex.
  std::vector<ChamferSelection> selections;
  bool operator==(const Chamfer&) const = default;
};

/// Whether everything that a feature of this type has could be read.
[[nodiscard]] bool IsComplete(const Fillet& fillet);
[[nodiscard]] bool IsComplete(const Chamfer& chamfer);

[[nodiscard]] const char* ToString(FilletType type) noexcept;
[[nodiscard]] const char* ToString(FilletProfile profile) noexcept;
[[nodiscard]] const char* ToString(ChamferMode mode) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_FILLET_H_
