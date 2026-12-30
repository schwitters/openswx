// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_HOLE_H_
#define OPENSWFEAT_HOLE_H_

/// @file
/// @brief How far the holes of the hole wizard reach.
#include <optional>

#include "openswfeat/extrusion.h"

namespace openswfeat {

struct Hole {
  EndCondition end = EndCondition::kUnknown;
  /// Absent if there is none, or if it cannot be read for certain.
  std::optional<LimitReference> end_reference = std::nullopt;
  bool operator==(const Hole&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_HOLE_H_
