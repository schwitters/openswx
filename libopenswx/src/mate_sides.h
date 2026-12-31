// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWX_SRC_MATE_SIDES_H_
#define OPENSWX_SRC_MATE_SIDES_H_

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "mate_entities.h"
#include "openswx/mates.h"

namespace openswx::internal {

/// A side of a mate that has a text with its component.
struct NamedMateSide {
  /// Its kind is not known yet.
  MateReference reference;
  /// Name of the mated feature. Its number can be missing in the reference.
  std::string feature_name;
  /// Whether it is a face, or an edge or a vertex. Absent for a feature.
  std::optional<bool> is_face;
  bool is_origin = false;
};

/// Both lists of the sides of a mate.
struct MateSides {
  MateType type = MateType::kUnknown;
  std::vector<NamedMateSide> named;
  std::vector<MateEntity> entities;
};

struct ResolvedMateSides {
  std::vector<MateReference> references;
  /// Number of the sides that are missing.
  std::size_t unknown = 0;
};

/// Combines both lists. What one mate tells about a component or a class helps
/// with the others.
///
/// @param mates All mates of a configuration.
/// @return The sides of each mate, in the same order.
[[nodiscard]] std::vector<ResolvedMateSides> ResolveMateSides(
    std::span<const MateSides> mates);

}  // namespace openswx::internal
#endif  // OPENSWX_SRC_MATE_SIDES_H_
