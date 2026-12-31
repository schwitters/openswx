// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "edge_stream.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>
#include <vector>

#include "class_numbers.h"
#include "object_stream.h"
#include "reference_stream.h"

// A fillet or chamfer first has the list of its new faces, a u16 with the
// number of its edges, and then one edge for each of these faces, in the same
// order. New faces at corners can be missing in both lists:
//
//   tag, u32 one, u32 zero, u32 number of faces, 4 bytes, 4 bytes,
//   kFacesMark, u16 zero, faces
//
// The edge is between the first two faces. The others are at its ends. A face
// that is stored already only has its number, and some entries are empty.
//
// The references to the selected edges follow. They have the same fields behind
// those that all references have in common, or only the number of an edge from
// the list. Other references, such as those of dimensions, look the same. Some
// references are in front of the list already. They have zero instead of the
// number of edges.
//
// The faces of a face fillet (moFaceBlendItem_c) have the same fields as an
// edge, but there is no number of edges in front of them.

namespace openswfeat::internal {
namespace {

constexpr std::size_t kOneOffset = 20;  // from the end of the tag to the mark

bool IsEdge(std::span<const uint8_t> data, std::size_t mark) {
  constexpr std::size_t kCountOffset = 12;
  constexpr uint32_t kMinFaces = 2;
  return mark >= kOneOffset && U32At(data, mark - kOneOffset) == 1 &&
         U32At(data, mark - kCountOffset) >= kMinFaces;
}

std::vector<std::size_t> FindEdges(std::span<const uint8_t> data) {
  std::vector<std::size_t> result;
  for (std::size_t at = 0;;) {
    const auto found = std::ranges::search(data.subspan(at), kFacesMark);
    if (found.empty()) return result;
    const auto mark = static_cast<std::size_t>(found.begin() - data.begin());
    at = mark + kFacesMark.size();
    if (IsEdge(data, mark)) result.push_back(mark);
  }
}

// Removes the edges in front of the first one that does not belong to a
// reference. Selected edges can be in front of it and behind the replaced ones.
void RemoveReferences(std::span<const uint8_t> data,
                      std::vector<std::size_t>& marks) {
  constexpr std::size_t kMaxReferenceFields = 60;
  const auto references = FindReferenceEnds(data);
  const auto is_reference = [&](std::size_t mark) {
    const auto next = std::ranges::upper_bound(references, mark);
    return next != references.begin() &&
           mark - *std::prev(next) < kMaxReferenceFields;
  };
  marks.erase(marks.begin(), std::ranges::find_if_not(marks, is_reference));
}

// The number of replaced edges, which is in front of the first one.
//
// @param mark That of the first edge.
std::size_t CountAt(std::span<const uint8_t> data, const TagFinder& tags,
                    std::size_t mark) {
  constexpr std::size_t kCountSize = 2;
  const auto edge = tags.EndingAt(mark - kOneOffset);
  if (!edge || edge->begin < kCountSize) return 0;
  return U16At(data, edge->begin - kCountSize);
}

// Reads as many edges as the number in front of the first one says.
//
// @param marks Those of the edges, relative to `begin`.
std::optional<StoredEdges> ReadEdges(std::span<const uint8_t> data,
                                     const TagFinder& tags,
                                     const FaceReader& faces, std::size_t begin,
                                     std::vector<std::size_t> marks) {
  // Selected edges can come first. They have zero in front of them.
  std::size_t count = 0;
  const auto first = std::ranges::find_if(marks, [&](std::size_t mark) {
    count = CountAt(data, tags, begin + mark);
    return count != 0;
  });
  marks.erase(marks.begin(), first);
  if (marks.empty() || count > marks.size()) return std::nullopt;
  marks.resize(count);
  StoredEdges result;
  for (const std::size_t mark : marks) {
    if (auto edge = ReadEdge(data, faces, begin + mark)) {
      result.replaced.edges.push_back(std::move(*edge));
      result.marks.push_back(begin + mark);
    } else {
      ++result.replaced.unreadable;
    }
  }
  return result;
}

}  // namespace

std::optional<Edge> ReadEdge(std::span<const uint8_t> data,
                             const FaceReader& faces, std::size_t mark) {
  Cursor in(data, mark + kFacesMark.size() + kFacesOffset);
  Edge edge;
  edge.first_face = faces.Read(in);
  if (edge.first_face.empty()) return std::nullopt;
  edge.second_face = faces.Read(in);
  if (edge.second_face.empty()) return std::nullopt;
  return edge;
}

bool ReplacesEdges(std::string_view class_name) {
  constexpr std::array<std::string_view, 3> kNames{"Fillet_c", "Chamfer_c",
                                                   "VarFillet_c"};
  return std::ranges::find(kNames, class_name) != kNames.end();
}

std::optional<StoredEdges> ReadReplacedEdges(std::span<const uint8_t> data,
                                             const TagFinder& tags,
                                             const FaceReader& faces,
                                             std::size_t begin,
                                             std::size_t end) {
  data = data.first(std::min(end, data.size()));
  begin = std::min(begin, data.size());
  auto marks = FindEdges(data.subspan(begin));
  RemoveReferences(data.subspan(begin), marks);
  return ReadEdges(data, tags, faces, begin, std::move(marks));
}

std::optional<StoredEdges> ReadEdgeList(std::span<const uint8_t> data,
                                        const TagFinder& tags,
                                        const FaceReader& faces,
                                        std::size_t begin, std::size_t end) {
  data = data.first(std::min(end, data.size()));
  begin = std::min(begin, data.size());
  return ReadEdges(data, tags, faces, begin, FindEdges(data.subspan(begin)));
}

std::optional<Edge> ReadFirstEdge(std::span<const uint8_t> data,
                                  const FaceReader& faces, std::size_t begin,
                                  std::size_t end) {
  data = data.first(std::min(end, data.size()));
  begin = std::min(begin, data.size());
  const auto found = std::ranges::search(data.subspan(begin), kFacesMark);
  const auto mark = static_cast<std::size_t>(found.begin() - data.begin());
  if (found.empty() || !IsEdge(data, mark)) return std::nullopt;
  return ReadEdge(data, faces, mark);
}

}  // namespace openswfeat::internal
