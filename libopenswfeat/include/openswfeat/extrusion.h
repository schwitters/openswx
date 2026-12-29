// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_EXTRUSION_H_
#define OPENSWFEAT_EXTRUSION_H_

/// @file
/// @brief Where extruded bosses and cuts start and end.
#include <optional>
#include <vector>

#include "openswfeat/face_step.h"
#include "openswfeat/feature_id.h"

namespace openswfeat {

enum class EndCondition {
  /// Stored with a value that is not known.
  kUnknown,
  kBlind,
  kThroughAll,
  kThroughNext,
  kUpToVertex,
  kUpToSurface,
  kOffsetFromSurface,
  kMidPlane,
  kThroughAllBoth,
  kUpToNext,
};

enum class StartCondition {
  /// Stored with a value that is not known, or not read for certain.
  kUnknown,
  kSketchPlane,
  /// At a surface, a face or a plane.
  kSurface,
  kVertex,
  /// At a distance from the sketch. The distance is a dimension of the feature.
  kOffset,
};

/// In metres, in the coordinates of the part.
struct Point {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  bool operator==(const Point&) const = default;
};

/// The face, plane, vertex or point where an extrusion starts or ends.
struct ExtrusionReference {
  /// The feature that made the face, the plane, or the sketch with the point.
  /// Absent for a vertex of a body, and if it cannot be read for certain.
  std::optional<FeatureId> feature_id;
  /// Only for a vertex or a point. Absent if it cannot be read for certain.
  std::optional<Point> point;
  /// Only for a face: the same steps as in the FaceHistory of this face. Empty
  /// if they cannot be read for certain. The finished body does not need to
  /// have the face, because later features can remove or change it.
  std::vector<FaceStep> face = {};
  bool operator==(const ExtrusionReference&) const = default;
};

struct Extrusion {
  EndCondition end = EndCondition::kUnknown;
  /// Present if the feature is extruded to both sides of its sketch.
  std::optional<EndCondition> second_end;
  /// The first direction is the reverse of the default one.
  bool is_reversed = false;
  /// A cut removes what is outside of the sketch. Has no meaning for a boss.
  bool cuts_outside = false;
  StartCondition start = StartCondition::kUnknown;
  /// Whether the offset of the start is in the reverse of the default
  /// direction. Nothing if it does not start at an offset, or if this is not
  /// known.
  std::optional<bool> is_start_offset_reversed = std::nullopt;
  /// Absent if there is none, or if it cannot be read for certain.
  std::optional<ExtrusionReference> end_reference = std::nullopt;
  /// The same for the second direction.
  std::optional<ExtrusionReference> second_end_reference = std::nullopt;
  /// The same for the start.
  std::optional<ExtrusionReference> start_reference = std::nullopt;
  bool operator==(const Extrusion&) const = default;
};

[[nodiscard]] const char* ToString(EndCondition condition) noexcept;
[[nodiscard]] const char* ToString(StartCondition condition) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_EXTRUSION_H_
