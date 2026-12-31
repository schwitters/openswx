// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SWEEP_STREAM_H_
#define OPENSWFEAT_SRC_SWEEP_STREAM_H_

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "openswfeat/dimension.h"
#include "openswfeat/loft.h"
#include "openswfeat/sweep.h"

namespace openswfeat::internal {

/// Reads the options of a sweep, without its path.
///
/// @param feature The part of the stream with the feature, from its name to the
/// next feature.
/// @param dimensions Those of the feature.
/// @return Nothing if they are not found.
[[nodiscard]] std::optional<Sweep> ReadSweepOptions(
    std::span<const uint8_t> feature, const std::vector<Dimension>& dimensions);

/// The same for a loft.
[[nodiscard]] std::optional<Loft> ReadLoftOptions(
    std::span<const uint8_t> feature, const std::vector<Dimension>& dimensions);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SWEEP_STREAM_H_
