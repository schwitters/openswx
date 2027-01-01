// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswx/drawing_annotations.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

#include "internal/message_pack.h"
#include "internal/placed_references.h"
#include "internal/record_database.h"

namespace openswx {
namespace {

using internal::MessageValue;

constexpr std::string_view kStreamName = "Contents/PMISemanticDataDB";

// Values of "annoType".
constexpr int64_t kDimension = 1, kGeometricTolerance = 3, kDatum = 6,
                  kSurfaceFinish = 8;

// In Contents/Definition, each annotation has a head:
//
//   ffff, u8, zero, 9 bytes, f32 -1, u32 zero, u32 number, 6 zeros,
//   u16 version of SolidWorks that made it
//
// The record of its dimension follows shortly behind it, unless the dimension
// is stored in a sketch. There is then
//
//   u32 zero, u16 number of the sketch, u16 number of the dimension, u16 zero,
//   u16, the same u16, u16 zero, four empty texts
//
// All dimensions of a sketch have the same number of the sketch. Their own
// numbers ascend in the order in which the sketch stores them.
//
// In symbols, such as those for the surface finish, the name of the annotation
// follows, and then what they are attached to:
//
//   name, kNameFlags, text, u16, u16 object or zero, u16 number of points
//
// A point starts with its class. One that stands free on the sheet goes on with
// its position, twice, u32 zero, u32, and zeros (moAbsolutePoint_c). One at the
// model has the reference to a face, an edge or the like about 240 bytes
// further on (moParametricPoint_c). One at a dimension contains that dimension
// with all its references (moDimPoint_c), unless the dimension is stored
// further ahead. The record is then missing behind the head of the dimension
// itself.
constexpr std::size_t kHeadSize = 35;
constexpr std::size_t kMinusOneAt = 13, kNumberAt = 21, kZerosAt = 25,
                      kVersionAt = 31;
constexpr std::array<uint8_t, 8> kMinusOneAndZero = {0, 0, 0x80, 0xbf,
                                                     0, 0, 0,    0};
constexpr uint32_t kMinVersion = 500, kMaxVersion = 40'000;
constexpr uint64_t kFarthestDimension = 1600;  // 1549 has been seen
constexpr std::array<uint8_t, 16> kNameFlags = {
    0, 0, 0, 0, 0, 0, 0, 0x40, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0};

template <typename Value>
struct Name {
  std::string_view text;
  Value value;
};
constexpr std::array kQuantities = {
    Name{"Linear", AnnotationQuantity::kLinear},
    Name{"Ordinate", AnnotationQuantity::kOrdinate},
    Name{"Angle", AnnotationQuantity::kAngle},
    Name{"Radial", AnnotationQuantity::kRadius},
    Name{"Diameter", AnnotationQuantity::kDiameter},
    Name{"Chamfer Size", AnnotationQuantity::kChamferSize},
    Name{"Chamfer Angle", AnnotationQuantity::kChamferAngle}};

struct Symbol {
  uint32_t number;
  GeometricCharacteristic value;
};
// Only those that were seen together with their text.
constexpr std::array kSymbols = {
    Symbol{13, GeometricCharacteristic::kSymmetry},
    Symbol{15, GeometricCharacteristic::kFlatness},
    Symbol{18, GeometricCharacteristic::kLineProfile},
    Symbol{19, GeometricCharacteristic::kSurfaceProfile},
    Symbol{21, GeometricCharacteristic::kPerpendicularity},
    Symbol{22, GeometricCharacteristic::kParallelism},
    Symbol{25, GeometricCharacteristic::kCircularRunout},
    Symbol{26, GeometricCharacteristic::kTotalRunout}};

std::optional<uint32_t> ToU32(std::optional<int64_t> value) {
  if (!value || *value < 0 || *value > std::numeric_limits<uint32_t>::max())
    return {};
  return static_cast<uint32_t>(*value);
}

// The number in "<objID=1572>". Zero means that there is none.
std::optional<uint32_t> ReadObjectNumber(std::string_view text) {
  constexpr std::string_view kBegin = "<objID=", kEnd = ">";
  if (!text.starts_with(kBegin)) return {};
  text.remove_prefix(kBegin.size());
  uint32_t number = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), number);
  if (error != std::errc() || number == 0 ||
      std::string_view(end, text.data() + text.size()) != kEnd)
    return {};
  return number;
}

