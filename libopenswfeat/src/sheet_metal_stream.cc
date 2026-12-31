// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "sheet_metal_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>
#include <string>
#include <utility>
#include <variant>

#include "object_stream.h"

// The parameters of the sheet metal, flanges and hems have some fields in
// common:
//
//   dimension D1 with the radius
//   ..., u32 one, u8 type of the allowance
//   dimension D2 with the K-factor
//   dimension D3 with the allowance or deduction
//   an empty text, 58 or 62 bytes, four texts, among them names of tables
//
// The parameters of the sheet metal continue with
//
//   26 zeros, u32, 8 zeros, f64 thickness or -1, u16 zero, u32 has relief,
//   dimension D6 with the ratio of the relief or u16 zero
//   ..., u16 zero, u32 type of the relief, u32 zero, text
//   16 zeros, u32, u32 follows the folder
//
// The folder has the dimension of its thickness, whose name depends on the
// language, instead of the first u16.
//
// and flanges with
//
//   8 zeros, u32 has the common allowance, u32 has the common radius, ...
//   dimension D6 with the offset of the position, can be missing
//   ..., u32 offset is reversed, f64 pi minus the angle, f64 ratio, f64 width
//   and f64 depth of the relief, 13 u32, see FlangeWord
//   dimension D7 with the length
//   ..., u16 number of edges, for each one its reference
//   dimension D8 with the gap, only if there are several edges
//   ..., list of the edges as in edge_stream.cc
//
// Hems have the list of the edges in front of D7 and continue with
//
//   dimension D7 with the length, dimension D8 with the gap
//   ..., f64 angle, u32 is reversed, u32 type, u32 position
//   dimension D9 with the gap between hems
//   50 or 54 bytes, u32 has the common relief, u16 zero or the relief
//
// Sketched bends continue with
//
//   8 zeros, u32 has the common allowance, u32 has the common radius, ...
//   f64 angle, u32 is reversed, three f64 point on the fixed face
//   u16 number of bends, their numbers, reference to the fixed face
//   ..., u32 zero, u32 flag, u32 position, u32 zero, another reference
//
// An unfold or fold has
//
//   u16 number of bends, their numbers, reference to the fixed face
//
// A flat pattern first refers to its fixed face, too, in the last of the
// objects that are stored inside it.

