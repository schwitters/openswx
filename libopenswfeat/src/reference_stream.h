// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_REFERENCE_STREAM_H_
#define OPENSWFEAT_SRC_REFERENCE_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "component_chain.h"
#include "face_reader.h"
#include "openswfeat/extrusion.h"

namespace openswfeat::internal {

/// Size of the fields that all references have behind their tags.
inline constexpr std::size_t kReferenceFieldsSize = 79;

/// What a feature refers to.
struct StoredReference {
  /// Where the common fields of all references end.
  std::size_t fields_end = 0;
  /// Absent if it cannot be read for certain. The number of a face is that of
  /// the feature that made it. A vertex has the number of one of its faces.
  std::optional<uint32_t> feature_number;
  /// It refers to a part of a body, and not to a feature such as a plane.
  bool is_on_body = false;
  /// Where kFacesMark is, for a reference to a part of a body.
  std::optional<std::size_t> faces_mark;
  /// Where the selected point is. Absent if it cannot be read for certain.
  /// Other references than those to points can have a meaningless one.
  std::optional<Point> point;
  std::size_t point_end = 0;  // only if there is one
  /// Where the f64 behind the faces or the feature begin. They are a point, a
  /// line or a plane. Also known for older files, which have no `point`.
  std::optional<std::size_t> numbers_at;
  /// The user has reversed the side of the selected edge.
  bool is_flipped = false;
  /// Steps of the first face, without FaceStep::feature_index. Empty if they
  /// cannot be read for certain.
  std::vector<FaceStep> face;
  /// It refers to something in a component of the assembly. The features are
  /// those of its document then, and `is_flipped` is not known.
  bool is_in_component = false;
  /// Absent if it is not certain, and if there is none.
  std::optional<ComponentPath> component;
  /// Where the moChainComponent_c is. Only if there is a component.
  std::size_t component_at = 0;
};

/// Whether a feature with this end has a reference.
[[nodiscard]] bool HasReference(EndCondition condition);

/// Nothing if neither the feature nor the point is known.
[[nodiscard]] std::optional<LimitReference> ToLimitReference(
    const StoredReference& stored, bool is_point);

/// The same for the reference of an end.
[[nodiscard]] std::optional<LimitReference> ToReference(
    const StoredReference& stored, EndCondition condition);

/// Finds the references in a part of the stream, in their order.
///
/// @param chains Of an assembly. Without them, references to something in a
/// component are missing.
[[nodiscard]] std::vector<StoredReference> FindReferences(
    std::span<const uint8_t> data, const FaceReader& reader, std::size_t begin,
    std::size_t end, const ComponentChains* chains = nullptr);

/// Where the objects of a reference to a part of a body begin.
[[nodiscard]] std::optional<std::size_t> FindReferenceBegin(
    const TagFinder& tags, const StoredReference& stored);

/// Finds where the common fields of the references end.
[[nodiscard]] std::vector<std::size_t> FindReferenceEnds(
    std::span<const uint8_t> data);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_REFERENCE_STREAM_H_
