// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string_view>
#include <utility>

#include "object_stream.h"
#include "pattern_settings_stream.h"
#include "pattern_stream.h"
#include "vector.h"

// A fill pattern continues behind the lists in pattern_stream.cc with
//
//   u16 one, reference (not known), reference of the direction, dimensions D5
//   and D6 (not known) u32 has loops, u16 number of boundaries, references to
//   them u32, u32, u32 shape of the loops dimensions: for loops D4 distance of
//   the loops, D5 distance of the instances, D9 number and D3 margin, for rows
//   D1 distance, D2 angle, D3 margin and D9 number u32 number of groups, and
//   for each of them: u32 number of the group, u32 number of its instances, and
//   for each instance: u32 position, u8 zero, three f64 distance from the
//   original, f64 one, u8 zero dimensions D7 and D8 (not known)
//
// A group is a loop or a row. D9 also counts the original, which is not in the
// groups. SolidWorks uses the name D5 twice.

namespace openswfeat::internal {
namespace {

constexpr std::size_t kCountSize = 2, kFlagSize = 4, kLayoutSize = 4;

struct Instances {
  std::vector<Point> offsets;
  std::size_t begin = 0;
};

std::optional<Point> ReadInstance(Cursor& in) {
  in.Skip(sizeof(uint32_t));
  in.Zeros(1);
  const auto offset = ReadVector(in);
  const double weight = in.F64();
  in.Zeros(1);
  if (!in.ok() || !IsPoint(offset) || weight != 1.0) return std::nullopt;
  return ToPoint(offset);
}

std::optional<Instances> ReadInstances(Cursor in) {
  Instances result{{}, in.at()};
  const uint32_t groups = in.U32();
  if (groups == 0) return std::nullopt;
  for (uint32_t group = 0; group < groups; ++group) {
    in.Skip(sizeof(uint32_t));
    const uint32_t count = in.U32();
    if (!in.ok() || count == 0) return std::nullopt;
    for (uint32_t i = 0; i < count; ++i) {
      const auto offset = ReadInstance(in);
      if (!offset) return std::nullopt;
      result.offsets.push_back(*offset);
    }
  }
  return result;
}

std::optional<Instances> FindInstances(std::span<const uint8_t> data,
                                       std::size_t begin) {
  for (std::size_t at = begin; at < data.size(); ++at)
    if (auto instances = ReadInstances(Cursor(data, at))) return instances;
  return std::nullopt;
}

std::optional<FillLayout> ToFillLayout(bool has_loops, uint32_t shape) {
  // Rows have the shape that the user has selected for loops before.
  if (shape > 2) return std::nullopt;
  if (!has_loops) return FillLayout::kPerforation;
  constexpr std::array kLayouts{FillLayout::kCircular, FillLayout::kSquare,
                                FillLayout::kPolygon};
  return kLayouts[shape];
}

// The dimensions between the boundaries and the instances. Their place tells
// the two with the same name apart.
class FillSizes {
 public:
  FillSizes(std::span<const uint8_t> data,
            const std::vector<Parameter>& parameters, std::size_t begin,
            std::size_t end)
      : data_(data), begin_(begin), end_(end), parameters_(parameters) {}

  // @return Nothing if it is missing, negative or not certain.
  [[nodiscard]] std::optional<double> Value(std::string_view name) const {
    const auto at = Find(name, sizeof(double));
    if (!at) return std::nullopt;
    const double value = Cursor(data_, *at).F64();
    return std::isfinite(value) && value >= 0.0 ? std::optional(value)
                                                : std::nullopt;
  }
  [[nodiscard]] std::optional<uint32_t> Number(std::string_view name) const {
    const auto at = Find(name, sizeof(uint32_t));
    return at ? std::optional(U32At(data_, *at)) : std::nullopt;
  }

 private:
  [[nodiscard]] std::optional<std::size_t> Find(std::string_view name,
                                                std::size_t size) const {
    std::optional<std::size_t> at;
    for (const auto& parameter : parameters_) {
      if (parameter.value_at < begin_ || parameter.value_at >= end_ ||
          parameter.name != name)
        continue;
      if (at) return std::nullopt;
      at = parameter.value_at;
    }
    return at && ReadParameterEnd(data_, *at + size) ? at : std::nullopt;
  }

