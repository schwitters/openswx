// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "fillet_stream.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>
#include <variant>

#include "edge_stream.h"
#include "object_stream.h"
#include "openswfeat/face_history.h"

// The edges that a fillet or chamfer replaces are described in edge_stream.cc.
// Behind them are lists of what the user has selected:
//
//   tag, u16 count, references
//
// The first list has edges, the second one faces. A reference to an edge only
// has the number of an object, which is one of the replaced edges. The highest
// bit of the u32 behind the tags of a reference tells that it is flipped.
//
// Each size of a fillet is an object with dimensions. The reference to its edge
// or face is behind the first dimension, so that a dimension without a
// reference belongs to the one in front of it. The settings follow the sizes:
//
//   u8 propagates, 7 zeros, u8 zero to two, u8 two, u8 one for edges, two for
//   faces or 32 for an asymmetric face fillet, 5 zeros, u8 one if there is one
//   size for all, u32 continuous curvature, f64 1/2, f64 1/2
//
// The first u8 of these three is two for edges and for a full round fillet. At
// the end of the feature are
//
//   u8 is asymmetric, u32 profile, u32 profile, 3 zeros
//
// A face fillet first has a list for each set of faces. It has its second
// radius behind the settings.
//
// A variable radius has no such settings. The sizes at the ends of the edges
// have a reference to a vertex, followed by u16 version, 6 zeros, u32 one and
// the point. The sizes between them have two references to the edge. Behind the
// point of the second one is the position in percent.
//
// Behind the dimensions of a chamfer are u8 10, u8 propagates and a reference.