// The numbers are those of `swTolType_e`.
AnnotationToleranceType ToToleranceType(int64_t type) {
  constexpr std::array kTypes = {AnnotationToleranceType::kBasic,
                                 AnnotationToleranceType::kBilateral,
                                 AnnotationToleranceType::kLimit,
                                 AnnotationToleranceType::kSymmetric,
                                 AnnotationToleranceType::kMin,
                                 AnnotationToleranceType::kMax,
                                 AnnotationToleranceType::kFit,
                                 AnnotationToleranceType::kFitWithTolerance,
                                 AnnotationToleranceType::kFitToleranceOnly,
                                 AnnotationToleranceType::kBlock,
                                 AnnotationToleranceType::kGeneral};
  return type >= 1 && type <= static_cast<int64_t>(kTypes.size())
             ? kTypes[static_cast<std::size_t>(type - 1)]
             : AnnotationToleranceType::kUnknown;
}

std::optional<AnnotationTolerance> ReadTolerance(const MessageValue& item) {
  const auto type = item.Integer("tolType");
  if (!type || *type == 0) {
    if (!item.IsTrue("isBasic")) return {};
    return AnnotationTolerance{AnnotationToleranceType::kBasic, 0, 0, {}, {}};
  }
  AnnotationTolerance result;
  result.type = ToToleranceType(*type);
  result.lower_deviation = item.Real("minVariation").value_or(0);
  result.upper_deviation = item.Real("maxVariation").value_or(0);
  result.hole_fit = item.Text("holeFit");
  result.shaft_fit = item.Text("shaftFit");
  // SolidWorks stores this for dimensions that show no tolerance.
  if (result.type == AnnotationToleranceType::kFit && result.hole_fit.empty() &&
      result.shaft_fit.empty())
    return {};
  return result;
}

AnnotationValue ReadValue(const MessageValue& item) {
  AnnotationValue result;
  result.quantity_name = item.Text("dimSubType");
  for (const auto& [text, quantity] : kQuantities)
    if (text == result.quantity_name) result.quantity = quantity;
  result.value = item.Real("value");
  if (result.value && !std::isfinite(*result.value)) result.value.reset();
  result.is_inspection = item.IsTrue("isInspection");
  result.is_reference = item.IsTrue("isReferenceOnly");
  result.tolerance = ReadTolerance(item);
  return result;
}

std::optional<DimensionAnnotation> ReadDimension(const MessageValue& record) {
  const auto* items = record.Find("dimItems");
  const auto* list =
      items ? std::get_if<MessageValue::List>(&items->data) : nullptr;
  if (list == nullptr) return {};
  DimensionAnnotation result;
  const std::string_view name = record.Text("cadText");
  const std::size_t at = name.find('@');
  result.name = name.substr(0, at);
  if (at != std::string_view::npos) result.owner = name.substr(at + 1);
  for (const auto& item : *list) result.values.push_back(ReadValue(item));
  result.prefix = record.Text("prefixText");
  result.suffix = record.Text("suffixText");
  result.text_above = record.Text("topText");
  result.text_below = record.Text("bottomText");
  result.instance_count = ToU32(record.Integer("instanceCount")).value_or(1);
  return result;
}

// The members differ between versions of SolidWorks.
std::string_view ReadToleranceText(const MessageValue& tolerance) {
  if (const auto text = tolerance.Text("tolValue"); !text.empty()) return text;
  const auto* range = tolerance.Find("ToleranceRangeInfo");
  return range ? range->Text("PrimaryToleranceValue") : std::string_view();
}
std::string_view ReadDatumText(const MessageValue& datum) {
  if (const auto text = datum.Text("datum"); !text.empty()) return text;
  const auto* detail = datum.Find("DatumDetail");
  return detail ? detail->Text("DatumLetter") : std::string_view();
}

