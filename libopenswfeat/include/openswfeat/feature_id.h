// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_FEATURE_ID_H_
#define OPENSWFEAT_FEATURE_ID_H_

/// @file
/// @brief Number of a feature.
#include <compare>
#include <cstdint>

namespace openswfeat {

/// Object number of a feature. It is the same in all configurations of a part,
/// but means nothing in another part.
struct FeatureId {
  uint32_t value = 0;
  auto operator<=>(const FeatureId&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_FEATURE_ID_H_
