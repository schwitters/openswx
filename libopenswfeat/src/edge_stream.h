// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_EDGE_STREAM_H_
#define OPENSWFEAT_SRC_EDGE_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "class_numbers.h"
#include "face_reader.h"
#include "openswfeat/edge.h"

namespace openswfeat::internal {

/// Whether features of this class replace edges.
[[nodiscard]] bool ReplacesEdges(std::string_view class_name);

struct StoredEdges {
  ReplacedEdges replaced;
  /// Positions of kFacesMark of the edges in `replaced`.
  std::vector<std::size_t> marks;
};

/// Reads the edges of one fillet or chamfer.
///
/// @param begin Where the feature begins.
/// @param end Where the next one begins.
/// @return The edges without FaceStep::feature_index. Nothing if they are not
/// where they are expected, as in a face fillet, which has no list of them.
[[nodiscard]] std::optional<StoredEdges> ReadReplacedEdges(
    std::span<const uint8_t> data, const TagFinder& tags,
    const FaceReader& faces, std::size_t begin, std::size_t end);

/// Reads a list of edges that starts behind a reference.
///
/// @param begin Where the fields in front of the list begin. They must not have
/// selected edges.
/// @param end Where the fields behind it begin.
/// @return As above.
[[nodiscard]] std::optional<StoredEdges> ReadEdgeList(
    std::span<const uint8_t> data, const TagFinder& tags,
    const FaceReader& faces, std::size_t begin, std::size_t end);

/// Reads the two faces that an edge is between.
///
/// @param mark Position of kFacesMark of the edge.
/// @return The edge without FaceStep::feature_index. Nothing if one of its
/// faces cannot be read for certain.
[[nodiscard]] std::optional<Edge> ReadEdge(std::span<const uint8_t> data,
                                           const FaceReader& faces,
                                           std::size_t mark);

/// Reads the edge that a feature refers to first, such as that of a thread.
///
/// @param begin Where the feature begins.
/// @param end Where the next one begins.
/// @return The edge without FaceStep::feature_index. Nothing if there is none
/// or if one of its two faces cannot be read for certain.
[[nodiscard]] std::optional<Edge> ReadFirstEdge(std::span<const uint8_t> data,
                                                const FaceReader& faces,
                                                std::size_t begin,
                                                std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_EDGE_STREAM_H_
