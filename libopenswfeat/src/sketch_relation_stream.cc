// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "sketch_relation_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string_view>
#include <utility>

#include "object_stream.h"

// Behind its curves, a sketch has lists of dimensions and then lists of
// relations. A dimension is
//
//   u16 number of entries (first one of a list, else zero), object, u32 zero,
//   parameter, 16 zeros or 17 bytes in newer files, link
//
// and a relation
//
//   u32 number of entries (first one of a list, else zero), 6 zeros,
//   u32 ffffffff, 16 zeros or 17 in newer files, link
//
// Both have the same link to what they refer to:
//
//   u32 type, u16 state, u16 one if outdated, u16, u16, u16,
//   for each reference: object, u16 position in its list, u32 ffffffff,
//   u32 zero
//
// A reference to something in a block has another number instead of ffffffff.
//
// The link of a dimension has two u16 only. If the second one is one, as in 3D
// sketches, 120 bytes with the plane of the dimension follow.
//
// Instead of the parameter, there can be the number of an object that the
// stream of the configuration has, which several dimensions share. The name and
// the value are missing then.
//
// The dimensions of offsets have no references.
//
// The state is 2, 3 if the entry over defines the sketch, or 4 if it is not
// solved. The 14 zeros behind the parameter of a dimension are followed by a
// u16, which is one if the dimension is driven.
// The entries that count the instances of a pattern are not in a list of
// dimensions.

namespace openswfeat::internal {
namespace {

constexpr uint32_t kMinusOne = 0xffffffff;
constexpr uint32_t kNoCount = 0xffff;
// Bytes in front of the link, less in older files.
constexpr std::size_t kNewGap = 17, kOldGap = 16;

struct StoredReference {
  /// Zero if the class is declared here.
  uint32_t class_number = 0;
  std::string_view class_name;
  uint32_t position = 0;
  /// The position is not one in the lists of the sketch.
  bool is_in_block = false;
};

struct Link {
  SketchRelationType type = SketchRelationType::kUnknown;
  uint32_t state = 0;
  bool is_outdated = false;
  bool is_driven = false;  // only for dimensions
  std::vector<StoredReference> references;
};

// Nothing if the state is only known for outdated entries.
std::optional<SketchConstraintState> StateOf(const Link& link) {
  switch (link.state) {
    case 2:
      return SketchConstraintState::kSolved;
    case 3:
      return SketchConstraintState::kOverDefining;
    case 4:
      return SketchConstraintState::kUnsolved;
    default:
      return {};
  }
}

std::optional<StoredReference> ReadReference(Cursor& in) {
  StoredReference result;
  const uint32_t tag = in.U16();
  if (tag == kNewClass) {
    in.Skip(kTagSize);
    result.class_name = in.Characters(in.U16());
  } else if (tag == kLongIndex) {
    const uint32_t number = in.U32();
    if ((number & kLongClassFlag) == 0) return {};
    result.class_number = number & ~kLongClassFlag;
  } else if ((tag & kClassFlag) != 0) {
    result.class_number = tag & ~kClassFlag;
  } else {
    return {};
  }
  result.position = in.U16();
  constexpr uint32_t kMaxBlock = 100'000'000;
  const uint32_t block = in.U32();
  result.is_in_block = block != kMinusOne;
  in.Zeros(4);
  if (!in.ok() || block == 0 || (result.is_in_block && block > kMaxBlock))
    return {};
  return result;
}

enum class LinkOwner { kDimension, kRelation };

// Nothing if there is no link at `at`.
std::optional<Link> ReadLink(std::span<const uint8_t> data, std::size_t at,
                             LinkOwner owner) {
  constexpr std::size_t kPlaneSize = 120;
  constexpr uint32_t kMaxType =
      static_cast<uint32_t>(SketchRelationType::kSameCurveLength);
  constexpr uint32_t kMaxState = 6;  // those above 4 are always outdated
  constexpr std::size_t kMaxReferences = 8;
  Cursor in(data, at);
  Link result;
  const uint32_t type = in.U32();
  result.state = in.U16();
  const uint32_t is_outdated = in.U16();
  if (owner == LinkOwner::kRelation) {
    in.Skip(6);
  } else {
    in.Skip(2);
    if (in.U16() == 1) in.Skip(kPlaneSize);
  }
  if (!in.ok() || type == 0 || type > kMaxType || result.state == 0 ||
      result.state > kMaxState || is_outdated > 1)
    return {};
  result.type = static_cast<SketchRelationType>(type);
  result.is_outdated = is_outdated == 1;
  // What follows the last one is not a reference.
  while (result.references.size() < kMaxReferences) {
    Cursor next = in;
    auto reference = ReadReference(next);
    if (!reference) break;
    result.references.push_back(*reference);
    in = next;
  }
  return result;
}

// Reads the link of a dimension behind the end of its parameter.
std::optional<Link> ReadDimensionLink(std::span<const uint8_t> data,
                                      std::size_t parameter_end,
                                      std::size_t gap) {
  constexpr std::size_t kDrivenOffset = 14;  // in both sizes of the gap
  auto result = ReadLink(data, parameter_end + gap, LinkOwner::kDimension);
  if (result)
    result->is_driven = U16At(data, parameter_end + kDrivenOffset) == 1;
  return result;
}

class ReferenceFinder {
 public:
  ReferenceFinder(const std::vector<ClassDeclaration>& declarations,
                  const ResolvedClasses& classes, const SketchLayout& layout)
      : declarations_(declarations), classes_(classes), layout_(layout) {}

