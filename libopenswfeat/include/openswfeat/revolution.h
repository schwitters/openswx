// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_REVOLUTION_H_
#define OPENSWFEAT_REVOLUTION_H_

/// @file
/// @brief How far revolved bosses and cuts reach.
#include <optional>

#include "openswfeat/extrusion.h"

namespace openswfeat {

/// The angles are dimensions of the feature.
struct Revolution {
  /// A full revolution is blind, with an angle of 360 degrees.
  EndCondition end = EndCondition::kUnknown;
  /// Present if the feature is revolved to both sides of its sketch.
  std::optional<EndCondition> second_end;
  /// The first direction is the reverse of the default one. Absent if it cannot
  /// be read for certain.
  std::optional<bool> is_reversed;
  /// Absent if there is none, or if it cannot be read for certain.
  std::optional<LimitReference> end_reference = std::nullopt;
  bool operator==(const Revolution&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_REVOLUTION_H_
