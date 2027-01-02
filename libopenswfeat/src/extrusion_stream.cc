// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "extrusion_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "object_stream.h"
#include "reference_stream.h"
#include "thin_wall_stream.h"

// An extrusion stores its ends in one object:
//
//   object moEndSpec_c, u16 zero, u32 one if it has a single direction,
//   u32 one if a cut removes the outside, u32 one if the direction is reversed,
//   u16 zero, u32 end condition, u32 end condition of the second direction
//
// The first field is an object if the user has selected a direction. The
// others then follow it:
//
//   object moDirectionSpec_c, u32 one, u16 one, reference, u32 three
//
// Its start is in another object:
//
//   u32 zero, u32 one if the result is merged, two u32 zero or one,
//   object moFromEndSpec_c, u32 start condition
//
// The drafts are between both objects. A dimension can also be there if the
// draft of this direction is not used:
//
//   u8 zero, u8 one, u16 zero, f64, u32 one if the first direction has a
//   draft, u32 the same for the second, u32 one if the first draft is outward,
//   u32 the same for the second, 8 bytes, dimension or none, dimension or none
//
// The objects have no name. Once their class is declared, they are only
// recognised by the class number.

namespace openswfeat::internal {

EndCondition ToEndCondition(uint32_t value) {
  switch (value) {
    case 0:
      return EndCondition::kBlind;
    case 1:
      return EndCondition::kThroughAll;
    case 2:
      return EndCondition::kThroughNext;
    case 3:
      return EndCondition::kUpToVertex;
    case 4:
      return EndCondition::kUpToSurface;
    case 5:
      return EndCondition::kOffsetFromSurface;
    case 6:
      return EndCondition::kMidPlane;
    case 7:
      return EndCondition::kUpToBody;
    case 9:
      return EndCondition::kThroughAllBoth;
    case 11:
      return EndCondition::kUpToNext;
    default:
      return EndCondition::kUnknown;
  }
}

namespace {

// Fails if the fields do not fit.
std::optional<Extrusion> ReadExtrusion(std::span<const uint8_t> data,
                                       std::size_t at) {
  constexpr uint32_t kMaxCondition = 32;
  Cursor in(data, at);
  const auto flag = [&in] {
    const uint32_t value = in.U32();
    if (value > 1) in.Fail();
    return value == 1;
  };
  in.Zeros(2);
  const bool is_single = flag();
  Extrusion result;
  result.cuts_outside = flag();
  result.is_reversed = flag();
  in.Zeros(2);
  const uint32_t end = in.U32();
  const uint32_t second_end = in.U32();
  if (!in.ok() || end > kMaxCondition || second_end > kMaxCondition) return {};
  result.end = ToEndCondition(end);
  if (!is_single) result.second_end = ToEndCondition(second_end);
  return result;
}

constexpr std::size_t kEndsSize = 24;

// Where the ends of an extrusion are.
struct StoredEnds {
  std::size_t at = 0;
  // Where the object with the selected direction is, if there is one.
  std::optional<std::size_t> direction_at = std::nullopt;
};

// Finds the ends behind the selected direction at `at`. The size of the
// reference in it is not known, so they are only certain if nothing else fits.
std::optional<StoredEnds> FindEndsBehindDirection(
    std::span<const uint8_t> data, const StreamClasses& stream_classes,
    std::size_t at) {
  constexpr uint32_t kOneReference = 1, kLastField = 3;
  constexpr std::size_t kMaxSize = 1000, kZerosSize = 2;
  const auto& declarations = stream_classes.declarations;
  const auto index = FindDeclaration(declarations, "moDirectionSpec_c");
  if (!index || at + kTagSize > data.size()) return {};
  std::size_t begin = at + kTagSize;
  if (at == declarations[*index].begin) {
    begin = declarations[*index].end;
  } else {
    const auto& ranges = stream_classes.numbers.ranges;
    const uint32_t tag = U16At(data, at);
    const int64_t number = tag & ~kClassFlag;
    if (ranges.empty() || tag == kNewClass || (tag & kClassFlag) == 0 ||
        number < ranges[*index].low || number > ranges[*index].high)
      return {};
  }
  Cursor in(data, begin);
  if (in.U32() != kOneReference || in.U16() != kOneReference || !in.ok())
    return {};
  std::optional<StoredEnds> result;
  const std::size_t end = std::min(data.size(), begin + kMaxSize);
  for (std::size_t field = in.at(); field < end; ++field) {
    Cursor last(data, field);
    if (last.U32() != kLastField || !last.ok()) continue;
    // The upper half of this field takes the place of the zeros.
    const std::size_t ends = last.at() - kZerosSize;
    if (!ReadExtrusion(data, ends)) continue;
    if (result) return {};
    result = StoredEnds{ends, at};
  }
  return result;
}

std::optional<StoredEnds> FindEnds(std::span<const uint8_t> data,
                                   const StreamClasses& stream_classes,
                                   std::size_t at) {
  if (ReadExtrusion(data, at)) return StoredEnds{at};
  return FindEndsBehindDirection(data, stream_classes, at);
}

// The numbers that the class of the object behind the ends at `at` can have.
// The first depth has an object there that shows its dimension.
std::optional<ClassNumberRange> FindShownClass(
    std::span<const uint8_t> data, const StreamClasses& stream_classes,
    std::size_t at) {
  const std::size_t begin = at + kEndsSize;
  if (begin + kTagSize > data.size()) return {};
  const uint32_t tag = U16At(data, begin);
  if (tag == kNewClass) {
    const auto& declarations = stream_classes.declarations;
    const auto declared =
        std::ranges::find(declarations, begin, &ClassDeclaration::begin);
    if (declared == declarations.end()) return {};
    return stream_classes.numbers
        .ranges[static_cast<std::size_t>(declared - declarations.begin())];
  }
  if ((tag & kClassFlag) == 0) return {};
  const int64_t number = tag & ~kClassFlag;
  return ClassNumberRange{number, number};
}

bool HasObjectBehind(std::span<const uint8_t> data, std::size_t at,
                     const ClassNumberRange& range) {
  const std::size_t begin = at + kEndsSize;
  if (begin + kTagSize > data.size()) return false;
  const uint32_t tag = U16At(data, begin);
  const int64_t number = tag & ~kClassFlag;
  return tag != kNewClass && (tag & kClassFlag) != 0 && range.low <= number &&
         number <= range.high;
}

struct EndsWithNumber {
  uint32_t number = 0;
  StoredEnds ends;
};

// The number of the class, if only one in the range is followed by an
// extrusion. Those with a single direction are the better proof. Two directions
// can look like other objects, and two blind ones can even consist of zeros.
// These need an object of the class `shown` behind them.
std::optional<uint32_t> FindNumber(
    std::span<const uint8_t> data, const std::vector<EndsWithNumber>& all,
    const std::optional<ClassNumberRange>& shown) {
  constexpr Extrusion kTwoBlindDirections{EndCondition::kBlind,
                                          EndCondition::kBlind};
  std::set<uint32_t> with_one_direction, with_two_directions, blind;
  for (const auto& [number, ends] : all) {
    const auto extrusion = ReadExtrusion(data, ends.at);
    if (!extrusion) continue;
    if (!extrusion->second_end)
      with_one_direction.insert(number);
    else if (*extrusion != kTwoBlindDirections)
      with_two_directions.insert(number);
    else if (shown && HasObjectBehind(data, ends.at, *shown))
      blind.insert(number);
  }
  const auto& numbers = !with_one_direction.empty()    ? with_one_direction
                        : !with_two_directions.empty() ? with_two_directions
                                                       : blind;
  if (numbers.size() != 1) return {};
  return *numbers.begin();
}

StartCondition ToStartCondition(uint32_t value) {
  switch (value) {
    case 0:
      return StartCondition::kSketchPlane;
    case 1:
      return StartCondition::kSurface;
    case 2:
      return StartCondition::kVertex;
    case 5:
      return StartCondition::kOffset;
    default:
      return StartCondition::kUnknown;
  }
}

struct Drafts {
  Draft first;
  Draft second;
  bool operator==(const Drafts&) const = default;
};

constexpr std::size_t kDraftsSize = 36;  // up to the first dimension
constexpr std::size_t kOffsetFlag = 28;  // see ReadOffset

// Fails if the fields do not fit.
std::optional<Drafts> ReadDraftFields(std::span<const uint8_t> data,
                                      std::size_t at) {
  constexpr double kMaxLength = 1e4;  // metres
  Cursor in(data, at);
  in.Zeros(1);
  if (in.U8() != 1) return std::nullopt;
  in.Zeros(2);
  const double length = in.F64();
  const std::array<uint32_t, 4> flags{in.U32(), in.U32(), in.U32(), in.U32()};
  in.Skip(kDraftsSize - kOffsetFlag);
  if (!in.ok() || !(std::abs(length) <= kMaxLength) ||
      std::ranges::any_of(flags, [](uint32_t flag) { return flag > 1; }))
    return std::nullopt;
  const auto draft = [](uint32_t is_used, uint32_t is_outward) {
    if (is_used == 0) return Draft{DraftType::kNone};
    return Draft{is_outward == 1 ? DraftType::kOutward : DraftType::kInward};
  };
  return Drafts{draft(flags[0], flags[2]), draft(flags[1], flags[3])};
}

// Finds the fields of the drafts of an extrusion without dimensions. They are
// always at the same place in front of its moFromEndSpec_c at `end`.
std::optional<std::size_t> FindUnusedDrafts(std::span<const uint8_t> data,
                                            std::size_t end) {
  constexpr std::size_t kSize = 72;
  constexpr Drafts kNoDrafts{{DraftType::kNone}, {DraftType::kNone}};
  if (end < kSize) return std::nullopt;
  const std::size_t at = end - kSize;
  Cursor behind(data.first(end), at + kDraftsSize);
  behind.Zeros(2 * sizeof(uint16_t));
  if (!behind.ok() || ReadDraftFields(data, at) != kNoDrafts)
    return std::nullopt;
  return at;
}

// How well the fields in front of a moFromEndSpec_c fit.
enum class Fit { kNone, kPossible, kProved };

Fit FitsInFront(std::span<const uint8_t> data, std::size_t at) {
  constexpr std::size_t kSizeBefore = 16;
  if (at < kSizeBefore) return Fit::kNone;
  Cursor in(data, at - kSizeBefore);
  in.Zeros(4);
  const uint32_t first = in.U32(), second = in.U32(), third = in.U32();
  // The second one is greater for an extrusion up to a body.
  if (!in.ok() || first > 1 || third > 1) return Fit::kNone;
  if (second > 1) return Fit::kPossible;
  // Zeros alone can be anything.
  return first == 1 ? Fit::kProved : Fit::kPossible;
}

// Reads the direction of an offset. It is behind the dimension of the offset:
//
//   Byte  Contents
//      0  u32 8, u32 16, u32 one, u32 one
//    344  two empty texts, u32 0xffffffff, 8 zeros, empty text
//    408  empty text, 54 zeros
//    466  u32, 1 if the direction is reversed
//
// @param begin,end Where the dimension can be.
// @return Nothing if the fields do not fit, for example because of a text.
std::optional<bool> ReadOffsetDirection(std::span<const uint8_t> data,
                                        std::size_t begin, std::size_t end) {
  constexpr std::array<uint8_t, 16> kStart{8, 0, 0, 0, 16, 0, 0, 0,
                                           1, 0, 0, 0, 1,  0, 0, 0};
  constexpr std::size_t kTexts = 344;
  constexpr std::size_t kLastText = 408;
  const auto range = data.first(end).subspan(begin);
  const auto found = std::ranges::search(range, kStart);
  if (found.empty()) return std::nullopt;
  const auto start =
      begin + static_cast<std::size_t>(found.begin() - range.begin());

  // Reading fails at the end of the range.
  Cursor in(data.first(end), start);
  in.Skip(kTexts);
  bool fits = in.Text().empty();
  fits = in.Text().empty() && fits;
  fits = in.U32() == 0xffffffff && fits;
  in.Zeros(8);
  fits = in.Text().empty() && fits;
  if (!in.ok() || !fits) return std::nullopt;
  in.Skip(start + kLastText - in.at());
  fits = in.Text().empty();
  in.Zeros(54);
  const uint32_t is_reversed = in.U32();
  if (!in.ok() || !fits || is_reversed > 1) return std::nullopt;
  return is_reversed == 1;
}

// Where a moFromEndSpec_c is stored, with its condition.
struct StoredStart {
  std::size_t begin = 0;
  std::size_t end = 0;
  StartCondition condition = StartCondition::kUnknown;
};

// Sets the starts of the extrusions that are known.
std::vector<StoredStart> ReadStarts(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const std::vector<ObjectOwner>& owners,
    ExtrusionStream& result) {
  constexpr uint32_t kMaxCondition = 32;
  std::vector<StoredStart> stored;
  const auto index = FindDeclaration(declarations, "moFromEndSpec_c");
  if (!index) return stored;
  const auto& declaration = declarations[*index];
  std::vector<Tag> objects;
  // The drafts only count if no flag proves the number of the class.
  std::set<uint32_t> proved, proved_by_drafts;
  if (!classes.ranges.empty())
    for (const auto& tag :
         FindTags(data, declaration.end, data.size(), classes.ranges[*index])) {
      const auto fit = FitsInFront(data, tag.begin);
      if (fit == Fit::kNone || tag.end + 4 > data.size() ||
          U32At(data, tag.end) > kMaxCondition)
        continue;
      objects.push_back(tag);
      if (fit == Fit::kProved) proved.insert(tag.number);
      if (FindUnusedDrafts(data, tag.begin))
        proved_by_drafts.insert(tag.number);
    }
  if (proved.empty()) proved = proved_by_drafts;
  if (proved.size() == 1)
    std::erase_if(
        objects, [&](const Tag& tag) { return tag.number != *proved.begin(); });
  else
    objects.clear();
  objects.push_back({0, declaration.begin, declaration.end});

  std::map<std::size_t, std::set<StartCondition>> starts;
  std::map<std::size_t, std::set<std::optional<bool>>> directions;
  for (const auto& object : objects) {
    const auto* owner = FindOwner(owners, object.begin);
    if (owner == nullptr || object.end + 4 > data.size()) continue;
    const auto start = ToStartCondition(U32At(data, object.end));
    starts[owner->feature_index].insert(start);
    stored.push_back({object.begin, object.end + 4, start});
    if (start == StartCondition::kOffset)
      directions[owner->feature_index].insert(ReadOffsetDirection(
          data, object.end + 4, FindNextFeature(data, owners, object.begin)));
  }
  for (const auto& [feature, conditions] : starts) {
    auto& extrusion = result.features[feature];
    if (!extrusion || conditions.size() != 1) continue;
    extrusion->start = *conditions.begin();
    if (extrusion->start == StartCondition::kOffset &&
        directions[feature].size() == 1)
      extrusion->is_start_offset_reversed = *directions[feature].begin();
  }
  return stored;
}

// Whether the dimensions behind the fields of the drafts fit to them. Files can
// have dimensions of drafts that are not used, but not the reverse.
bool HasDimensionsOfDrafts(std::span<const uint8_t> data, std::size_t at,
                           const Drafts& drafts) {
  if (StartsDimension(data, at)) return true;
  if (drafts.first.type != DraftType::kNone) return false;
  Cursor in(data, at);
  in.Zeros(sizeof(uint16_t));
  return in.ok() && StartsDimension(data, in.at());
}

// Finds the fields of the drafts of the extrusion that is stored from `begin`
// up to its moFromEndSpec_c at `end`.
std::optional<std::size_t> FindDrafts(std::span<const uint8_t> data,
                                      std::size_t begin, std::size_t end) {
  const auto unused = FindUnusedDrafts(data, end);
  if (unused && *unused >= begin) return unused;
  data = data.first(end);
  std::optional<std::size_t> result;
  for (std::size_t at = begin; at + kDraftsSize < end; ++at) {
    const auto drafts = ReadDraftFields(data, at);
    if (!drafts || !HasDimensionsOfDrafts(data, at + kDraftsSize, *drafts))
      continue;
    if (result) return std::nullopt;
    result = at;
  }
  return result;
}

// Reads how the offset from a surface is applied:
//
//   u32 at the end of the fields of the drafts, and
//   u32 at 32 bytes in front of the moFromEndSpec_c
//
// The first one is one if the surface is translated, and the second one if the
// offset is reversed.
std::optional<SurfaceOffset> ReadOffset(std::span<const uint8_t> data,
                                        std::size_t drafts, std::size_t start) {
  constexpr std::size_t kSizeBefore = 32;
  const uint32_t translates = U32At(data, drafts + kOffsetFlag);
  const uint32_t is_reversed = U32At(data, start - kSizeBefore);
  if (is_reversed > 1 || translates > 1) return std::nullopt;
  return SurfaceOffset{.is_reversed = is_reversed == 1,
                       .translates_surface = translates == 1};
}

// Whether the result is merged, from the fields in front of a moFromEndSpec_c.
std::optional<bool> ReadMerge(std::span<const uint8_t> data, std::size_t at) {
  constexpr std::size_t kSizeBefore = 12, kSecondBefore = 8;
  if (FitsInFront(data, at) == Fit::kNone) return std::nullopt;
  // It is not known whether the first field has the same meaning then.
  if (U32At(data, at - kSecondBefore) > 1) return std::nullopt;
  return U32At(data, at - kSizeBefore) == 1;
}

// Sets what is stored around the start of one stored extrusion, such as its
// references. Those of the ends are between its two objects, and that of the
// start is behind the second one.
//
// @param at Where the fields of the moEndSpec_c begin.
// @param next Where the next feature begins.
void ReadAttributes(std::span<const uint8_t> data,
                    const StreamClasses& stream_classes,
                    const FaceReader& faces, std::size_t at, std::size_t next,
                    const std::vector<StoredStart>& starts,
                    Extrusion& extrusion) {
  const auto is_inside = [&](const StoredStart& start) {
    return start.begin > at && start.begin < next;
  };
  // The end of the references is only known with exactly one start.
  if (std::ranges::count_if(starts, is_inside) != 1) return;
  const auto& start = *std::ranges::find_if(starts, is_inside);

  extrusion.merges_result = ReadMerge(data, start.begin);
  Drafts drafts;
  if (const auto found = FindDrafts(data, at, start.begin)) {
    drafts = ReadDraftFields(data, *found).value_or(Drafts{});
    if (extrusion.end == EndCondition::kOffsetFromSurface)
      extrusion.end_offset = ReadOffset(data, *found, start.begin);
  }
  extrusion.draft = drafts.first;
  // The draft of a direction that is not used has no meaning.
  extrusion.second_draft =
      extrusion.second_end ? drafts.second : Draft{DraftType::kNone};
  extrusion.wall = ReadThinWall(data, stream_classes, start.end, next);

  const auto ends = FindReferences(data, faces, at, start.begin);
  const bool has_first = HasReference(extrusion.end);
  const bool has_second =
      extrusion.second_end && HasReference(*extrusion.second_end);
  const std::size_t count = (has_first ? 1U : 0U) + (has_second ? 1U : 0U);
  if (ends.size() == count) {
    if (has_first)
      extrusion.end_reference = ToReference(ends.front(), extrusion.end);
    if (has_second)
      extrusion.second_end_reference =
          ToReference(ends.back(), *extrusion.second_end);
  }

  const bool starts_at_point = start.condition == StartCondition::kVertex;
  if (!starts_at_point && start.condition != StartCondition::kSurface) return;
  const auto behind = FindReferences(data, faces, start.end, next);
  if (behind.size() == 1)
    extrusion.start_reference =
        ToLimitReference(behind.front(), starts_at_point);
}

std::optional<LimitReference> ReadDirection(std::span<const uint8_t> data,
                                            const FaceReader& faces,
                                            std::size_t begin,
                                            std::size_t end) {
  const auto references = FindReferences(data, faces, begin, end);
  if (references.size() != 1) return {};
  return ToLimitReference(references.front(), false);
}

std::vector<StoredEnds> FindAllEnds(std::span<const uint8_t> data,
                                    const StreamClasses& stream_classes) {
  const auto& declarations = stream_classes.declarations;
  const auto& classes = stream_classes.numbers;
  const auto index = FindDeclaration(declarations, "moEndSpec_c");
  if (!index) return {};
  const auto& declaration = declarations[*index];
  std::vector<StoredEnds> result;
  const auto declared = FindEnds(data, stream_classes, declaration.end);
  if (declared) result.push_back(*declared);
  if (classes.ranges.empty()) return result;
  std::vector<EndsWithNumber> others;
  for (const auto& tag :
       FindTags(data, declaration.end, data.size(), classes.ranges[*index]))
    if (const auto ends = FindEnds(data, stream_classes, tag.end))
      others.push_back({tag.number, *ends});
  const auto shown = declared
                         ? FindShownClass(data, stream_classes, declared->at)
                         : std::nullopt;
  const auto number = FindNumber(data, others, shown);
  for (const auto& other : others)
    if (other.number == number) result.push_back(other.ends);
  return result;
}

}  // namespace

std::vector<std::size_t> FindExtrusionEnds(
    std::span<const uint8_t> data, const StreamClasses& stream_classes) {
  std::vector<std::size_t> result;
  for (const auto& ends : FindAllEnds(data, stream_classes))
    result.push_back(ends.at);
  return result;
}

ExtrusionStream ReadExtrusions(std::span<const uint8_t> data,
                               const StreamClasses& stream_classes,
                               const FaceReader& faces,
                               const std::vector<ObjectOwner>& owners,
                               std::size_t feature_count) {
  const auto& declarations = stream_classes.declarations;
  const auto& classes = stream_classes.numbers;
  ExtrusionStream result;
  result.features.resize(feature_count);
  std::set<std::size_t> contradictory;
  std::vector<std::pair<std::size_t, StoredEnds>> stored;
  for (const auto& ends : FindAllEnds(data, stream_classes)) {
    auto extrusion = ReadExtrusion(data, ends.at);
    if (!extrusion) continue;
    if (ends.direction_at) extrusion->direction.emplace();
    const auto* owner = FindOwner(owners, ends.at);
    if (owner == nullptr) {
      ++result.without_feature;
      continue;
    }
    auto& known = result.features[owner->feature_index];
    if (known && *known != *extrusion)
      contradictory.insert(owner->feature_index);
    known = extrusion;
    stored.emplace_back(owner->feature_index, ends);
  }
  for (const std::size_t feature : contradictory)
    result.features[feature].reset();
  const auto starts = ReadStarts(data, declarations, classes, owners, result);

  // A feature that is stored several times must have the same attributes.
  std::map<std::size_t, Extrusion> read;
  for (const auto& [feature, ends] : stored) {
    const auto& [position, direction_at] = ends;
    if (!result.features[feature]) continue;
    auto extrusion = *result.features[feature];
    ReadAttributes(data, stream_classes, faces, position,
                   FindNextFeature(data, owners, position), starts, extrusion);
    if (extrusion.direction)
      extrusion.direction->reference =
          ReadDirection(data, faces, *direction_at, position);
    const auto [known, is_new] = read.try_emplace(feature, extrusion);
    if (is_new) continue;
    const auto keep_same = [](auto& first, const auto& second) {
      if (first != second) first = {};
    };
    keep_same(known->second.end_reference, extrusion.end_reference);
    keep_same(known->second.second_end_reference,
              extrusion.second_end_reference);
    keep_same(known->second.start_reference, extrusion.start_reference);
    keep_same(known->second.end_offset, extrusion.end_offset);
    keep_same(known->second.merges_result, extrusion.merges_result);
    keep_same(known->second.draft, extrusion.draft);
    keep_same(known->second.second_draft, extrusion.second_draft);
    keep_same(known->second.wall, extrusion.wall);
    if (known->second.direction && extrusion.direction)
      keep_same(known->second.direction->reference,
                extrusion.direction->reference);
  }
  for (const auto& [feature, extrusion] : read)
    result.features[feature] = extrusion;
  return result;
}

void SetSizes(const std::vector<Dimension>& dimensions, Extrusion& extrusion) {
  const auto set_angle = [&](std::string_view name, Draft& draft) {
    if (draft.type != DraftType::kInward && draft.type != DraftType::kOutward)
      return;
    if (const auto angle = FindValue<Angle>(dimensions, name))
      draft.angle = angle->radians;
  };
  set_angle("D3", extrusion.draft);
  set_angle("D4", extrusion.second_draft);
  SetThicknesses(dimensions, "D5", "D6", extrusion.wall);
}

}  // namespace openswfeat::internal