  [[nodiscard]] std::vector<SketchReference> Of(const Link& link) const {
    std::vector<SketchReference> result;
    for (const auto& reference : link.references)
      result.push_back(Find(reference));
    return result;
  }

  [[nodiscard]] std::vector<std::optional<SketchEntry>> EntriesOf(
      const Link& link) const {
    std::vector<std::optional<SketchEntry>> result;
    for (const auto& reference : link.references)
      result.push_back(FindEntry(reference));
    return result;
  }

 private:
  struct HandleClass {
    std::string_view name;
    EntryKind kind;
  };
  static constexpr std::array kHandleClasses{
      HandleClass{"sgPointHandle", EntryKind::kPoint},
      HandleClass{"sgLineHandle", EntryKind::kLine},
      HandleClass{"sgArcHandle", EntryKind::kArc},
      HandleClass{"sgEllipseHandle", EntryKind::kEllipse},
      HandleClass{"sgParabolaHandle", EntryKind::kParabola},
      HandleClass{"sgConicHandle", EntryKind::kConic},
      HandleClass{"sgSplineHandle", EntryKind::kSpline},
      HandleClass{"sgTextHandle", EntryKind::kText},
  };

  // Finds the classes that the reference can have by its number.
  [[nodiscard]] std::set<std::string_view> ClassesOf(
      const StoredReference& reference) const {
    if (reference.class_number == 0) return {reference.class_name};
    std::set<std::string_view> result;
    const int64_t number = reference.class_number;
    for (std::size_t i = 0; i < classes_.ranges.size(); ++i) {
      const auto& [low, high] = classes_.ranges[i];
      const auto name = declarations_[i].name;
      // sgEntHandle stands for a missing reference, which has other fields.
      if (low <= number && number <= high && name.starts_with("sg") &&
          name.ends_with("Handle") && name != "sgEntHandle")
        result.insert(name);
    }
    return result;
  }

  // Nothing if the sketch does not have the entry.
  [[nodiscard]] std::optional<SketchReference> Find(
      EntryKind kind, std::size_t position) const {
    if (kind == EntryKind::kPoint) {
      if (position >= layout_.points.size()) return {};
      return layout_.points[position];
    }
    // The curves of a kind have a single list. The kind of a list is not known
    // if nothing in it belongs to the sketch.
    std::optional<SketchReference> result;
    for (const auto& list : layout_.curves) {
      if (list.kind && list.kind != kind) continue;
      if (position >= list.entries.size()) continue;
      if (result) return UnknownReference{};
      result = list.entries[position];
    }
    return result;
  }

  // Nothing if more than one entry is possible.
  [[nodiscard]] std::optional<SketchEntry> FindEntry(
      const StoredReference& reference) const {
    if (reference.is_in_block) return {};
    std::vector<SketchEntry> found;
    const auto add = [&](EntryKind kind, const auto& entries,
                         const auto& places) {
      if (reference.position < entries.size())
        found.push_back({kind, places[reference.position],
                         std::holds_alternative<ExternalReference>(
                             entries[reference.position])});
    };
    for (const auto name : ClassesOf(reference)) {
      const auto known =
          std::ranges::find(kHandleClasses, name, &HandleClass::name);
      if (known == kHandleClasses.end()) continue;
      if (known->kind == EntryKind::kPoint)
        add(EntryKind::kPoint, layout_.points, layout_.point_places);
      else
        for (const auto& list : layout_.curves)
          if (!list.kind || list.kind == known->kind)
            add(known->kind, list.entries, list.places);
    }
    if (found.size() != 1) return {};
    return found.front();
  }

