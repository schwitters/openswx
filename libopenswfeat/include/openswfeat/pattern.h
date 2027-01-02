// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_PATTERN_H_
#define OPENSWFEAT_PATTERN_H_

/// @file
/// @brief The features that patterns and mirrors repeat, and where they do.
/// All places are in the coordinates of the part.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "openswfeat/extrusion.h"
#include "openswfeat/feature_id.h"
#include "openswfeat/parent_reference.h"
#include "openswfeat/sketch.h"

namespace openswfeat {

struct RepeatedFeature {
  FeatureId id;
  /// Position in ConfigurationFeatures::features. Always in front of the
  /// pattern.
  std::size_t index = 0;
  bool operator==(const RepeatedFeature&) const = default;
};

/// What a pattern or a mirror repeats.
struct RepeatedFeatures {
  /// In the order of the stream. Empty if the pattern repeats bodies.
  std::vector<RepeatedFeature> features;
  /// Number of the bodies if the pattern repeats bodies. Which bodies these are
  /// is not read.
  std::size_t bodies = 0;
  /// Number of further features that are not known for certain.
  std::size_t unreadable = 0;
  bool operator==(const RepeatedFeatures&) const = default;
};

/// An instance that the user has removed from a pattern. The first instance has
/// the position zero.
struct SkippedInstance {
  /// Position in the first direction.
  uint32_t first = 0;
  /// Position in the second direction. Absent for circular and sketch patterns
  /// of features. PatternPosition tells what it means for components.
  std::optional<uint32_t> second;
  bool operator==(const SkippedInstance&) const = default;
};

/// What a pattern has besides its directions.
struct PatternOptions {
  /// Repeats the faces as they are, without solving each instance ("geometry
  /// pattern"). Absent if it repeats components, and if it is not certain.
  std::optional<bool> copies_geometry;
  /// In the order of the stream. Absent if they are not certain.
  std::optional<std::vector<SkippedInstance>> skipped;
  bool operator==(const PatternOptions&) const = default;
};

/// How the number of instances in a direction is given.
enum class LinearExtent {
  /// By their distance and number.
  kSpacing,
  /// They reach up to something. SolidWorks has calculated their distance or
  /// number.
  kUpToReference,
};

/// Components can also turn from each instance to the next one. This is only
/// seen in GeneratedComponent::placement.
struct LinearDirection {
  /// Points from each instance to the next one, with the length one. Absent if
  /// a dimension gives it, and if it is not certain.
  std::optional<Direction> direction;
  /// `direction` is the reverse of that of the reference.
  bool is_reversed = false;
  /// What gives the direction. ParentType::kUnknown if it is not certain.
  ParentReference reference;
  /// Includes the first instance. Absent if it is not certain.
  std::optional<uint32_t> count;
  /// In metres, from each instance to the next one. Absent if it is not
  /// certain.
  std::optional<double> spacing;
  LinearExtent extent = LinearExtent::kSpacing;
  /// Only for LinearExtent::kUpToReference. Absent if they are not certain.
  std::optional<ParentReference> end_reference;
  std::optional<double> end_offset;  // metres
  bool operator==(const LinearDirection&) const = default;
};

struct LinearPattern {
  LinearDirection first;
  std::optional<LinearDirection> second;
  /// The second direction only repeats the original, and not the instances of
  /// the first direction. For components, the instances tell it. If they do
  /// not, this is false, and the pattern is reported as incomplete.
  bool second_repeats_only_seed = false;
  PatternOptions options;
  bool operator==(const LinearPattern&) const = default;
};

enum class CircularSpacing {
  /// `angle` is the whole angle. All instances share a full circle. Of a
  /// smaller angle, the last instance is at the end.
  kEqual,
  /// `angle` is that from each instance to the next one.
  kStep,
};

struct CircularDirection {
  CircularSpacing spacing = CircularSpacing::kEqual;
  /// Includes the first instance, except in the second direction of a pattern
  /// of components with steps that is not symmetric. Absent if it is not
  /// certain.
  std::optional<uint32_t> count;
  /// In radians, see CircularSpacing. Absent if it is not certain.
  std::optional<double> angle;
  bool operator==(const CircularDirection&) const = default;
};

struct CircularPattern {
  /// A point on the axis.
  Point origin;
  /// The first direction turns counterclockwise if this points to the viewer.
  Direction axis;
  /// `axis` is the reverse of that of the reference.
  bool is_reversed = false;
  /// What gives the axis. ParentType::kUnknown if it is not certain.
  ParentReference reference;
  CircularDirection first;
  /// Turns the other way.
  std::optional<CircularDirection> second;
  /// The second direction always has the values of the first one.
  bool is_symmetric = false;
  PatternOptions options;
  bool operator==(const CircularPattern&) const = default;
};

/// What the point of a sketch pattern is that moves to the points of the
/// sketch.
enum class PatternBase {
  /// The centroid of what is repeated, as SolidWorks has calculated it.
  kCentroid,
  /// A point that the user has selected.
  kSelectedPoint,
};

/// Repeats features at the points of a sketch. Feature::sketches has the sketch
/// with SketchRole::kPosition. Each instance is moved by the distance from
/// `base_point` to one of its points, without being turned. A point of the
/// sketch at `base_point` is the original.
struct SketchPattern {
  PatternBase base = PatternBase::kCentroid;
  Point base_point;
  PatternOptions options;
  bool operator==(const SketchPattern&) const = default;
};

enum class FillLayout {
  /// Staggered rows.
  kPerforation,
  /// The others are loops around the original.
  kCircular,
  kSquare,
  kPolygon,
};

/// Fills an area with instances.
struct FillPattern {
  FillLayout layout = FillLayout::kPerforation;
  /// What gives the direction of the rows. ParentType::kUnknown if it is not
  /// certain.
  ParentReference direction;
  /// The face that is filled, or the sketches and edges around the area.
  std::vector<ParentReference> boundaries;
  // Each of these is absent if it is not certain. Distances are in metres.
  /// The smallest distance from the edge of the area.
  std::optional<double> margin;
  /// From each instance to the next one in a row or loop. SolidWorks can also
  /// divide a loop into a number of instances. It is not known where a file
  /// tells this, so that this distance can be without effect there.
  std::optional<double> spacing;
  /// Between the rows in radians. Only for FillLayout::kPerforation.
  std::optional<double> stagger_angle;
  /// From each loop to the next one. Only for loops.
  std::optional<double> loop_spacing;
  /// See PatternOptions.
  std::optional<bool> copies_geometry;
  /// How far each instance is moved from the original, without being turned.
  /// The original is not among them.
  std::optional<std::vector<Point>> instances;
  bool operator==(const FillPattern&) const = default;
};

enum class MirroredKind {
  /// Not certain.
  kUnknown,
  kFeatures,
  kFaces,
  kBodies,
  /// Of an assembly, see Feature::repeated_components.
  kComponents,
};

struct Mirror {
  MirroredKind kind = MirroredKind::kUnknown;
  /// A point on the plane.
  Point origin;
  Direction normal;
  /// The plane or face. ParentType::kUnknown if it is not certain.
  ParentReference plane;
  /// Whether the new bodies become one with those that they touch. Absent if
  /// it does not mirror bodies.
  std::optional<bool> merges_bodies;
  /// See PatternOptions. Absent if it does not mirror features, and if it is
  /// not certain.
  std::optional<bool> copies_geometry;
  bool operator==(const Mirror&) const = default;
};

/// Whether everything that a pattern of this kind has could be read, except for
/// the references that give a direction, an axis or a plane.
[[nodiscard]] bool IsComplete(const LinearPattern& pattern);
[[nodiscard]] bool IsComplete(const CircularPattern& pattern);
[[nodiscard]] bool IsComplete(const SketchPattern& pattern);
[[nodiscard]] bool IsComplete(const FillPattern& pattern);
[[nodiscard]] bool IsComplete(const Mirror& mirror);

[[nodiscard]] const char* ToString(LinearExtent extent) noexcept;
[[nodiscard]] const char* ToString(CircularSpacing spacing) noexcept;
[[nodiscard]] const char* ToString(PatternBase base) noexcept;
[[nodiscard]] const char* ToString(FillLayout layout) noexcept;
[[nodiscard]] const char* ToString(MirroredKind kind) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_PATTERN_H_
