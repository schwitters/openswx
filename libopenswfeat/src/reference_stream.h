// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_REFERENCE_STREAM_H_
#define OPENSWFEAT_SRC_REFERENCE_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "face_reader.h"
#include "openswfeat/extrusion.h"

namespace openswfeat::internal {

/// What a feature refers to.
struct StoredReference {
  /// Absent if it cannot be read for certain. The number of a face is that of
  /// the feature that made it. A vertex has the number of one of its faces.
  std::optional<uint32_t> feature_number;
  /// It refers to a part of a body, and not to a feature such as a plane.
  bool is_on_body = false;
  /// Where the selected point is. Absent if it cannot be read for certain.
  /// Other references than those to points can have a meaningless one.
  std::optional<Point> point;
  /// Steps of the first face, without FaceStep::feature_index. Empty if they
  /// cannot be read for certain.
  std::vector<FaceStep> face;
};

/// Finds the references in a part of the stream, in their order.
[[nodiscard]] std::vector<StoredReference> FindReferences(
    std::span<const uint8_t> data, const FaceReader& reader, std::size_t begin,
    std::size_t end);

/// Finds where the common fields of the references end.
[[nodiscard]] std::vector<std::size_t> FindReferenceEnds(
    std::span<const uint8_t> data);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_REFERENCE_STREAM_H_
