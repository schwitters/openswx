// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_HELIX_STREAM_H_
#define OPENSWFEAT_SRC_HELIX_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "dimension_stream.h"
#include "openswfeat/helix.h"

namespace openswfeat::internal {

/// Reads a helix or a spiral.
///
/// @param parameters In the order of the stream.
/// @param begin Where the text with the name of the feature is.
/// @param end Where the next feature begins.
/// @return Nothing if the values are not there exactly once, or if they
/// contradict the dimensions.
[[nodiscard]] std::optional<Helix> ReadHelix(
    std::span<const uint8_t> data, const TagFinder& tags,
    const std::vector<Parameter>& parameters, std::size_t begin,
    std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_HELIX_STREAM_H_