namespace openswfeat::internal {
namespace {

constexpr std::size_t kNumberSize = 8;  // of a f64

struct Settings {
  std::size_t begin = 0;
  FilletType type = FilletType::kConstantRadius;
  bool propagates = false;
  bool has_one_size = false;
  bool is_curvature_continuous = false;
};

std::optional<bool> ToFlag(uint32_t value) {
  return value > 1 ? std::nullopt : std::optional(value == 1);
}

std::optional<FilletType> ToType(uint8_t kind, uint8_t second, uint8_t items) {
  constexpr uint8_t kEdges = 1, kFaces = 2, kAsymmetricFaces = 32, kMax = 2;
  if (second != kMax || kind > kMax) return std::nullopt;
  if (items == kEdges && kind == kMax) return FilletType::kConstantRadius;
  if (items == kAsymmetricFaces && kind != kMax) return FilletType::kFace;
  if (items != kFaces) return std::nullopt;
  return kind == kMax ? FilletType::kFullRound : FilletType::kFace;
}

std::optional<Settings> ReadSettings(std::span<const uint8_t> data,
                                     std::size_t at) {
  Cursor in(data, at);
  Settings settings;
  settings.begin = at;
  const auto propagates = ToFlag(in.U8());
  in.Zeros(7);
  const uint8_t kind = in.U8();
  const uint8_t second = in.U8();
  const auto type = ToType(kind, second, in.U8());
  in.Zeros(5);
  const auto has_one_size = ToFlag(in.U8());
  const auto is_continuous = ToFlag(in.U32());
  if (!in.ok() || !propagates || !type || !has_one_size || !is_continuous)
    return std::nullopt;
  settings.type = *type;
  settings.propagates = *propagates;
  settings.has_one_size = *has_one_size;
  settings.is_curvature_continuous = *is_continuous;
  return settings;
}

// @return Nothing if there are none or several ones.
std::optional<Settings> FindSettings(std::span<const uint8_t> data,
                                     std::size_t begin, std::size_t end) {
  constexpr std::size_t kSize = 21;
  constexpr std::array<uint8_t, 2 * kNumberSize> kHalves{
      0, 0, 0, 0, 0, 0, 0xe0, 0x3f, 0, 0, 0, 0, 0, 0, 0xe0, 0x3f};
  std::optional<Settings> result;
  for (std::size_t at = begin; at < end;) {
    const auto found = std::ranges::search(data.subspan(at, end - at), kHalves);
    if (found.empty()) break;
    const auto halves = static_cast<std::size_t>(found.begin() - data.begin());
    at = halves + 1;
    if (halves < begin + kSize) continue;
    const auto settings = ReadSettings(data, halves - kSize);
    if (!settings) continue;
    if (result) return std::nullopt;
    result = settings;
  }
  return result;
}

struct Section {
  bool is_asymmetric = false;
  FilletProfile profile = FilletProfile::kUnknown;
};

FilletProfile ToProfile(uint32_t value) {
  switch (value) {
    case 0:
      return FilletProfile::kCircular;
    case 1:
      return FilletProfile::kConicRho;
    case 2:
      return FilletProfile::kConicRadius;
    case 3:
      return FilletProfile::kChamfer;
    default:
      return FilletProfile::kUnknown;
  }
}

// @param end That of the feature.
std::optional<Section> ReadSection(std::span<const uint8_t> data,
                                   std::size_t end) {
  constexpr std::size_t kSize = 12, kStreamEnd = 4;
  // The last feature has the end of the stream behind it.
  if (end == data.size()) end -= std::min(end, kStreamEnd);
  if (end < kSize) return std::nullopt;
  Cursor in(data.first(end), end - kSize);
  const auto is_asymmetric = ToFlag(in.U8());
  const uint32_t profile = in.U32();
  const uint32_t copy = in.U32();
  in.Zeros(3);
  if (!in.ok() || !is_asymmetric || profile != copy) return std::nullopt;
  return Section{*is_asymmetric, ToProfile(profile)};
}

std::optional<double> ToLength(const DimensionValue& value) {
  const auto* length = std::get_if<Length>(&value);
  return length == nullptr ? std::nullopt : std::optional(length->metres);
}

// @param sizes The dimensions of one size.
template <typename Sizes>
std::optional<FilletSize> ToSize(const Sizes& sizes, const Section& section) {
  const bool has_conic = section.profile == FilletProfile::kConicRho ||
                         section.profile == FilletProfile::kConicRadius;
  const std::size_t count =
      1 + (section.is_asymmetric ? 1 : 0) + (has_conic ? 1 : 0);
  if (sizes.size() != count) return std::nullopt;
  const auto radius = ToLength(sizes.front().value);
  if (!radius) return std::nullopt;
  FilletSize size;
  size.radius = *radius;
  if (section.is_asymmetric) {
    size.second_radius = ToLength(sizes[1].value);
    if (!size.second_radius) return std::nullopt;
  }
  if (section.profile == FilletProfile::kConicRadius) {
    size.conic = ToLength(sizes.back().value);
    if (!size.conic) return std::nullopt;
  } else if (section.profile == FilletProfile::kConicRho) {
    const auto* rho = std::get_if<Factor>(&sizes.back().value);
    if (rho == nullptr) return std::nullopt;
    size.conic = rho->value;
  }
  return size;
}

// Splits the dimensions before each one that has references.
//
// @return Empty if the first one has none.
template <typename Size>
std::vector<std::span<const Size>> ToGroups(const std::vector<Size>& sizes) {
  std::vector<std::span<const Size>> groups;
  for (std::size_t i = 0; i < sizes.size();) {
    if (sizes[i].references.empty()) return {};
    std::size_t next = i + 1;
    while (next < sizes.size() && sizes[next].references.empty()) ++next;
    groups.push_back(std::span(sizes).subspan(i, next - i));
    i = next;
  }
  return groups;
}

// Finds the point of a vertex, which is behind its faces.
std::optional<Point> FindVertexPoint(std::span<const uint8_t> data,
                                     const StoredReference& vertex,
                                     std::size_t end) {
  constexpr std::size_t kVersionSize = 2, kZeros = 6;
  if (!vertex.faces_mark || end > data.size()) return std::nullopt;
  std::array<uint8_t, kVersionSize + kZeros + 4> mark{};
  std::ranges::copy(data.subspan(vertex.fields_end, kVersionSize),
                    mark.begin());
  mark[kVersionSize + kZeros] = 1;
  const std::size_t begin = *vertex.faces_mark + kFacesMark.size();
  if (begin > end) return std::nullopt;
  const auto found =
      std::ranges::search(data.subspan(begin, end - begin), mark);
  if (found.empty()) return std::nullopt;
  Cursor in(data.first(end),
            static_cast<std::size_t>(found.end() - data.begin()));
  const Point point{in.F64(), in.F64(), in.F64()};
  constexpr double kMaxCoordinate = 1e4;  // metres
  for (const double value : {point.x, point.y, point.z})
    if (!(std::abs(value) <= kMaxCoordinate)) return std::nullopt;
  return in.ok() ? std::optional(point) : std::nullopt;
}

bool IsVertex(std::span<const uint8_t> data, const StoredReference& stored) {
  constexpr std::size_t kNumberOffset = 20;  // back from the mark
  constexpr uint32_t kNoNumber = 0xffffffff;
  return stored.faces_mark &&
         U32At(data, *stored.faces_mark - kNumberOffset) == kNoNumber;
}

// The number of the object that a reference only names.
std::optional<uint32_t> ReadObjectNumber(std::span<const uint8_t> data,
                                         const StoredReference& stored) {
  constexpr std::size_t kVersionSize = 4;
  if (stored.fields_end >= data.size()) return std::nullopt;
  // Older files have no version.
  const bool has_version = data[stored.fields_end] != 0;
  Cursor in(data, stored.fields_end + (has_version ? kVersionSize : 0));
  in.Zeros(1);
  return ReadNumber(in);
}

}  // namespace

FilletReader::FilletReader(std::span<const uint8_t> data,
                           const StreamClasses& classes,
                           const FaceReader& faces,
                           const std::vector<Parameter>& parameters)
    : data_(data),
      faces_(faces),
      parameters_(parameters),
      parents_(data, classes, faces),
      tags_(data, classes.declarations) {}

std::optional<std::vector<FilletReader::Size>> FilletReader::ReadSizes(
    const Feature& feature, const FilletPlace& place,
    std::size_t references_end) const {
  std::vector<Size> sizes;
  for (const auto& parameter : parameters_) {
    if (parameter.object.begin < place.begin ||
        parameter.object.begin >= place.end)
      continue;
    // Two dimensions with the same name could not be told apart.
    if (std::ranges::count(feature.dimensions, parameter.name,
                           &Dimension::name) != 1)
      return std::nullopt;
    const auto& dimension = *std::ranges::find(
        feature.dimensions, parameter.name, &Dimension::name);
    sizes.push_back({.begin = parameter.dimension ? parameter.dimension->begin
                                                  : parameter.object.begin,
                     .value_end = parameter.value_at + kNumberSize,
                     .value = dimension.value,
                     .references = {}});
  }
  if (sizes.size() != feature.dimensions.size()) return std::nullopt;
  for (std::size_t i = 0; i < sizes.size(); ++i) {
    const std::size_t end = std::min(
        i + 1 < sizes.size() ? sizes[i + 1].begin : place.end, references_end);
    if (sizes[i].value_end < end)
      sizes[i].references =
          FindReferences(data_, faces_, sizes[i].value_end, end);
  }
  return sizes;
}

std::optional<std::size_t> FilletReader::FindBegin(
    const StoredReference& stored) const {
  const auto last = tags_.EndingAt(stored.fields_end - kReferenceFieldsSize);
  const auto component = last ? tags_.EndingAt(last->begin) : std::nullopt;
  return component ? std::optional(component->begin) : std::nullopt;
}

// The replaced edges are the selected ones and those that follow smoothly. The
// last one is always a selected one, with the greatest number of these.
std::vector<uint32_t> FilletReader::FindEdgeNumbers(
    const FilletPlace& place) const {
  if (place.edge_marks.empty()) return {};
  std::vector<uint32_t> used;
  for (const auto& stored :
       FindReferences(data_, faces_, place.edge_marks.back(), place.end)) {
    if (stored.faces_mark) continue;
    const auto number = ReadObjectNumber(data_, stored);
    if (!number) return {};
    used.push_back(*number);
  }
  return faces_.FindEdgeNumbers(place.edge_marks, used)
      .value_or(std::vector<uint32_t>{});
}

std::optional<std::size_t> FilletReader::FindEdge(
    const Context& context, const StoredReference& stored) const {
  const auto& [features, place, numbers] = context;
  const auto& replaced = features.back().replaced_edges;
  if (!replaced || replaced->edges.size() != place.edge_marks.size())
    return std::nullopt;
  if (!stored.faces_mark) {
    const auto number = ReadObjectNumber(data_, stored);
    if (!number) return std::nullopt;
    const auto found = std::ranges::find(numbers, *number);
    if (found == numbers.end()) return std::nullopt;
    return static_cast<std::size_t>(found - numbers.begin());
  }
  auto edge = ReadEdge(data_.first(place.end), faces_, *stored.faces_mark);
  if (!edge) return std::nullopt;
  // The other ones have FaceStep::feature_index already.
  const auto is_same = [&](const Edge& other) {
    return IsSameFace(other.first_face, edge->first_face) &&
           IsSameFace(other.second_face, edge->second_face);
  };
  const auto& edges = replaced->edges;
  if (std::ranges::count_if(edges, is_same) != 1) return std::nullopt;
  return static_cast<std::size_t>(std::ranges::find_if(edges, is_same) -
                                  edges.begin());
}

EdgeSelection FilletReader::ReadSelection(const Context& context,
                                          const StoredReference& stored) const {
  const auto known = context.features.first(context.features.size() - 1);
  EdgeSelection selection;
  if (stored.faces_mark && parents_.FindType(stored) == ParentType::kFace)
    selection.face = parents_.ToFace(known, stored);
  else
    selection.edge = FindEdge(context, stored);
  return selection;
}

// The count of a list is in front of its first reference.
std::vector<std::vector<ParentReference>> FilletReader::ReadFaceSets(
    std::span<const Feature> features, std::size_t begin,
    std::size_t end) const {
  constexpr std::size_t kCountSize = 2;
  const auto known = features.first(features.size() - 1);
  const auto references = FindReferences(data_, faces_, begin, end);
  std::vector<std::vector<ParentReference>> sets;
  for (std::size_t i = 0; i < references.size();) {
    const auto first = FindBegin(references[i]);
    if (!first || *first < kCountSize) return {};
    const std::size_t count = U16At(data_, *first - kCountSize);
    if (count == 0 || count > references.size() - i) return {};
    auto& set = sets.emplace_back();
    for (const auto& stored : std::span(references).subspan(i, count)) {
      if (!stored.is_on_body) return {};
      set.push_back(parents_.ToFace(known, stored));
    }
    i += count;
  }
  return sets;
}

bool FilletReader::ReadVariableSize(const Context& context, Group group,
                                    std::size_t end, Fillet& fillet) const {
  constexpr double kPercent = 100;
  const auto size = ToSize(group, {.is_asymmetric = group.size() > 1,
                                   .profile = FilletProfile::kUnknown});
  if (!size) return false;
  const auto& references = group.front().references;
  if (IsVertex(data_, references.front())) {
    // Further references can follow the last size.
    const auto point = FindVertexPoint(data_, references.front(), end);
    if (point) fillet.vertices.push_back({*size, *point});
    return point.has_value();
  }
  // How the second radius would be stored is not known.
  if (group.size() != 1 || references.size() != 2) return false;
  const auto& start = references.back();
  if (!start.point) return false;
  Cursor in(data_.first(end), start.point_end);
  const double position = in.F64() / kPercent;
  if (!in.ok() || !(position > 0 && position < 1)) return false;
  fillet.control_points.push_back({*size,
                                   ReadSelection(context, references.front()),
                                   *start.point, position});
  return true;
}

Fillet FilletReader::ReadVariableFillet(const Context& context) const {
  const std::size_t feature_end = context.place.end;
  Fillet fillet;
  fillet.type = FilletType::kVariableRadius;
  const auto sizes =
      ReadSizes(context.features.back(), context.place, feature_end);
  if (!sizes) return fillet;
  const auto groups = ToGroups(*sizes);
  for (std::size_t i = 0; i < groups.size(); ++i) {
    const std::size_t end =
        i + 1 < groups.size() ? groups[i + 1].front().begin : feature_end;
    if (ReadVariableSize(context, groups[i], end, fillet)) continue;
    fillet.vertices.clear();
    fillet.control_points.clear();
    break;
  }
  return fillet;
}

std::optional<Fillet> FilletReader::ReadFillet(
    std::span<const Feature> features, const FilletPlace& place) const {
  const auto& feature = features.back();
  const Context context{features, place, FindEdgeNumbers(place)};
  if (feature.class_name == "VarFillet_c") return ReadVariableFillet(context);
  const auto settings = FindSettings(data_, place.begin, place.end);
  if (!settings) return std::nullopt;
  Fillet fillet;
  fillet.type = settings->type;
  fillet.propagates = settings->propagates;
  const auto section = ReadSection(data_, place.end);
  if (section) fillet.profile = section->profile;
  if (settings->is_curvature_continuous)
    fillet.profile = FilletProfile::kCurvatureContinuous;
  const auto sizes = ReadSizes(feature, place, settings->begin);
  if (settings->type != FilletType::kConstantRadius) {
    const std::size_t end =
        sizes && !sizes->empty() ? sizes->front().begin : settings->begin;
    fillet.face_sets =
        ReadFaceSets(features, place.begin, std::min(end, settings->begin));
  }
  if (!sizes || !section || settings->type == FilletType::kFullRound)
    return fillet;
  if (settings->type == FilletType::kFace) {
    if (const auto size = ToSize(*sizes, *section))
      fillet.radii.push_back({*size, std::nullopt});
    return fillet;
  }
  const auto groups = ToGroups(*sizes);
  if (settings->has_one_size && groups.size() != 1) return fillet;
  for (const auto& group : groups) {
    const auto size = ToSize(group, *section);
    if (!size) {
      fillet.radii.clear();
      break;
    }
    auto& radius = fillet.radii.emplace_back(FilletRadius{*size, std::nullopt});
    if (!settings->has_one_size)
      radius.selection =
          ReadSelection(context, group.front().references.front());
  }
  return fillet;
}

std::optional<Chamfer> FilletReader::ReadChamfer(
    std::span<const Feature> features, const FilletPlace& place) const {
  const auto sizes = ReadSizes(features.back(), place, place.end);
  if (!sizes || sizes->empty()) return std::nullopt;
  Chamfer chamfer;
  for (const auto& size : *sizes) {
    if (const auto length = ToLength(size.value))
      chamfer.distances.push_back(*length);
    else if (const auto* angle = std::get_if<Angle>(&size.value);
             angle != nullptr && !chamfer.angle)
      chamfer.angle = angle->radians;
    else
      return std::nullopt;
  }
  constexpr std::size_t kVertexDistances = 3;
  const std::size_t count = chamfer.distances.size();
  if (count == 0 || count > kVertexDistances || (chamfer.angle && count > 1))
    return std::nullopt;
  if (count == kVertexDistances)
    chamfer.mode = ChamferMode::kVertex;
  else if (count > 1)
    chamfer.mode = ChamferMode::kDistanceDistance;
  else if (!chamfer.angle)
    chamfer.mode = ChamferMode::kEqualDistance;
  if (chamfer.mode == ChamferMode::kVertex) return chamfer;

  if (const auto& references = sizes->back().references; !references.empty()) {
    constexpr uint8_t kMark = 10;
    const auto begin = FindBegin(references.front());
    if (begin && *begin >= 2 && data_[*begin - 2] == kMark)
      chamfer.propagates = ToFlag(data_[*begin - 1]);
  }
  const Context context{features, place, FindEdgeNumbers(place)};
  const std::size_t selections_begin =
      place.edge_marks.empty() ? place.begin : place.edge_marks.back();
  for (const auto& stored :
       FindReferences(data_, faces_, selections_begin, sizes->front().begin))
    chamfer.selections.push_back(
        {ReadSelection(context, stored), stored.is_flipped});
  return chamfer;
}

}  // namespace openswfeat::internal

