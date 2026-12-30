// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_PATTERN_H_
#define OPENSWFEAT_PATTERN_H_

/// @file
/// @brief The features that patterns and mirrors repeat.
#include <cstddef>
#include <vector>

#include "openswfeat/feature_id.h"

namespace openswfeat {

struct RepeatedFeature {
  FeatureId id;
  /// Position in ConfigurationFeatures::features. Always in front of the
  /// pattern.
  std::size_t index = 0;
  bool operator==(const RepeatedFeature&) const = default;
};

/// What a pattern or a mirror repeats.
struct RepeatedFeatures {
  /// In the order of the stream.
  std::vector<RepeatedFeature> features;
  /// Number of further features that are not known for certain.
  std::size_t unreadable = 0;
  bool operator==(const RepeatedFeatures&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_PATTERN_H_
