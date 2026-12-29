// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_EXTRUSION_H_
#define OPENSWFEAT_EXTRUSION_H_

/// @file
/// @brief Where extruded bosses and cuts start and end.
#include <optional>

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
  bool operator==(const Extrusion&) const = default;
};

[[nodiscard]] const char* ToString(EndCondition condition) noexcept;
[[nodiscard]] const char* ToString(StartCondition condition) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_EXTRUSION_H_
