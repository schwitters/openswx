// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "shell_stream.h"

#include <algorithm>
#include <string_view>
#include <utility>
#include <variant>

#include "object_stream.h"

namespace openswfeat::internal {
namespace {

constexpr std::size_t kValueSize = 8;

std::size_t FindBegin(const Parameter& parameter) {
  return parameter.dimension ? parameter.dimension->begin
                             : parameter.object.begin;
}

std::optional<double> FindLength(const Feature& feature,
                                 std::string_view name) {
  // Two dimensions with the same name could not be told apart.
  if (std::ranges::count(feature.dimensions, name, &Dimension::name) != 1)
    return std::nullopt;
  const auto& dimension =
      *std::ranges::find(feature.dimensions, name, &Dimension::name);
  const auto* length = std::get_if<Length>(&dimension.value);
  if (length == nullptr || !(length->metres > 0)) return std::nullopt;
  return length->metres;
}

ShellDirection ToDirection(uint8_t value) {
  switch (value) {
    case 0:
      return ShellDirection::kInward;
    case 1:     // set by a user
    case 0xff:  // set by the API
      return ShellDirection::kOutward;
    default:
      return ShellDirection::kUnknown;
  }
}

}  // namespace

ShellReader::ShellReader(std::span<const uint8_t> data,
                         const StreamClasses& classes, const FaceReader& faces,
                         const std::vector<Parameter>& parameters)
    : data_(data),
      faces_(faces),
      parameters_(parameters),
      parents_(data, classes, faces),
      tags_(data, classes.declarations) {}

std::vector<const Parameter*> ShellReader::FindOwn(
    const ShellPlace& place) const {
  std::vector<const Parameter*> own;
  for (const auto& parameter : parameters_)
    if (parameter.object.begin >= place.begin &&
        parameter.object.begin < place.end)
      own.push_back(&parameter);
  return own;
}

std::optional<ShellReader::List> ShellReader::ReadList(std::size_t at,
                                                       std::size_t end) const {
  Cursor in(data_.first(end), at);
  const auto tag = ReadClassTag(in);
  const std::size_t count = in.U16();
  if (!tag || !in.ok()) return std::nullopt;
  return List{at, *tag, count, in.at()};
}

// The list is the first one behind many zeros.
std::optional<ShellReader::List> ShellReader::FindRemovedFaces(
    std::size_t begin, std::size_t end) const {
  constexpr std::size_t kMinZeros = 48;
  std::size_t zeros = 0;
  for (std::size_t at = begin; at < end; ++at) {
    if (data_[at] == 0) {
      ++zeros;
      continue;
    }
    if (zeros >= kMinZeros) {
      if (const auto list = ReadList(at, end)) return list;
      // The tag itself can start with a zero.
      if (const auto list = ReadList(at - 1, end)) return list;
    }
    zeros = 0;
  }
  return std::nullopt;
}

std::optional<ShellReader::List> ShellReader::FindOtherFaces(
    uint32_t tag, std::size_t begin, std::size_t end) const {
  const auto references = FindReferences(data_, faces_, begin, end);
  const auto first = references.empty()
                         ? std::nullopt
                         : FindReferenceBegin(tags_, references.front());
  for (std::size_t at = begin; at < end; ++at) {
    const auto list = ReadList(at, end);
    if (!list || list->tag != tag) continue;
    if (list->count > 0) {
      if (first == list->end) return list;
      continue;
    }
    Cursor in(data_.first(end), list->end);
    if (ReadStoredNumber(in) == 0U) return list;
    const auto dimensions = ReadList(list->end, end);
    if (dimensions && dimensions->tag == tag && dimensions->count == 0)
      return list;
  }
  return std::nullopt;
}

std::optional<std::vector<ParentReference>> ShellReader::ReadFaces(
    std::span<const Feature> known, const List& list, std::size_t end) const {
  std::vector<ParentReference> result;
  if (list.count == 0) return result;
  const auto references = FindReferences(data_, faces_, list.begin, end);
  if (references.size() < list.count ||
      FindReferenceBegin(tags_, references.front()) != list.end)
    return std::nullopt;
  for (const auto& stored : std::span(references).first(list.count)) {
    if (!stored.is_on_body) return std::nullopt;
    const auto type = parents_.FindType(stored);
    if (type != ParentType::kFace && type != ParentType::kUnknown)
      return std::nullopt;
    result.push_back(ParentReader::ToFace(known, stored));
  }
  return result;
}

Shell ShellReader::Read(std::span<const Feature> features,
                        const ShellPlace& place) const {
  constexpr std::string_view kThicknessName = "D1";
  const auto& feature = features.back();
  const auto known = features.first(features.size() - 1);
  const auto own = FindOwn(place);
  Shell shell;
  shell.thickness = FindLength(
      feature, own.empty() ? kThicknessName : std::string_view(own[0]->name));

  const std::size_t first_begin = own.empty() ? place.end : FindBegin(*own[0]);
  const auto removed = FindRemovedFaces(place.begin, first_begin);
  if (!removed) return shell;
  shell.removed_faces = ReadFaces(known, *removed, first_begin);
  if (own.empty()) return shell;

  const std::size_t second_begin =
      own.size() > 1 ? FindBegin(*own[1]) : place.end;
  const auto others =
      FindOtherFaces(removed->tag, own[0]->value_at + kValueSize, second_begin);
  if (!others) return shell;
  shell.direction = ToDirection(data_[others->begin - 1]);
  // Each of these faces has a dimension.
  if (others->count != own.size() - 1) return shell;
  auto faces = ReadFaces(known, *others, second_begin);
  if (!faces) return shell;
  std::vector<ShellWall> walls;
  for (std::size_t i = 0; i < faces->size(); ++i) {
    const auto thickness = FindLength(feature, own[i + 1]->name);
    if (!thickness) return shell;
    walls.push_back({std::move((*faces)[i]), *thickness});
  }
  shell.walls = std::move(walls);
  return shell;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const Shell& shell) {
  return shell.thickness && shell.direction != ShellDirection::kUnknown &&
         shell.removed_faces && shell.walls &&
         std::ranges::all_of(
             *shell.removed_faces,
             [](const ParentReference& face) { return IsComplete(face); }) &&
         std::ranges::all_of(*shell.walls, [](const ShellWall& wall) {
           return IsComplete(wall.face);
         });
}

const char* ToString(ShellDirection direction) noexcept {
  switch (direction) {
    case ShellDirection::kUnknown:
      return "unknown";
    case ShellDirection::kInward:
      return "inward";
    case ShellDirection::kOutward:
      return "outward";
  }
  return "unknown";
}

}  // namespace openswfeat