namespace openswfeat::internal {
namespace {

constexpr std::array<uint8_t, 4> kEmptyText{0xff, 0xfe, 0xff, 0};
// Of the type of the relief of a sheet metal, up to the text behind it.
constexpr std::size_t kReliefFieldsSize = 10;

constexpr std::size_t kNumberSize = 8;  // of a f64
constexpr std::size_t kWordSize = 4;    // of a u32

// The numbers in front of the length of a flange.
enum FlangeWord : std::size_t {
  kUsesRatio,
  kLengthIsReversed,
  kPosition,
  kReliefType,
  kLengthStart = 8,
  kHasOffset,
  kRipsSheet,
  kTrimsSideBends,
  kHasCommonRelief,
  kFlangeWords,
};

std::optional<bool> ToFlag(uint32_t value) {
  return value > 1 ? std::nullopt : std::optional(value == 1);
}

std::optional<BendAllowanceType> ToAllowanceType(uint8_t value) {
  switch (value) {
    case 0:
      return BendAllowanceType::kTable;
    case 1:
      return BendAllowanceType::kKFactor;
    case 2:
      return BendAllowanceType::kAllowance;
    case 3:
      return BendAllowanceType::kDeduction;
    default:
      return std::nullopt;
  }
}

bool IsFolder(std::string_view class_name) {
  return class_name == "moTemplateSheetMetal_c";
}

std::optional<BendReliefType> ToReliefType(uint32_t value) {
  switch (value) {
    case 0:
      return BendReliefType::kRectangular;
    case 1:
      return BendReliefType::kTear;
    case 2:
      return BendReliefType::kObround;
    default:
      return std::nullopt;
  }
}

std::optional<BendPosition> ToFlangePosition(uint32_t value) {
  switch (value) {
    case 1:
      return BendPosition::kMaterialInside;
    case 2:
      return BendPosition::kMaterialOutside;
    case 3:
      return BendPosition::kBendOutside;
    case 6:
      return BendPosition::kVirtualSharp;
    case 7:
      return BendPosition::kTangent;
    default:
      return std::nullopt;
  }
}

std::optional<BendPosition> ToSketchedPosition(uint32_t value) {
  if (value == 0) return BendPosition::kBendCenterline;
  const auto position = ToFlangePosition(value);
  return value <= 3 ? position : std::nullopt;
}

std::optional<FlangeLengthStart> ToLengthStart(uint32_t value) {
  switch (value) {
    case 0:
      return FlangeLengthStart::kInnerVirtualSharp;
    case 1:
      return FlangeLengthStart::kOuterVirtualSharp;
    case 2:
      return FlangeLengthStart::kTangent;
    default:
      return std::nullopt;
  }
}

std::optional<HemType> ToHemType(uint32_t value) {
  switch (value) {
    case 1:
      return HemType::kOpen;
    case 2:
      return HemType::kClosed;
    case 3:
      return HemType::kTearDrop;
    case 4:
      return HemType::kRolled;
    default:
      return std::nullopt;
  }
}

struct ReliefFields {
  uint32_t type = 0;
  uint32_t uses_ratio = 0;
  uint32_t rips_sheet = 0;
  double ratio = 0;
  double width = 0;
  double depth = 0;
};

bool IsSize(double value) {
  constexpr double kMaxSize = 1e3;
  return value >= 0 && value <= kMaxSize;
}

std::optional<BendRelief> ToRelief(const ReliefFields& fields) {
  const auto type = ToReliefType(fields.type);
  const auto uses_ratio = ToFlag(fields.uses_ratio);
  const auto rips_sheet = ToFlag(fields.rips_sheet);
  if (!type || !uses_ratio || !rips_sheet || !IsSize(fields.ratio) ||
      !IsSize(fields.width) || !IsSize(fields.depth))
    return std::nullopt;
  BendRelief relief;
  relief.type = *type;
  if (*type == BendReliefType::kTear) {
    relief.extends_sheet = !*rips_sheet;
  } else if (*uses_ratio) {
    relief.ratio = fields.ratio;
  } else {
    relief.width = fields.width;
    relief.depth = fields.depth;
  }
  return relief;
}

bool IsComplete(const BendAllowance& allowance) {
  return allowance.type == BendAllowanceType::kTable || allowance.value;
}

bool IsComplete(const BendOverrides& overrides) {
  return !overrides.allowance || IsComplete(*overrides.allowance);
}

// Whether the edges are the only ones and all known.
bool AreComplete(const ReplacedEdges& edges) {
  return !edges.edges.empty() && edges.unreadable == 0;
}

}  // namespace

SheetMetalReader::SheetMetalReader(std::span<const uint8_t> data,
                                   const StreamClasses& classes,
                                   const FaceReader& faces,
                                   const std::vector<Parameter>& parameters)
    : data_(data),
      faces_(faces),
      parameters_(parameters),
      parents_(data, classes, faces),
      tags_(data, classes.declarations) {}

SheetMetalReader::OwnDimensions SheetMetalReader::FindOwn(
    const SheetMetalPlace& place) const {
  constexpr std::array<
      std::pair<std::string_view, const Parameter * OwnDimensions::*>, 7>
      kNames{{{"D1", &OwnDimensions::radius},
              {"D2", &OwnDimensions::factor},
              {"D3", &OwnDimensions::allowance},
              {"D6", &OwnDimensions::fourth},
              {"D7", &OwnDimensions::length},
              {"D8", &OwnDimensions::gap},
              {"D9", &OwnDimensions::last}}};
  OwnDimensions own;
  for (const auto& parameter : parameters_) {
    if (parameter.object.begin < place.last_part ||
        parameter.object.begin >= place.end || !parameter.dimension)
      continue;
    // Those behind the last radius are its own.
    if (parameter.name == kNames.front().first) own = {};
    for (const auto& [name, member] : kNames)
      if (parameter.name == name) own.*member = &parameter;
  }
  return own;
}

std::optional<double> SheetMetalReader::ReadValue(
    const Parameter* parameter) const {
  if (parameter == nullptr) return std::nullopt;
  Cursor in(data_, parameter->value_at);
  const double value = in.F64();
  return in.ok() && IsSize(value) ? std::optional(value) : std::nullopt;
}

std::optional<bool> SheetMetalReader::ReadFollowsFolder(std::size_t at) const {
  constexpr std::size_t kZeros = 16;
  Cursor in(data_, at);
  in.Zeros(kZeros);
  in.Skip(kWordSize);
  const auto follows_folder = ToFlag(in.U32());
  return in.ok() ? follows_folder : std::nullopt;
}

std::optional<std::size_t> SheetMetalReader::FindShownDimension(
    std::size_t begin, std::size_t end) const {
  // Behind the tag are 16 bytes, ffff, u16 zero, u8 and these.
  constexpr std::array<uint8_t, 12> kMark{0xff, 0xff, 0xff, 0xff, 0,    0,
                                          0,    0,    0,    0,    0x80, 0xbf};
  constexpr std::size_t kOffset = 16 + 5;
  end = std::min(end, data_.size());
  if (begin > end) return std::nullopt;
  const auto part = data_.subspan(begin, end - begin);
  const auto found = std::ranges::find_end(part, kMark);
  if (found.empty()) return std::nullopt;
  const auto at = static_cast<std::size_t>(found.begin() - data_.begin());
  if (at < begin + kOffset) return std::nullopt;
  const auto object = tags_.EndingAt(at - kOffset);
  if (!object || object->begin < begin) return std::nullopt;
  return object->begin;
}

std::optional<std::size_t> SheetMetalReader::FindTextsEnd(
    std::size_t begin, std::size_t end) const {
  // Newer files have the greater distance to the last text of the dimension.
  constexpr std::array<std::size_t, 2> kDistances{58, 62};
  constexpr int kTexts = 4;
  end = std::min(end, data_.size());
  const auto part = data_.first(end);
  for (std::size_t at = begin; at < end;) {
    const auto text = std::ranges::search(part.subspan(at), kEmptyText);
    if (text.empty()) return std::nullopt;
    at = static_cast<std::size_t>(text.end() - part.begin());
    for (const std::size_t distance : kDistances) {
      if (!HasTextAt(part, at + distance)) continue;
      Cursor in(part, at + distance);
      for (int i = 0; i < kTexts; ++i) static_cast<void>(in.Text());
      if (in.ok()) return in.at();
    }
  }
  return std::nullopt;
}

std::optional<SheetMetalReader::BendFields> SheetMetalReader::ReadBendFields(
    const OwnDimensions& own, std::size_t end) const {
  constexpr std::size_t kTypeSize = 1;
  if (own.radius == nullptr || own.factor == nullptr ||
      own.allowance == nullptr)
    return std::nullopt;
  const auto shown =
      FindShownDimension(own.radius->value_at, own.factor->object.begin);
  const auto texts_end = FindTextsEnd(own.allowance->value_at, end);
  if (!shown || !texts_end) return std::nullopt;
  BendFields fields;
  fields.texts_end = *texts_end;
  if (U32At(data_, *shown - kTypeSize - kWordSize) != 1) return fields;
  const auto type = ToAllowanceType(data_[*shown - kTypeSize]);
  if (!type) return fields;
  auto& allowance = fields.allowance.emplace();
  allowance.type = *type;
  // SolidWorks stores both without a unit. Lengths are in metres nevertheless.
  if (*type == BendAllowanceType::kKFactor)
    allowance.value = ReadValue(own.factor);
  else if (*type != BendAllowanceType::kTable)
    allowance.value = ReadValue(own.allowance);
  return fields;
}

// @param flag_at Where it is stored whether there is a relief.
// @param text_at The last text of the feature, which is behind the type.
void SheetMetalReader::ReadRelief(const OwnDimensions& own, bool is_folder,
                                  std::size_t flag_at, std::size_t text_at,
                                  SheetMetalParameters& parameters) const {
  Cursor in(data_, flag_at);
  const auto has_relief = ToFlag(in.U32());
  if (!in.ok() || !has_relief) return;
  if (!*has_relief) {
    parameters.relief_use =
        is_folder ? BendReliefUse::kLeftToBodies : BendReliefUse::kNone;
    return;
  }
  Cursor fields(data_, text_at - kReliefFieldsSize);
  fields.Zeros(2);
  const auto type = ToReliefType(fields.U32());
  fields.Zeros(kWordSize);
  if (!fields.ok() || !type) return;
  parameters.relief_use = BendReliefUse::kOwn;
  auto& relief = parameters.relief.emplace();
  relief.type = *type;
  if (*type != BendReliefType::kTear) relief.ratio = ReadValue(own.fourth);
}

std::optional<StoredSheetMetal> SheetMetalReader::ReadParameters(
    std::string_view class_name, const SheetMetalPlace& place) const {
  constexpr std::size_t kThicknessOffset = 38;
  // Without the dimension of a relief, its flag and u16 zero follow.
  constexpr std::size_t kFlagOffset = kReliefFieldsSize + 2 + kWordSize;
  const bool is_folder = IsFolder(class_name);
  const auto own = FindOwn(place);
  if (own.radius == nullptr && own.factor == nullptr) return std::nullopt;
  StoredSheetMetal result;
  auto& parameters = result.parameters;
  parameters.bend_radius = ReadValue(own.radius);
  const auto fields = ReadBendFields(own, place.end);
  if (!fields) return result;
  parameters.allowance = fields->allowance;
  Cursor in(data_.first(place.end), fields->texts_end);
  in.Skip(kThicknessOffset);
  const double thickness = in.F64();
  if (in.ok() && thickness > 0 && IsSize(thickness))
    parameters.thickness = thickness;
  const std::size_t behind_thickness = in.at();

  std::size_t text_begin = behind_thickness;
  if (own.fourth != nullptr)
    text_begin = std::max(text_begin, own.fourth->value_at);
  if (!in.ok() || text_begin > place.end) return result;
  const auto text = std::ranges::find_end(
      data_.subspan(text_begin, place.end - text_begin), kEmptyText);
  if (text.empty()) return result;
  const auto text_at = static_cast<std::size_t>(text.begin() - data_.begin());
  result.follows_folder = ReadFollowsFolder(text_at + kEmptyText.size());

  in.Zeros(2);
  if (in.ok()) {
    ReadRelief(own, is_folder, in.at(), text_at, parameters);
  } else if (own.fourth != nullptr) {
    // The dimension of the thickness is in front of the flag.
    const auto shown =
        FindShownDimension(behind_thickness, own.fourth->object.begin);
    if (shown && *shown >= behind_thickness + kWordSize)
      ReadRelief(own, is_folder, *shown - kWordSize, text_at, parameters);
  } else if (text_at >= behind_thickness + kFlagOffset) {
    ReadRelief(own, is_folder, text_at - kFlagOffset, text_at, parameters);
  }
  return result;
}

ReplacedEdges SheetMetalReader::ReadEdges(std::size_t begin,
                                          std::size_t end) const {
  auto stored = ReadReplacedEdges(data_, tags_, faces_, begin, end);
  return stored ? std::move(stored->replaced) : ReplacedEdges{};
}

std::optional<EdgeFlange> SheetMetalReader::ReadEdgeFlange(
    const SheetMetalPlace& place) const {
  constexpr std::size_t kNumbers = 4;
  constexpr std::size_t kSize =
      kWordSize + kNumbers * kNumberSize + kFlangeWords * kWordSize;
  constexpr std::size_t kZeros = 8;
  const auto own = FindOwn(place);
  if (own.length == nullptr) return std::nullopt;
  const auto bend = ReadBendFields(own, own.length->object.begin);
  if (!bend) return std::nullopt;
  const std::size_t begin =
      own.fourth != nullptr ? own.fourth->value_at : bend->texts_end;
  const auto shown = FindShownDimension(begin, own.length->object.begin);
  if (!shown || *shown < begin + kSize) return std::nullopt;

  Cursor flags(data_, bend->texts_end);
  flags.Zeros(kZeros);
  const auto has_common_allowance = ToFlag(flags.U32());
  const auto has_common_radius = ToFlag(flags.U32());

  Cursor in(data_, *shown - kSize);
  const auto is_offset_reversed = ToFlag(in.U32());
  EdgeFlange flange;
  flange.angle = std::numbers::pi - in.F64();
  ReliefFields relief;
  relief.ratio = in.F64();
  relief.width = in.F64();
  relief.depth = in.F64();
  std::array<uint32_t, kFlangeWords> words{};
  for (auto& word : words) word = in.U32();
  relief.type = words[kReliefType];
  relief.uses_ratio = words[kUsesRatio];
  relief.rips_sheet = words[kRipsSheet];

  const auto position = ToFlangePosition(words[kPosition]);
  const auto length_start = ToLengthStart(words[kLengthStart]);
  const auto is_length_reversed = ToFlag(words[kLengthIsReversed]);
  const auto has_offset = ToFlag(words[kHasOffset]);
  const auto trims_side_bends = ToFlag(words[kTrimsSideBends]);
  const auto has_common_relief = ToFlag(words[kHasCommonRelief]);
  auto stored_relief = ToRelief(relief);
  const bool has_unknown = std::ranges::any_of(
      std::span(words).subspan(kReliefType + 1, kLengthStart - kReliefType - 1),
      [](uint32_t word) { return word != 0; });
  if (!flags.ok() || !in.ok() || !has_common_allowance || !has_common_radius ||
      !is_offset_reversed || !position || !length_start ||
      !is_length_reversed || !has_offset || !trims_side_bends ||
      !has_common_relief || !stored_relief || has_unknown ||
      !(flange.angle > 0 && flange.angle < std::numbers::pi))
    return std::nullopt;

  flange.position = *position;
  flange.length_start = *length_start;
  flange.is_length_reversed = *is_length_reversed;
  flange.trims_side_bends = *trims_side_bends;
  flange.length = ReadValue(own.length);
  if (*has_offset) {
    const auto offset = ReadValue(own.fourth);
    if (!offset) return std::nullopt;
    flange.position_offset = *is_offset_reversed ? -*offset : *offset;
  }
  if (!*has_common_radius) {
    flange.overrides.radius = ReadValue(own.radius);
    if (!flange.overrides.radius) return std::nullopt;
  }
  if (!*has_common_allowance) {
    if (!bend->allowance) return std::nullopt;
    flange.overrides.allowance = bend->allowance;
  }
  if (!*has_common_relief) flange.overrides.relief = std::move(stored_relief);
  const auto* before_edges = own.gap != nullptr ? own.gap : own.length;
  flange.edges = ReadEdges(before_edges->value_at, place.end);
  if (own.gap != nullptr) flange.gap = ReadValue(own.gap);
  return flange;
}

bool SheetMetalReader::ReadHemRelief(const OwnDimensions& own, std::size_t end,
                                     std::optional<BendRelief>& relief) const {
  // Behind the last text of the dimension, in newer and in older files.
  constexpr std::array<std::size_t, 2> kFieldsSizes{54, 50};
  const auto part = data_.first(end);
  const auto text =
      std::ranges::find_end(part.subspan(own.last->value_at), kEmptyText);
  if (text.empty()) return false;
  const auto text_end = static_cast<std::size_t>(text.end() - data_.begin());
  for (const std::size_t size : kFieldsSizes) {
    Cursor in(part, text_end);
    in.Skip(size);
    const auto is_common = ToFlag(in.U32());
    if (!in.ok() || !is_common) continue;
    if (*is_common) {
      if (in.U16() == 0 && in.ok()) return true;
      continue;
    }
    if (!SkipClass(in, part)) continue;
    ReliefFields fields;
    fields.type = in.U32();
    fields.uses_ratio = in.U32();
    fields.ratio = in.F64();
    fields.width = in.F64();
    fields.depth = in.F64();
    fields.rips_sheet = in.U32();
    relief = ToRelief(fields);
    if (in.ok() && relief) return true;
  }
  relief.reset();
  return false;
}

std::optional<Hem> SheetMetalReader::ReadHem(
    const SheetMetalPlace& place) const {
  constexpr std::size_t kSize = kNumberSize + 3 * kWordSize;
  constexpr std::size_t kZeros = 8;
  // The API calls the second one inside. Nevertheless, the sheet is only
  // shortened with the first one, so that the hem ends where the edge was.
  constexpr uint32_t kInside = 0, kOutside = 1;
  const auto own = FindOwn(place);
  if (own.length == nullptr || own.gap == nullptr || own.last == nullptr)
    return std::nullopt;
  const auto bend = ReadBendFields(own, own.length->object.begin);
  const auto shown =
      FindShownDimension(own.gap->value_at, own.last->object.begin);
  if (!bend || !shown || *shown < own.gap->value_at + kSize)
    return std::nullopt;
  Cursor flags(data_, bend->texts_end);
  flags.Zeros(kZeros);
  const auto has_common_allowance = ToFlag(flags.U32());

  Cursor in(data_, *shown - kSize);
  const double angle = in.F64();
  const auto is_reversed = ToFlag(in.U32());
  const auto type = ToHemType(in.U32());
  const uint32_t position = in.U32();
  constexpr double kMaxAngle = 2 * std::numbers::pi;
  Hem hem;
  if (!flags.ok() || !in.ok() || !has_common_allowance || !is_reversed ||
      !type || (position != kInside && position != kOutside) ||
      !(angle > 0 && angle < kMaxAngle) ||
      !ReadHemRelief(own, place.end, hem.overrides.relief))
    return std::nullopt;
  hem.type = *type;
  hem.position = position == kInside ? BendPosition::kMaterialInside
                                     : BendPosition::kBendOutside;
  hem.is_reversed = *is_reversed;
  if (*type == HemType::kOpen || *type == HemType::kClosed) {
    hem.length = ReadValue(own.length);
    if (*type == HemType::kOpen) hem.gap = ReadValue(own.gap);
  } else {
    hem.angle = angle;
    hem.radius = ReadValue(own.radius);
  }
  if (!*has_common_allowance) {
    if (!bend->allowance) return std::nullopt;
    hem.overrides.allowance = bend->allowance;
  }
  if (auto stored = ReadEdgeList(data_, tags_, faces_, bend->texts_end,
                                 own.length->object.begin))
    hem.edges = std::move(stored->replaced);
  if (hem.edges.edges.size() + hem.edges.unreadable > 1)
    hem.miter_gap = ReadValue(own.last);
  return hem;
}

std::optional<StoredReference> SheetMetalReader::FindFace(
    const SheetMetalPlace& place) const {
  for (auto& stored : FindReferences(data_, faces_, place.last_part, place.end))
    if (stored.is_on_body && parents_.FindType(stored) == ParentType::kFace)
      return std::move(stored);
  return std::nullopt;
}

std::optional<std::size_t> SheetMetalReader::FindBegin(
    const StoredReference& stored) const {
  constexpr int kTags = 2;
  std::size_t at = stored.fields_end - kReferenceFieldsSize;
  for (int i = 0; i < kTags; ++i) {
    const auto object = tags_.EndingAt(at);
    if (!object) return std::nullopt;
    at = object->begin;
  }
  return at;
}

std::optional<SheetMetalReader::BendList> SheetMetalReader::ReadBendList(
    std::size_t begin, std::size_t end) const {
  constexpr std::size_t kMaxBends = 500, kEntrySize = 2;
  std::optional<BendList> result;
  for (std::size_t count = 1; count <= kMaxBends; ++count) {
    const std::size_t size = (count + 1) * kEntrySize;
    if (end < begin + size) break;
    Cursor in(data_.first(end), end - size);
    if (in.U16() != count) continue;
    BendList list{end - size, {}};
    while (list.numbers.size() < count) {
      const auto number = ReadNumber(in);
      if (!number) break;
      list.numbers.push_back(*number);
    }
    if (list.numbers.size() != count || in.at() != end) continue;
    // Two counts that fit contradict each other.
    if (result) return std::nullopt;
    result = std::move(list);
  }
  return result;
}

std::optional<SketchedBend> SheetMetalReader::ReadSketchedBend(
    std::span<const Feature> known, const SheetMetalPlace& place) const {
  constexpr std::size_t kSize = 4 * kNumberSize + kWordSize;
  constexpr std::size_t kPositionSize = 4 * kWordSize;
  constexpr std::size_t kZeros = 8;
  const auto own = FindOwn(place);
  const auto bend = ReadBendFields(own, place.end);
  if (!bend) return std::nullopt;
  const auto references =
      FindReferences(data_, faces_, bend->texts_end, place.end);
  const auto face =
      std::ranges::find_if(references, [this](const StoredReference& stored) {
        return stored.is_on_body &&
               parents_.FindType(stored) == ParentType::kFace;
      });
  if (face == references.end() || std::next(face) == references.end())
    return std::nullopt;
  const auto face_begin = FindBegin(*face);
  const auto next_begin = FindBegin(*std::next(face));
  if (!face_begin || !next_begin) return std::nullopt;
  const auto list = ReadBendList(bend->texts_end + kSize, *face_begin);
  if (!list) return std::nullopt;

  Cursor flags(data_, bend->texts_end);
  flags.Zeros(kZeros);
  const auto has_common_allowance = ToFlag(flags.U32());
  const auto has_common_radius = ToFlag(flags.U32());
  Cursor in(data_, list->begin - kSize);
  SketchedBend result;
  result.angle = in.F64();
  const auto is_reversed = ToFlag(in.U32());
  result.fixed_point = {in.F64(), in.F64(), in.F64()};
  Cursor end(data_, *next_begin - kPositionSize);
  const bool is_known = end.U32() == 0 && ToFlag(end.U32());
  const auto position = ToSketchedPosition(end.U32());
  end.Zeros(kWordSize);
  if (!flags.ok() || !in.ok() || !end.ok() || !has_common_allowance ||
      !has_common_radius || !is_reversed || !is_known || !position ||
      !(result.angle > 0 && result.angle < std::numbers::pi))
    return std::nullopt;
  result.position = *position;
  result.is_reversed = *is_reversed;
  result.fixed_face = ParentReader::ToFace(known, *face);
  if (!*has_common_radius) {
    result.overrides.radius = ReadValue(own.radius);
    if (!result.overrides.radius) return std::nullopt;
  }
  if (!*has_common_allowance) {
    if (!bend->allowance) return std::nullopt;
    result.overrides.allowance = bend->allowance;
  }
  return result;
}

StoredBendStates SheetMetalReader::ReadBendStates(
    std::span<const Feature> known, const SheetMetalPlace& place) const {
  StoredBendStates result;
  const auto face = FindFace(place);
  if (!face) return result;
  result.fixed_face = ParentReader::ToFace(known, *face);
  if (const auto begin = FindBegin(*face))
    if (auto list = ReadBendList(place.last_part, *begin))
      result.bends = std::move(list->numbers);
  return result;
}

FlatPattern SheetMetalReader::ReadFlatPattern(
    std::span<const Feature> known, const SheetMetalPlace& place) const {
  FlatPattern pattern;
  if (const auto face = FindFace(place))
    pattern.fixed_face = ParentReader::ToFace(known, *face);
  return pattern;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const SheetMetalParameters& parameters) {
  return parameters.bend_radius && parameters.allowance &&
         internal::IsComplete(*parameters.allowance) &&
         parameters.relief_use != BendReliefUse::kUnknown &&
         (!parameters.relief || parameters.relief->ratio ||
          parameters.relief->type == BendReliefType::kTear);
}

bool IsComplete(const EdgeFlange& flange) {
  return flange.length && internal::AreComplete(flange.edges) &&
         (flange.edges.edges.size() == 1 || flange.gap) &&
         internal::IsComplete(flange.overrides);
}

bool IsComplete(const Hem& hem) {
  const bool has_sizes = hem.type == HemType::kOpen ? hem.length && hem.gap
                         : hem.type == HemType::kClosed
                             ? hem.length.has_value()
                             : hem.radius.has_value();
  return has_sizes && internal::AreComplete(hem.edges) &&
         (hem.edges.edges.size() == 1 || hem.miter_gap) &&
         internal::IsComplete(hem.overrides);
}

bool IsComplete(const SketchedBend& bend) {
  return IsComplete(bend.fixed_face) && internal::IsComplete(bend.overrides);
}

bool IsComplete(const BendStates& states) {
  return IsComplete(states.fixed_face) && !states.bends.empty() &&
         states.unreadable == 0;
}

bool IsComplete(const FlatPattern& pattern) {
  return IsComplete(pattern.fixed_face);
}

const char* ToString(BendAllowanceType type) noexcept {
  switch (type) {
    case BendAllowanceType::kTable:
      return "table";
    case BendAllowanceType::kKFactor:
      return "k-factor";
    case BendAllowanceType::kAllowance:
      return "allowance";
    case BendAllowanceType::kDeduction:
      return "deduction";
  }
  return "unknown";
}

const char* ToString(BendReliefType type) noexcept {
  switch (type) {
    case BendReliefType::kRectangular:
      return "rectangular";
    case BendReliefType::kTear:
      return "tear";
    case BendReliefType::kObround:
      return "obround";
  }
  return "unknown";
}

const char* ToString(BendReliefUse use) noexcept {
  switch (use) {
    case BendReliefUse::kUnknown:
      return "unknown";
    case BendReliefUse::kNone:
      return "none";
    case BendReliefUse::kOwn:
      return "own";
    case BendReliefUse::kLeftToBodies:
      return "left to bodies";
  }
  return "unknown";
}

const char* ToString(BendPosition position) noexcept {
  switch (position) {
    case BendPosition::kMaterialInside:
      return "material inside";
    case BendPosition::kMaterialOutside:
      return "material outside";
    case BendPosition::kBendOutside:
      return "bend outside";
    case BendPosition::kBendCenterline:
      return "bend centerline";
    case BendPosition::kVirtualSharp:
      return "virtual sharp";
    case BendPosition::kTangent:
      return "tangent";
  }
  return "unknown";
}

const char* ToString(FlangeLengthStart start) noexcept {
  switch (start) {
    case FlangeLengthStart::kInnerVirtualSharp:
      return "inner virtual sharp";
    case FlangeLengthStart::kOuterVirtualSharp:
      return "outer virtual sharp";
    case FlangeLengthStart::kTangent:
      return "tangent";
  }
  return "unknown";
}

const char* ToString(HemType type) noexcept {
  switch (type) {
    case HemType::kOpen:
      return "open";
    case HemType::kClosed:
      return "closed";
    case HemType::kTearDrop:
      return "tear drop";
    case HemType::kRolled:
      return "rolled";
  }
  return "unknown";
}

}  // namespace openswfeat
