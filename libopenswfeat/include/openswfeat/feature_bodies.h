// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_FEATURE_BODIES_H_
#define OPENSWFEAT_FEATURE_BODIES_H_

/// @file
/// @brief The bodies that a feature works on.
#include <cstddef>
#include <vector>

#include "openswfeat/feature_id.h"

namespace openswfeat {

/// A body as a feature has left it.
struct BodyReference {
  /// The feature that has made the body or was the last to change it. Features
  /// without FeatureBodies, such as most fillets, do not count here.
  FeatureId feature_id;
  /// Position of this feature in ConfigurationFeatures::features.
  std::size_t feature_index = 0;
  /// Which one it is of FeatureBodies::result_count.
  std::size_t position = 0;

  bool operator==(const BodyReference&) const = default;
};

struct FeatureBodies {
  /// The number of bodies that the feature has made or changed. More than those
  /// in `changed` if it cuts a body into pieces, and less if it joins some.
  std::size_t result_count = 0;
  /// The bodies of earlier features that a cut removes material from, that a
  /// boss is merged with, and so on. Empty if the feature only makes new ones.
  /// These are the bodies that the feature had an effect on. Whether the user
  /// selected them or all bodies is not known.
  std::vector<BodyReference> changed;
  /// The number of changed bodies of which the feature is not known.
  std::size_t unreadable = 0;

  bool operator==(const FeatureBodies&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_FEATURE_BODIES_H_