std::optional<GeometricToleranceAnnotation> ReadGeometricTolerance(
    const MessageValue& record) {
  const auto* frame = record.Find("frameInfo");
  const auto symbol =
      frame ? ToU32(frame->Integer("symbolType")) : std::nullopt;
  if (!symbol) return {};
  GeometricToleranceAnnotation result;
  result.symbol = *symbol;
  for (const auto& [number, value] : kSymbols)
    if (number == *symbol) result.characteristic = value;
  for (const auto name : {"frameTol1info", "frameTol2info"})
    if (const auto* tolerance = frame->Find(name))
      if (const auto text = ReadToleranceText(*tolerance); !text.empty())
        result.tolerances.emplace_back(text);
  for (const auto name : {"primaryDatum", "secondaryDatum", "tertiaryDatum"})
    if (const auto* datum = frame->Find(name))
      if (const auto text = ReadDatumText(*datum); !text.empty())
        result.datums.emplace_back(text);
  result.prefix = record.Text("prefixText");
  result.text_below = record.Text("belowFrame");
  result.is_composite = frame->IsTrue("IsComposite");
  result.is_all_around = record.IsTrue("allAround");
  return result;
}

SurfaceFinishAnnotation ReadSurfaceFinish(const MessageValue& record) {
  SurfaceFinishAnnotation result;
  result.symbol = ToU32(record.Integer("sfSymType")).value_or(0);
  result.roughness_values = {std::string(record.Text("roughnessValue1")),
                             std::string(record.Text("roughnessValue2")),
                             std::string(record.Text("roughnessValue3"))};
  result.maximum_roughness = record.Text("maxRough");
  result.minimum_roughness = record.Text("minRough");
  result.other_roughness = record.Text("otherVal");
  result.production_method = record.Text("prodMethod");
  result.sampling_length = record.Text("sampLen");
  result.machining_allowance = record.Text("machAllowance");
  result.roughness_spacing = record.Text("roughSpacing");
  result.is_all_around = record.IsTrue("isAllAround");
  return result;
}

std::optional<DrawingAnnotation> ReadAnnotation(const MessageValue& record) {
  DrawingAnnotation result;
  const auto set = [&](auto content) {
    if (!content) return false;
    result.content = std::move(*content);
    return true;
  };
  bool is_read = false;
  switch (record.Integer("annoType").value_or(0)) {
    case kDimension:
      is_read = set(ReadDimension(record));
      break;
    case kGeometricTolerance:
      is_read = set(ReadGeometricTolerance(record));
      break;
    case kDatum:
      is_read = set(
          std::optional(DatumAnnotation{std::string(record.Text("label"))}));
      break;
    case kSurfaceFinish:
      is_read = set(std::optional(ReadSurfaceFinish(record)));
      break;
    default:
      break;
  }
  if (!is_read) return {};
  result.number = ReadObjectNumber(record.Text("iDString"));
  result.text = record.Text("dispListText");
  result.is_suppressed = record.IsTrue("supressState");
  return result;
}

uint32_t U16At(std::span<const uint8_t> data, std::size_t at) {
  return data[at] | uint32_t{data[at + 1]} << 8;
}
uint32_t U32At(std::span<const uint8_t> data, std::size_t at) {
  return U16At(data, at) | U16At(data, at + 2) << 16;
}

// Where an annotation starts.
struct Head {
  uint64_t begin = 0;
  uint64_t next = std::numeric_limits<uint64_t>::max();  // where one follows
};

// Returns the heads by the number of their annotation. Those of a number that
// occurs several times are nothing.
std::map<uint32_t, std::optional<Head>> FindHeads(
    std::span<const uint8_t> data) {
  std::map<uint32_t, std::optional<Head>> result;
  std::optional<uint32_t> last;
  for (std::size_t at = 0; at + kHeadSize <= data.size(); ++at) {
    const auto head = data.subspan(at, kHeadSize);
    if (head[0] != 0xff || head[1] != 0xff || head[3] != 0 ||
        !std::ranges::equal(head.subspan(kMinusOneAt, kMinusOneAndZero.size()),
                            kMinusOneAndZero) ||
        std::ranges::any_of(head.subspan(kZerosAt, kVersionAt - kZerosAt),
                            [](uint8_t byte) { return byte != 0; }))
      continue;
    const uint32_t version = U16At(head, kVersionAt);
    if (version < kMinVersion || version > kMaxVersion) continue;
    if (last)
      if (auto& before = result[*last]) before->next = at;
    const uint32_t number = U32At(head, kNumberAt);
    const auto [entry, is_new] = result.try_emplace(number, Head{.begin = at});
    if (!is_new) entry->second.reset();
    last = number;
  }
  return result;
}

