// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_FEATURE_STREAM_H_
#define OPENSWFEAT_SRC_FEATURE_STREAM_H_

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "openswfeat/feature_tree.h"

namespace openswfeat::internal {

/// Reads `Contents/Config-N-ResolvedFeatures`.
///
/// @return Nothing if there are no features.
[[nodiscard]] std::optional<std::vector<Feature>> ReadFeatureStream(
    std::span<const uint8_t> data);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_FEATURE_STREAM_H_
