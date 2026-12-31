// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "pattern_settings_stream.h"

#include <algorithm>
#include <array>
#include <tuple>
#include <utility>
#include <variant>

#include "object_stream.h"
#include "pattern_stream.h"
#include "vector.h"

// The lists of a pattern are described in pattern_stream.cc. A linear pattern
// continues with
//
//   dimensions: number and distance of the first direction, then of the second
//   u8 first direction is reversed, u8 second one is reversed, 4 zeros
//   reference of the first direction, u8 zero, reference of the second one or
//   none, u8 zero (missing if there is none)
//   u8 the second direction only repeats the seed
//   u32, u32 one for each direction that reaches up to something
//   references to these, or none
//
// The offsets of these ends are further dimensions. A circular pattern
// continues with
//
//   dimensions: number and angle of a step of the first direction, then of
//   the second
//   reference of the axis, u8 zero, u8 is reversed, 52 zeros in some files
//   dimension of the whole angle, u8 has equal spacing
//   the same for the second direction
//   u8 first direction has steps, u8 second one has steps, u8 is symmetric,
//   u8 has a second direction
//
// Each dimension can be missing. The reference of a direction or axis ends with
//
//   f64 start on the line, f64 end on the line, three f64 origin, three f64
//   direction
//
// and that of a plane with
//
//   four f64 with its size, three f64 origin, three f64 normal
//
// The latter is the last one of a mirror. A mirror of bodies is different:
//
//   three f64 origin, three f64 normal, u16 zero, u16 count, references to the
//   bodies, u32 one if the result is merged, reference of the plane
//
// All these values are in the coordinates of the part.

