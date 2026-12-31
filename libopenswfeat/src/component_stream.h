// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_COMPONENT_STREAM_H_
#define OPENSWFEAT_SRC_COMPONENT_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "openswfeat/component_pattern.h"
#include "openswfeat/pattern.h"

namespace openswfeat::internal {

/// The instance of a pattern that a component is.
struct ComponentOrigin {
  PatternPosition position;
  /// StoredComponent::number of the component that it repeats.
  uint32_t seed_number = 0;
};

struct StoredComponent {
  ComponentReference component;
  /// The number of the object, which other objects refer to it with.
  uint32_t number = 0;
  std::optional<BodyTransform> placement;
  /// The pattern or mirror that has made it. Absent if the user has inserted
  /// it.
  std::optional<FeatureId> made_by;
  /// Absent if `made_by` is, and if it cannot be read for certain.
  std::optional<ComponentOrigin> origin;
};

/// Reads the components from the stream `Contents/Config-N` of an assembly. A
/// component that cannot be read is missing.
///
/// @param patterns All patterns and mirrors that can have made some.
[[nodiscard]] std::vector<StoredComponent> ReadComponents(
    std::span<const uint8_t> configuration_data,
    std::span<const FeatureId> patterns);

struct StoredSeeds {
  /// StoredComponent::number of each component. If there are others, these are
  /// the numbers of patterns.
  std::vector<uint32_t> numbers;
  /// The same with the components of these patterns instead. Absent if there is
  /// no such list, as in a mirror.
  std::optional<std::vector<uint32_t>> components;
  /// Behind the lists.
  std::size_t end = 0;
};

/// Finds what a pattern or a mirror repeats.
///
/// @param data The stream `Contents/Config-N-ResolvedFeatures`.
/// @param begin Where the text with the name of the feature is.
/// @param end Where the next feature begins.
/// @return Nothing if there is no list with at least one of the components.
[[nodiscard]] std::optional<StoredSeeds> FindSeeds(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end,
    const std::vector<StoredComponent>& components);

/// @param skipped Instances to leave out.
[[nodiscard]] RepeatedComponents ToRepeatedComponents(
    const StoredSeeds& seeds, FeatureId pattern,
    std::span<const SkippedInstance> skipped,
    const std::vector<StoredComponent>& components);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_COMPONENT_STREAM_H_