  std::span<const uint8_t> data_;
  std::size_t begin_;
  std::size_t end_;
  const std::vector<Parameter>& parameters_;
};

}  // namespace

// Finds the list of references that the shape of the loops follows.
std::optional<PatternReader::FillArea> PatternReader::FindFillArea(
    std::span<const uint8_t> data,
    std::span<const StoredReference> references) const {
  for (std::size_t i = 0; i < references.size(); ++i) {
    const auto begin = FindPatternReferenceBegin(
        tags_, references[i].fields_end - kReferenceFieldsSize);
    if (!begin || *begin < kCountSize + kFlagSize) continue;
    Cursor in(data, *begin - kCountSize - kFlagSize);
    const auto has_loops = ToFlag(in.U32());
    const std::size_t count = in.U16();
    if (!has_loops || count == 0 || count > references.size() - i) continue;
    const std::size_t last = references[i + count - 1].fields_end;
    const std::size_t next = i + count < references.size()
                                 ? references[i + count].fields_end
                                 : data.size();
    const auto shown = FindShownDimension(data, last, next);
    if (!shown || *shown - last < kLayoutSize) continue;
    const auto layout =
        ToFillLayout(*has_loops, U32At(data, *shown - kLayoutSize));
    if (layout) return FillArea{*layout, i, count, *shown};
  }
  return std::nullopt;
}

// The direction is directly in front of the first dimension. There is another
// reference before it, which has one tag less.
const StoredReference* PatternReader::FindFillDirection(
    std::span<const uint8_t> data, std::span<const StoredReference> references,
    std::size_t begin) const {
  const auto shown = FindShownDimension(data, begin, data.size());
  if (!shown) return nullptr;
  const auto behind =
      std::ranges::find_if(references, [&](const StoredReference& reference) {
        return reference.fields_end > *shown;
      });
  if (behind == references.begin()) return nullptr;
  const auto& last = *std::prev(behind);
  return FindPatternReferenceBegin(tags_,
                                   last.fields_end - kReferenceFieldsSize)
             ? &last
             : nullptr;
}

std::optional<FillPattern> PatternReader::ReadFill(
    std::span<const Feature> features, const PatternPlace& place) const {
  const auto known = features.first(features.size() - 1);
  const auto data = data_.first(std::min(place.end, data_.size()));
  const auto references = FindReferences(data_, faces_, place.begin, place.end);
  const auto area = FindFillArea(data, references);
  if (!area) return std::nullopt;
  auto instances = FindInstances(data, area->sizes_begin);
  const FillSizes sizes(data, parameters_, area->sizes_begin,
                        instances ? instances->begin : data.size());
  FillPattern pattern;
  pattern.layout = area->layout;
  if (const auto* direction = FindFillDirection(
          data, std::span(references).first(area->first), place.begin))
    pattern.direction = parents_.ToParent(known, *direction, place.end);
  for (const auto& boundary :
       std::span(references).subspan(area->first, area->count))
    pattern.boundaries.push_back(parents_.ToParent(known, boundary, place.end));
  pattern.margin = sizes.Value("D3");
  if (pattern.layout == FillLayout::kPerforation) {
    pattern.spacing = sizes.Value("D1");
    pattern.stagger_angle = sizes.Value("D2");
  } else {
    pattern.spacing = sizes.Value("D5");
    pattern.loop_spacing = sizes.Value("D4");
  }
  const auto options = ReadPatternOptions(data.subspan(place.begin));
  if (options) pattern.copies_geometry = options->copies_geometry;
  // Whether skipped instances are among the others is not known.
  const auto number = sizes.Number("D9");
  if (instances && options && options->skipped.empty() && number &&
      *number == instances->offsets.size() + 1)
    pattern.instances = std::move(instances->offsets);
  return pattern;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const FillPattern& pattern) {
  const bool has_sizes = pattern.layout == FillLayout::kPerforation
                             ? pattern.stagger_angle.has_value()
                             : pattern.loop_spacing.has_value();
  return has_sizes && pattern.spacing && pattern.margin &&
         pattern.copies_geometry && pattern.instances &&
         std::ranges::none_of(pattern.boundaries,
                              [](const ParentReference& boundary) {
                                return boundary.type == ParentType::kUnknown;
                              });
}

const char* ToString(FillLayout layout) noexcept {
  switch (layout) {
    case FillLayout::kPerforation:
      return "perforation";
    case FillLayout::kCircular:
      return "circular";
    case FillLayout::kSquare:
      return "square";
    case FillLayout::kPolygon:
      return "polygon";
  }
  return "unknown";
}

}  // namespace openswfeat
