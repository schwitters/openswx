// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_CHANGED_BODIES_H_
#define OPENSWFEAT_CHANGED_BODIES_H_

/// @file
/// @brief The bodies of parts that the features of an assembly have changed.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "openswfeat/component_reference.h"
#include "openswfeat/feature_id.h"

namespace openswfeat {

/// A body that features of an assembly have changed, for example with a hole
/// through several parts. The part file keeps the unchanged body.
struct ChangedBody {
  /// From the component that is directly in the assembly down to the part, as
  /// in AffectedComponent::path. Never empty.
  std::vector<ComponentReference> component;
  /// Stream of the assembly file below "Attachments/" with the changed body.
  /// Several changed bodies of a component can share a stream.
  std::string stream;
  /// The features that have changed it, in this order. Never empty.
  std::vector<FeatureId> features;
};

/// Reads the stream "Contents/Config-N-Attachment" of an assembly. The changes
/// of features that propagate to the parts are not in it.
///
/// @return Nothing unless the complete stream has a known layout.
[[nodiscard]] std::optional<std::vector<ChangedBody>> ReadChangedBodies(
    std::span<const uint8_t> data);

/// A component that a feature of an assembly has changed.
struct ChangedComponent {
  /// As in ChangedBody::component.
  std::vector<ComponentReference> path;
  std::size_t body_count = 0;
  bool operator==(const ChangedComponent&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_CHANGED_BODIES_H_
