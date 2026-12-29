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

// A fillet or chamfer first has the list of its new faces and then one edge for
// each of them, in the same order:
//
//   tag, u32 one, u32 zero, u32 number of faces, 4 bytes, 4 bytes,
//   kFacesMark, u16 zero, faces
//
// The edge is between the first two faces. The others are at its ends. A face
// that is stored already only has its number, and some entries are empty.
//
// The references to the selected edges follow. They have the same fields behind
// those that all references have in common, or only the number of an edge from
// the list. Other references, such as those of dimensions, look the same.

namespace openswfeat::internal {
namespace {

// Where the lists of faces of the edges begin, behind the mark.
struct EdgeLists {
  std::vector<std::size_t> replaced;
  /// They are not all in one place.
  bool is_scattered = false;
};

bool IsEdge(std::span<const uint8_t> data, std::size_t mark) {
  constexpr std::size_t kOneOffset = 20, kCountOffset = 12;
  constexpr uint32_t kMinFaces = 2;
  return mark >= kOneOffset && U32At(data, mark - kOneOffset) == 1 &&
         U32At(data, mark - kCountOffset) >= kMinFaces;
}

EdgeLists FindEdges(std::span<const uint8_t> data) {
  constexpr std::size_t kMaxReferenceFields = 60;
  const auto references = FindReferenceEnds(data);
  const auto is_reference = [&](std::size_t mark) {
    const auto next = std::ranges::upper_bound(references, mark);
    return next != references.begin() &&
           mark - *std::prev(next) < kMaxReferenceFields;
  };
  EdgeLists result;
  bool has_ended = false;
  for (std::size_t at = 0;;) {
    const auto found = std::ranges::search(data.subspan(at), kFacesMark);
    if (found.empty()) return result;
    const auto mark = static_cast<std::size_t>(found.begin() - data.begin());
    at = mark + kFacesMark.size();
    if (!IsEdge(data, mark)) continue;
    if (is_reference(mark)) {
      has_ended = !result.replaced.empty();
      continue;
    }
    result.is_scattered = result.is_scattered || has_ended;
    result.replaced.push_back(at);
  }
}

}  // namespace

bool ReplacesEdges(std::string_view class_name) {
  constexpr std::array<std::string_view, 3> kNames{"Fillet_c", "Chamfer_c",
                                                   "VarFillet_c"};
  return std::ranges::find(kNames, class_name) != kNames.end();
}

std::optional<ReplacedEdges> ReadReplacedEdges(std::span<const uint8_t> data,
                                               const FaceReader& faces,
                                               std::size_t begin,
                                               std::size_t end) {
  data = data.first(std::min(end, data.size()));
  begin = std::min(begin, data.size());
  const auto lists = FindEdges(data.subspan(begin));
  if (lists.replaced.empty() || lists.is_scattered) return std::nullopt;
  ReplacedEdges result;
  for (const std::size_t at : lists.replaced) {
    Cursor in(data, begin + at + kFacesOffset);
    Edge edge;
    edge.first_face = faces.Read(in);
    if (!edge.first_face.empty()) edge.second_face = faces.Read(in);
    if (edge.second_face.empty())
      ++result.unreadable;
    else
      result.edges.push_back(std::move(edge));
  }
  return result;
}

}  // namespace openswfeat::internal
