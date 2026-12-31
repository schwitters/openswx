// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "component_pattern_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

#include "object_stream.h"
#include "vector.h"

// The lists of seeds are described in component_stream.cc. A linear or circular
// pattern continues with
//
//   tag of a list, u16 count, for each skipped instance: tag, two u32 with its
//   position as in the item of a component, 9 zeros
//
// Then, for each direction:
//
//   text, dimensions: number, and distance or angle
//   reference of the line, u8 zero, u32 is reversed
//   in some files the angle that turns each instance
//   fields, the reference of the line once more, fields
//
// The last fields of a linear direction begin with
//
//   3 zeros, u32 the direction reaches up to something, reference to it,
//   dimension of the offset
//
// and those of a circular one end with
//
//   u32 has equal spacing, u32 the second direction has equal spacing, 8 bytes,
//   f64 whole angle, 4 bytes, and 14 zeros in the last direction
//
// Those of a second circular direction end with this instead:
//
//   f64 whole angle, u32 is symmetric
//
// If the spacing is not equal, the whole angle is a full circle. The flag of
// the second direction has no meaning without one.
//
// The seeds of a mirror are followed by the reference of the plane. Then there
// is for each seed:
//
//   tag, number of the feature, u32 orientation, two empty texts, fields
//
// The mirror ends with
//
//   u32 center, 2 zeros, u32 count, and for each seed u32 number of its
//   FeatureId and u32 number of a change
//
// Older files end in front of this count.

