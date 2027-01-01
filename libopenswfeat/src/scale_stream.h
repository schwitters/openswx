// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SCALE_STREAM_H_
#define OPENSWFEAT_SRC_SCALE_STREAM_H_

// Reads features that scale bodies. Anywhere behind the name follow
//
//   18 zeros, u32 one if all factors are the same, three f64 factors,
//   u32 centre, u16 zero, u16 number of bodies

#include <cstdint>
#include <span>

#include "openswfeat/scale.h"

namespace openswfeat::internal {

/// @param feature From the name of the feature up to the next feature.
/// @return Without a factor if the fields are not there exactly once.
[[nodiscard]] Scale ReadScale(std::span<const uint8_t> feature);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SCALE_STREAM_H_