namespace openswfeat {
namespace {

bool IsComplete(const EdgeSelection& selection) {
  return selection.edge || (selection.face && IsComplete(*selection.face));
}

}  // namespace

bool IsComplete(const Fillet& fillet) {
  constexpr std::size_t kMinVertices = 2;
  if (fillet.type == FilletType::kVariableRadius)
    return fillet.vertices.size() >= kMinVertices &&
           std::ranges::all_of(fillet.control_points, [](const auto& point) {
             return IsComplete(point.selection);
           });
  if (fillet.profile == FilletProfile::kUnknown) return false;
  if (fillet.type == FilletType::kConstantRadius)
    return !fillet.radii.empty() &&
           std::ranges::all_of(fillet.radii, [](const auto& radius) {
             return !radius.selection || IsComplete(*radius.selection);
           });
  const bool is_full_round = fillet.type == FilletType::kFullRound;
  const std::size_t sets = is_full_round ? 3 : 2;
  return fillet.face_sets.size() == sets &&
         std::ranges::all_of(fillet.face_sets,
                             [](const auto& set) {
                               return std::ranges::all_of(
                                   set, [](const ParentReference& face) {
                                     return IsComplete(face);
                                   });
                             }) &&
         (is_full_round || !fillet.radii.empty());
}

bool IsComplete(const Chamfer& chamfer) {
  if (chamfer.mode == ChamferMode::kVertex) return true;
  return !chamfer.selections.empty() &&
         std::ranges::all_of(chamfer.selections, [](const auto& selected) {
           return IsComplete(selected.selection);
         });
}

const char* ToString(FilletType type) noexcept {
  switch (type) {
    case FilletType::kConstantRadius:
      return "constant radius";
    case FilletType::kVariableRadius:
      return "variable radius";
    case FilletType::kFace:
      return "face";
    case FilletType::kFullRound:
      return "full round";
  }
  return "unknown";
}

const char* ToString(FilletProfile profile) noexcept {
  switch (profile) {
    case FilletProfile::kUnknown:
      return "unknown";
    case FilletProfile::kCircular:
      return "circular";
    case FilletProfile::kConicRho:
      return "conic rho";
    case FilletProfile::kConicRadius:
      return "conic radius";
    case FilletProfile::kCurvatureContinuous:
      return "curvature continuous";
    case FilletProfile::kChamfer:
      return "chamfer";
  }
  return "unknown";
}

const char* ToString(ChamferMode mode) noexcept {
  switch (mode) {
    case ChamferMode::kDistanceAngle:
      return "distance angle";
    case ChamferMode::kDistanceDistance:
      return "distance distance";
    case ChamferMode::kEqualDistance:
      return "equal distance";
    case ChamferMode::kVertex:
      return "vertex";
  }
  return "unknown";
}

}  // namespace openswfeat