namespace openswfeat::internal {
namespace {

constexpr std::size_t kNumberSize = 8;  // of a f64
constexpr std::size_t kVectorSize = 3 * kNumberSize;

struct Line {
  Vector origin{};
  Vector direction{};
  /// Behind the direction.
  std::size_t end = 0;
};

// Reads the origin and the direction or normal behind some numbers.
//
// @param numbers How many there are.
std::optional<Line> ReadLine(std::span<const uint8_t> data,
                             const StoredReference& stored,
                             std::size_t numbers) {
  if (!stored.numbers_at) return std::nullopt;
  Cursor in(data, *stored.numbers_at);
  in.Skip(numbers * kNumberSize);
  Line line;
  line.origin = ReadVector(in);
  line.direction = ReadVector(in);
  line.end = in.at();
  if (!in.ok() || !IsPoint(line.origin) || !IsUnit(line.direction))
    return std::nullopt;
  return line;
}

std::optional<Line> ReadAxis(std::span<const uint8_t> data,
                             const StoredReference& stored) {
  constexpr std::size_t kEndsOnLine = 2;
  return ReadLine(data, stored, kEndsOnLine);
}

std::optional<Line> ReadPlane(std::span<const uint8_t> data,
                              const StoredReference& stored) {
  constexpr std::size_t kSizes = 4;
  return ReadLine(data, stored, kSizes);
}

Direction ToPatternDirection(const Vector& vector, bool is_reversed) {
  if (!is_reversed) return ToDirection(vector);
  // Adding zero avoids a negative one.
  return {0.0 - vector[0], 0.0 - vector[1], 0.0 - vector[2]};
}

std::optional<bool> ToFlag(uint32_t value) {
  return value > 1 ? std::nullopt : std::optional(value == 1);
}

template <typename Value>
const Value* As(const std::optional<DimensionValue>& value) {
  return value ? std::get_if<Value>(&*value) : nullptr;
}

std::optional<double> ToLength(const std::optional<DimensionValue>& value) {
  const auto* length = As<Length>(value);
  return length == nullptr ? std::nullopt : std::optional(length->metres);
}

// Number and spacing of the first direction, then of the second.
using LinearSizes = std::array<std::optional<DimensionValue>, 4>;

// @param missing_in_front How many dimensions are missing in front of these.
// @return Without values if they do not fit.
template <typename Sizes>
LinearSizes ToLinearSizes(const Sizes& sizes, std::size_t missing_in_front) {
  LinearSizes result;
  if (sizes.size() + missing_in_front > result.size()) return {};
  for (std::size_t i = 0; i < sizes.size(); ++i) {
    const std::size_t position = missing_in_front + i;
    const auto& value = sizes[i].value;
    const bool is_number = position % 2 == 0;
    if (value && is_number != (As<Count>(value) != nullptr)) return {};
    result[position] = value;
  }
  return result;
}

// @param position That of the direction.
void SetSizes(const LinearSizes& sizes, std::size_t position,
              LinearDirection& direction) {
  if (const auto* count = As<Count>(sizes[2 * position]))
    direction.count = count->value;
  direction.spacing = ToLength(sizes[2 * position + 1]);
}

// Finds the end of the last empty text.
std::optional<std::size_t> FindLastTextEnd(std::span<const uint8_t> data,
                                           std::size_t begin, std::size_t end) {
  constexpr std::array<uint8_t, 4> kEmptyText{0xff, 0xfe, 0xff, 0};
  if (begin > end) return std::nullopt;
  const auto text =
      std::ranges::find_end(data.subspan(begin, end - begin), kEmptyText);
  if (text.empty()) return std::nullopt;
  return static_cast<std::size_t>(text.end() - data.begin());
}

// Finds where the last angle ends. The fields behind its last text are not
// known, but they always have the same size.
std::optional<std::size_t> FindAngleEnd(std::span<const uint8_t> data,
                                        std::size_t begin, std::size_t end) {
  constexpr std::size_t kFieldsSize = 89;
  const auto text = FindLastTextEnd(data, begin, end);
  if (!text || end - *text < kFieldsSize) return std::nullopt;
  return *text + kFieldsSize;
}

// Finds the tag of the next object that shows a dimension.
std::optional<std::size_t> FindShownDimension(std::span<const uint8_t> data,
                                              std::size_t begin,
                                              std::size_t end) {
  // Behind the tag are 16 zeros, ffff, u16 zero, u8 and ffffffff.
  constexpr std::size_t kZeros = 16, kTagSize = 2;
  constexpr std::array<uint8_t, kZeros + 4> kStart{
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 0, 0};
  if (begin > end) return std::nullopt;
  const auto found =
      std::ranges::search(data.subspan(begin, end - begin), kStart);
  if (found.empty()) return std::nullopt;
  const auto at = static_cast<std::size_t>(found.begin() - data.begin());
  return at < begin + kTagSize ? std::nullopt : std::optional(at - kTagSize);
}

struct CircularFlags {
  bool second_is_equal = false;
  bool is_symmetric = false;
  bool has_second = false;
};

// Reads the flags behind the whole angle of the second direction.
std::optional<CircularFlags> ReadCircularFlags(Cursor& in) {
  const auto second_is_equal = ToFlag(in.U8());
  // In older files, this is also one for equal spacing.
  const auto first_has_steps = ToFlag(in.U8());
  const auto second_has_steps = ToFlag(in.U8());
  const auto is_symmetric = ToFlag(in.U8());
  const auto has_second = ToFlag(in.U8());
  if (!in.ok() || !second_is_equal || !first_has_steps || !second_has_steps ||
      !is_symmetric || !has_second || *second_is_equal == *second_has_steps)
    return std::nullopt;
  return CircularFlags{*second_is_equal, *is_symmetric, *has_second};
}

struct CircularStep {
  std::optional<uint32_t> count;
  std::optional<double> angle;
};

struct CircularSizes {
  /// Of both directions.
  std::array<CircularStep, 2> steps;
  std::vector<std::optional<double>> whole_angles;
};

// Dimensions without value are left out. In front of the axis, it is not known
// what those behind them mean.
//
// @param first The dimensions in front of the axis.
// @param last Those behind it.
template <typename Sizes>
std::optional<CircularSizes> ToCircularSizes(const Sizes& first,
                                             const Sizes& last) {
  CircularSizes result;
  std::size_t used = 0;  // directions
  for (const auto& size : first) {
    if (!size.value) break;
    if (const auto* count = As<Count>(size.value)) {
      if (used == result.steps.size()) return std::nullopt;
      result.steps[used++].count = count->value;
    } else if (const auto* angle = As<Angle>(size.value);
               angle != nullptr && used > 0 && !result.steps[used - 1].angle) {
      result.steps[used - 1].angle = angle->radians;
    } else {
      return std::nullopt;
    }
  }
  if (last.size() > result.steps.size()) return std::nullopt;
  for (const auto& size : last) {
    const auto* angle = As<Angle>(size.value);
    if (size.value && angle == nullptr) return std::nullopt;
    result.whole_angles.push_back(
        angle != nullptr ? std::optional(angle->radians) : std::nullopt);
  }
  return result;
}

CircularDirection ToCircularDirection(const CircularStep& step, bool is_equal,
                                      std::optional<double> whole_angle) {
  if (is_equal) return {CircularSpacing::kEqual, step.count, whole_angle};
  return {CircularSpacing::kStep, step.count, step.angle};
}

PatternOptions ToOptions(std::span<const uint8_t> pattern, bool is_linear) {
  const auto stored = ReadPatternOptions(pattern);
  if (!stored) return {};
  PatternOptions options{stored->copies_geometry,
                         std::vector<SkippedInstance>{}};
  for (const auto& [first, second] : stored->skipped) {
    // What the second number of a circular pattern means is not known.
    constexpr uint32_t kNone = 0xffffffff;
    if ((second == kNone) == is_linear) {
      options.skipped.reset();
      break;
    }
    options.skipped->push_back(
        {first, is_linear ? std::optional(second) : std::nullopt});
  }
  return options;
}

}  // namespace

PatternReader::PatternReader(std::span<const uint8_t> data,
                             const StreamClasses& classes,
                             const FaceReader& faces,
                             const std::vector<Parameter>& parameters)
    : data_(data),
      faces_(faces),
      parameters_(parameters),
      parents_(data, classes, faces),
      tags_(data, classes.declarations) {}

std::vector<PatternReader::Size> PatternReader::ReadSizes(
    const Feature& feature, const PatternPlace& place) const {
  std::vector<Size> sizes;
  for (const auto& parameter : parameters_) {
    if (parameter.object.begin < place.begin ||
        parameter.object.begin >= place.end)
      continue;
    Size size{.value_end = parameter.value_at + kNumberSize, .value = {}};
    // Two dimensions with the same name could not be told apart.
    if (std::ranges::count(feature.dimensions, parameter.name,
                           &Dimension::name) == 1)
      size.value = std::ranges::find(feature.dimensions, parameter.name,
                                     &Dimension::name)
                       ->value;
    sizes.push_back(size);
  }
  return sizes;
}

std::optional<std::size_t> PatternReader::FindBegin(
    const StoredReference& stored) const {
  constexpr int kTags = 3;
  std::size_t at = stored.fields_end - kReferenceFieldsSize;
  for (int i = 0; i < kTags; ++i) {
    const auto object = tags_.EndingAt(at);
    if (!object) return std::nullopt;
    at = object->begin;
  }
  return at;
}

bool PatternReader::BeginsAt(const StoredReference& stored,
                             std::size_t at) const {
  return FindBegin(stored) == at;
}

// Reads what is between the dimensions and the reference of the first
// direction. If a dimension gives this direction, there is no such reference,
// and that of the second one does not follow the dimensions.
std::optional<PatternReader::LinearHead> PatternReader::ReadLinearHead(
    const StoredReference& reference, std::span<const Size> spacings) const {
  constexpr std::size_t kFlagsSize = 6, kZeros = 4;
  constexpr std::size_t kMaxSizes = std::tuple_size_v<LinearSizes>;
  constexpr std::size_t kNoObjectSize = 2;
  // Behind the last text of a distance, in older and in newer files.
  constexpr std::size_t kOldFieldsSize = 50, kFieldsSize = 54;
  const auto begin = FindBegin(reference);
  if (!begin || spacings.empty() || spacings.size() > kMaxSizes)
    return std::nullopt;
  const auto text = FindLastTextEnd(data_, spacings.back().value_end, *begin);
  if (!text || *begin - *text < kOldFieldsSize + kFlagsSize)
    return std::nullopt;
  Cursor in(data_, *begin - kFlagsSize);
  const auto first = ToFlag(in.U8()), second = ToFlag(in.U8());
  in.Zeros(kZeros);
  if (!in.ok() || !first || !second) return std::nullopt;
  const std::size_t size = *begin - *text - kFlagsSize;
  const std::size_t missing = kMaxSizes - spacings.size();
  // Missing dimensions of the second direction leave their absence here.
  constexpr std::size_t kAbsenceSize = 2 * kNoObjectSize;
  const bool may_miss_second = missing >= 2;
  const bool has_last = size == kOldFieldsSize || size == kFieldsSize;
  const bool misses_second =
      may_miss_second && (size == kOldFieldsSize + kAbsenceSize ||
                          size == kFieldsSize + kAbsenceSize);
  // An absence is as large as the difference between older and newer files.
  if (has_last == misses_second) return std::nullopt;
  return LinearHead{*first, *second, misses_second ? missing - 2 : missing};
}

std::optional<LinearPattern> PatternReader::ReadLinear(
    std::span<const Feature> features, const PatternPlace& place) const {
  const auto known = features.first(features.size() - 1);
  const auto sizes = ReadSizes(features.back(), place);
  if (sizes.empty()) return std::nullopt;
  const auto references =
      FindReferences(data_, faces_, sizes.front().value_end, place.end);
  const auto offsets = std::ranges::find_if(sizes, [&](const Size& size) {
    return !references.empty() &&
           size.value_end > references.front().fields_end;
  });
  const std::span<const Size> spacings(sizes.begin(), offsets);

  LinearPattern pattern;
  pattern.options = ToOptions(
      data_.subspan(place.begin, place.end - place.begin), /*is_linear=*/true);
  const auto head = references.empty()
                        ? std::nullopt
                        : ReadLinearHead(references.front(), spacings);
  LinearSizes slots;
  if (head)
    slots = ToLinearSizes(spacings, head->missing_in_front);
  else if (spacings.size() >= slots.size())
    slots = ToLinearSizes(spacings.first(slots.size()),
                          /*missing_in_front=*/0);
  SetSizes(slots, 0, pattern.first);
  if (!head) return pattern;
  const auto line = ReadAxis(data_, references.front());
  if (!line) return pattern;

  Cursor in(data_, line->end);
  in.Zeros(1);
  std::size_t used = 1;  // references
  std::optional<Line> second_line;
  if (used < references.size() && BeginsAt(references[used], in.at())) {
    second_line = ReadAxis(data_, references[used]);
    if (!second_line) return pattern;
    SetSizes(slots, 1, pattern.second.emplace());
    in = Cursor(data_, second_line->end);
    ++used;
    in.Zeros(1);
  } else {
    in.Zeros(2);
  }
  const auto repeats_only_seed = ToFlag(in.U8());
  const std::array ends{ToFlag(in.U32()), ToFlag(in.U32())};
  if (!in.ok() || !repeats_only_seed || !ends[0] || !ends[1]) return pattern;

  pattern.first.direction =
      ToPatternDirection(line->direction, head->first_is_reversed);
  pattern.first.is_reversed = head->first_is_reversed;
  pattern.first.reference =
      parents_.ToParent(known, references.front(), place.end);
  if (pattern.second) {
    pattern.second->direction =
        ToPatternDirection(second_line->direction, head->second_is_reversed);
    pattern.second->is_reversed = head->second_is_reversed;
    pattern.second->reference =
        parents_.ToParent(known, references[1], place.end);
    pattern.second_repeats_only_seed = *repeats_only_seed;
  }
  const std::array directions{&pattern.first,
                              pattern.second ? &*pattern.second : nullptr};
  // Only the reference that follows directly is certain.
  std::size_t at = in.at();
  for (std::size_t i = 0; i < directions.size(); ++i) {
    if (!*ends[i] || directions[i] == nullptr) continue;
    directions[i]->extent = LinearExtent::kUpToReference;
    if (used < references.size() && BeginsAt(references[used], at))
      directions[i]->end_reference =
          parents_.ToParent(known, references[used], place.end);
    at = place.end;
    const auto offset = static_cast<std::size_t>(offsets - sizes.begin()) + i;
    if (offset < sizes.size())
      directions[i]->end_offset = ToLength(sizes[offset].value);
  }
  return pattern;
}

std::optional<CircularPattern> PatternReader::ReadCircularTail(
    std::size_t at, std::size_t end, std::span<const Size> first,
    std::span<const Size> last) const {
  constexpr std::size_t kNoObjectSize = 2;
  const auto data = data_.first(end);
  const auto sizes = ToCircularSizes(first, last);
  if (!sizes) return std::nullopt;
  Cursor in(data, at);
  in.Zeros(1);
  const auto is_reversed = ToFlag(in.U8());
  // Some files have more zeros here. Without them, one of the flags would be
  // among these bytes.
  constexpr std::size_t kMoreZeros = 52;
  Cursor zeros(data, in.at());
  zeros.Zeros(kMoreZeros);
  if (zeros.ok()) in = zeros;
  // Skips a whole angle, or its absence.
  std::size_t used = 0;
  const auto skip_angle = [&] {
    std::optional<double> angle;
    if (used == last.size() || Cursor(data, in.at()).U16() == 0) {
      in.Zeros(kNoObjectSize);
      return angle;
    }
    const auto next = used + 1 < last.size()
                          ? FindShownDimension(data, last[used].value_end, end)
                          : std::optional(end);
    const auto angle_end =
        next ? FindAngleEnd(data, last[used].value_end, *next) : std::nullopt;
    if (angle_end)
      in = Cursor(data, *angle_end);
    else
      in.Fail();
    angle = sizes->whole_angles[used++];
    return angle;
  };
  const auto first_angle = skip_angle();
  const auto first_is_equal = ToFlag(in.U8());
  const auto second_angle = skip_angle();
  const auto flags = ReadCircularFlags(in);
  if (!is_reversed || !first_is_equal || !flags || used != last.size())
    return std::nullopt;
  CircularPattern pattern;
  pattern.is_reversed = *is_reversed;
  pattern.first =
      ToCircularDirection(sizes->steps[0], *first_is_equal, first_angle);
  if (flags->has_second) {
    pattern.is_symmetric = flags->is_symmetric;
    pattern.second =
        flags->is_symmetric
            ? pattern.first
            : ToCircularDirection(sizes->steps[1], flags->second_is_equal,
                                  second_angle);
  }
  return pattern;
}

std::optional<CircularPattern> PatternReader::ReadCircular(
    std::span<const Feature> features, const PatternPlace& place) const {
  const auto known = features.first(features.size() - 1);
  const auto sizes = ReadSizes(features.back(), place);
  if (sizes.empty()) return std::nullopt;
  const auto references =
      FindReferences(data_, faces_, sizes.front().value_end, place.end);
  if (references.empty()) return std::nullopt;
  const auto& reference = references.front();
  const auto line = ReadAxis(data_, reference);
  if (!line) return std::nullopt;
  const auto last = std::ranges::find_if(sizes, [&](const Size& size) {
    return size.value_end > reference.fields_end;
  });
  auto pattern = ReadCircularTail(line->end, place.end, {sizes.begin(), last},
                                  {last, sizes.end()});
  if (!pattern) return std::nullopt;
  pattern->origin = ToPoint(line->origin);
  pattern->axis = ToPatternDirection(line->direction, pattern->is_reversed);
  pattern->reference = parents_.ToParent(known, reference, place.end);
  pattern->options = ToOptions(
      data_.subspan(place.begin, place.end - place.begin), /*is_linear=*/false);
  return pattern;
}

std::optional<Mirror> PatternReader::ReadBodyMirror(
    std::span<const Feature> known, const PatternPlace& place) const {
  constexpr std::size_t kCountSize = 2;
  constexpr std::size_t kFieldsSize = 2 * kVectorSize + 2 * kCountSize;
  constexpr std::size_t kFlagSize = 4;
  const auto references = FindReferences(data_, faces_, place.begin, place.end);
  if (references.empty()) return std::nullopt;
  // The first body has one tag less than other references.
  const auto version =
      tags_.EndingAt(references.front().fields_end - kReferenceFieldsSize);
  const auto body = version ? tags_.EndingAt(version->begin) : std::nullopt;
  if (!body || body->begin < place.begin + kFieldsSize) return std::nullopt;
  Cursor in(data_, body->begin - kFieldsSize);
  const auto origin = ReadVector(in), normal = ReadVector(in);
  in.Zeros(kCountSize);
  const std::size_t count = in.U16();
  if (!in.ok() || !IsPoint(origin) || !IsUnit(normal) || count == 0 ||
      count >= references.size())
    return std::nullopt;
  const auto& plane = references[count];
  const auto plane_begin = FindBegin(plane);
  if (!plane_begin) return std::nullopt;
  const auto merges_bodies = ToFlag(U32At(data_, *plane_begin - kFlagSize));
  if (!merges_bodies) return std::nullopt;
  Mirror mirror;
  mirror.kind = MirroredKind::kBodies;
  mirror.origin = ToPoint(origin);
  mirror.normal = ToDirection(normal);
  mirror.plane = parents_.ToParent(known, plane, place.end);
  mirror.merges_bodies = merges_bodies;
  return mirror;
}

std::optional<Mirror> PatternReader::ReadMirror(
    std::span<const Feature> features, const PatternPlace& place) const {
  const auto known = features.first(features.size() - 1);
  const auto& feature = features.back();
  if (feature.class_name == kBodyMirrorClass)
    return ReadBodyMirror(known, place);
  const auto references = FindReferences(data_, faces_, place.begin, place.end);
  if (references.empty()) return std::nullopt;
  const auto plane = ReadPlane(data_, references.back());
  if (!plane) return std::nullopt;
  const auto pattern = data_.subspan(place.begin, place.end - place.begin);
  Mirror mirror;
  mirror.origin = ToPoint(plane->origin);
  mirror.normal = ToDirection(plane->direction);
  mirror.plane = parents_.ToParent(known, references.back(), place.end);
  if (feature.repeated_features && feature.repeated_features->bodies == 0) {
    mirror.kind = MirroredKind::kFeatures;
    if (const auto options = ReadPatternOptions(pattern))
      mirror.copies_geometry = options->copies_geometry;
  } else if (RepeatsFaces(pattern)) {
    mirror.kind = MirroredKind::kFaces;
  }
  return mirror;
}

}  // namespace openswfeat::internal

