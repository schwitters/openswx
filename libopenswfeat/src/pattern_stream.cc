// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "pattern_stream.h"

#include <algorithm>
#include <array>
#include <utility>

#include "face_reader.h"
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
// These lists are known from the notes of https://github.com/cadmpeg/cadmpeg.
//
// If it repeats faces, their list is directly behind the first u16 zero. The
// options follow the u32 one:
//
//   skipped instances or u16 zero, u32 one or two, u8 zero, the same tag
//
// The u32 is two if the faces are copied as they are. The skipped instances
// are an object:
//
//   tag, u16 count, then for each: tag, u32 position in the first direction,
//   u32 position in the second one or ffffffff, 9 zeros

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

// Reads the objects of the skipped instances behind the tag of their list.
std::optional<std::vector<std::pair<uint32_t, uint32_t>>> ReadSkipped(
    Cursor& in, std::span<const uint8_t> data) {
  constexpr std::size_t kZeros = 9;
  std::vector<std::pair<uint32_t, uint32_t>> result;
  const uint32_t count = in.U16();
  if (count == 0) return std::nullopt;
  for (uint32_t i = 0; i < count; ++i) {
    if (!SkipClass(in, data)) return std::nullopt;
    const uint32_t first = in.U32();
    const uint32_t second = in.U32();
    in.Zeros(kZeros);
    if (!in.ok()) return std::nullopt;
    result.emplace_back(first, second);
  }
  return result;
}

std::optional<StoredPatternOptions> ReadOptions(std::span<const uint8_t> data,
                                                std::size_t at) {
  constexpr std::size_t kNoObjectSize = 2;
  constexpr uint32_t kSolves = 1, kCopies = 2;
  Cursor in(data, at);
  const auto tag = ReadClassTag(in);
  if (!tag || in.U16() != 0 || in.U32() != 1 || !in.ok()) return std::nullopt;
  StoredPatternOptions options;
  if (Cursor(data, in.at()).U16() == 0) {
    in.Skip(kNoObjectSize);
  } else {
    if (!SkipClass(in, data)) return std::nullopt;
    auto skipped = ReadSkipped(in, data);
    if (!skipped) return std::nullopt;
    options.skipped = std::move(*skipped);
  }
  const uint32_t mode = in.U32();
  in.Zeros(1);
  if ((mode != kSolves && mode != kCopies) || ReadClassTag(in) != tag ||
      !in.ok())
    return std::nullopt;
  options.copies_geometry = mode == kCopies;
  return options;
}

// Whether the list of faces is at `at`.
bool HasFaces(std::span<const uint8_t> data, std::size_t at) {
  Cursor in(data, at);
  const auto tag = ReadClassTag(in);
  if (!tag || in.U16() != 0 || ReadClassTag(in) != tag || in.U16() == 0)
    return false;
  return SkipClass(in, data) && SkipClass(in, data) && SkipTag(in) && in.ok();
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

bool RepeatsFaces(std::span<const uint8_t> data) {
  for (std::size_t at = 0; at < data.size(); ++at)
    if (HasFaces(data, at)) return true;
  return false;
}

std::optional<StoredPatternOptions> ReadPatternOptions(
    std::span<const uint8_t> data) {
  std::optional<StoredPatternOptions> result;
  for (std::size_t at = 0; at < data.size(); ++at) {
    auto options = ReadOptions(data, at);
    if (!options) continue;
    if (result) return std::nullopt;
    result = std::move(options);
  }
  return result;
}

}  // namespace openswfeat::internal
