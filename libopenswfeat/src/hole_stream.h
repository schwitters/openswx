// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_HOLE_STREAM_H_
#define OPENSWFEAT_SRC_HOLE_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "face_reader.h"
#include "hole_specification.h"
#include "openswfeat/hole.h"

namespace openswfeat::internal {

struct StoredHole {
  /// Only with the end and its reference.
  Hole hole;
  /// Absent if it cannot be read for certain.
  std::optional<HoleSpecification> specification;
};

/// Whether the names of the dimensions of a hole are stored from `begin` to
/// `end`. No other feature has them.
[[nodiscard]] bool HasHoleNames(std::span<const uint8_t> data,
                                std::size_t begin, std::size_t end);

/// Reads the hole that is stored from `begin` to `end`.
///
/// @param end Start of the next feature that is not a part of the hole.
/// @return Nothing if the hole cannot be read for certain.
[[nodiscard]] std::optional<StoredHole> ReadHole(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const FaceReader& faces, std::size_t begin,
    std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_HOLE_STREAM_H_
