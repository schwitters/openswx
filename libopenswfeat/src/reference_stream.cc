// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "reference_stream.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "class_numbers.h"
#include "object_stream.h"

// A reference is an object such as moSingleFaceRef_w or moPlaneRef_w. It has
// the same fields for all classes:
//
//   object of the reference, object of the kind of component, tag, u32 two,
//   39 bytes, 16 bytes 0xff, 20 zeros
//
// The highest bit of the u32 is set for an edge whose side is reversed.
//
// Newer files continue with u16 version, u16 zero. A reference to a feature
// then has its number and time. One to a part of a body has a list of faces
// instead:
//
//   up to 75 bytes, kFacesMark, u16 zero, faces
//
// The first face is the selected one, and its neighbours follow. The selected
// point is behind it:
//
//   three times the i32 -12345, u32 zero, u16 version, 14 zeros,
//   u32 0xffffffff in newer files, three f64

namespace openswfeat::internal {
namespace {

// Files with an older version have other fields.
constexpr uint32_t kMinVersion = 10000;
constexpr uint32_t kMaxVersion = 0xffff;

// The position is that of the first tag. Also works if its class is not known.
std::optional<uint32_t> ReadFeatureOfFace(std::span<const uint8_t> data,
                                          std::size_t at) {
  Cursor in(data, at);
  if (!SkipClass(in, data)) return std::nullopt;
  in.Skip(2);
  if (!SkipTag(in)) return std::nullopt;
  in.Skip(2);
  const uint32_t number = in.U32();
  in.Skip(4);
  if (!in.ok()) return std::nullopt;
  return number;
}

std::optional<uint32_t> ReadFeature(std::span<const uint8_t> data,
                                    std::size_t at) {
  Cursor in(data, at);
  const uint32_t version = in.U32();
  // Older files begin with the number.
  const uint32_t number = version < kMinVersion ? version : in.U32();
  in.Skip(4);
  if (!in.ok() || version > kMaxVersion) return std::nullopt;
  return number;
}

constexpr uint32_t kFlipped = 0x80000000;

struct StoredNumbers {
  std::size_t begin = 0;
  /// In older files, it is not known what the numbers of vertices mean.
  bool is_current = false;
};

std::optional<StoredNumbers> FindNumbers(std::span<const uint8_t> data) {
  constexpr std::array<uint8_t, 12> kMark{0xc7, 0xcf, 0xff, 0xff, 0xc7, 0xcf,
                                          0xff, 0xff, 0xc7, 0xcf, 0xff, 0xff};
  const auto mark = std::ranges::search(data, kMark);
  if (mark.empty()) return std::nullopt;
  Cursor in(data, static_cast<std::size_t>(mark.end() - data.begin()));
  in.Zeros(4);
  const uint16_t version = in.U16();
  in.Zeros(14);
  if (!in.ok()) return std::nullopt;
  const auto rest = data.subspan(in.at());
  if (rest.size() >= 4 && U32At(rest, 0) == 0xffffffff) in.Skip(4);
  return StoredNumbers{in.at(), version >= kMinVersion};
}

struct StoredPoint {
  Point point;
  std::size_t end = 0;
};

std::optional<StoredPoint> ReadPoint(std::span<const uint8_t> data,
                                     std::size_t at) {
  Cursor in(data, at);
  Point point;
  point.x = in.F64();
  point.y = in.F64();
  point.z = in.F64();
  // Metres. No part is larger than this.
  constexpr double kMaxCoordinate = 1e4;
  for (const double value : {point.x, point.y, point.z})
    if (!(std::abs(value) <= kMaxCoordinate)) return std::nullopt;
  if (!in.ok()) return std::nullopt;
  return StoredPoint{point, in.at()};
}

}  // namespace

bool HasReference(EndCondition condition) {
  return condition == EndCondition::kUpToVertex ||
         condition == EndCondition::kUpToSurface ||
         condition == EndCondition::kOffsetFromSurface;
}

std::optional<LimitReference> ToLimitReference(const StoredReference& stored,
                                               bool is_point) {
  LimitReference result;
  if (is_point) result.point = stored.point;
  if (stored.feature_number && !(is_point && stored.is_on_body))
    result.feature_id = FeatureId{*stored.feature_number};
  if (!result.feature_id && !result.point) return std::nullopt;
  if (!is_point) result.face = stored.face;
  return result;
}

std::optional<LimitReference> ToReference(const StoredReference& stored,
                                          EndCondition condition) {
  return ToLimitReference(stored, condition == EndCondition::kUpToVertex);
}

std::vector<std::size_t> FindReferenceEnds(std::span<const uint8_t> data) {
  constexpr std::size_t kFieldsSize = 4 + 39, kOnes = 16, kZeros = 20;
  const auto is_one = [](uint8_t byte) { return byte == 0xff; };
  const auto is_zero = [](uint8_t byte) { return byte == 0; };
  std::vector<std::size_t> result;
  for (std::size_t at = 1; at + kFieldsSize + kOnes + kZeros <= data.size();
       ++at) {
    if ((data[at - 1] & 0x80) == 0 || (U32At(data, at) & ~kFlipped) != 2)
      continue;
    const std::size_t ones = at + kFieldsSize;
    if (std::ranges::all_of(data.subspan(ones, kOnes), is_one) &&
        std::ranges::all_of(data.subspan(ones + kOnes, kZeros), is_zero))
      result.push_back(ones + kOnes + kZeros);
  }
  return result;
}

std::vector<StoredReference> FindReferences(std::span<const uint8_t> data,
                                            const FaceReader& reader,
                                            std::size_t begin,
                                            std::size_t end) {
  constexpr std::size_t kMaxFacesOffset = 100;
  const auto stream = data.first(std::min(end, data.size()));
  begin = std::min(begin, stream.size());
  data = stream.subspan(begin);
  const auto ends = FindReferenceEnds(data);
  std::vector<StoredReference> result;
  for (std::size_t i = 0; i < ends.size(); ++i) {
    // Fields of the next reference must not be taken.
    const auto fields =
        data.first(i + 1 < ends.size() ? ends[i + 1] : data.size())
            .subspan(ends[i]);
    const auto faces = std::ranges::search(
        fields.first(std::min(fields.size(), kMaxFacesOffset)), kFacesMark);
    StoredReference reference;
    reference.fields_end = begin + ends[i];
    reference.is_on_body = !faces.empty();
    if (reference.is_on_body) {
      reference.faces_mark =
          reference.fields_end +
          static_cast<std::size_t>(faces.begin() - fields.begin());
      const auto first =
          static_cast<std::size_t>(faces.end() - fields.begin()) + kFacesOffset;
      reference.feature_number = ReadFeatureOfFace(fields, first);
      Cursor face(stream, begin + ends[i] + first);
      reference.face = reader.Read(face);
    } else {
      reference.feature_number = ReadFeature(fields, 0);
    }
    if (const auto numbers = FindNumbers(fields)) {
      reference.numbers_at = reference.fields_end + numbers->begin;
      const auto stored = numbers->is_current
                              ? ReadPoint(fields, numbers->begin)
                              : std::nullopt;
      if (stored) {
        reference.point = stored->point;
        reference.point_end = reference.fields_end + stored->end;
      }
    }
    reference.is_flipped =
        (U32At(data, ends[i] - kReferenceFieldsSize) & kFlipped) != 0;
    result.push_back(reference);
  }
  return result;
}

std::optional<std::size_t> FindReferenceBegin(const TagFinder& tags,
                                              const StoredReference& stored) {
  const auto last = tags.EndingAt(stored.fields_end - kReferenceFieldsSize);
  const auto component = last ? tags.EndingAt(last->begin) : std::nullopt;
  return component ? std::optional(component->begin) : std::nullopt;
}

}  // namespace openswfeat::internal