// How an annotation names a dimension of a sketch.
struct SketchLink {
  uint32_t sketch = 0;
  uint32_t dimension = 0;
};

// Nothing if the annotation does not have exactly one link.
std::optional<SketchLink> FindSketchLink(std::span<const uint8_t> data,
                                         const Head& head) {
  constexpr std::array<uint8_t, 16> kEmptyTexts = {
      0xff, 0xfe, 0xff, 0, 0xff, 0xfe, 0xff, 0,
      0xff, 0xfe, 0xff, 0, 0xff, 0xfe, 0xff, 0};
  constexpr std::size_t kLinkSize = 16;
  constexpr uint32_t kFirstSpecialNumber = 0x7fff;
  const std::size_t end =
      std::min({uint64_t{data.size()}, head.next,
                head.begin + kFarthestDimension + kEmptyTexts.size()});
  std::optional<SketchLink> result;
  for (std::size_t at = head.begin + kHeadSize;
       at + kLinkSize + kEmptyTexts.size() <= end; ++at) {
    const auto link = data.subspan(at, kLinkSize);
    if (U32At(link, 0) != 0 || U16At(link, 8) != 0 || U16At(link, 14) != 0 ||
        U16At(link, 10) != U16At(link, 12) ||
        !std::ranges::equal(data.subspan(at + kLinkSize, kEmptyTexts.size()),
                            kEmptyTexts))
      continue;
    const SketchLink found{U16At(link, 4), U16At(link, 6)};
    if (found.sketch == 0 || found.sketch >= kFirstSpecialNumber ||
        found.dimension == 0)
      continue;
    if (result) return {};
    result = found;
  }
  return result;
}

// Whether name and value agree. An annotation can lack the sign.
bool IsSame(const DimensionReferences& stored,
            const DimensionAnnotation& shown) {
  constexpr double kTolerance = 1e-9;
  if (stored.name != shown.name || shown.values.empty()) return false;
  const auto& value = shown.values.front().value;
  return value &&
         std::abs(std::abs(stored.value) - std::abs(*value)) < kTolerance;
}

// Links the dimensions that are stored in sketches. The name and the value of
// one dimension can occur in several sketches, but all dimensions with the same
// number of a sketch have to be in one.
class SketchLinker {
 public:
  explicit SketchLinker(std::span<const DimensionReferences> references)
      : references_(references) {
    for (std::size_t i = 0; i < references.size(); ++i)
      if (references[i].sketch) by_name_[references[i].name].push_back(i);
  }

  void Add(const SketchLink& link, DrawingAnnotation& annotation) {
    const auto& dimension = std::get<DimensionAnnotation>(annotation.content);
    const auto named = by_name_.find(dimension.name);
    if (named == by_name_.end()) return;
    Member member{link.dimension, &annotation, {}};
    for (const std::size_t i : named->second)
      if (IsSame(references_[i], dimension)) member.candidates.push_back(i);
    if (!member.candidates.empty())
      members_[link.sketch].push_back(std::move(member));
  }

  // Returns the annotations whose numbers contradict all sketches.
  std::set<const DrawingAnnotation*> LinkAll() {
    std::set<const DrawingAnnotation*> result;
    for (auto& [number, members] : members_)
      if (!Link(members))
        for (const auto& member : members) result.insert(member.annotation);
    return result;
  }

 private:
  struct Member {
    uint32_t number = 0;
    DrawingAnnotation* annotation = nullptr;
    std::vector<std::size_t> candidates;
  };

