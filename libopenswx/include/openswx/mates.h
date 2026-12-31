// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWX_MATES_H_
#define OPENSWX_MATES_H_

/// @file
/// @brief Reads the mates of an assembly.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "openswx/container.h"

namespace openswx {

/// Kind of a mate. Mates with limits have the kind of the plain mate.
enum class MateType {
  kUnknown,
  kCoincident,
  kConcentric,
  kParallel,
  kPerpendicular,
  kTangent,
  kDistance,
  kAngle,
  kSymmetric,
  kWidth,
  kSlot,
  kPath,
  kLock,
  /// Coincident origins or coordinate systems with aligned axes.
  kCoordinate,
  /// Made by SolidWorks for a part that was created within the assembly.
  kInPlace,
};

/// Relative direction of the two sides of a mate.
enum class MateAlignment {
  /// The file gives no direction, for example because the sides are points.
  kNone,
  kAligned,
  kAntiAligned,
};

/// One feature in the history of a face of a part.
struct MateFaceStep {
  /// Class name used by SolidWorks, such as "moEndFaceSurfIdRep_c". It tells
  /// what the numbers mean.
  std::string class_name;
  /// Number of the feature within the part.
  uint32_t feature_id = 0;
  /// Tell the faces of the feature apart.
  std::vector<uint32_t> numbers;
  bool operator==(const MateFaceStep&) const = default;
};

/// The steps of a face. The first one is the last feature that made or repeated
/// it, such as a pattern. The part only has the face as long as no later change
/// has removed it.
using MateFace = std::vector<MateFaceStep>;

/// What kind of thing a mate refers to.
enum class MateReferenceKind {
  /// The whole component, or not known for certain.
  kUnknown,
  kFace,
  kEdge,
  kVertex,
  /// A reference plane, also one of the three default planes.
  kPlane,
  kAxis,
  /// A reference point.
  kPoint,
  kCoordinateSystem,
  /// A point or a curve of a sketch. An origin is a sketch as well, and is only
  /// this if nothing in the file tells it apart.
  kSketch,
  /// The origin of a part or an assembly.
  kOrigin,
};

/// What a mate refers to on one of its sides.
struct MateReference {
  /// The names on the way from the assembly, as in Mate::components. Empty if
  /// the side belongs to the assembly itself.
  std::vector<std::string> component;
  /// One for a face, and several for an edge or a vertex between them. Empty
  /// for other references, and if they are not known.
  std::vector<MateFace> faces;
  /// The feature of the part or assembly that is mated, such as a plane, an
  /// axis or a sketch. Absent if there is none or if it is not known.
  std::optional<uint32_t> feature_id;
  /// Name of this feature. Can be empty if only the number is stored. ReadMates()
  /// knows that of a feature of the assembly itself, ParseMates() does not.
  std::string feature_name;
  MateReferenceKind kind = MateReferenceKind::kUnknown;
  bool operator==(const MateReference&) const = default;
};

/// One mate as stored for one configuration.
struct Mate {
  /// Feature number, unique within the configuration.
  uint32_t id = 0;
  std::string name;
  MateType type = MateType::kUnknown;
  /// Class name used by SolidWorks. Empty, with an unknown type, if the file
  /// does not show it unambiguously.
  std::string class_name;
  /// A distance or an angle that can vary between minimum and maximum.
  bool has_limits = false;
  /// Absent, like the following values, if it is not at its known place.
  std::optional<bool> suppressed;
  std::optional<MateAlignment> alignment;
  /// Distance in metres or angle in radians.
  std::optional<double> value;
  /// Limits in the unit of the value. Both or none are present.
  std::optional<double> minimum;
  std::optional<double> maximum;
  /// Components of the mate without repetitions, each as the names on the way
  /// from the assembly, see Component::name. Stored since model version 12000;
  /// a side without a component belongs to the assembly itself. The names
  /// can be outdated if a component was renamed.
  std::vector<std::vector<std::string>> components;
  /// The sides of the mate, in the order of the file and with the same
  /// limitations as the components. A width mate alternates between its two
  /// pairs of faces.
  std::vector<MateReference> references;
  /// Number of further sides that are missing in the list, because their
  /// component or what they refer to is not known for certain.
  std::size_t unknown_references = 0;
};

/// Reads the mates of a configuration in the order of the file. An assembly
/// without mates has an empty list.
///
/// @param inspection Complete result of InspectContainer().
/// @param configuration_index Configuration::index of the configuration.
/// @return The mates, or an error if there is no such list or if it cannot be
/// read completely. Parts, files of model version 4400 and earlier and
/// configurations that were never active have no list.
[[nodiscard]] Result<std::vector<Mate>> ReadMates(
    const ContainerInspection& inspection, int configuration_index);

/// Reads the decoded stream `Contents/Config-N-MatesList`.
[[nodiscard]] Result<std::vector<Mate>> ParseMates(
    std::span<const uint8_t> stream);

[[nodiscard]] const char* ToString(MateType type) noexcept;
[[nodiscard]] const char* ToString(MateReferenceKind kind) noexcept;

}  // namespace openswx
#endif  // OPENSWX_MATES_H_
