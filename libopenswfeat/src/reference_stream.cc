// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "reference_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "class_numbers.h"
#include "object_stream.h"

// A reference is an object such as moSingleFaceRef_w or moPlaneRef_w. It has
// the same fields for all classes:
//
//   object of the reference, object of the kind of component, tag, u32 two,
//   39 bytes, 16 bytes 0xff, 20 zeros
//
// Newer files continue with u16 version, u16 zero. A reference to a feature
// then has its number and time. One to a part of a body has a list of faces
// instead:
//
//   up to 75 bytes, twice the same 8 bytes, and for each face:
//   u16 zero, tag, u16 zero, tag, u16, u32 feature number, u32 time, numbers
//
// The first face is the selected one, and its neighbours follow. The selected
// point is behind it:
//
//   three times the i32 -12345, u32 zero, u16 version, 14 zeros,
//   u32 0xffffffff in newer files, three f64

namespace openswfeat::internal {
namespace {

// Files with an older version have other fields.
constexpr uint16_t kMinVersion = 10000;

bool SkipTag(Cursor& in) {
  const uint32_t value = in.U16();
  if (value == kLongIndex) return (in.U32() & kLongClassFlag) != 0;
  return (value & kClassFlag) != 0;
}

std::optional<uint32_t> ReadFirstFace(std::span<const uint8_t> data,
                                      std::size_t at) {
  Cursor in(data, at);
  for (int i = 0; i < 2; ++i) {
    in.Zeros(2);
    if (!SkipTag(in)) return std::nullopt;
  }
  in.Skip(2);
  const uint32_t number = in.U32();
  in.Skip(4);
  if (!in.ok()) return std::nullopt;
  return number;
}

std::optional<uint32_t> ReadFeature(std::span<const uint8_t> data,
                                    std::size_t at) {
  Cursor in(data, at);
  const uint16_t version = in.U16();
  in.Zeros(2);
  const uint32_t number = in.U32();
  in.Skip(4);
  if (!in.ok() || version < kMinVersion) return std::nullopt;
  return number;
}

std::optional<Point> ReadPoint(std::span<const uint8_t> data) {
  constexpr std::array<uint8_t, 12> kMark{0xc7, 0xcf, 0xff, 0xff, 0xc7, 0xcf,
                                          0xff, 0xff, 0xc7, 0xcf, 0xff, 0xff};
  const auto mark = std::ranges::search(data, kMark);
  if (mark.empty()) return std::nullopt;
  Cursor in(data, static_cast<std::size_t>(mark.end() - data.begin()));
  in.Zeros(4);
  const uint16_t version = in.U16();
  in.Zeros(14);
  if (!in.ok() || version < kMinVersion) return std::nullopt;
  const auto rest = data.subspan(in.at());
  if (rest.size() >= 4 && U32At(rest, 0) == 0xffffffff) in.Skip(4);
  Point point;
  point.x = in.F64();
  point.y = in.F64();
  point.z = in.F64();
  // Metres. No part is larger than this.
  constexpr double kMaxCoordinate = 1e4;
  for (const double value : {point.x, point.y, point.z})
    if (!(std::abs(value) <= kMaxCoordinate)) return std::nullopt;
  if (!in.ok()) return std::nullopt;
  return point;
}

// Where the common fields of the references end.
std::vector<std::size_t> FindEnds(std::span<const uint8_t> data) {
  constexpr std::size_t kFieldsSize = 4 + 39, kOnes = 16, kZeros = 20;
  const auto is_one = [](uint8_t byte) { return byte == 0xff; };
  const auto is_zero = [](uint8_t byte) { return byte == 0; };
  std::vector<std::size_t> result;
  for (std::size_t at = 1; at + kFieldsSize + kOnes + kZeros <= data.size();
       ++at) {
    if ((data[at - 1] & 0x80) == 0 || U32At(data, at) != 2) continue;
    const std::size_t ones = at + kFieldsSize;
    if (std::ranges::all_of(data.subspan(ones, kOnes), is_one) &&
        std::ranges::all_of(data.subspan(ones + kOnes, kZeros), is_zero))
      result.push_back(ones + kOnes + kZeros);
  }
  return result;
}

}  // namespace

std::vector<StoredReference> FindReferences(std::span<const uint8_t> data,
                                            std::size_t begin,
                                            std::size_t end) {
  constexpr std::size_t kMaxFacesOffset = 100;
  constexpr std::array<uint8_t, 16> kFaces{0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49,
                                           0xb2, 0x54, 0x7d, 0xc3, 0x94, 0x25,
                                           0xad, 0x49, 0xb2, 0x54};
  data = data.first(std::min(end, data.size()));
  data = data.subspan(std::min(begin, data.size()));
  const auto ends = FindEnds(data);
  std::vector<StoredReference> result;
  for (std::size_t i = 0; i < ends.size(); ++i) {
    // Fields of the next reference must not be taken.
    const auto fields =
        data.first(i + 1 < ends.size() ? ends[i + 1] : data.size())
            .subspan(ends[i]);
    const auto faces = std::ranges::search(
        fields.first(std::min(fields.size(), kMaxFacesOffset)), kFaces);
    StoredReference reference;
    reference.is_on_body = !faces.empty();
    reference.feature_number =
        faces.empty()
            ? ReadFeature(fields, 0)
            : ReadFirstFace(fields, static_cast<std::size_t>(faces.end() -
                                                             fields.begin()));
    reference.point = ReadPoint(fields);
    result.push_back(reference);
  }
  return result;
}

}  // namespace openswfeat::internal