  // Returns the candidate in the sketch if there is exactly one.
  [[nodiscard]] std::optional<std::size_t> In(uint64_t sketch,
                                              const Member& member) const {
    std::optional<std::size_t> result;
    for (const std::size_t i : member.candidates) {
      if (references_[i].sketch != sketch) continue;
      if (result) return {};
      result = i;
    }
    return result;
  }

  // Whether all dimensions are in the sketch and in the order of their numbers.
  [[nodiscard]] bool Fits(uint64_t sketch,
                          const std::vector<Member>& members) const {
    const Member* last = nullptr;
    std::size_t last_found = 0;
    for (const auto& member : members) {
      const auto found = In(sketch, member);
      if (!found) return false;
      if (last != nullptr &&
          (last->number == member.number) != (last_found == *found))
        return false;
      if (last != nullptr && references_[*found].source_offset <
                                 references_[last_found].source_offset)
        return false;
      last = &member;
      last_found = *found;
    }
    return true;
  }

  // Returns false if no sketch is possible.
  [[nodiscard]] bool Link(std::vector<Member>& members) const {
    std::ranges::stable_sort(members, {}, &Member::number);
    std::set<uint64_t> sketches;
    for (const std::size_t i : members.front().candidates)
      if (Fits(*references_[i].sketch, members))
        sketches.insert(*references_[i].sketch);
    for (const auto& member : members) {
      auto& annotation = *member.annotation;
      annotation.link = AnnotationLink::kAmbiguous;
      if (sketches.size() != 1) continue;
      annotation.reference = In(*sketches.begin(), member);
      annotation.link = AnnotationLink::kLinked;
    }
    return !sketches.empty();
  }

  std::span<const DimensionReferences> references_;
  std::map<std::string_view, std::vector<std::size_t>> by_name_;
  std::map<uint32_t, std::vector<Member>> members_;  // by the sketch
};

// Links the remaining dimensions to the remaining references if name and value
// leave no choice. The excluded annotations still count as a choice.
void LinkRemaining(std::span<const DimensionReferences> references,
                   const std::set<const DrawingAnnotation*>& excluded,
                   std::span<DrawingAnnotation> annotations) {
  std::vector<bool> is_used(references.size());
  for (const auto& annotation : annotations)
    if (std::holds_alternative<DimensionAnnotation>(annotation.content) &&
        annotation.reference)
      is_used[*annotation.reference] = true;
  std::map<std::string_view, std::vector<std::size_t>> by_name;
  for (std::size_t i = 0; i < references.size(); ++i)
    if (!is_used[i]) by_name[references[i].name].push_back(i);

  std::vector<std::pair<DrawingAnnotation*, std::size_t>> choices;
  std::vector<std::size_t> annotation_counts(references.size());
  for (auto& annotation : annotations) {
    const auto* dimension =
        std::get_if<DimensionAnnotation>(&annotation.content);
    if (dimension == nullptr || annotation.reference) continue;
    const auto named = by_name.find(dimension->name);
    if (named == by_name.end()) continue;
    std::size_t count = 0, last = 0;
    for (const std::size_t i : named->second) {
      if (!IsSame(references[i], *dimension)) continue;
      ++count;
      ++annotation_counts[i];
      last = i;
    }
    if (count == 1 && !excluded.contains(&annotation))
      choices.emplace_back(&annotation, last);
  }
  for (const auto& [annotation, reference] : choices) {
    if (annotation_counts[reference] != 1) continue;
    annotation->reference = reference;
    annotation->link = AnnotationLink::kLinked;
  }
}

// The first point that a symbol is attached to.
struct AttachPoint {
  std::size_t begin = 0;  // behind its class
  std::size_t count = 0;  // of all points
};

// Returns the position behind a class, which is a number or a name.
std::optional<std::size_t> SkipClass(std::span<const uint8_t> data,
                                     std::size_t at) {
  constexpr uint32_t kNewClass = 0xffff, kLongNumber = 0x7fff, kClass = 0x8000;
  constexpr std::size_t kMaxName = 64, kNameAt = 6;
  if (at + kNameAt > data.size()) return {};
  const uint32_t tag = U16At(data, at);
  if (tag == kNewClass) {
    const std::size_t size = U16At(data, at + 4);
    if (size > kMaxName || at + kNameAt + size > data.size()) return {};
    return at + kNameAt + size;
  }
  if (tag == kLongNumber) return at + kNameAt;
  if ((tag & kClass) == 0) return {};
  return at + sizeof(uint16_t);
}

