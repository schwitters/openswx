// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "pattern_stream.h"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

#include "object_stream.h"

// A pattern has a list of the features that it repeats:
//
//   tag, u16 count, numbers of the objects, the same tag, u16 zero, u32 one
//
// The numbers count all classes and objects of the stream. A feature does not
// show its own number, but some of its parts refer to it:
//
// - The profile of an extrusion or a revolution:
//     number, u16 one, u32 one, the same number
// - The new faces of a fillet and others:
//     number, tag, u16, u32 number of the FeatureId, u32 time
//
// A feature that declares its class has the number after that of the class. For
// others the order helps. The numbers increase in the stream, so the feature is
// between objects with a smaller and a greater number. It is certain if there
// is only one that can be repeated.

namespace openswfeat::internal {
namespace {

// Reads the number of an object that is stored already.
std::optional<uint32_t> ReadNumber(Cursor& in) {
  uint32_t number = in.U16();
  uint32_t flag = kClassFlag;
  if (number == kLongIndex) {
    number = in.U32();
    flag = kLongClassFlag;
  }
  if (!in.ok() || number == 0 || (number & flag) != 0) return std::nullopt;
  return number;
}

std::optional<uint32_t> ReadClassTag(Cursor& in) {
  uint32_t number = in.U16();
  uint32_t flag = kClassFlag;
  if (number == kLongIndex) {
    number = in.U32();
    flag = kLongClassFlag;
  }
  if (!in.ok() || (number & flag) == 0 || number == kNewClass)
    return std::nullopt;
  return number & ~flag;
}

std::optional<uint32_t> ReadOwnerOfProfile(Cursor in) {
  const auto number = ReadNumber(in);
  if (!number || in.U16() != 1 || in.U32() != 1) return std::nullopt;
  return ReadNumber(in) == number ? number : std::nullopt;
}

std::optional<uint32_t> ReadOwnerOfFace(Cursor in, FeatureId id) {
  // From 1995, when SolidWorks was released, to 2029.
  constexpr uint32_t kMinTime = 0x30000000, kMaxTime = 0x70000000;
  const auto number = ReadNumber(in);
  if (!number || !ReadClassTag(in)) return std::nullopt;
  in.Skip(2);
  if (in.U32() != id.value) return std::nullopt;
  const uint32_t time = in.U32();
  if (!in.ok() || time < kMinTime || time >= kMaxTime) return std::nullopt;
  return number;
}

std::optional<std::vector<uint32_t>> ReadList(Cursor in) {
  constexpr uint32_t kMaxCount = 1000;
  const auto tag = ReadClassTag(in);
  if (!tag) return std::nullopt;
  const uint32_t count = in.U16();
  if (count == 0 || count > kMaxCount) return std::nullopt;
  std::vector<uint32_t> numbers;
  for (uint32_t i = 0; i < count; ++i) {
    const auto number = ReadNumber(in);
    if (!number) return std::nullopt;
    numbers.push_back(*number);
  }
  if (ReadClassTag(in) != tag || in.U16() != 0 || in.U32() != 1 || !in.ok())
    return std::nullopt;
  return numbers;
}

// Threads belong to a hole, which is repeated instead of them.
bool IsRepeatable(std::string_view class_name) {
  return !class_name.ends_with("ProfileFeature_c") &&
         !class_name.ends_with("CosmeticThread_c") &&
         !class_name.ends_with("Folder_c") && class_name != "moAlignGroup_c" &&
         class_name != "moAttribute_c";
}

}  // namespace

bool RepeatsFeatures(std::string_view class_name) {
  constexpr std::array<std::string_view, 6> kNames{
      "moLPattern_c",      "moCirPattern_c",   "moMirrorPattern_c",
      "moSketchPattern_c", "moCurvePattern_c", "moAPattern_c"};
  return std::ranges::find(kNames, class_name) != kNames.end();
}

FeaturePlace ToFeaturePlace(const Feature& feature, std::size_t feature_index,
                            std::size_t begin, std::size_t end) {
  FeaturePlace place{begin, end, feature_index, feature.id};
  auto classes = feature.possible_classes;
  if (!feature.class_name.empty()) classes = {feature.class_name};
  place.can_be_repeated =
      !feature.is_folder_end &&
      (classes.empty() || std::ranges::any_of(classes, IsRepeatable));
  place.has_own_parts = !feature.is_folder_end && !classes.empty() &&
                        std::ranges::all_of(classes, IsRepeatable);
  return place;
}

FeatureNumbers::FeatureNumbers(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, std::vector<FeaturePlace> places)
    : places_(std::move(places)) {
  // Without the number of the first class, nothing is known.
  if (classes.ranges.empty()) return;
  CollectOwnNumbers(data);
  for (const auto& [number, owners] : own_numbers_)
    if (owners.size() == 1)
      points_.push_back({places_[*owners.begin()].begin, number});
  for (std::size_t i = 0; i < declarations.size(); ++i) {
    const auto& [low, high] = classes.ranges[i];
    if (low != high) continue;
    points_.push_back({declarations[i].begin, low});
    declaring_objects_[static_cast<uint32_t>(low + 1)] = declarations[i].begin;
  }
}

void FeatureNumbers::CollectOwnNumbers(std::span<const uint8_t> data) {
  const uint32_t first = U32At(data, 0);
  for (std::size_t i = 0; i < places_.size(); ++i) {
    if (!places_[i].has_own_parts) continue;
    const auto part = data.first(places_[i].end);
    for (std::size_t at = places_[i].begin; at < part.size(); ++at) {
      auto number = ReadOwnerOfProfile(Cursor(part, at));
      if (!number) number = ReadOwnerOfFace(Cursor(part, at), places_[i].id);
      if (number && *number > first) own_numbers_[*number].insert(i);
    }
  }
}

std::optional<std::size_t> FeatureNumbers::Find(uint32_t number,
                                                std::size_t position) const {
  std::set<std::size_t> found;
  if (const auto own = own_numbers_.find(number); own != own_numbers_.end()) {
    for (const std::size_t i : own->second)
      if (places_[i].begin < position) found.insert(places_[i].feature_index);
    if (found.size() != 1 || own->second.size() != 1) return std::nullopt;
    return *found.begin();
  }
  if (const auto object = declaring_objects_.find(number);
      object != declaring_objects_.end()) {
    const auto place =
        std::ranges::find(places_, object->second, &FeaturePlace::begin);
    if (place == places_.end() || place->begin >= position) return std::nullopt;
    return place->feature_index;
  }
  // Limits that are not included.
  std::size_t low = 0, high = position;
  for (const auto& point : points_) {
    if (point.number == number) return std::nullopt;  // a class
    if (point.number < number)
      low = std::max(low, point.position);
    else
      high = std::min(high, point.position);
  }
  for (const auto& place : places_)
    if (place.can_be_repeated && place.begin > low && place.begin < high)
      found.insert(place.feature_index);
  if (found.size() != 1) return std::nullopt;
  return *found.begin();
}

std::optional<std::vector<uint32_t>> ReadRepeatedNumbers(
    std::span<const uint8_t> data) {
  std::optional<std::vector<uint32_t>> result;
  for (std::size_t at = 0; at < data.size(); ++at) {
    auto numbers = ReadList(Cursor(data, at));
    if (!numbers) continue;
    if (result) return std::nullopt;
    result = std::move(numbers);
  }
  return result;
}

}  // namespace openswfeat::internal
