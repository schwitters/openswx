// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "feature_numbers.h"

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>
#include <utility>

#include "object_stream.h"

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
// between objects with a smaller and a greater number. How much its number
// differs from theirs is known from what is stored in between, see
// TakenNumbers. The feature is certain if there is only one that is possible.

namespace openswfeat::internal {
namespace {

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

// Threads belong to a hole, which is repeated instead of them.
bool IsRepeatable(std::string_view class_name) {
  return !class_name.ends_with("ProfileFeature_c") &&
         !class_name.ends_with("CosmeticThread_c") &&
         !class_name.ends_with("Folder_c") && class_name != "moAlignGroup_c" &&
         class_name != "moAttribute_c";
}

// The origin has the class of a sketch, too, but no feature starts from it.
bool IsSketch(std::string_view class_name) {
  return class_name.ends_with("ProfileFeature_c") &&
         class_name != "moOriginProfileFeature_c";
}

bool IsBend(std::string_view class_name) {
  constexpr std::array<std::string_view, 3> kNames{
      "moOneBend_c", "moSketchBend_c", "moUiBend_c"};
  return std::ranges::find(kNames, class_name) != kNames.end();
}

}  // namespace

FeaturePlace ToFeaturePlace(const Feature& feature) {
  FeaturePlace place;
  place.id = feature.id;
  auto classes = feature.possible_classes;
  if (!feature.class_name.empty()) classes = {feature.class_name};
  place.can_be_repeated =
      !feature.is_folder_end &&
      (classes.empty() || std::ranges::any_of(classes, IsRepeatable));
  place.can_be_sketch =
      !feature.is_folder_end &&
      (classes.empty() || std::ranges::any_of(classes, IsSketch));
  place.can_be_bend = !feature.is_folder_end &&
                      (classes.empty() || std::ranges::any_of(classes, IsBend));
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
  first_number_ = classes.FirstNumber();
  taken_ = classes.taken;
  for (const auto& declaration : declarations)
    declarations_.insert(declaration.begin);
  for (std::size_t i = 0; i < declarations.size(); ++i) {
    const auto& [low, high] = classes.ranges[i];
    if (low != high) continue;
    points_.push_back({declarations[i].begin, low, false, /*is_class=*/true});
    declaring_objects_[static_cast<uint32_t>(low + 1)] = declarations[i].begin;
  }
  CollectOwnNumbers(data);
  RemoveContradictions();
  for (const auto& [number, owners] : own_numbers_)
    if (owners.size() == 1)
      points_.push_back({places_[*owners.begin()].begin, number, false});
}

int64_t FeatureNumbers::FirstNumberAt(const Point& point) const {
  return point.number -
         (!point.is_class && declarations_.contains(point.position) ? 1 : 0);
}

bool FeatureNumbers::Contradict(const Point& a, const Point& b) const {
  if (a.position > b.position) return Contradict(b, a);
  const int64_t distance = FirstNumberAt(b) - FirstNumberAt(a);
  const auto count = taken_.CountBetween(a.position, b.position);
  return distance < count.low || distance > count.high;
}

// Other bytes can look like the number of a feature by chance. They then mostly
// do not fit to the others.
void FeatureNumbers::RemoveContradictions() {
  const auto point = [this](uint32_t number, std::size_t place) {
    return Point{places_[place].begin, number, false};
  };
  std::erase_if(own_numbers_, [&](auto& entry) {
    std::erase_if(entry.second, [&](std::size_t place) {
      return std::ranges::any_of(points_, [&](const Point& known) {
        return Contradict(point(entry.first, place), known);
      });
    });
    return entry.second.empty();
  });
  std::set<uint32_t> wrong;
  for (const auto& [number, owners] : own_numbers_)
    for (const auto& [other, other_owners] : own_numbers_)
      if (number < other && owners.size() == 1 && other_owners.size() == 1 &&
          Contradict(point(number, *owners.begin()),
                     point(other, *other_owners.begin())))
        wrong.insert({number, other});
  for (const uint32_t number : wrong) own_numbers_.erase(number);
}

ClassNumberRange FeatureNumbers::NumbersOf(const FeaturePlace& place) const {
  ClassNumberRange result{0, std::numeric_limits<int64_t>::max()};
  for (const auto& point : points_) {
    const int64_t first = FirstNumberAt(point);
    if (point.position <= place.begin) {
      const auto count = taken_.CountBetween(point.position, place.begin);
      result.low = std::max(result.low, first + count.low);
      result.high = std::min(result.high, first + count.high);
    } else {
      const auto count = taken_.CountBetween(place.begin, point.position);
      result.low = std::max(result.low, first - count.high);
      result.high = std::min(result.high, first - count.low);
    }
  }
  if (declarations_.contains(place.begin)) {
    ++result.low;
    ++result.high;
  }
  return result;
}

void FeatureNumbers::CollectOwnNumbers(std::span<const uint8_t> data) {
  for (std::size_t i = 0; i < places_.size(); ++i) {
    if (!places_[i].has_own_parts) continue;
    const auto part = data.first(places_[i].end);
    for (std::size_t at = places_[i].begin; at < part.size(); ++at) {
      auto number = ReadOwnerOfProfile(Cursor(part, at));
      if (!number) number = ReadOwnerOfFace(Cursor(part, at), places_[i].id);
      if (number && *number > first_number_) own_numbers_[*number].insert(i);
    }
  }
}

std::optional<std::size_t> FeatureNumbers::Find(
    uint32_t number, std::size_t position, bool FeaturePlace::* can_be,
    std::optional<std::size_t> likely) {
  if (number <= first_number_) return std::nullopt;
  std::set<std::size_t> found;
  if (const auto own = own_numbers_.find(number); own != own_numbers_.end()) {
    for (const std::size_t i : own->second)
      if (places_[i].*can_be && places_[i].begin < position)
        found.insert(places_[i].feature_index);
    if (found.size() != 1 || own->second.size() != 1) return std::nullopt;
    return *found.begin();
  }
  if (const auto object = declaring_objects_.find(number);
      object != declaring_objects_.end()) {
    const auto place =
        std::ranges::find(places_, object->second, &FeaturePlace::begin);
    if (place == places_.end() || place->begin >= position ||
        !((*place).*can_be))
      return std::nullopt;
    return place->feature_index;
  }
  // Limits that are not included.
  std::size_t low = 0, high = position;
  for (const auto& point : points_) {
    if (point.number == number) {
      const auto place = std::ranges::find_if(places_, [&](const auto& known) {
        return known.begin == point.position && point.is_found;
      });
      if (place == places_.end() || !((*place).*can_be) ||
          place->begin >= position)
        return std::nullopt;  // a class or something else
      return place->feature_index;
    }
    if (point.number < number)
      low = std::max(low, point.position);
    else
      high = std::min(high, point.position);
  }
  std::vector<std::size_t> begins;
  std::optional<std::size_t> likely_feature;
  for (std::size_t i = 0; i < places_.size(); ++i) {
    const auto& place = places_[i];
    if (!(place.*can_be) || place.begin <= low || place.begin >= high) continue;
    const auto numbers = NumbersOf(place);
    if (number < numbers.low || number > numbers.high) continue;
    found.insert(place.feature_index);
    begins.push_back(place.begin);
    if (i == likely) likely_feature = place.feature_index;
  }
  if (found.size() != 1) return likely_feature;
  if (begins.size() == 1)
    points_.push_back({begins.front(), number, /*is_found=*/true});
  return *found.begin();
}

}  // namespace openswfeat::internal
