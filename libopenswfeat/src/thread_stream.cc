// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "thread_stream.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "object_stream.h"

// A cosmetic thread first refers to the edge that it starts from. Then follows
// a moCThreadData_c, which is found by its fields:
//
//   u32 one, u32 zero or one, u32 zero (or zero, one, zero), u8 end, f64 depth
//   of the profile, f64 length, f64 default length, u32 one if internal, f64
//   length of the cylinder, two points on the cylinder, centre of the edge
//   twice, direction, f64 radius of the edge, 48 bytes, u32, u32 number of
//   copies, their transforms
//
// A point and a direction are three f64. A transform is u8 one and nine f64 of
// a rotation, or u8 zero without one, then a translation, f64 scale and u8
// zero. Further objects follow, and then the texts: standard, type and size,
// each with a u32 for the choice of the user or fffffffe, an empty text, f64
// pitch or zero, a point, u32 zero and the callout. Files can lack the fields
// between the last two texts or only the u32. Older ones have the callout
// instead of the empty text.

namespace openswfeat::internal {
namespace {

constexpr double kTolerance = 1e-9;
constexpr double kMaxLength = 1000;  // metres

using Vector = std::array<double, 3>;

Vector ReadVector(Cursor& in) {
  Vector result{};
  for (double& value : result) value = in.F64();
  return result;
}

bool IsNear(double a, double b) { return std::abs(a - b) <= kTolerance; }
bool IsNear(const Vector& a, const Vector& b) {
  return IsNear(a[0], b[0]) && IsNear(a[1], b[1]) && IsNear(a[2], b[2]);
}
double Dot(const Vector& a, const Vector& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
bool IsInside(const Vector& point) {
  return std::abs(point[0]) < kMaxLength && std::abs(point[1]) < kMaxLength &&
         std::abs(point[2]) < kMaxLength;
}

// The fields in front of the texts.
struct Data {
  uint8_t end = 0;
  double depth = 0;
  double length = 0;
  bool is_internal = false;
  Vector centre{};
  Vector direction{};
  double radius = 0;
};

std::optional<Data> ReadData(Cursor& in) {
  constexpr uint8_t kMaxEnd = static_cast<uint8_t>(ThreadEnd::kTwoDiameters);
  const uint32_t first_flag = in.U32();
  const uint32_t second_flag = in.U32();
  if (first_flag > 1 || second_flag > 1 || first_flag + second_flag == 0 ||
      in.U32() != 0)
    return std::nullopt;
  Data data;
  data.end = in.U8();
  data.depth = in.F64();
  data.length = in.F64();
  in.F64();  // the default length
  const uint32_t side = in.U32();
  data.is_internal = side == 1;
  const double cylinder_length = in.F64();
  const Vector first = ReadVector(in);
  const Vector last = ReadVector(in);
  data.centre = ReadVector(in);
  const Vector centre = ReadVector(in);
  data.direction = ReadVector(in);
  data.radius = in.F64();
  // Negated, so that NaN fails.
  if (!in.ok() || data.end > kMaxEnd || side > 1 ||
      !(data.depth > 0 && data.length > 0 && data.length < kMaxLength &&
        cylinder_length > 0 && data.radius > 0 && data.radius < kMaxLength) ||
      !IsInside(first) || !IsInside(last) || !IsInside(centre) ||
      !IsNear(data.centre, centre) ||
      !IsNear(Dot(data.direction, data.direction), 1))
    return std::nullopt;
  // The profile has to leave a core.
  if (!data.is_internal && data.depth >= data.radius) return std::nullopt;
  return data;
}

struct Transform {
  std::array<Vector, 3> axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
  Vector translation{};

  [[nodiscard]] Vector Rotate(const Vector& v) const {
    Vector result{};
    for (std::size_t i = 0; i < 3; ++i)
      for (std::size_t j = 0; j < 3; ++j) result[j] += v[i] * axes[i][j];
    return result;
  }
  [[nodiscard]] Vector Move(const Vector& point) const {
    Vector result = Rotate(point);
    for (std::size_t i = 0; i < 3; ++i) result[i] += translation[i];
    return result;
  }
};

std::optional<Transform> ReadTransform(Cursor& in) {
  Transform result;
  const uint8_t has_rotation = in.U8();
  if (has_rotation > 1) return std::nullopt;
  if (has_rotation == 1)
    for (auto& axis : result.axes) axis = ReadVector(in);
  result.translation = ReadVector(in);
  const double scale = in.F64();
  const uint8_t last = in.U8();
  if (!in.ok() || scale != 1 || last != 0 || !IsInside(result.translation))
    return std::nullopt;
  for (std::size_t i = 0; i < 3; ++i)
    for (std::size_t j = 0; j <= i; ++j)
      if (!IsNear(Dot(result.axes[i], result.axes[j]), i == j ? 1 : 0))
        return std::nullopt;
  return result;
}

ThreadPlacement ToPlacement(const Vector& start, const Vector& direction) {
  return {{start[0], start[1], start[2]},
          {direction[0], direction[1], direction[2]}};
}

std::optional<std::vector<ThreadPlacement>> ReadPlacements(Cursor& in,
                                                           const Data& data) {
  constexpr std::size_t kUnknown = 52;
  constexpr uint32_t kMaxCopies = 10'000;
  std::vector<ThreadPlacement> result{ToPlacement(data.centre, data.direction)};
  in.Skip(kUnknown);
  const uint32_t copies = in.U32();
  if (!in.ok() || copies > kMaxCopies) return std::nullopt;
  for (uint32_t i = 0; i < copies; ++i) {
    const auto transform = ReadTransform(in);
    if (!transform) return std::nullopt;
    result.push_back(ToPlacement(transform->Move(data.centre),
                                 transform->Rotate(data.direction)));
  }
  return result;
}

constexpr uint32_t kNoChoice = 0xfffffffe;

// Whether `value` can be the number of a standard, a type or a size.
bool IsChoice(uint32_t value) {
  constexpr uint32_t kMaxChoice = 10'000;
  return value == kNoChoice || value <= kMaxChoice;
}

struct Texts {
  std::array<std::string, 3> selected;
  std::string callout;
  std::optional<double> pitch;
};

// Reads the pitch and the callout, which can follow the fourth text.
void ReadPitchAndCallout(std::span<const uint8_t> data, std::size_t begin,
                         Texts& result) {
  constexpr double kMaxPitch = 1;  // metres
  constexpr std::size_t kPitch = 8, kPoint = 24, kUnknown = 4;
  for (const std::size_t size :
       {std::size_t{0}, kPitch + kPoint, kPitch + kPoint + kUnknown}) {
    Cursor in(data, begin);
    const double pitch = size > 0 ? in.F64() : 0;
    if (size > 0) in.Skip(size - kPitch);
    auto text = in.Text();
    if (!in.ok()) continue;
    result.callout = std::move(text);
    if (pitch > 0 && pitch < kMaxPitch) result.pitch = pitch;
    return;
  }
}

std::optional<Texts> ReadTexts(std::span<const uint8_t> data,
                               std::size_t begin) {
  Cursor in(data, begin);
  Texts result;
  for (auto& text : result.selected) {
    text = in.Text();
    if (!IsChoice(in.U32()) || !in.ok()) return std::nullopt;
  }
  // Older versions have the callout here and nothing behind it.
  result.callout = in.Text();
  if (!in.ok()) return std::nullopt;
  if (result.callout.empty()) ReadPitchAndCallout(data, in.at(), result);
  return result;
}

std::optional<Texts> FindTexts(std::span<const uint8_t> data,
                               std::size_t begin) {
  for (std::size_t at = begin; at < data.size(); ++at)
    if (data[at] == 0xff)
      if (auto texts = ReadTexts(data, at)) return texts;
  return std::nullopt;
}

}  // namespace

bool IsThreadClass(std::string_view class_name) {
  return class_name.ends_with("CosmeticThread_c");
}

std::optional<Thread> ReadThread(std::span<const uint8_t> data,
                                 std::size_t begin, std::size_t end) {
  if (end > data.size() || begin > end) return std::nullopt;
  data = data.first(end);
  std::optional<Thread> result;
  for (std::size_t at = begin; at < end; ++at) {
    if (data[at] > 1) continue;
    Cursor in(data, at);
    const auto found = ReadData(in);
    if (!found) continue;
    if (result) return std::nullopt;
    auto placements = ReadPlacements(in, *found);
    if (!placements) return std::nullopt;
    auto& thread = result.emplace();
    thread.side =
        found->is_internal ? ThreadSide::kInternal : ThreadSide::kExternal;
    thread.end = static_cast<ThreadEnd>(found->end);
    const double cylinder = 2 * found->radius;
    const double profile = 2 * found->depth;
    thread.major_diameter = cylinder + (found->is_internal ? profile : 0);
    thread.minor_diameter = cylinder - (found->is_internal ? 0 : profile);
    thread.length = found->length;
    thread.placements = std::move(*placements);
    if (auto texts = FindTexts(data, in.at())) {
      thread.standard = std::move(texts->selected[0]);
      thread.type = std::move(texts->selected[1]);
      thread.size = std::move(texts->selected[2]);
      thread.callout = std::move(texts->callout);
      thread.pitch = texts->pitch;
    }
  }
  return result;
}

}  // namespace openswfeat::internal

namespace openswfeat {

std::string ThreadDesignation(const Thread& thread) {
  if (!thread.size.empty()) return thread.size;
  constexpr double kMillimetres = 1000;
  constexpr double kTolerance = 0.01;
  const std::string_view callout = thread.callout;
  if (callout.empty() && thread.original) return thread.original->designation;
  if (!callout.starts_with('M')) return {};
  // Some countries write a comma in numbers.
  std::string word(callout.substr(0, callout.find_first_of(" \t\r\n")));
  std::ranges::replace(word, ',', '.');
  const char* const end = word.data() + word.size();
  double diameter = 0;
  const auto number = std::from_chars(word.data() + 1, end, diameter);
  if (number.ec != std::errc{} ||
      std::abs(diameter - thread.major_diameter * kMillimetres) > kTolerance)
    return {};
  if (number.ptr == end) return word;
  // The pitch
  if (*number.ptr != 'x') return {};
  double pitch = 0;
  const auto second = std::from_chars(number.ptr + 1, end, pitch);
  if (second.ec != std::errc{} || second.ptr != end || !(pitch > 0)) return {};
  return word;
}

std::optional<double> ThreadPitch(const Thread& thread) noexcept {
  if (thread.pitch || !thread.original) return thread.pitch;
  return thread.original->pitch;
}

}  // namespace openswfeat