std::optional<AttachPoint> FindAttachPoint(std::span<const uint8_t> data,
                                           const Head& head) {
  constexpr std::array<uint8_t, 4> kEmptyText = {0xff, 0xfe, 0xff, 0};
  constexpr uint32_t kFirstSpecialNumber = 0x7fff, kMaxPoints = 64;
  constexpr std::size_t kObjectAt = 2, kCountAt = 4, kClassAt = 6;
  const auto part =
      data.first(std::min({uint64_t{data.size()}, head.next,
                           head.begin + kHeadSize + kFarthestDimension}));
  const auto name =
      std::search(part.begin() + static_cast<std::ptrdiff_t>(head.begin),
                  part.end(), kNameFlags.begin(), kNameFlags.end());
  const std::size_t text_at =
      static_cast<std::size_t>(name - part.begin()) + kNameFlags.size();
  const std::size_t list_at = text_at + kEmptyText.size();
  if (list_at + kClassAt > part.size() ||
      !std::ranges::equal(part.subspan(text_at, kEmptyText.size()), kEmptyText))
    return {};
  const auto list = part.subspan(list_at);
  const std::size_t count = U16At(list, kCountAt);
  if (U16At(list, kObjectAt) >= kFirstSpecialNumber || count == 0 ||
      count > kMaxPoints)
    return {};
  const auto begin = SkipClass(part, list_at + kClassAt);
  if (!begin) return {};
  return AttachPoint{*begin, count};
}

// Whether all points of the symbol stand free on the sheet.
bool StandsFree(std::span<const uint8_t> data, const AttachPoint& point) {
  constexpr std::size_t kPosition = 3 * sizeof(double);
  constexpr std::size_t kFirstZerosAt = 2 * kPosition;
  constexpr std::size_t kLastZerosAt = kFirstZerosAt + 2 * sizeof(uint32_t);
  constexpr std::size_t kZeros = 32, kSize = 103;
  std::optional<std::size_t> begin = point.begin;
  for (std::size_t i = 0; i < point.count; ++i) {
    if (i > 0) begin = SkipClass(data, *begin + kSize);
    if (!begin || *begin + kSize > data.size()) return false;
    const auto stored = data.subspan(*begin, kSize);
    if (!std::ranges::equal(stored.first(kPosition),
                            stored.subspan(kPosition, kPosition)) ||
        U32At(stored, kFirstZerosAt) != 0 ||
        std::ranges::any_of(stored.subspan(kLastZerosAt, kZeros),
                            [](uint8_t byte) { return byte != 0; }))
      return false;
  }
  return true;
}

// Returns the dimension that is stored in the point.
std::optional<std::size_t> FindDimensionAt(
    const AttachPoint& point, uint64_t next,
    const std::map<uint64_t, std::size_t>& by_offset) {
  constexpr uint64_t kFarthestName = 500;  // 354 has been seen
  if (point.count != 1) return {};
  const auto found = by_offset.lower_bound(point.begin);
  if (found == by_offset.end() ||
      found->first >= std::min(next, point.begin + kFarthestName))
    return {};
  return found->second;
}

// Returns the index of the references by their position, without those in
// sketches.
std::map<uint64_t, std::size_t> IndexByOffset(
    std::span<const DimensionReferences> references) {
  std::map<uint64_t, std::size_t> result;
  for (std::size_t i = 0; i < references.size(); ++i)
    if (!references[i].sketch) result.emplace(references[i].source_offset, i);
  return result;
}

// Where the references of a symbol are. Only those of the first point are
// certain.
internal::PlacedDimension PlaceReferences(const AttachPoint& point,
                                          uint64_t next) {
  using internal::DimensionEnd;
  constexpr uint64_t kFarthestReference = 320;  // 292 has been seen
  internal::PlacedDimension result;
  result.ends.push_back({DimensionEnd::Kind::kModel,
                         point.begin,
                         std::min(next, point.begin + kFarthestReference),
                         {}});
  if (point.count > 1) result.ends.emplace_back();
  return result;
}

