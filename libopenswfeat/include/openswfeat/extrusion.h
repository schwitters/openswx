// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_EXTRUSION_H_
#define OPENSWFEAT_EXTRUSION_H_

/// @file
/// @brief How far extruded bosses and cuts reach.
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

struct Extrusion {
  EndCondition end = EndCondition::kUnknown;
  /// Present if the feature is extruded to both sides of its sketch.
  std::optional<EndCondition> second_end;
  /// The first direction is the reverse of the default one.
  bool is_reversed = false;
  /// A cut removes what is outside of the sketch. Has no meaning for a boss.
  bool cuts_outside = false;
  bool operator==(const Extrusion&) const = default;
};

[[nodiscard]] const char* ToString(EndCondition condition) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_EXTRUSION_H_