namespace openswfeat::internal {
namespace {

constexpr std::string_view kLinearClass = "moLocalLPattern_c";
constexpr std::string_view kCircularClass = "moLocalCirPattern_c";
constexpr std::string_view kMirrorClass = "moMirrorCompFeat_c";
constexpr double kFullCircle = 2 * std::numbers::pi;

// Reads the common fields of a reference to something in a component:
//
//   tag, u16 two, number of the object that leads to the component, 44 bytes,
//   16 bytes 0xff, 20 zeros
//
// @param at Behind the tag.
// @return Where the fields end.
std::optional<std::size_t> ReadComponentFields(std::span<const uint8_t> data,
                                               std::size_t at) {
  constexpr std::size_t kFieldsSize = 44, kZeros = 20;
  constexpr uint32_t kNone = 0xffffffff;
  Cursor in(data, at);
  if (in.U16() != 2 || !ReadNumber(in)) return std::nullopt;
  in.Skip(kFieldsSize);
  for (int i = 0; i < 4; ++i)
    if (in.U32() != kNone) return std::nullopt;
  in.Zeros(kZeros);
  return in.ok() ? std::optional(in.at()) : std::nullopt;
}

// Reads the line or plane of a reference. Some references, among them all that
// are in a component, have no known mark in front of its numbers:
//
//   u16 version, 14 zeros, ffffffff in newer files
//
// The version can also be the end of another number. Thus only what is a line
// or plane counts.
//
// @param read ReadAxis or ReadPlane.
template <typename Read>
std::optional<Line> FindLine(std::span<const uint8_t> data,
                             const PlacedReference& reference, Read read) {
  constexpr std::size_t kZeros = 14, kNoneSize = 4;
  constexpr uint32_t kMinVersion = 10000, kNone = 0xffffffff;
  auto stored = reference.stored;
  data = data.first(std::min(reference.end, data.size()));
  if (stored.numbers_at && *stored.numbers_at < data.size())
    return read(data, stored);
  for (std::size_t at = stored.fields_end; at < data.size(); ++at) {
    Cursor in(data, at);
    if (in.U16() < kMinVersion) continue;
    in.Zeros(kZeros);
    if (!in.ok()) continue;
    if (Cursor(data, in.at()).U32() == kNone) in.Skip(kNoneSize);
    stored.numbers_at = in.at();
    if (const auto line = read(data, stored)) return line;
  }
  return std::nullopt;
}

// Finds the references of the feature, also those to something in a component.
std::vector<PlacedReference> FindAllReferences(std::span<const uint8_t> data,
                                               const FaceReader& faces,
                                               std::size_t begin,
                                               std::size_t end) {
  std::vector<PlacedReference> result;
  for (auto& stored : FindReferences(data, faces, begin, end)) {
    const std::size_t fields = stored.fields_end - kReferenceFieldsSize;
    result.push_back(
        {std::move(stored), fields, end, /*is_in_component=*/false});
  }
  const auto get_end = [](const PlacedReference& reference) {
    return reference.stored.fields_end;
  };
  const std::size_t own = result.size();
  const auto part = data.first(end);
  for (std::size_t at = begin; at < end; ++at) {
    const auto fields_end = ReadComponentFields(part, at);
    if (!fields_end) continue;
    // What is in front of another reference can look like the start of one.
    const auto others = std::span(result).first(own);
    if (std::ranges::find(others, *fields_end, get_end) != others.end())
      continue;
    PlacedReference found{
        .stored = {}, .begin = at, .end = end, .is_in_component = true};
    found.stored.fields_end = *fields_end;
    result.push_back(std::move(found));
  }
  std::ranges::sort(result, {}, get_end);
  for (std::size_t i = 0; i < result.size(); ++i)
    result[i].end = i + 1 < result.size() ? get_end(result[i + 1]) : end;
  return result;
}

constexpr std::size_t kVectorSize = 3 * sizeof(double);

// Whether a direction that ends here is followed by what follows that of a
// pattern:
//
//   u8 zero, u32 is reversed, 16 zeros, u32 one, u32 not known, the direction
//
// This does not depend on the version.
bool EndsDirection(std::span<const uint8_t> data, std::size_t at) {
  constexpr std::size_t kZeros = 16;
  Cursor in(data, at);
  in.Zeros(1);
  const auto is_reversed = ToFlag(in.U32());
  in.Zeros(kZeros);
  if (!in.ok() || !is_reversed || in.U32() != 1 || !ToFlag(in.U32()))
    return false;
  const std::size_t again = in.at();
  in.Skip(kVectorSize);
  return in.ok() &&
         std::ranges::equal(data.subspan(at - kVectorSize, kVectorSize),
                            data.subspan(again, kVectorSize));
}

struct PlacedLine {
  Line line;
  /// Nothing if it has none before the line.
  std::optional<PlacedReference> reference;
};

// Finds the line of a direction.
//
// @param references In the order of the stream.
// @param begin Behind the dimensions.
std::optional<PlacedLine> FindDirection(
    std::span<const uint8_t> data, std::span<const PlacedReference> references,
    std::size_t begin) {
  for (std::size_t at = begin + 2 * kVectorSize; at < data.size(); ++at) {
    if (!EndsDirection(data, at)) continue;
    Cursor in(data, at - 2 * kVectorSize);
    Line line;
    line.origin = ReadVector(in);
    line.direction = ReadVector(in);
    line.end = at;
    if (!IsPoint(line.origin) || !IsUnit(line.direction)) continue;
    const auto next = std::ranges::upper_bound(
        references, at, {}, [](const PlacedReference& reference) {
          return reference.stored.fields_end;
        });
    PlacedLine result{.line = line, .reference = {}};
    if (next != references.begin() &&
        std::prev(next)->stored.fields_end > begin)
      result.reference = *std::prev(next);
    return result;
  }
  // The angle that turns each instance can follow the flag.
  const auto first =
      std::ranges::find_if(references, [&](const PlacedReference& reference) {
        return reference.stored.fields_end > begin;
      });
  if (first == references.end() || first->stored.fields_end > data.size())
    return std::nullopt;
  const auto line = FindLine(data, *first, ReadAxis);
  if (!line) return std::nullopt;
  return PlacedLine{*line, *first};
}

std::optional<std::vector<SkippedInstance>> ReadSkipped(
    std::span<const uint8_t> data, const StoredSeeds& seeds) {
  constexpr std::size_t kZeros = 9;
  constexpr uint32_t kNone = 0xffffffff;
  if (!seeds.components) return std::nullopt;
  Cursor in(data, seeds.end);
  if (!SkipClass(in, data)) return std::nullopt;
  std::vector<SkippedInstance> skipped;
  const uint32_t count = in.U16();
  for (uint32_t i = 0; i < count; ++i) {
    if (!SkipClass(in, data)) return std::nullopt;
    SkippedInstance instance{.first = in.U32(), .second = {}};
    if (const uint32_t second = in.U32(); second != kNone)
      instance.second = second;
    in.Zeros(kZeros);
    if (!in.ok()) return std::nullopt;
    skipped.push_back(instance);
  }
  return in.ok() ? std::optional(std::move(skipped)) : std::nullopt;
}

// Whether the second direction only repeats the seeds. The instances tell it.
//
// @return Nothing if they do not. False if there is no instance that both
// directions could make.
std::optional<bool> FindRepeatsOnlySeed(const LinearPattern& pattern,
                                        const RepeatedComponents& components) {
  if (pattern.first.count.value_or(0) < 2 ||
      pattern.second->count.value_or(0) < 2)
    return false;
  const auto is_inside = [](const auto& position) {
    return position.first > 0 && position.second.value_or(0) > 0;
  };
  if (pattern.options.skipped &&
      std::ranges::any_of(*pattern.options.skipped, is_inside))
    return false;
  for (const auto& generated : components.generated) {
    if (!generated.position) return std::nullopt;
    if (is_inside(*generated.position)) return false;
  }
  if (components.generated.empty() || !pattern.options.skipped)
    return std::nullopt;
  return true;
}

std::optional<MirroredOrientation> ToOrientation(uint32_t code) {
  constexpr std::array kOrientations{
      MirroredOrientation::kReversedZ, MirroredOrientation::kReversedX,
      MirroredOrientation::kReversedY, MirroredOrientation::kReversedAll};
  return code < kOrientations.size() ? std::optional(kOrientations[code])
                                     : std::nullopt;
}

// @param begin Behind the plane.
std::vector<std::optional<MirroredOrientation>> ReadOrientations(
    std::span<const uint8_t> data, std::size_t begin, std::size_t seeds) {
  constexpr std::size_t kCodeSize = 4;
  constexpr std::array<uint8_t, 8> kEmptyTexts{0xff, 0xfe, 0xff, 0,
                                               0xff, 0xfe, 0xff, 0};
  std::vector<std::optional<MirroredOrientation>> result;
  auto rest = data.subspan(begin);
  while (true) {
    const auto texts = std::ranges::search(rest, kEmptyTexts);
    if (texts.empty()) break;
    const auto at = static_cast<std::size_t>(texts.begin() - data.begin());
    if (at >= begin + kCodeSize)
      result.push_back(ToOrientation(U32At(data, at - kCodeSize)));
    rest = rest.subspan(static_cast<std::size_t>(texts.end() - rest.begin()));
  }
  // Otherwise it is not known which seed they belong to.
  if (result.size() != seeds) result.assign(seeds, std::nullopt);
  return result;
}

std::optional<MirroredCenter> ReadCenter(std::span<const uint8_t> data,
                                         const RepeatedComponents& components) {
  constexpr std::array kCenters{MirroredCenter::kCenterOfMass,
                                MirroredCenter::kCenterOfBoundingBox,
                                MirroredCenter::kOrigin};
  constexpr std::size_t kNumber = 4, kZeros = 2;
  constexpr std::size_t kFieldsSize = kNumber + kZeros + kNumber;
  const std::size_t size = kFieldsSize + components.seeds.size() * 2 * kNumber;
  if (components.unreadable > 0 || data.size() < size) return std::nullopt;
  Cursor in(data, data.size() - size);
  const uint32_t center = in.U32();
  in.Zeros(kZeros);
  if (in.U32() != components.seeds.size()) return std::nullopt;
  for (const auto& seed : components.seeds) {
    if (in.U32() != seed.id.value) return std::nullopt;
    in.Skip(kNumber);
  }
  if (!in.ok() || center >= kCenters.size()) return std::nullopt;
  return kCenters[center];
}

struct CircularEnd {
  bool first_is_equal = false;
  /// Absent if it has no meaning, as without a second direction.
  std::optional<bool> second_is_equal;
  double whole_angle = 0;
};

// @param at Where the whole angle is.
std::optional<CircularEnd> ReadCircularEnd(std::span<const uint8_t> data,
                                           std::size_t at) {
  constexpr std::size_t kFlagsOffset = 16, kFieldsSize = 8;
  if (at < kFlagsOffset) return std::nullopt;
  Cursor in(data, at - kFlagsOffset);
  const auto first = ToFlag(in.U32()), second = ToFlag(in.U32());
  in.Skip(kFieldsSize);
  const double angle = in.F64();
  if (!in.ok() || !first) return std::nullopt;
  return CircularEnd{*first, second, angle};
}

// Some patterns with equal spacing have the angle of a step as dimension.
bool IsStepOf(double step, double whole_angle, std::optional<uint32_t> count) {
  if (!count || *count < 2) return false;
  const bool is_circle = IsNear(whole_angle, kFullCircle);
  return IsNear(step * (is_circle ? *count : *count - 1), whole_angle);
}

// @param whole_angle As stored. Confirms what the flag says.
std::optional<CircularDirection> ToCircularDirection(
    std::optional<uint32_t> count, const PatternSize& size, bool is_equal,
    double whole_angle) {
  CircularDirection result{
      is_equal ? CircularSpacing::kEqual : CircularSpacing::kStep, count, {}};
  const auto* angle = As<Angle>(size.value);
  if (angle == nullptr) return std::nullopt;
  result.angle = is_equal ? whole_angle : angle->radians;
  const bool is_confirmed =
      is_equal ? IsNear(whole_angle, angle->radians) ||
                     IsStepOf(angle->radians, whole_angle, count)
               : IsNear(whole_angle, kFullCircle);
  return is_confirmed ? std::optional(result) : std::nullopt;
}

}  // namespace

bool RepeatsComponents(std::string_view class_name) {
  constexpr std::array<std::string_view, 9> kClasses{
      kLinearClass,
      kCircularClass,
      kMirrorClass,
      "moLocalSketchPattern_c",
      "moLocalCurvePattern_c",
      "moDerivedLPattern_c",
      "moDerivedCirPattern_c",
      "moDerivedHolePattern_c",
      "moDerivedSketchPattern_c"};
  return std::ranges::find(kClasses, class_name) != kClasses.end();
}

bool IsComplete(const ComponentPattern& pattern, std::string_view class_name) {
  if (!pattern.components || !IsComplete(*pattern.components) ||
      !pattern.is_only_seed_known)
    return false;
  // Only patterns of features have this option.
  const auto is_complete = [](auto known) {
    if (!known) return false;
    known->options.copies_geometry = false;
    return IsComplete(*known);
  };
  if (class_name == kLinearClass) return is_complete(pattern.linear);
  if (class_name == kCircularClass) return is_complete(pattern.circular);
  return class_name != kMirrorClass || pattern.mirror.has_value();
}

ComponentPatternReader::ComponentPatternReader(
    std::span<const uint8_t> data, const StreamClasses& classes,
    const FaceReader& faces, const std::vector<Parameter>& parameters,
    const std::vector<StoredComponent>& components)
    : data_(data),
      faces_(faces),
      parameters_(parameters),
      components_(components),
      parents_(data, classes, faces),
      tags_(data, classes.declarations) {}

ParentReference ComponentPatternReader::ToParent(
    std::span<const Feature> known, const PlacedReference& reference,
    std::size_t end) const {
  // An assembly has no body of its own that a face or an edge could be on.
  return reference.is_in_component || reference.stored.is_on_body
             ? ParentReference{}
             : parents_.ToParent(known, reference.stored, end);
}

std::optional<ComponentPatternReader::StoredDirection>
ComponentPatternReader::ReadDirection(
    std::span<const Feature> known, std::span<const PatternSize> sizes,
    std::span<const PlacedReference> references, std::size_t end) const {
  if (sizes.size() < 2) return std::nullopt;
  StoredDirection result;
  const auto* count = As<Count>(sizes[0].value);
  if (count == nullptr) return std::nullopt;
  result.count = count->value;
  result.spacing = sizes[1];
  result.more_sizes.assign(sizes.begin() + 2, sizes.end());
  result.end = end;

  const auto found =
      FindDirection(data_.first(end), references, result.spacing.value_end);
  if (!found) return std::nullopt;
  const auto& line = found->line;
  Cursor in(data_, line.end);
  in.Zeros(1);
  const auto is_reversed = ToFlag(in.U32());
  if (!in.ok() || !is_reversed) return std::nullopt;
  result.line = line;
  result.is_reversed = *is_reversed;
  if (found->reference)
    result.reference = ToParent(known, *found->reference, end);
  // The line is stored again, in older files without the fields of a reference.
  // The dimension of an offset can follow.
  const auto offset =
      std::ranges::find_if(result.more_sizes, [](const PatternSize& size) {
        return As<Length>(size.value) != nullptr;
      });
  if (offset != result.more_sizes.end()) end = offset->value_end;
  constexpr std::size_t kLineSize = 2 * kVectorSize;
  const auto again =
      std::ranges::find_end(data_.subspan(line.end, end - line.end),
                            data_.subspan(line.end - kLineSize, kLineSize));
  if (again.empty()) return std::nullopt;
  result.tail = static_cast<std::size_t>(again.end() - data_.begin());
  return result;
}

std::optional<std::vector<ComponentPatternReader::StoredDirection>>
ComponentPatternReader::ReadDirections(std::span<const Feature> features,
                                       const PatternPlace& place) const {
  constexpr std::size_t kMaxDirections = 2;
  const auto sizes = ReadSizes(parameters_, features.back(), place);
  const auto references =
      FindAllReferences(data_, faces_, place.begin, place.end);
  std::vector<StoredDirection> result;
  const auto is_count = [](const PatternSize& size) {
    return As<Count>(size.value) != nullptr;
  };
  auto begin = sizes.begin();
  while (begin != sizes.end()) {
    const auto next = std::find_if(std::next(begin), sizes.end(), is_count);
    auto direction = ReadDirection(
        features.first(features.size() - 1), {begin, next}, references,
        next == sizes.end() ? place.end : next->value_end);
    if (!direction || result.size() == kMaxDirections) return std::nullopt;
    result.push_back(std::move(*direction));
    begin = next;
  }
  return result.empty() ? std::nullopt : std::optional(std::move(result));
}

std::optional<LinearDirection> ComponentPatternReader::ToLinearDirection(
    std::span<const Feature> known, const StoredDirection& stored) const {
  LinearDirection result;
  result.direction =
      ToPatternDirection(stored.line.direction, stored.is_reversed);
  result.is_reversed = stored.is_reversed;
  result.reference = stored.reference;
  result.count = stored.count;
  result.spacing = ToLength(stored.spacing.value);
  if (!result.spacing) return std::nullopt;

  constexpr std::size_t kZeros = 3;
  Cursor in(data_, stored.tail);
  in.Zeros(kZeros);
  if (in.U32() != 1 || !in.ok()) return result;
  const auto references =
      FindAllReferences(data_, faces_, stored.tail, stored.end);
  // Without a reference here, these are other fields.
  if (references.empty() ||
      FindPatternReferenceBegin(tags_, references.front().begin) != in.at())
    return result;
  result.extent = LinearExtent::kUpToReference;
  result.end_reference = ToParent(known, references.front(), stored.end);
  const auto offset = std::ranges::find_if(
      stored.more_sizes,
      [&](const PatternSize& size) { return size.value_end > in.at(); });
  if (offset != stored.more_sizes.end())
    result.end_offset = ToLength(offset->value);
  return result;
}

std::optional<LinearPattern> ComponentPatternReader::ReadLinear(
    std::span<const Feature> features, const PatternPlace& place) const {
  const auto known = features.first(features.size() - 1);
  const auto stored = ReadDirections(features, place);
  if (!stored) return std::nullopt;
  const auto first = ToLinearDirection(known, stored->front());
  if (!first) return std::nullopt;
  LinearPattern pattern{.first = *first, .second = {}, .options = {}};
  if (stored->size() > 1) {
    pattern.second = ToLinearDirection(known, stored->back());
    if (!pattern.second) return std::nullopt;
  }
  return pattern;
}

std::optional<CircularPattern> ComponentPatternReader::ReadCircular(
    std::span<const Feature> features, const PatternPlace& place) const {
  constexpr std::size_t kLastFieldsSize = 26, kMiddleFieldsSize = 14,
                        kSecondEndSize = 12;
  const auto stored = ReadDirections(features, place);
  if (!stored) return std::nullopt;
  const auto& first = stored->front();
  const bool has_second = stored->size() > 1;
  std::optional<std::size_t> angle_at;
  if (!has_second) {
    angle_at = place.end - kLastFieldsSize;
  } else if (const auto shown =
                 FindShownDimension(data_, first.tail, first.end)) {
    angle_at = *shown - kMiddleFieldsSize;
  }
  if (!angle_at || *angle_at < first.tail) return std::nullopt;
  const auto end = ReadCircularEnd(data_, *angle_at);
  if (!end) return std::nullopt;
  const auto first_direction = ToCircularDirection(
      first.count, first.spacing, end->first_is_equal, end->whole_angle);
  if (!first_direction) return std::nullopt;

  CircularPattern pattern;
  pattern.origin = ToPoint(first.line.origin);
  pattern.axis = ToPatternDirection(first.line.direction, first.is_reversed);
  pattern.is_reversed = first.is_reversed;
  pattern.reference = first.reference;
  pattern.first = *first_direction;
  if (!has_second) return pattern;
  const auto& second = stored->back();
  if (place.end - kSecondEndSize < second.tail) return std::nullopt;
  Cursor in(data_, place.end - kSecondEndSize);
  const double whole_angle = in.F64();
  const auto is_symmetric = ToFlag(in.U32());
  if (!end->second_is_equal) return std::nullopt;
  pattern.second = ToCircularDirection(second.count, second.spacing,
                                       *end->second_is_equal, whole_angle);
  if (!is_symmetric || !pattern.second) return std::nullopt;
  pattern.is_symmetric = *is_symmetric;
  return pattern;
}

std::optional<ComponentPatternReader::StoredMirror>
ComponentPatternReader::ReadMirror(std::span<const Feature> known,
                                   std::size_t begin, std::size_t end) const {
  const auto references = FindAllReferences(data_, faces_, begin, end);
  if (references.empty()) return std::nullopt;
  const auto plane = FindLine(data_, references.front(), ReadPlane);
  if (!plane) return std::nullopt;
  Mirror mirror;
  mirror.kind = MirroredKind::kComponents;
  mirror.origin = ToPoint(plane->origin);
  mirror.normal = ToDirection(plane->direction);
  mirror.plane = ToParent(known, references.front(), end);
  return StoredMirror{std::move(mirror), plane->end};
}

ComponentPattern ComponentPatternReader::Read(std::span<const Feature> features,
                                              const PatternPlace& place) const {
  const auto& feature = features.back();
  const auto data = data_.first(place.end);
  const bool is_linear = feature.class_name == kLinearClass;
  const bool is_circular = feature.class_name == kCircularClass;
  ComponentPattern result;
  if (is_linear) result.linear = ReadLinear(features, place);
  if (is_circular) result.circular = ReadCircular(features, place);
  const auto seeds = FindSeeds(data, place.begin, place.end, components_);
  if (!seeds) return result;
  const auto skipped =
      is_linear || is_circular ? ReadSkipped(data, *seeds) : std::nullopt;
  result.components = ToRepeatedComponents(
      *seeds, feature.id, skipped.value_or(std::vector<SkippedInstance>{}),
      components_);
  if (result.circular) result.circular->options.skipped = skipped;
  if (result.linear) {
    result.linear->options.skipped = skipped;
    if (result.linear->second) {
      const auto only_seed =
          FindRepeatsOnlySeed(*result.linear, *result.components);
      result.linear->second_repeats_only_seed = only_seed.value_or(false);
      result.is_only_seed_known = only_seed.has_value();
    }
  }
  if (feature.class_name == kMirrorClass) {
    auto mirror =
        ReadMirror(features.first(features.size() - 1), seeds->end, place.end);
    result.components->mirror = ComponentMirror{
        ReadOrientations(data, mirror ? mirror->end : seeds->end,
                         seeds->numbers.size()),
        ReadCenter(data, *result.components)};
    if (mirror) result.mirror = std::move(mirror->mirror);
  }
  return result;
}

}  // namespace openswfeat::internal