namespace openswfeat {
namespace {

bool IsComplete(const PatternOptions& options) {
  return options.copies_geometry && options.skipped;
}

bool IsComplete(const LinearDirection& direction) {
  const bool has_end = direction.end_reference && direction.end_offset;
  return direction.direction && direction.count && direction.spacing &&
         (direction.extent == LinearExtent::kSpacing || has_end);
}

bool IsComplete(const CircularDirection& direction) {
  return direction.count && direction.angle;
}

}  // namespace

bool IsComplete(const LinearPattern& pattern) {
  return IsComplete(pattern.options) && IsComplete(pattern.first) &&
         (!pattern.second || IsComplete(*pattern.second));
}

bool IsComplete(const CircularPattern& pattern) {
  return IsComplete(pattern.options) && IsComplete(pattern.first) &&
         (!pattern.second || IsComplete(*pattern.second));
}

bool IsComplete(const Mirror& mirror) {
  switch (mirror.kind) {
    case MirroredKind::kUnknown:
      return false;
    case MirroredKind::kFeatures:
      return mirror.copies_geometry.has_value();
    case MirroredKind::kFaces:
      return true;
    case MirroredKind::kBodies:
      return mirror.merges_bodies.has_value();
  }
  return false;
}

const char* ToString(LinearExtent extent) noexcept {
  switch (extent) {
    case LinearExtent::kSpacing:
      return "spacing";
    case LinearExtent::kUpToReference:
      return "up to reference";
  }
  return "unknown";
}

const char* ToString(CircularSpacing spacing) noexcept {
  switch (spacing) {
    case CircularSpacing::kEqual:
      return "equal";
    case CircularSpacing::kStep:
      return "step";
  }
  return "unknown";
}

const char* ToString(MirroredKind kind) noexcept {
  switch (kind) {
    case MirroredKind::kUnknown:
      return "unknown";
    case MirroredKind::kFeatures:
      return "features";
    case MirroredKind::kFaces:
      return "faces";
    case MirroredKind::kBodies:
      return "bodies";
  }
  return "unknown";
}

}  // namespace openswfeat
