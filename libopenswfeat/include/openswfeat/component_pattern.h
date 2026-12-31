// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_COMPONENT_PATTERN_H_
#define OPENSWFEAT_COMPONENT_PATTERN_H_

/// @file
/// @brief The components that patterns and mirrors of an assembly repeat. All
/// places are in the coordinates of the assembly.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "openswfeat/body_operation.h"
#include "openswfeat/feature_id.h"

namespace openswfeat {

/// A part or subassembly that is directly in the assembly. Its number is unique
/// among the features and components of the assembly.
struct ComponentReference {
  FeatureId id;
  /// Such as "bolt-3".
  std::string name;
  bool operator==(const ComponentReference&) const = default;
};

/// The place of an instance in a pattern. That of the original is zero.
struct PatternPosition {
  /// Position in the first direction, or in the second one of a circular
  /// pattern.
  uint32_t first = 0;
  /// Position in the second direction of a linear pattern. For a circular one,
  /// this is zero in the second direction and absent in the first one. Other
  /// patterns do not have it.
  std::optional<uint32_t> second;
  bool operator==(const PatternPosition&) const = default;
};

/// A component that a pattern or a mirror has made.
struct GeneratedComponent {
  ComponentReference component;
  /// The component that it repeats. Absent if it is not certain.
  std::optional<ComponentReference> seed;
  /// Absent for a mirror, and if it is not certain.
  std::optional<PatternPosition> position;
  /// Where the component is, from its own coordinates to those of the assembly.
  /// Absent if it is not certain.
  std::optional<BodyTransform> placement;
  bool operator==(const GeneratedComponent&) const = default;
};

/// SolidWorks does not mirror the shape of a component. It turns the copy
/// instead, so that one or all axes of the component point the other way than
/// in the mirror.
enum class MirroredOrientation {
  kReversedZ,
  kReversedX,
  kReversedY,
  kReversedAll,
};

/// What of a component is where the mirror shows it.
enum class MirroredCenter {
  kCenterOfMass,
  kCenterOfBoundingBox,
  kOrigin,
};

struct ComponentMirror {
  /// For each entry of RepeatedComponents::seeds. Absent if it is not certain.
  std::vector<std::optional<MirroredOrientation>> orientations;
  /// Absent if it is not certain, as in older files.
  std::optional<MirroredCenter> center;
  bool operator==(const ComponentMirror&) const = default;
};

/// What a pattern or a mirror of components repeats.
struct RepeatedComponents {
  /// In the order of the stream. If it repeats another pattern, the components
  /// of that pattern are here.
  std::vector<ComponentReference> seeds;
  /// Other patterns and mirrors that it repeats.
  std::vector<FeatureId> seed_patterns;
  /// Number of further seeds that are not known for certain.
  std::size_t unreadable = 0;
  /// In the order of the stream. Those that are suppressed are here as well,
  /// but not PatternOptions::skipped.
  std::vector<GeneratedComponent> generated;
  /// Only for a mirror. Its plane is in Feature::mirror.
  std::optional<ComponentMirror> mirror;
  bool operator==(const RepeatedComponents&) const = default;
};

/// Whether all seeds are known, and the seed and the placement of everything
/// that was made from them. For a mirror, also whether its options are known.
[[nodiscard]] bool IsComplete(const RepeatedComponents& components);

[[nodiscard]] const char* ToString(MirroredOrientation orientation) noexcept;
[[nodiscard]] const char* ToString(MirroredCenter center) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_COMPONENT_PATTERN_H_
