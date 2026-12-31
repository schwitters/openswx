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
#include "face_reader.h"
#include "object_search.h"
#include "openswfeat/dimension.h"
#include "openswfeat/extrusion.h"

namespace openswfeat::internal {

/// @param value As in swEndConditions_e of the API.
[[nodiscard]] EndCondition ToEndCondition(uint32_t value);

struct ExtrusionStream {
  /// For each feature. Absent if there is none or if it is not certain.
  std::vector<std::optional<Extrusion>> features;
  /// Number of the extrusions of which the feature is not certain.
  std::size_t without_feature = 0;
};

/// @return Where the ends of extrusions are for certain.
[[nodiscard]] std::vector<std::size_t> FindExtrusionEnds(
    std::span<const uint8_t> data, const StreamClasses& stream_classes);

/// @param owners In the order of the stream.
/// @param feature_count Greater than the index of each feature.
[[nodiscard]] ExtrusionStream ReadExtrusions(
    std::span<const uint8_t> data, const StreamClasses& stream_classes,
    const FaceReader& faces, const std::vector<ObjectOwner>& owners,
    std::size_t feature_count);

/// Sets the angles and thicknesses from the dimensions of the feature.
void SetSizes(const std::vector<Dimension>& dimensions, Extrusion& extrusion);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_EXTRUSION_STREAM_H_