bool IsEmpty(const ModelReferences& references) {
  return references.faces.empty() && references.edges.empty() &&
         references.vertices.empty() && references.silhouettes.empty();
}

}  // namespace

Result<DrawingAnnotations> ParseDrawingAnnotations(
    std::span<const uint8_t> database) {
  using Return = Result<DrawingAnnotations>;
  const auto records = internal::ReadRecordDatabase(database);
  if (!records.ok()) return Return::Err(records.error());
  DrawingAnnotations result;
  result.is_stored = true;
  for (const auto& data : records.value()) {
    const auto record = internal::ReadMessagePack(data);
    auto annotation = record ? ReadAnnotation(*record) : std::nullopt;
    if (annotation)
      result.annotations.push_back(std::move(*annotation));
    else
      ++result.unreadable;
  }
  // The database has no order. Those without a number are at the end.
  std::ranges::stable_sort(result.annotations, {}, [](const auto& annotation) {
    return annotation.number.value_or(std::numeric_limits<uint32_t>::max());
  });
  return Return::Ok(std::move(result));
}

Result<DrawingAnnotations> ReadDrawingAnnotations(
    const ContainerInspection& inspection) {
  using Return = Result<DrawingAnnotations>;
  for (const auto& stream : inspection.streams) {
    if (stream.name != kStreamName || !stream.selected_as_primary) continue;
    if (stream.status != StreamDecodeStatus::kDecoded)
      return Return::Err("The annotations of the drawing cannot be decoded");
    return ParseDrawingAnnotations(stream.decoded_data);
  }
  return Return::Ok({});
}

void LinkDimensionReferences(std::span<const uint8_t> definition,
                             std::span<const DimensionReferences> references,
                             std::span<DrawingAnnotation> annotations) {
  const auto heads = FindHeads(definition);
  const auto by_offset = IndexByOffset(references);
  SketchLinker sketches(references);
  for (auto& annotation : annotations) {
    const auto* dimension =
        std::get_if<DimensionAnnotation>(&annotation.content);
    if (dimension == nullptr) continue;
    annotation.reference.reset();
    if (!annotation.number) {
      annotation.link = AnnotationLink::kNoNumber;
      continue;
    }
    const auto head = heads.find(*annotation.number);
    if (head == heads.end() || !head->second) {
      annotation.link = head == heads.end() ? AnnotationLink::kNotFound
                                            : AnnotationLink::kAmbiguous;
      continue;
    }
    const auto [begin, next] = *head->second;
    const auto found = by_offset.upper_bound(begin);
    const bool is_same = found != by_offset.end() && found->first < next &&
                         found->first - begin <= kFarthestDimension &&
                         references[found->second].name == dimension->name;
    annotation.link =
        is_same ? AnnotationLink::kLinked : AnnotationLink::kNoReferences;
    if (is_same) {
      annotation.reference = found->second;
    } else if (const auto link = FindSketchLink(definition, *head->second)) {
      sketches.Add(*link, annotation);
    }
  }
  const auto contradictory = sketches.LinkAll();
  LinkRemaining(references, contradictory, annotations);
}

