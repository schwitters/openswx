// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_PATTERN_STREAM_H_
#define OPENSWFEAT_SRC_PATTERN_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace openswfeat::internal {

/// Whether features of this class repeat others.
[[nodiscard]] bool RepeatsFeatures(std::string_view class_name);

/// Reads the numbers of the objects that a pattern repeats.
///
/// @param data The part of the stream with the pattern.
/// @return Nothing if the list is not where it is expected.
[[nodiscard]] std::optional<std::vector<uint32_t>> ReadRepeatedNumbers(
    std::span<const uint8_t> data);

/// @param data The part of the stream with the pattern.
/// @return The number of bodies that the pattern repeats. Zero if it does not
/// repeat bodies or if this is not certain.
[[nodiscard]] std::size_t CountRepeatedBodies(std::span<const uint8_t> data);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_PATTERN_STREAM_H_