  [[nodiscard]] SketchReference Find(const StoredReference& reference) const {
    if (reference.is_in_block) return UnknownReference{};
    std::optional<SketchReference> result;
    for (const auto name : ClassesOf(reference)) {
      const auto known =
          std::ranges::find(kHandleClasses, name, &HandleClass::name);
      if (known == kHandleClasses.end()) {
        // Slots have entries that are not read as curves.
        if (layout_.has_other_entries) return UnknownReference{};
        continue;
      }
      const auto found = Find(known->kind, reference.position);
      if (!found) continue;
      if (result) return UnknownReference{};
      result = found;
    }
    return result.value_or(UnknownReference{});
  }

  const std::vector<ClassDeclaration>& declarations_;
  const ResolvedClasses& classes_;
  const SketchLayout& layout_;
};

// Whether an entry behind the first one of a list can have the number instead
// of a count. It is zero, or sometimes another one, which is not understood.
bool CanFollow(uint32_t count) {
  constexpr uint32_t kMark = 0x8000;
  return count <= 1 || count == kNoCount || count == kMark;
}

// Whether the lists contain as many entries as their first ones say.
template <typename Entry>
bool AreComplete(const std::vector<Entry>& entries) {
  std::size_t next = 0;
  while (next < entries.size()) {
    const std::size_t count = entries[next].count;
    if (count == 0 || count > entries.size() - next) return false;
    for (std::size_t i = next + 1; i < next + count; ++i)
      if (!CanFollow(entries[i].count)) return false;
    next += count;
  }
  return true;
}

struct StoredRelation {
  Link link;
  uint32_t count = 0;
};

std::vector<StoredRelation> FindRelations(std::span<const uint8_t> data,
                                          std::size_t begin, std::size_t end) {
  constexpr std::size_t kCountOffset = 10;
  std::vector<StoredRelation> result;
  for (std::size_t at = begin + kCountOffset; at + kOldGap < end; ++at) {
    if (data[at] != 0xff || Cursor(data, at).U32() != kMinusOne) continue;
    for (const std::size_t gap : {kOldGap, kNewGap}) {
      Cursor in(data, at + 4);
      in.Zeros(gap);
      if (!in.ok()) break;
      auto link = ReadLink(data, in.at(), LinkOwner::kRelation);
      if (!link || link->references.empty()) continue;
      const uint32_t count = U32At(data, at - kCountOffset);
      result.push_back({std::move(*link), count});
      at += gap;
      break;
    }
  }
  return result;
}

enum class ValueKind { kLength, kAngle, kCount, kNone };

ValueKind KindOfValue(SketchRelationType type) {
  switch (type) {
    case SketchRelationType::kDistance:
    case SketchRelationType::kRadius:
    case SketchRelationType::kDiameter:
    case SketchRelationType::kDoubleDistance:
    case SketchRelationType::kArcLength:
    case SketchRelationType::kOffsetEdge:
    case SketchRelationType::kSketchOffset:
      return ValueKind::kLength;
    case SketchRelationType::kAngle:
    case SketchRelationType::kAngleOfThreePoints:
      return ValueKind::kAngle;
    case SketchRelationType::kLinearPatternCount:
    case SketchRelationType::kCircularPatternCount:
      return ValueKind::kCount;
    default:
      return ValueKind::kNone;
  }
}

DimensionForm FormOf(SketchRelationType type) {
  switch (type) {
    case SketchRelationType::kDistance:
      return DimensionForm::kDistance;
    case SketchRelationType::kRadius:
      return DimensionForm::kRadius;
    case SketchRelationType::kDiameter:
      return DimensionForm::kDiameter;
    default:
      return DimensionForm::kUnknown;
  }
}

struct StoredDimension {
  std::size_t begin = 0;
  Dimension dimension;  // without name if it is not known
  Link link;
  bool is_pattern_count = false;
  bool is_shared = false;
  uint32_t count = 0;
};

// Whether a dimension of the kind can have these references.
bool HasReferences(const Link& link) {
  return !link.references.empty() ||
         link.type == SketchRelationType::kOffsetEdge ||
         link.type == SketchRelationType::kSketchOffset ||
         KindOfValue(link.type) == ValueKind::kCount;
}

// Whether a dimension measures from something to itself. Ordinate dimensions
// have one of these for their origin. It is not recognised if the first
// reference declares its class, which has not been seen.
bool IsFromItself(const Link& link) {
  const auto& all = link.references;
  return all.size() == 2 && all[0].class_number != 0 &&
         all[0].class_number == all[1].class_number &&
         all[0].position == all[1].position && !all[0].is_in_block &&
         !all[1].is_in_block;
}

// Nothing if the parameter is not a dimension of a sketch.
std::optional<StoredDimension> ReadStoredDimension(
    std::span<const uint8_t> data, const TagFinder& tags,
    const Parameter& parameter) {
  constexpr std::size_t kUsesSize = 4, kCountSize = 2;
  Cursor uses(data, parameter.object.begin - kUsesSize);
  uses.Zeros(kUsesSize);
  const auto object = tags.EndingAt(parameter.object.begin - kUsesSize);
  if (!uses.ok() || !object || object->begin < kCountSize) return {};
  StoredDimension result;
  result.begin = parameter.object.begin;
  result.count = U16At(data, object->begin - kCountSize);
  result.dimension.name = parameter.name;
  // The size of the value depends on the type, which follows it.
  for (const bool is_count : {false, true}) {
    Cursor in(data, parameter.value_at);
    const double number = is_count ? 0.0 : in.F64();
    const uint32_t count = is_count ? in.U32() : 0;
    if (!in.ok()) continue;
    auto end = ReadParameterEnd(data, in.at());
    if (!end) continue;
    for (const std::size_t gap : {kOldGap, kNewGap}) {
      auto link = ReadDimensionLink(data, end->end, gap);
      if (!link) continue;
      const auto kind = KindOfValue(link->type);
      if (kind == ValueKind::kNone || (kind == ValueKind::kCount) != is_count ||
          !std::isfinite(number) || !HasReferences(*link))
        continue;
      if (kind == ValueKind::kLength)
        result.dimension.value = Length{number};
      else if (kind == ValueKind::kAngle)
        result.dimension.value = Angle{number};
      else
        result.dimension.value = Count{count};
      result.is_pattern_count = is_count;
      result.dimension.form = FormOf(link->type);
      result.dimension.tolerance = std::move(end->tolerance);
      result.link = std::move(*link);
      // Such a dimension cannot change the sketch, but lacks the mark for that.
      if (IsFromItself(result.link)) result.link.is_driven = true;
      return result;
    }
  }
  return {};
}

// A dimension that has the number of a shared one.
struct NumberedUse {
  uint32_t number = 0;
  ValueKind kind = ValueKind::kNone;
  StoredDimension dimension;  // without name and value
};

// @param at Where the number could be.
std::optional<NumberedUse> ReadUse(std::span<const uint8_t> data,
                                   const TagFinder& tags, std::size_t at) {
  constexpr std::size_t kUsesSize = 4, kCountSize = 2;
  // The fields behind a value start with a byte that is missing here.
  constexpr std::size_t kMissing = 1;
  if (at < kUsesSize || at + kTagSize > data.size()) return {};
  NumberedUse result;
  result.number = U16At(data, at);
  if (result.number == 0 || (result.number & kClassFlag) != 0 ||
      U32At(data, at - kUsesSize) != 0)
    return {};
  const auto object = tags.EndingAt(at - kUsesSize);
  if (!object || object->begin < kCountSize) return {};
  auto behind = ReadParameterEnd(data, at + kTagSize - kMissing);
  if (!behind) return {};
  for (const std::size_t gap : {kOldGap, kNewGap}) {
    auto link = ReadDimensionLink(data, behind->end, gap);
    if (!link || !HasReferences(*link)) continue;
    result.kind = KindOfValue(link->type);
    if (result.kind != ValueKind::kLength && result.kind != ValueKind::kAngle)
      continue;
    auto& dimension = result.dimension;
    dimension.begin = at;
    dimension.dimension.form = FormOf(link->type);
    dimension.dimension.tolerance = std::move(behind->tolerance);
    dimension.link = std::move(*link);
    dimension.is_shared = true;
    dimension.count = U16At(data, object->begin - kCountSize);
    return result;
  }
  return {};
}

bool HasKind(const DimensionValue& value, ValueKind kind) {
  return kind == ValueKind::kLength ? std::holds_alternative<Length>(value)
                                    : std::holds_alternative<Angle>(value);
}

// Finds the dimensions from `begin` to `end` that have the number of a shared
// one. Those with an unknown number have no name.
std::vector<StoredDimension> FindSharedDimensions(
    std::span<const uint8_t> data, const TagFinder& tags, std::size_t begin,
    std::size_t end, const NumberedDimensions& shared) {
  constexpr std::size_t kInFront = 8;  // count, tag and u32
  std::vector<StoredDimension> result;
  end = std::min(end, data.size());
  for (std::size_t at = begin + kInFront; at + kTagSize <= end; ++at) {
    auto use = ReadUse(data, tags, at);
    if (!use) continue;
    const auto known = shared.find(use->number);
    if (known != shared.end() && HasKind(known->second.value, use->kind)) {
      use->dimension.dimension.name = known->second.name;
      use->dimension.dimension.value = known->second.value;
    }
    result.push_back(std::move(use->dimension));
  }
  return result;
}

// Finds the dimensions from `begin` to `end` whose parameter has no name.
std::vector<StoredDimension> FindUnnamedDimensions(
    std::span<const uint8_t> data, const TagFinder& tags, std::size_t begin,
    std::size_t end) {
  constexpr std::size_t kInFront = 10;  // count, two tags and u32
  std::vector<StoredDimension> result;
  end = std::min(end, data.size());
  for (std::size_t at = begin + kInFront; at + kTagSize <= end; ++at) {
    if (U16At(data, at) != 0) continue;
    const auto parameter = ReadUnnamedParameter(data, tags, at);
    if (!parameter) continue;
    if (auto dimension = ReadStoredDimension(data, tags, *parameter))
      result.push_back(std::move(*dimension));
  }
  return result;
}

}  // namespace

std::optional<SketchConstraints> ReadSketchConstraints(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const std::vector<Parameter>& parameters,
    const SketchLayout& layout, const NumberedDimensions& shared) {
  const ReferenceFinder finder(declarations, classes, layout);
  const TagFinder tags(data, declarations);

  std::vector<StoredDimension> dimensions;
  bool is_behind = false;
  for (const auto& parameter : parameters) {
    if (parameter.object.begin < layout.curves_end ||
        parameter.object.begin >= layout.end)
      continue;
    auto dimension = ReadStoredDimension(data, tags, parameter);
    // Those of other objects follow the ones of the sketch.
    if (dimension && is_behind) return {};
    if (dimension)
      dimensions.push_back(std::move(*dimension));
    else
      is_behind = true;
  }
  std::ranges::move(
      FindSharedDimensions(data, tags, layout.curves_end, layout.end, shared),
      std::back_inserter(dimensions));
  std::ranges::move(
      FindUnnamedDimensions(data, tags, layout.curves_end, layout.end),
      std::back_inserter(dimensions));
  std::ranges::sort(dimensions, {}, &StoredDimension::begin);
  auto relations = FindRelations(data, layout.curves_end, layout.end);
  std::vector<StoredDimension> listed;
  std::ranges::copy_if(dimensions, std::back_inserter(listed),
                       [](const StoredDimension& dimension) {
                         return !dimension.is_pattern_count;
                       });
  if (!AreComplete(listed) || !AreComplete(relations)) return {};

  SketchConstraints result;
  std::set<std::string> names, shared_names, unreadable;
  for (auto& [begin, dimension, link, is_pattern_count, is_shared, count] :
       dimensions) {
    if (link.is_outdated) continue;
    if (dimension.name.empty()) {
      unreadable.emplace();
      continue;
    }
    // All with the name of a shared dimension have the same value.
    const bool is_repeated = is_shared
                                 ? names.contains(dimension.name)
                                 : shared_names.contains(dimension.name) ||
                                       !names.insert(dimension.name).second;
    if (is_shared) shared_names.insert(dimension.name);
    const auto state = StateOf(link);
    const bool is_contradiction =
        IsFromItself(link) && dimension.value != DimensionValue(Length{0});
    if (!state || is_contradiction || is_repeated) {
      unreadable.insert(dimension.name);
      continue;
    }
    result.dimensions.push_back({std::move(dimension), link.type,
                                 link.is_driven, finder.Of(link), *state});
  }
  std::erase_if(result.dimensions, [&](const SketchDimension& dimension) {
    return unreadable.contains(dimension.dimension.name);
  });
  result.unreadable_dimensions.assign(unreadable.begin(), unreadable.end());
  for (const auto& [link, count] : relations) {
    if (link.is_outdated) continue;
    const auto state = StateOf(link);
    if (!state) return {};
    result.relations.push_back({link.type, finder.Of(link), *state});
  }
  return result;
}

std::vector<SharedDimensionUse> FindSharedDimensionUses(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations) {
  const TagFinder tags(data, declarations);
  std::vector<SharedDimensionUse> result;
  for (std::size_t at = 0; at + kTagSize <= data.size(); ++at)
    if (const auto use = ReadUse(data, tags, at))
      result.push_back({use->number, use->kind == ValueKind::kAngle});
  return result;
}

std::vector<PlacedSketchDimension> ReadPlacedSketchDimensions(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const std::vector<Parameter>& parameters,
    const SketchLayout& layout) {
  const ReferenceFinder finder(declarations, classes, layout);
  const TagFinder tags(data, declarations);
  std::vector<PlacedSketchDimension> result;
  for (std::size_t i = 0; i < parameters.size(); ++i) {
    const std::size_t begin = parameters[i].object.begin;
    if (begin < layout.curves_end || begin >= layout.end) continue;
    auto stored = ReadStoredDimension(data, tags, parameters[i]);
    if (!stored || stored->link.is_outdated) continue;
    const auto& link = stored->link;
    const auto state = StateOf(link);
    if (!state) continue;
    result.push_back({i,
                      {std::move(stored->dimension), link.type, link.is_driven,
                       finder.Of(link), *state},
                      finder.EntriesOf(link)});
  }
  return result;
}

}  // namespace openswfeat::internal