Result<std::size_t> LinkSymbols(std::span<const uint8_t> definition,
                                int version,
                                std::span<const DimensionReferences> references,
                                std::span<DrawingAnnotation> annotations) {
  using Return = Result<std::size_t>;
  const auto heads = FindHeads(definition);
  std::vector<internal::PlacedDimension> placed;
  std::vector<DrawingAnnotation*> attached;
  const auto by_offset = IndexByOffset(references);
  std::size_t linked = 0;
  const auto find = [&](DrawingAnnotation& annotation) {
    if (!annotation.number) return AnnotationLink::kNoNumber;
    const auto head = heads.find(*annotation.number);
    if (head == heads.end()) return AnnotationLink::kNotFound;
    if (!head->second) return AnnotationLink::kAmbiguous;
    const auto point = FindAttachPoint(definition, *head->second);
    if (!point) return AnnotationLink::kNoReferences;
    if (StandsFree(definition, *point)) return AnnotationLink::kNotAttached;
    annotation.reference =
        FindDimensionAt(*point, head->second->next, by_offset);
    if (annotation.reference) {
      ++linked;
      return AnnotationLink::kLinked;
    }
    placed.push_back(PlaceReferences(*point, head->second->next));
    attached.push_back(&annotation);
    return AnnotationLink::kNoReferences;
  };
  for (auto& annotation : annotations) {
    if (std::holds_alternative<DimensionAnnotation>(annotation.content))
      continue;
    annotation.reference.reset();
    annotation.attached_to.reset();
    annotation.link = find(annotation);
  }
  auto read = internal::ReadPlacedReferences(definition, version, placed);
  if (!read.ok()) return Return::Err(read.error());
  auto found = std::move(read).value();
  for (std::size_t i = 0; i < attached.size(); ++i) {
    if (IsEmpty(found[i])) continue;
    attached[i]->link = AnnotationLink::kLinked;
    attached[i]->attached_to = std::move(found[i]);
    ++linked;
  }
  return Return::Ok(linked);
}

std::string_view ToString(AnnotationLink link) noexcept {
  switch (link) {
    case AnnotationLink::kNotRead:
      return "not read";
    case AnnotationLink::kLinked:
      return "linked";
    case AnnotationLink::kNoNumber:
      return "no number";
    case AnnotationLink::kNotFound:
      return "not found";
    case AnnotationLink::kAmbiguous:
      return "ambiguous";
    case AnnotationLink::kNoReferences:
      return "no references";
    case AnnotationLink::kNotAttached:
      return "not attached";
  }
  return "invalid";
}

std::string_view ToString(AnnotationToleranceType type) noexcept {
  switch (type) {
    case AnnotationToleranceType::kBasic:
      return "basic";
    case AnnotationToleranceType::kBilateral:
      return "bilateral";
    case AnnotationToleranceType::kLimit:
      return "limit";
    case AnnotationToleranceType::kSymmetric:
      return "symmetric";
    case AnnotationToleranceType::kMin:
      return "min";
    case AnnotationToleranceType::kMax:
      return "max";
    case AnnotationToleranceType::kFit:
      return "fit";
    case AnnotationToleranceType::kFitWithTolerance:
      return "fit with tolerance";
    case AnnotationToleranceType::kFitToleranceOnly:
      return "fit, tolerance only";
    case AnnotationToleranceType::kBlock:
      return "block";
    case AnnotationToleranceType::kGeneral:
      return "general";
    case AnnotationToleranceType::kUnknown:
      return "unknown";
  }
  return "invalid";
}

std::string_view ToString(AnnotationQuantity quantity) noexcept {
  switch (quantity) {
    case AnnotationQuantity::kLinear:
      return "linear";
    case AnnotationQuantity::kOrdinate:
      return "ordinate";
    case AnnotationQuantity::kAngle:
      return "angle";
    case AnnotationQuantity::kRadius:
      return "radius";
    case AnnotationQuantity::kDiameter:
      return "diameter";
    case AnnotationQuantity::kChamferSize:
      return "chamfer size";
    case AnnotationQuantity::kChamferAngle:
      return "chamfer angle";
    case AnnotationQuantity::kOther:
      return "other";
  }
  return "invalid";
}

std::string_view ToString(GeometricCharacteristic characteristic) noexcept {
  switch (characteristic) {
    case GeometricCharacteristic::kSymmetry:
      return "symmetry";
    case GeometricCharacteristic::kFlatness:
      return "flatness";
    case GeometricCharacteristic::kLineProfile:
      return "line profile";
    case GeometricCharacteristic::kSurfaceProfile:
      return "surface profile";
    case GeometricCharacteristic::kPerpendicularity:
      return "perpendicularity";
    case GeometricCharacteristic::kParallelism:
      return "parallelism";
    case GeometricCharacteristic::kCircularRunout:
      return "circular runout";
    case GeometricCharacteristic::kTotalRunout:
      return "total runout";
    case GeometricCharacteristic::kUnknown:
      return "unknown";
  }
  return "invalid";
}

}  // namespace openswx