namespace openswfeat {

const char* ToString(EndCondition condition) noexcept {
  switch (condition) {
    case EndCondition::kUnknown:
      return "unknown";
    case EndCondition::kBlind:
      return "blind";
    case EndCondition::kThroughAll:
      return "through all";
    case EndCondition::kThroughNext:
      return "through next";
    case EndCondition::kUpToVertex:
      return "up to vertex";
    case EndCondition::kUpToSurface:
      return "up to surface";
    case EndCondition::kOffsetFromSurface:
      return "offset from surface";
    case EndCondition::kMidPlane:
      return "mid plane";
    case EndCondition::kUpToBody:
      return "up to body";
    case EndCondition::kThroughAllBoth:
      return "through all both";
    case EndCondition::kUpToNext:
      return "up to next";
  }
  return "invalid";
}

const char* ToString(StartCondition condition) noexcept {
  switch (condition) {
    case StartCondition::kUnknown:
      return "unknown";
    case StartCondition::kSketchPlane:
      return "sketch plane";
    case StartCondition::kSurface:
      return "surface";
    case StartCondition::kVertex:
      return "vertex";
    case StartCondition::kOffset:
      return "offset";
  }
  return "invalid";
}

const char* ToString(DraftType type) noexcept {
  switch (type) {
    case DraftType::kUnknown:
      return "unknown";
    case DraftType::kNone:
      return "none";
    case DraftType::kInward:
      return "inward";
    case DraftType::kOutward:
      return "outward";
  }
  return "invalid";
}

}  // namespace openswfeat
