// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "pattern_stream.h"

#include <algorithm>
#include <array>
#include <utility>

#include "object_stream.h"

// A pattern has a list of the features that it repeats:
//
//   tag, u16 count, numbers of the objects, the same tag, u16 zero, u32 one
//
// FeatureNumbers finds the features by these numbers. If the pattern repeats
// bodies, this list is empty and another one follows with the bodies:
//
//   u16 zero, u16 one or two, 3 bytes zero, the same tag, u16 count
//
// This is known from the notes of https://github.com/cadmpeg/cadmpeg.

namespace openswfeat::internal {
namespace {

std::optional<std::vector<uint32_t>> ReadList(Cursor in) {
  constexpr uint32_t kMaxCount = 1000;
  const auto tag = ReadClassTag(in);
  if (!tag) return std::nullopt;
  const uint32_t count = in.U16();
  if (count == 0 || count > kMaxCount) return std::nullopt;
  std::vector<uint32_t> numbers;
  for (uint32_t i = 0; i < count; ++i) {
    const auto number = ReadNumber(in);
    if (!number) return std::nullopt;
    numbers.push_back(*number);
  }
  if (ReadClassTag(in) != tag || in.U16() != 0 || in.U32() != 1 || !in.ok())
    return std::nullopt;
  return numbers;
}

// Returns the number of bodies if there are no features.
std::optional<uint32_t> ReadBodyCount(Cursor in) {
  constexpr std::size_t kZeros = 3;
  const auto tag = ReadClassTag(in);
  if (!tag || in.U16() != 0 || ReadClassTag(in) != tag || in.U16() != 0 ||
      in.U32() != 1 || in.U16() != 0)
    return std::nullopt;
  const uint32_t state = in.U16();
  if (state != 1 && state != 2) return std::nullopt;
  in.Zeros(kZeros);
  if (ReadClassTag(in) != tag) return std::nullopt;
  const uint32_t count = in.U16();
  if (!in.ok() || count == 0) return std::nullopt;
  return count;
}

}  // namespace

bool RepeatsFeatures(std::string_view class_name) {
  constexpr std::array<std::string_view, 6> kNames{
      "moLPattern_c",      "moCirPattern_c",   "moMirrorPattern_c",
      "moSketchPattern_c", "moCurvePattern_c", "moAPattern_c"};
  return std::ranges::find(kNames, class_name) != kNames.end();
}

std::optional<std::vector<uint32_t>> ReadRepeatedNumbers(
    std::span<const uint8_t> data) {
  std::optional<std::vector<uint32_t>> result;
  for (std::size_t at = 0; at < data.size(); ++at) {
    auto numbers = ReadList(Cursor(data, at));
    if (!numbers) continue;
    if (result) return std::nullopt;
    result = std::move(numbers);
  }
  return result;
}

std::size_t CountRepeatedBodies(std::span<const uint8_t> data) {
  std::size_t result = 0;
  for (std::size_t at = 0; at < data.size(); ++at) {
    const auto count = ReadBodyCount(Cursor(data, at));
    if (!count) continue;
    if (result != 0) return 0;
    result = *count;
  }
  return result;
}

}  // namespace openswfeat::internal
