// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "affected_component_stream.h"

#include <algorithm>
#include <map>
#include <span>
#include <utility>

#include "object_stream.h"

namespace openswfeat::internal {
namespace {

constexpr std::string_view kListClass = "moAsmFeatData_c";

struct Place {
  std::size_t begin = 0;
  std::size_t entries = 0;
  uint32_t count = 0;
  /// Class number of the first entry. Zero if it declares its class.
  uint32_t chain_class = 0;
};

// Skips the tag of an object, also if it declares its class.
void SkipAnyTag(Cursor& in, std::span<const uint8_t> data) {
  constexpr std::size_t kHeader = 6;
  if (in.at() + kHeader <= data.size() && U16At(data, in.at()) == kNewClass)
    in.Skip(kHeader + U16At(data, in.at() + 4));
  else if (!ReadClassTag(in))
    in.Fail();
}

// Reads the start of the list at a position.
std::optional<Place> ReadPlace(const NumberedStream& stream, std::size_t index,
                               std::size_t at) {
  const auto& declaration = stream.declarations[index];
  Cursor in(stream.data, at);
  if (at == declaration.begin) {
    in.Skip(declaration.end - declaration.begin);
  } else {
    const auto number = ReadClassTag(in);
    const auto& range = stream.classes.ranges[index];
    if (at < declaration.begin || !number || *number < range.low ||
        *number > range.high)
      return std::nullopt;
  }
  if (in.U32() != 1) return std::nullopt;
  SkipAnyTag(in, stream.data);
  Place place{.begin = at, .entries = 0, .count = in.U16(), .chain_class = 0};
  if (!in.ok()) return std::nullopt;
  place.entries = in.at();
  if (place.count == 0) return place;
  const auto chain = ReadClassTag(in);
  if (chain) {
    place.chain_class = *chain;
  } else if (U16At(stream.data, place.entries) != kNewClass) {
    return std::nullopt;
  }
  return place;
}

// The class of the lists, the first one of them, its list, which can declare
// its class, and the class of the first entry follow each other.
std::optional<uint32_t> DeclaredChainClass(const NumberedStream& stream,
                                           std::size_t index,
                                           const std::vector<Place>& places) {
  const auto& declaration = stream.declarations[index];
  const auto& range = stream.classes.ranges[index];
  if (places.empty() || places.front().count == 0 ||
      places.front().begin != declaration.begin || range.low != range.high)
    return std::nullopt;
  const bool is_list_declared =
      U16At(stream.data, declaration.end + sizeof(uint32_t)) == kNewClass;
  return static_cast<uint32_t>(range.low + (is_list_declared ? 4 : 3));
}

// Some places only look like a list, so most of them decide.
//
// @param index That of the class of the lists.
std::optional<uint32_t> FindChainClass(const NumberedStream& stream,
                                       std::size_t index,
                                       const std::vector<Place>& places) {
  std::map<uint32_t, std::size_t> uses;
  for (const auto& place : places)
    if (place.count > 0 && place.chain_class != 0) ++uses[place.chain_class];
  if (uses.empty()) return DeclaredChainClass(stream, index, places);
  return std::ranges::max_element(uses, {},
                                  [](const auto& use) { return use.second; })
      ->first;
}

// Fails unless everything behind the entries is as expected, too.
//
// @param chains Null if nothing refers to a component.
bool ReadEntries(const NumberedStream& stream, const ComponentChains* chains,
                 const Place& place, AffectedList& list) {
  if (place.count > 0 && chains == nullptr) return false;
  Cursor in(stream.data, place.entries);
  AffectedComponents affected;
  bool is_certain = true;
  for (uint32_t i = 0; i < place.count && in.ok(); ++i) {
    auto path = chains->Read(in);
    if (!path) is_certain = false;
    affected.components.push_back({path.value_or(ComponentPath{}), false});
  }
  SkipAnyTag(in, stream.data);
  in.Zeros(2);
  SkipAnyTag(in, stream.data);
  if (in.U16() != place.count) return false;
  for (auto& component : affected.components) {
    const uint32_t can_change = in.U16();
    if (can_change > 1) return false;
    component.can_change = can_change == 1;
  }
  const uint32_t is_limited = in.U32(), propagates = in.U32();
  if (!in.ok() || is_limited > 1 || propagates > 1) return false;
  affected.includes_all = is_limited == 0;
  affected.propagates_to_parts = propagates == 1;
  if (is_certain) list.affected = std::move(affected);
  return true;
}

struct Lists {
  /// That of their class among the declarations.
  std::size_t index = 0;
  std::vector<Place> places;
};

// @return Nothing if there is no such class or if its number is not known.
std::optional<Lists> FindLists(const NumberedStream& stream) {
  const auto declared = std::ranges::find(stream.declarations, kListClass,
                                          &ClassDeclaration::name);
  if (declared == stream.declarations.end() || stream.classes.ranges.empty())
    return std::nullopt;
  Lists lists{
      .index = static_cast<std::size_t>(declared - stream.declarations.begin()),
      .places = {}};
  for (std::size_t at = declared->begin; at + kTagSize < stream.data.size();
       ++at)
    if (const auto place = ReadPlace(stream, lists.index, at))
      lists.places.push_back(*place);
  return lists;
}

}  // namespace

bool ChangesComponents(std::string_view class_name) {
  return class_name == "moCut_c" || class_name == "moCutThin_c" ||
         class_name == "moRevCut_c" || class_name == "moHoleWzd_c";
}

std::optional<uint32_t> FindChainClass(const NumberedStream& features) {
  const auto lists = FindLists(features);
  return lists ? FindChainClass(features, lists->index, lists->places)
               : std::nullopt;
}

std::vector<AffectedList> ReadAffectedComponents(
    const NumberedStream& features, const ComponentChains* chains) {
  std::vector<AffectedList> result;
  const auto lists = FindLists(features);
  if (!lists) return result;
  for (const auto& place : lists->places) {
    AffectedList list{.begin = place.begin, .affected = {}};
    if (ReadEntries(features, chains, place, list))
      result.push_back(std::move(list));
  }
  return result;
}

}  // namespace openswfeat::internal
