// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SKETCH_USE_H_
#define OPENSWFEAT_SRC_SKETCH_USE_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "feature_numbers.h"
#include "openswfeat/feature_tree.h"

namespace openswfeat::internal {

/// Whether features of this class have sketches that ReadUsedSketches finds.
[[nodiscard]] bool UsesSketches(std::string_view class_name);

struct UsedSketches {
  std::vector<UsedSketch> sketches;
  /// Whether some or all of them are not certain.
  bool is_incomplete = false;
};

/// @param places In the order of the stream.
/// @param position The feature in `places`.
[[nodiscard]] UsedSketches ReadUsedSketches(
    std::span<const uint8_t> data, const std::vector<Feature>& features,
    const std::vector<FeaturePlace>& places, std::size_t position,
    FeatureNumbers& numbers);

/// Finds the edge of a body that is the path of a sweep.
///
/// @param feature The part of the stream with the sweep, from its name to the
/// next feature.
/// @return Position of kFacesMark of the edge. Nothing if the path is a sketch
/// or a curve, or if it is not certain.
[[nodiscard]] std::optional<std::size_t> FindPathEdge(
    std::span<const uint8_t> feature);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SKETCH_USE_H_
