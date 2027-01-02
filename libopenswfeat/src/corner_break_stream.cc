// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "corner_break_stream.h"

#include <algorithm>
#include <numbers>
#include <utility>
#include <vector>

#include "object_stream.h"
#include "reference_stream.h"

// A feature that breaks corners has
//
//   tag, u16 number of faces, references to them, tag, u16 number of edges,
//   references to them, u32 type, f64 size, dimension
//
// Without faces and edges, it trims corners of the flat sheet. Then follow
//
//   u32 only internal corners, tag, u16 number of corners, references to them,
//   u32 type of the relief, f64 its size, dimension
//
// A cross break has its sketch inside, a reference to its face, the number of
// the sketch and
//
//   moCrossBreakData_c, u32 one, f64 angle, f64 radius, empty text, u32
//   reversed

namespace openswfeat::internal {
namespace {

constexpr std::size_t kCountSize = 2;

bool IsSize(double value) {
  constexpr double kMin = 1e-7, kMax = 10;
  return value > kMin && value < kMax;
}

// Whether a dimension that is shown begins here.
bool IsDimension(Cursor in) {
  constexpr std::size_t kZeros = 14;
  if (!ReadClassTag(in)) return false;
  in.Zeros(kZeros);
  return in.ok();
}

// A number and a size in front of a dimension.
struct Settings {
  uint32_t type = 0;
  double size = 0;
  std::size_t begin = 0;
  std::size_t end = 0;
};

std::optional<Settings> ReadSettings(Cursor in) {
  constexpr uint32_t kMaxType = 2;
  Settings settings;
  settings.begin = in.at();
  settings.type = in.U32();
  settings.size = in.F64();
  settings.end = in.at();
  if (!in.ok() || settings.type > kMaxType || !IsSize(settings.size) ||
      !IsDimension(in))
    return std::nullopt;
  return settings;
}

std::optional<Settings> FindFirstSettings(std::span<const uint8_t> data,
                                          std::size_t begin) {
  for (std::size_t at = begin; at < data.size(); ++at)
    if (const auto settings = ReadSettings(Cursor(data, at))) return settings;
  return std::nullopt;
}

// @param at Where the first reference of the list begins.
bool IsList(std::span<const uint8_t> data, std::size_t at, std::size_t count) {
  return at >= kCountSize && Cursor(data, at - kCountSize).U16() == count;
}

// Where the tag and the number in front of a list begin.
//
// @param end Where the first reference begins, or what follows an empty list.
// @return Nothing if they do not belong to a list with this number.
std::optional<std::size_t> FindListBegin(std::span<const uint8_t> data,
                                         const TagFinder& tags, std::size_t end,
                                         std::size_t count) {
  if (!IsList(data, end, count)) return std::nullopt;
  const auto tag = tags.EndingAt(end - kCountSize);
  return tag ? std::optional(tag->begin) : std::nullopt;
}

// Whether the references are those of a list of faces and then one of edges.
// Each can be empty.
//
// @param end Where the fields behind both lists begin.
bool AreTwoLists(std::span<const uint8_t> data, const TagFinder& tags,
                 std::span<const StoredReference> references, std::size_t end) {
  const auto begin_of = [&](std::size_t i) {
    return i < references.size() ? FindReferenceBegin(tags, references[i])
                                 : std::optional(end);
  };
  for (std::size_t faces = 0; faces <= references.size(); ++faces) {
    const auto edge = begin_of(faces);
    if (!edge) continue;
    const auto edges =
        FindListBegin(data, tags, *edge, references.size() - faces);
    if (!edges) continue;
    const auto face = faces == 0 ? edges : begin_of(0);
    if (face && FindListBegin(data, tags, *face, faces)) return true;
  }
  return false;
}

struct List {
  std::vector<ParentReference> entries;
  /// Where the first reference begins.
  std::size_t begin = 0;
  /// Where the common fields of the last one end.
  std::size_t end = 0;
};

// Finds the list that the last ones of some references are. Empty if there is
// none.
List FindList(std::span<const uint8_t> data, const TagFinder& tags,
              const ParentReader& parents, std::span<const Feature> known,
              std::span<const StoredReference> references, std::size_t end) {
  for (std::size_t i = 0; i < references.size(); ++i) {
    const auto at = FindReferenceBegin(tags, references[i]);
    if (!at || !IsList(data, *at, references.size() - i)) continue;
    List list{{}, *at, references.back().fields_end};
    for (const auto& stored : references.subspan(i))
      list.entries.push_back(parents.ToParent(known, stored, end));
    return list;
  }
  return {};
}

std::optional<CornerBreakType> ToBreakType(uint32_t value) {
  // One known file has zero. Its body has cylinders with the size as radius.
  if (value <= 1) return CornerBreakType::kFillet;
  if (value == 2) return CornerBreakType::kChamfer;
  return std::nullopt;
}

CornerTrimRelief ToRelief(uint32_t value) {
  return value == 0   ? CornerTrimRelief::kCircular
         : value == 1 ? CornerTrimRelief::kSquare
                      : CornerTrimRelief::kBendWaist;
}

// Reads whether only internal corners are trimmed.
//
// @param at Where the first corner begins.
std::optional<bool> ReadIsInternal(std::span<const uint8_t> data,
                                   const TagFinder& tags, std::size_t at) {
  constexpr std::size_t kFlagSize = 4;
  const auto tag = tags.EndingAt(at - kCountSize);
  if (!tag || tag->begin < kFlagSize) return std::nullopt;
  const uint32_t flag = Cursor(data, tag->begin - kFlagSize).U32();
  if (flag > 1) return std::nullopt;
  return flag == 1;
}

// @param begin Behind the size of the broken corners.
std::optional<CornerTrim> ReadTrim(std::span<const uint8_t> data,
                                   const TagFinder& tags,
                                   const ParentReader& parents,
                                   const FaceReader& faces,
                                   std::span<const Feature> known,
                                   std::size_t begin) {
  auto references = FindReferences(data, faces, begin, data.size());
  std::erase_if(references, [](const StoredReference& stored) {
    return !stored.is_on_body;
  });
  auto list = FindList(data, tags, parents, known, references, data.size());
  if (list.entries.empty()) return std::nullopt;
  const auto is_internal = ReadIsInternal(data, tags, list.begin);
  const auto relief = FindFirstSettings(data, list.end);
  if (!is_internal || !relief) return std::nullopt;
  return CornerTrim{*is_internal, ToRelief(relief->type), relief->size,
                    std::move(list.entries)};
}

struct CrossSettings {
  CrossBreak cross;  // without its face
  std::size_t begin = 0;
};

std::optional<CrossSettings> ReadCrossSettings(std::span<const uint8_t> data,
                                               std::size_t at) {
  constexpr double kMaxRadius = 10;
  Cursor in(data, at);
  if (!ReadNumber(in) || !SkipClass(in, data) || in.U32() != 1)
    return std::nullopt;
  CrossSettings settings;
  auto& cross = settings.cross;
  cross.angle = in.F64();
  cross.radius = in.F64();
  const auto text = in.Text();
  const uint32_t reversed = in.U32();
  if (!in.ok() || !text.empty() || reversed > 1 ||
      !(cross.angle > 0 && cross.angle <= std::numbers::pi) ||
      !(cross.radius >= 0 && cross.radius < kMaxRadius))
    return std::nullopt;
  cross.is_reversed = reversed == 1;
  settings.begin = at;
  return settings;
}

}  // namespace

std::optional<CornerBreak> ReadCornerBreak(std::span<const uint8_t> data,
                                           const TagFinder& tags,
                                           const ParentReader& parents,
                                           const FaceReader& faces,
                                           std::span<const Feature> known,
                                           std::size_t begin, std::size_t end) {
  const auto inside = data.first(end);
  const auto settings = FindFirstSettings(inside, begin);
  if (!settings) return std::nullopt;
  auto references = FindReferences(data, faces, begin, settings->begin);
  std::erase_if(references, [](const StoredReference& stored) {
    return !stored.is_on_body;
  });
  if (!AreTwoLists(inside, tags, references, settings->begin))
    return std::nullopt;
  CornerBreak corners;
  corners.type = ToBreakType(settings->type);
  corners.size = settings->size;
  if (references.empty()) {
    corners.trim = ReadTrim(inside, tags, parents, faces, known, settings->end);
    if (!corners.trim) return std::nullopt;
    return corners;
  }
  for (const auto& stored : references)
    corners.entities.push_back(parents.ToParent(known, stored, end));
  return corners;
}

std::optional<CrossBreak> ReadCrossBreak(std::span<const uint8_t> data,
                                         const ParentReader& parents,
                                         const FaceReader& faces,
                                         std::span<const Feature> known,
                                         std::size_t begin, std::size_t end) {
  std::optional<CrossSettings> found;
  for (std::size_t at = begin; at < end; ++at) {
    const auto settings = ReadCrossSettings(data.first(end), at);
    if (!settings) continue;
    if (found) return std::nullopt;
    found = settings;
  }
  if (!found) return std::nullopt;
  const auto references = FindReferences(data, faces, begin, found->begin);
  if (!references.empty())
    found->cross.face = parents.ToParent(known, references.back(), end);
  return std::move(found->cross);
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const CornerBreak& corners) {
  const auto are_complete = [](const std::vector<ParentReference>& parents) {
    return !parents.empty() &&
           std::ranges::all_of(parents, [](const ParentReference& parent) {
             return IsComplete(parent);
           });
  };
  return corners.type &&
         are_complete(corners.trim ? corners.trim->corners : corners.entities);
}

bool IsComplete(const CrossBreak& cross) {
  return cross.face.type == ParentType::kFace && IsComplete(cross.face);
}

const char* ToString(CornerBreakType type) noexcept {
  switch (type) {
    case CornerBreakType::kFillet:
      return "fillet";
    case CornerBreakType::kChamfer:
      return "chamfer";
  }
  return "unknown";
}

const char* ToString(CornerTrimRelief relief) noexcept {
  switch (relief) {
    case CornerTrimRelief::kCircular:
      return "circular";
    case CornerTrimRelief::kSquare:
      return "square";
    case CornerTrimRelief::kBendWaist:
      return "bend waist";
  }
  return "unknown";
}

}  // namespace openswfeat
