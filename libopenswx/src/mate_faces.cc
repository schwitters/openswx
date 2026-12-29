// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "mate_faces.h"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <system_error>
#include <utility>

namespace openswx::internal {
namespace {

// Takes the text up to the separator, or all of it, from the front.
std::string_view TakeField(std::string_view& text) {
  const auto end = text.find(',');
  const auto field = text.substr(0, end);
  text.remove_prefix(end == text.npos ? text.size() : end + 1);
  return field;
}

// Numbers above the range of an i32 can be negative.
std::optional<uint32_t> ParseNumber(std::string_view text) {
  int64_t value = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size() ||
      value < std::numeric_limits<int32_t>::min() ||
      value > std::numeric_limits<uint32_t>::max())
    return std::nullopt;
  return static_cast<uint32_t>(value);
}

bool IsClassName(std::string_view name) {
  constexpr std::string_view kSuffix = "IdRep_c";
  return name.size() > kSuffix.size() && name.ends_with(kSuffix) &&
         name.find_first_of("<> \n") == name.npos;
}

std::optional<MateFace> ParseFace(std::string_view text) {
  constexpr std::size_t kMaxSteps = 32;
  MateFace face;
  while (!text.empty()) {
    if (face.size() == kMaxSteps) return std::nullopt;
    MateFaceStep step;
    step.class_name = TakeField(text);
    const auto feature = ParseNumber(TakeField(text));
    if (!IsClassName(step.class_name) || !feature) return std::nullopt;
    step.feature_id = *feature;
    while (!text.empty() && text.front() != '<') {
      const auto number = ParseNumber(TakeField(text));
      if (!number) return std::nullopt;
      step.numbers.push_back(*number);
    }
    face.push_back(std::move(step));
    if (text.empty()) break;
    // The next step ends together with this one.
    if (text.size() < 2 || text.back() != '>') return std::nullopt;
    text = text.substr(1, text.size() - 2);
    if (text.empty()) return std::nullopt;
  }
  if (face.empty()) return std::nullopt;
  return face;
}

}  // namespace

std::optional<std::vector<MateFace>> ParseMateFaces(std::string_view text) {
  constexpr std::string_view kLineEnd = ", \n";
  std::vector<MateFace> faces;
  while (!text.empty()) {
    const auto end = text.find(kLineEnd);
    if (end == text.npos) return std::nullopt;
    auto face = ParseFace(text.substr(0, end));
    if (!face) return std::nullopt;
    faces.push_back(*std::move(face));
    text.remove_prefix(end + kLineEnd.size());
  }
  if (faces.empty()) return std::nullopt;
  return faces;
}

}  // namespace openswx::internal
