// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_HOLE_H_
#define OPENSWFEAT_HOLE_H_

/// @file
/// @brief The holes of the hole wizard: their type, dimensions and place.
#include <optional>
#include <string>

#include "openswfeat/extrusion.h"
#include "openswfeat/parent_reference.h"

namespace openswfeat {

/// The types that the hole wizard offers.
enum class HoleType {
  kUnknown,
  kSimple,
  kCounterbore,
  kCountersink,
  /// Only in the legacy holes of old files.
  kCounterdrill,
  kTap,
  /// A tapered thread. Straight pipe threads are kTap.
  kPipeTap,
  kCounterboreSlot,
  kCountersinkSlot,
  kSlot,
};

// All lengths are in metres and all angles in radians. Angles are those between
// opposite sides of a cone.

struct Counterbore {
  double diameter = 0;
  double depth = 0;
  bool operator==(const Counterbore&) const = default;
};

struct Countersink {
  double diameter = 0;
  double angle = 0;
  bool operator==(const Countersink&) const = default;
};

struct Counterdrill {
  double diameter = 0;
  double depth = 0;
  double angle = 0;
  bool operator==(const Counterdrill&) const = default;
};

struct HoleThread {
  double diameter = 0;
  double depth = 0;
  /// Absent for a straight thread.
  std::optional<double> taper_angle;
  bool operator==(const HoleThread&) const = default;
};

struct HeadClearance {
  double length = 0;
  /// The counterbore or countersink is already larger by it. Otherwise there is
  /// a cylinder of this length above the countersink.
  bool is_included = false;
  bool operator==(const HeadClearance&) const = default;
};

struct HoleDimensions {
  /// Of the drill. The width of a slot.
  double diameter = 0;
  /// Without the tip of the drill. Absent if the hole is not blind.
  std::optional<double> depth;
  /// Angle of the tip. Absent if the hole has none.
  std::optional<double> drill_angle;
  std::optional<Counterbore> counterbore;
  std::optional<Counterdrill> counterdrill;
  /// Where the hole starts. This is also the one for the head of a screw.
  std::optional<Countersink> near_countersink;
  /// At the bottom of the counterbore.
  std::optional<Countersink> middle_countersink;
  /// Where the hole leaves the body.
  std::optional<Countersink> far_countersink;
  /// A thread that is a part of the shape. A cosmetic one is the feature behind
  /// the hole with Feature::thread.
  std::optional<HoleThread> thread;
  /// Absent if there is none.
  std::optional<HeadClearance> head_clearance;
  /// Between the centres of both ends. Only slots have it.
  std::optional<double> slot_length;
  bool operator==(const HoleDimensions&) const = default;
};

struct Hole {
  EndCondition end = EndCondition::kUnknown;
  /// Absent if there is none, or if it cannot be read for certain.
  std::optional<LimitReference> end_reference = std::nullopt;
  HoleType type = HoleType::kUnknown;
  /// Such as "ISO", "Tapped hole" and "M6". They depend on the language and on
  /// the database of the hole wizard. Empty if they cannot be read.
  std::string standard = {};
  std::string fastener = {};
  std::string size = {};
  /// Absent if they cannot be read for certain.
  std::optional<HoleDimensions> dimensions = std::nullopt;
  /// The face or plane where the hole starts. The centres are the points of the
  /// sketch with SketchRole::kPosition. Absent if it cannot be read for certain
  /// or if this is a 3D sketch, whose points can be on several faces.
  /// ParentReference::face is empty if only the feature of the face is known.
  /// In an assembly, it is usually on a component.
  std::optional<ParentReference> start = std::nullopt;
  bool operator==(const Hole&) const = default;
};

[[nodiscard]] const char* ToString(HoleType type) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_HOLE_H_
