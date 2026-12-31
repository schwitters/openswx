// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_EQUATION_STREAM_H_
#define OPENSWFEAT_SRC_EQUATION_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "openswfeat/equation.h"
#include "openswfeat/feature_tree.h"

namespace openswfeat::internal {

/// A dimension that an equation has instead of its feature.
struct FeatureDimension {
  FeatureId feature_id;
  Dimension dimension;
};

struct EquationStream {
  Equations equations;
  std::vector<FeatureDimension> dimensions;
};

/// Reads the equations of a configuration.
///
/// @param data The stream "Contents/Config-N".
/// @param features Those of the configuration, to find features and
/// dimensions. Can be empty.
/// @return Nothing if equations are stored but cannot be read. Without
/// equations, the list is empty.
[[nodiscard]] std::optional<EquationStream> ReadEquations(
    std::span<const uint8_t> data, std::span<const Feature> features);

/// Where the geometry of a sketch is, if an equation has it.
struct EquationSketch {
  FeatureId feature_id;
  std::size_t begin = 0;
  std::size_t end = 0;
};

/// Finds the places of the stream "Contents/Config-N" that can have a sketch,
/// because an equation sets or uses one of its dimensions.
///
/// @return Also places without a sketch, and several for a feature.
[[nodiscard]] std::vector<EquationSketch> FindEquationSketches(
    std::span<const uint8_t> data, std::span<const Feature> features);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_EQUATION_STREAM_H_
