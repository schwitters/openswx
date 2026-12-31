// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_EQUATION_STREAM_H_
#define OPENSWFEAT_SRC_EQUATION_STREAM_H_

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

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_EQUATION_STREAM_H_