namespace openswfeat {

const char* ToString(SketchConstraintState state) noexcept {
  switch (state) {
    case SketchConstraintState::kSolved:
      return "solved";
    case SketchConstraintState::kOverDefining:
      return "over defining";
    case SketchConstraintState::kUnsolved:
      return "unsolved";
  }
  return "unknown";
}

const char* ToString(SketchRelationType type) noexcept {
  constexpr std::array kNames{
      "unknown",
      "distance",
      "angle",
      "radius",
      "horizontal",
      "vertical",
      "tangent",
      "parallel",
      "perpendicular",
      "coincident",
      "concentric",
      "symmetric",
      "at middle",
      "at intersection",
      "same length",
      "diameter",
      "offset edge",
      "fixed",
      "arc angle90",
      "arc angle180",
      "arc angle270",
      "arc angle top",
      "arc angle bottom",
      "arc angle left",
      "arc angle right",
      "horizontal points",
      "vertical points",
      "collinear",
      "coradial",
      "snap grid",
      "snap length",
      "snap angle",
      "use edge",
      "ellipse angle90",
      "ellipse angle180",
      "ellipse angle270",
      "ellipse angle top",
      "ellipse angle bottom",
      "ellipse angle left",
      "ellipse angle right",
      "at pierce",
      "double distance",
      "merge points",
      "angle of three points",
      "arc length",
      "normal",
      "normal points",
      "sketch offset",
      "along x",
      "along y",
      "along z",
      "along x points",
      "along y points",
      "along z points",
      "parallel yz",
      "parallel zx",
      "intersection",
      "patterned",
      "iso by point",
      "same iso parameter",
      "fit spline",
      "equal curvature",
      "equal tangent",
      "tangent face",
      "along x 3d",
      "along y 3d",
      "along x points 3d",
      "along y points 3d",
      "traction",
      "belt traction",
      "block fixed lock",
      "block normal lock",
      "block rotate lock",
      "fake slot constraint",
      "fixed slot",
      "same slots",
      "linear pattern count",
      "circular pattern count",
      "radial offset",
      "planar offset",
      "equal curvature 3d align",
      "flange face distance",
      "conic rho",
      "c3 touch",
      "double angle",
      "same curve length",
  };
  static_assert(kNames.size() ==
                static_cast<std::size_t>(SketchRelationType::kSameCurveLength) +
                    1);
  const auto index = static_cast<std::size_t>(type);
  return index < kNames.size() ? kNames[index] : "invalid";
}

}  // namespace openswfeat
