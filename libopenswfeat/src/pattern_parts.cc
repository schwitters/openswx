// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "pattern_parts.h"

#include <algorithm>
#include <array>

#include "object_stream.h"

namespace openswfeat::internal {
namespace {

constexpr std::size_t kNumberSize = 8;  // of a f64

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

}  // namespace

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

std::optional<double> ToLength(const std::optional<DimensionValue>& value) {
  const auto* length = As<Length>(value);
  return length == nullptr ? std::nullopt : std::optional(length->metres);
}

std::optional<std::size_t> FindPatternReferenceBegin(const TagFinder& tags,
                                                     std::size_t fields) {
  constexpr int kTags = 3;
  std::size_t at = fields;
  for (int i = 0; i < kTags; ++i) {
    const auto object = tags.EndingAt(at);
    if (!object) return std::nullopt;
    at = object->begin;
  }
  return at;
}

std::optional<std::size_t> FindShownDimension(std::span<const uint8_t> data,
                                              std::size_t begin,
                                              std::size_t end) {
  // Behind the tag are 16 zeros, ffff, u16 zero, u8 and ffffffff.
  constexpr std::size_t kZeros = 16;
  constexpr std::array<uint8_t, kZeros + 4> kStart{
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 0, 0};
  if (begin > end) return std::nullopt;
  const auto found =
      std::ranges::search(data.subspan(begin, end - begin), kStart);
  if (found.empty()) return std::nullopt;
  const auto at = static_cast<std::size_t>(found.begin() - data.begin());
  return at < begin + kTagSize ? std::nullopt : std::optional(at - kTagSize);
}

std::vector<PatternSize> ReadSizes(const std::vector<Parameter>& parameters,
                                   const Feature& feature,
                                   const PatternPlace& place) {
  std::vector<PatternSize> sizes;
  for (const auto& parameter : parameters) {
    if (parameter.object.begin < place.begin ||
        parameter.object.begin >= place.end)
      continue;
    PatternSize size{.value_end = parameter.value_at + kNumberSize,
                     .value = {}};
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

}  // namespace openswfeat::internal
