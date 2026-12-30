// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_REFERENCE_GEOMETRY_STREAM_H_
#define OPENSWFEAT_SRC_REFERENCE_GEOMETRY_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "openswfeat/reference_geometry.h"

namespace openswfeat::internal {

/// Both functions search between two positions, which are those of the text
/// with the name of the feature and of the next feature.
///
/// @return Nothing unless exactly one place has fields that fit together.
[[nodiscard]] std::optional<ReferencePlane> FindPlane(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end);
[[nodiscard]] std::optional<ReferenceAxis> FindAxis(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_REFERENCE_GEOMETRY_STREAM_H_
