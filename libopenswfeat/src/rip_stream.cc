// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "rip_stream.h"

#include <utility>
#include <vector>

#include "edge_stream.h"
#include "object_stream.h"
#include "reference_stream.h"

// A rip has a list of edges:
//
//   u16 number, for each edge: smRipEdgeDirEntry_c, moCompEdge_c, tag, common
//   fields of a reference, edge, zeros, u32 direction, u16 zero
//
// Directly behind the last one are
//
//   tag, u16 one, u16, f64 gap

namespace openswfeat::internal {
namespace {

// The direction and the zero behind it.
constexpr std::size_t kDirectionSize = 6;

std::optional<RipDirection> ReadDirection(Cursor& in) {
  const uint32_t direction = in.U32();
  in.Zeros(2);
  if (!in.ok()) return std::nullopt;
  switch (direction) {
    case 0:
      return RipDirection::kCurrent;
    case 1:
      return RipDirection::kOther;
    case 2:
      return RipDirection::kBoth;
    default:
      return std::nullopt;
  }
}

// Where the smRipEdgeDirEntry_c of an edge begins.
std::optional<std::size_t> FindEntry(const TagFinder& tags,
                                     const StoredReference& edge) {
  auto object = tags.EndingAt(edge.fields_end - kReferenceFieldsSize);
  for (int i = 0; i < 2 && object; ++i) object = tags.EndingAt(object->begin);
  if (!object) return std::nullopt;
  return object->begin;
}

struct LastFields {
  RipDirection direction = RipDirection::kCurrent;
  double gap = 0;
};

// @return Nothing if the fields are not there exactly once.
std::optional<LastFields> FindLastFields(std::span<const uint8_t> data,
                                         std::size_t begin, std::size_t end) {
  constexpr double kMinGap = 1e-9, kMaxGap = 1;
  std::optional<LastFields> found;
  for (std::size_t at = begin; at < end; ++at) {
    Cursor in(data.first(end), at);
    const auto direction = ReadDirection(in);
    if (!direction || !ReadClassTag(in) || in.U16() != 1) continue;
    in.Skip(2);
    const double gap = in.F64();
    if (!in.ok() || !(gap > kMinGap && gap < kMaxGap)) continue;
    if (found) return std::nullopt;
    found = {*direction, gap};
  }
  return found;
}

}  // namespace

std::optional<Rip> ReadRip(std::span<const uint8_t> data, const TagFinder& tags,
                           const FaceReader& faces, std::size_t begin,
                           std::size_t end) {
  constexpr std::size_t kCountSize = 2;
  const auto references = FindReferences(data, faces, begin, end);
  if (references.empty()) return std::nullopt;
  std::vector<RipDirection> directions;
  for (std::size_t i = 0; i < references.size(); ++i) {
    const auto entry = FindEntry(tags, references[i]);
    if (!entry || *entry < begin + kDirectionSize) return std::nullopt;
    if (i == 0) {
      if (Cursor(data, *entry - kCountSize).U16() != references.size())
        return std::nullopt;
      continue;
    }
    Cursor in(data, *entry - kDirectionSize);
    const auto direction = ReadDirection(in);
    if (!direction) return std::nullopt;
    directions.push_back(*direction);
  }
  const auto last = FindLastFields(data, references.back().fields_end, end);
  if (!last) return std::nullopt;
  directions.push_back(last->direction);

  Rip rip;
  rip.gap = last->gap;
  for (std::size_t i = 0; i < references.size(); ++i) {
    const auto& mark = references[i].faces_mark;
    auto edge = mark ? ReadEdge(data, faces, *mark) : std::nullopt;
    if (edge)
      rip.edges.push_back({std::move(*edge), directions[i]});
    else
      ++rip.unreadable;
  }
  return rip;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const Rip& rip) {
  return !rip.edges.empty() && rip.unreadable == 0;
}

const char* ToString(RipDirection direction) noexcept {
  switch (direction) {
    case RipDirection::kCurrent:
      return "current";
    case RipDirection::kOther:
      return "other";
    case RipDirection::kBoth:
      return "both";
  }
  return "unknown";
}

}  // namespace openswfeat
