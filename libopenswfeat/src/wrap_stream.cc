// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "wrap_stream.h"

#include <algorithm>

#include "object_stream.h"
#include "reference_stream.h"

// A wrap has these settings behind a compressed body and, if it is stored
// inside, its sketch:
//
//   number of the sketch, u32 one, f64 thickness, u8 type, 5 zeros, pull
//   direction or u16 zero, dimension with the thickness or u16 zero, u32
//   reversed, 8 zeros, u32 number of faces, references to the faces
//
// The last fields are
//
//   u32 version or zero, 10 zeros, u32 method, u32 mesh factor, u32 zero

namespace openswfeat::internal {
namespace {

std::optional<WrapType> ToWrapType(uint8_t value) {
  switch (value) {
    case 0:
      return WrapType::kEmboss;
    case 1:
      return WrapType::kDeboss;
    case 2:
      return WrapType::kScribe;
    default:
      return std::nullopt;
  }
}

struct Settings {
  StoredWrap stored;
  bool has_pull_direction = false;
  std::size_t end = 0;
};

std::optional<Settings> ReadSettings(std::span<const uint8_t> data,
                                     std::size_t at) {
  constexpr double kMinThickness = 1e-7, kMaxThickness = 1e3;
  Cursor in(data, at);
  const auto sketch = ReadNumber(in);
  if (!sketch || in.U32() != 1) return std::nullopt;
  const double thickness = in.F64();
  const auto type = ToWrapType(in.U8());
  in.Zeros(5);
  if (!in.ok() || !type ||
      !(thickness > kMinThickness && thickness < kMaxThickness))
    return std::nullopt;
  Settings settings;
  settings.stored.sketch_number = *sketch;
  settings.stored.at = at;
  settings.stored.wrap.type = *type;
  settings.stored.wrap.thickness = thickness;
  settings.end = in.at();
  settings.has_pull_direction = in.U16() != 0;
  if (!in.ok()) return std::nullopt;
  return settings;
}

std::optional<Settings> FindSettings(std::span<const uint8_t> data,
                                     std::size_t begin) {
  std::optional<Settings> found;
  for (std::size_t at = begin; at < data.size(); ++at) {
    auto settings = ReadSettings(data, at);
    if (!settings) continue;
    if (found) return std::nullopt;
    found = std::move(settings);
  }
  return found;
}

// Reads the number in front of the first face and whether the wrap is reversed.
//
// @param at Where the first face begins.
std::optional<bool> ReadIsReversed(std::span<const uint8_t> data,
                                   std::size_t at, std::size_t faces) {
  constexpr std::size_t kSize = 16;
  if (at < kSize) return std::nullopt;
  Cursor in(data, at - kSize);
  const uint32_t reversed = in.U32();
  in.Zeros(8);
  if (in.U32() != faces || !in.ok() || reversed > 1) return std::nullopt;
  return reversed == 1;
}

std::optional<WrapMethod> ReadMethod(Cursor in) {
  constexpr uint32_t kMinVersion = 1000, kMaxVersion = 100000;
  constexpr uint32_t kMaxMeshFactor = 10;
  const uint32_t version = in.U32();
  in.Zeros(10);
  const uint32_t method = in.U32();
  const uint32_t mesh_factor = in.U32();
  in.Zeros(4);
  const bool is_version =
      version == 0 || (version >= kMinVersion && version <= kMaxVersion);
  if (!in.ok() || !is_version || method > 1 || mesh_factor == 0 ||
      mesh_factor > kMaxMeshFactor)
    return std::nullopt;
  return method == 0 ? WrapMethod::kAnalytical : WrapMethod::kSplineSurface;
}

// Other fields behind the last face can look the same, but these are the last.
std::optional<WrapMethod> FindMethod(std::span<const uint8_t> data,
                                     std::size_t begin) {
  for (std::size_t at = data.size(); at-- > begin;)
    if (const auto method = ReadMethod(Cursor(data, at))) return method;
  return std::nullopt;
}

// The class of the reference is not always certain, but it can only be a face.
ParentReference ToWrappedFace(const ParentReader& parents,
                              std::span<const Feature> known,
                              const StoredReference& stored, std::size_t end) {
  if (stored.is_on_body && parents.FindType(stored) == ParentType::kUnknown)
    return ParentReader::ToFace(known, stored);
  return parents.ToParent(known, stored, end);
}

}  // namespace

std::optional<StoredWrap> ReadWrap(std::span<const uint8_t> data,
                                   const TagFinder& tags,
                                   const ParentReader& parents,
                                   const FaceReader& faces,
                                   std::span<const Feature> known,
                                   std::size_t begin, std::size_t end) {
  const auto inside = data.first(end);
  auto settings = FindSettings(inside, begin);
  if (!settings) return std::nullopt;
  auto& wrap = settings->stored.wrap;
  const auto references = FindReferences(data, faces, settings->end, end);
  std::size_t first = 0;
  for (; first < references.size() && !wrap.is_reversed; ++first)
    if (const auto at = FindReferenceBegin(tags, references[first]))
      wrap.is_reversed = ReadIsReversed(inside, *at, references.size() - first);
  // It is one behind the first face now.
  if (wrap.is_reversed) {
    --first;
    for (const auto& stored : std::span(references).subspan(first))
      wrap.faces.push_back(ToWrappedFace(parents, known, stored, end));
    wrap.method = FindMethod(inside, references.back().fields_end);
  }
  if (settings->has_pull_direction)
    wrap.pull_direction = wrap.is_reversed && first == 1
                              ? parents.ToParent(known, references[0], end)
                              : ParentReference{};
  return std::move(settings->stored);
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const Wrap& wrap) {
  return wrap.is_reversed && wrap.method && !wrap.faces.empty() &&
         std::ranges::all_of(wrap.faces,
                             [](const ParentReference& face) {
                               return face.type == ParentType::kFace &&
                                      IsComplete(face);
                             }) &&
         (!wrap.pull_direction || IsComplete(*wrap.pull_direction));
}

const char* ToString(WrapType type) noexcept {
  switch (type) {
    case WrapType::kEmboss:
      return "emboss";
    case WrapType::kDeboss:
      return "deboss";
    case WrapType::kScribe:
      return "scribe";
  }
  return "unknown";
}

const char* ToString(WrapMethod method) noexcept {
  switch (method) {
    case WrapMethod::kAnalytical:
      return "analytical";
    case WrapMethod::kSplineSurface:
      return "spline surface";
  }
  return "unknown";
}

}  // namespace openswfeat
