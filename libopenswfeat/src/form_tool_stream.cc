// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "form_tool_stream.h"

#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>

#include "object_stream.h"

// A form tool has its sketches behind its name and then a copy of the document
// of the tool. The name of its file is in these fields:
//
//   u16 zero, u32, two tags, path, tag, name without folder and extension
//
// The settings are behind this copy:
//
//   name of the configuration, i32, 12 zeros, empty text, i32 display is
//   overridden, i32 shows punch, i32 shows profile, i32 shows centre, 12 zeros,
//   3 f64 selected point, f64 angle, 4 zeros, u16, i32 is linked, i32 two
//
// The first i32 is zero for linked tools and -1 for others. Older files have no
// name of the configuration and only 2 zeros behind this i32. Their point and
// angle are always zero.

namespace openswfeat::internal {
namespace {

// Calls `read` for each place with a text.
//
// @return The result, if there is exactly one.
template <typename Read>
auto FindOnce(std::span<const uint8_t> data, std::size_t begin,
              const Read& read) -> decltype(read(begin)) {
  decltype(read(begin)) found;
  for (std::size_t at = begin; at < data.size(); ++at) {
    if (!HasTextAt(data, at)) continue;
    auto value = read(at);
    if (!value) continue;
    if (found) return std::nullopt;
    found = std::move(value);
  }
  return found;
}

struct FileName {
  std::string text;
  std::size_t at = 0;
  std::size_t end = 0;
};

std::optional<FileName> ReadFileName(std::span<const uint8_t> data,
                                     std::size_t at) {
  constexpr std::size_t kFieldsInFront = 10;
  if (at < kFieldsInFront) return std::nullopt;
  Cursor in(data, at - kFieldsInFront);
  in.Zeros(2);
  in.Skip(4);
  if (!ReadClassTag(in) || !ReadClassTag(in)) return std::nullopt;
  const std::string path = in.Text();
  if (!ReadClassTag(in)) return std::nullopt;
  const std::string name = in.Text();
  const auto folder = path.find_last_of("\\/");
  if (!in.ok() || folder == std::string::npos) return std::nullopt;
  const std::string file = path.substr(folder + 1);
  if (name.empty() || file.substr(0, file.find_last_of('.')) != name)
    return std::nullopt;
  return FileName{file, at, in.at()};
}

// SolidWorks stores true as 1 or, from the API, as -1.
std::optional<bool> ReadBool(Cursor& in) {
  constexpr uint32_t kMinusOne = 0xffffffff;
  const uint32_t value = in.U32();
  if (!in.ok() || (value > 1 && value != kMinusOne)) return std::nullopt;
  return value != 0;
}

bool IsLength(double value) {
  constexpr double kMaxLength = 1e3;
  return std::abs(value) < kMaxLength;  // false for NaN
}

struct Settings {
  /// Absent in the older layout, which has no selected point and no angle.
  std::optional<FormToolSettings> value;
  std::size_t at = 0;
};

enum class Layout { kOld, kNew };

std::optional<Settings> ReadSettings(std::span<const uint8_t> data,
                                     std::size_t at, Layout layout) {
  constexpr std::size_t kZeros = 12;
  constexpr double kMaxAngle = 2 * std::numbers::pi + 1e-9;
  const bool is_new = layout == Layout::kNew;
  Cursor in(data, at);
  FormToolSettings settings;
  settings.configuration = in.Text();
  const uint32_t tool_reference = in.U32();
  in.Zeros(is_new ? kZeros : 2);
  if (!in.ok() || settings.configuration.empty() == is_new ||
      !HasTextAt(data, in.at()) || !in.Text().empty())
    return std::nullopt;
  const auto is_overridden = ReadBool(in);
  const auto punch = ReadBool(in);
  const auto profile = ReadBool(in);
  const auto center = ReadBool(in);
  in.Zeros(kZeros);
  auto& point = settings.pick_point;
  point.x = in.F64();
  point.y = in.F64();
  point.z = in.F64();
  settings.angle = in.F64();
  in.Zeros(4);
  in.Skip(2);
  const auto is_linked = ReadBool(in);
  const uint32_t two = in.U32();
  if (!in.ok() || !IsLength(point.x) || !IsLength(point.y) ||
      !IsLength(point.z) || !is_overridden || !punch || !profile || !center ||
      !is_linked || two != 2 || !(std::abs(settings.angle) <= kMaxAngle))
    return std::nullopt;
  if (!is_new) return Settings{std::nullopt, at};
  if (*is_overridden)
    settings.display = FormToolDisplay{*punch, *profile, *center};
  const bool has_reference = tool_reference == 0;
  if (has_reference == *is_linked) settings.is_linked = is_linked;
  return Settings{std::move(settings), at};
}

std::optional<Settings> FindSettings(std::span<const uint8_t> data,
                                     std::size_t begin) {
  return FindOnce(data, begin, [&](std::size_t at) {
    auto settings = ReadSettings(data, at, Layout::kNew);
    return settings ? settings : ReadSettings(data, at, Layout::kOld);
  });
}

}  // namespace

std::optional<StoredFormTool> ReadFormTool(std::span<const uint8_t> data,
                                           std::size_t begin, std::size_t end) {
  const auto inside = data.first(end);
  auto file = FindOnce(
      inside, begin, [&](std::size_t at) { return ReadFileName(inside, at); });
  if (!file) return std::nullopt;
  StoredFormTool stored;
  stored.tool.file_name = std::move(file->text);
  if (auto settings = FindSettings(inside, file->end)) {
    stored.tool.settings = std::move(settings->value);
    stored.document = {file->end, settings->at};
  }
  stored.at = file->at;
  return stored;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const FormTool& tool) noexcept {
  return tool.settings && tool.settings->is_linked;
}

}  // namespace openswfeat
