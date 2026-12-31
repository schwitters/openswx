// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_PATTERN_STREAM_H_
#define OPENSWFEAT_SRC_PATTERN_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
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

/// The class of a mirror that repeats whole bodies. RepeatsFeatures() does not
/// include it.
inline constexpr std::string_view kBodyMirrorClass = "moMirrorSolid_c";

/// Whether a mirror repeats single faces instead of features.
///
/// @param data The part of the stream with the mirror.
[[nodiscard]] bool RepeatsFaces(std::span<const uint8_t> data);

struct StoredPatternOptions {
  /// The faces are copied without solving the features again.
  bool copies_geometry = false;
  /// The positions of the skipped instances in both directions, as stored.
  std::vector<std::pair<uint32_t, uint32_t>> skipped;
};

/// Reads the options behind the lists of a pattern.
///
/// @param data The part of the stream with the pattern.
/// @return Nothing if they are not where they are expected.
[[nodiscard]] std::optional<StoredPatternOptions> ReadPatternOptions(
    std::span<const uint8_t> data);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_PATTERN_STREAM_H_
