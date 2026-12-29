// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_EXTRUSION_STREAM_H_
#define OPENSWFEAT_SRC_EXTRUSION_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "openswfeat/extrusion.h"

namespace openswfeat::internal {

/// @param value As in swEndConditions_e of the API.
[[nodiscard]] EndCondition ToEndCondition(uint32_t value);

/// A feature that an extrusion can follow.
struct ExtrusionOwner {
  std::size_t begin = 0;
  /// Index of the feature in the result. A feature can be stored several times.
  std::size_t feature_index = 0;
  /// False only if the class is known to be another one.
  bool can_be_extruded = false;
  /// Threads can be stored inside the feature that they belong to.
  bool is_thread = false;
};

struct ExtrusionStream {
  /// For each feature. Absent if there is none or if it is not certain.
  std::vector<std::optional<Extrusion>> features;
  /// Number of the extrusions of which the feature is not certain.
  std::size_t without_feature = 0;
};

/// @param owners In the order of the stream.
/// @param feature_count Greater than the index of each feature.
[[nodiscard]] ExtrusionStream ReadExtrusions(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const std::vector<ExtrusionOwner>& owners,
    std::size_t feature_count);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_EXTRUSION_STREAM_H_
