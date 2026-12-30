// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_COORDINATE_SYSTEM_STREAM_H_
#define OPENSWFEAT_SRC_COORDINATE_SYSTEM_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "openswfeat/reference_geometry.h"
#include "vector.h"

namespace openswfeat::internal {

/// @param data Ends where the next feature begins.
/// @param at Position of the object for the origin.
/// @param origin The fields in front of this object.
/// @return Nothing if the axes are not certain.
[[nodiscard]] std::optional<CoordinateSystem> ReadCoordinateSystem(
    std::span<const uint8_t> data, std::size_t at, const Vector& origin);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_COORDINATE_SYSTEM_STREAM_H_
