// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "mate_entities.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <utility>

#include "mate_bytes.h"

// An entity has these fields:
//
//   three classes: geometry, kind of the entity, and one that is always the
//   same u16 two the component:
//     u16 zero and 39 bytes, if the entity belongs to the assembly itself
//     number of the object and 44 bytes, if the component is known already
//     or else an object that ends with an empty text and ffffffff, and 44 bytes
//   16 bytes ff, 20 zeros, in newer files the u32 version
//
// A feature continues with its u32 number and its u32 time, and then:
//
//   plane              u16 zero, u32 up to three, u32 one
//   axis, point        u16 zero, u32 one, u32 zero
//   coordinate system  u16 zero, 9 f64 rotation
//   sketch             class, u16, ffffffff, u32 zero, u32 number of the entity
//
// The numbers of an axis are behind the u16 version, 14 zeros and, in newer
// files, ffffffff: two f64, a point and the direction. A point only has its
// place there.
//
// A face, an edge or a vertex continues with u8 zero, or u8 one and a text, and
// then its class. Behind it are u32 one and u32 zero, or for a vertex twice
// ffffffff.

namespace openswx::internal {
namespace {

constexpr uint32_t kNone = 0xffffffff;
constexpr std::size_t kNumberSize = 2, kLongSize = 4, kDoubleSize = 8;
constexpr std::size_t kOnes = 16, kZeros = 20;

bool HasZeros(const MateBytes& data, std::size_t at, std::size_t size) {
  const auto text = data.Text(at, size);
  return text.size() == size && text.find_first_not_of('\0') == text.npos;
}

bool IsVersion(uint32_t value) { return value >= 1000 && value < 40000; }

struct ClassPlace {
  std::string name;  // or its number
  std::size_t end = 0;
};
std::optional<ClassPlace> ReadClass(const MateBytes& data, std::size_t at) {
  constexpr uint32_t kDeclaration = 0x0001ffff, kNumberFlag = 0x8000;
  constexpr uint32_t kNoNumber = 0xffff, kMaxName = 64;
  constexpr std::size_t kNameOffset = 6;
  if (data.U32(at) == kDeclaration) {
    const uint32_t size = data.U16(at + kLongSize);
    const auto name = data.Text(at + kNameOffset, size);
    if (name.empty() || size > kMaxName) return std::nullopt;
    return ClassPlace{std::string(name), at + kNameOffset + size};
  }
  const uint32_t number = data.U16(at);
  if (number <= kNumberFlag || number == kNoNumber) return std::nullopt;
  return ClassPlace{std::to_string(number - kNumberFlag), at + kNumberSize};
}

// @param mark Where the 16 bytes ff are.
// @return Nothing if this is no entity, like the dimension of a mate.
std::optional<MateEntity> ReadOwner(const MateBytes& data, std::size_t mark) {
  constexpr std::size_t kFields = 44, kOwnFields = 39, kTextSize = 4;
  constexpr uint32_t kBegin = 2, kLongNumber = 0x7fff, kEmptyText = 0x00fffeff;
  using Owner = MateEntity::Owner;
  MateEntity entity;
  if (mark >= kFields + 2 * kNumberSize &&
      data.U16(mark - kFields - 2 * kNumberSize) == kBegin) {
    const uint32_t number = data.U16(mark - kFields - kNumberSize);
    if (number != 0 && number < kLongNumber) {
      entity.owner = Owner::kNumbered;
      entity.component = number;
      return entity;
    }
  }
  constexpr std::size_t kLongFields = kFields + 2 * kNumberSize + kLongSize;
  if (mark < kLongFields) return std::nullopt;
  if (data.U16(mark - kLongFields) == kBegin &&
      data.U16(mark - kLongFields + kNumberSize) == kLongNumber) {
    entity.owner = Owner::kNumbered;
    entity.component = data.U32(mark - kFields - kLongSize);
    return entity;
  }
  if (data.U32(mark - kFields - kLongSize) == kNone &&
      data.U32(mark - kFields - kLongSize - kTextSize) == kEmptyText) {
    entity.owner = Owner::kNew;
    return entity;
  }
  // In front of it is the number of a class, which has this flag.
  constexpr uint8_t kClassFlag = 0x80;
  const std::size_t own = mark - kOwnFields - 2 * kNumberSize;
  if (data.U16(own) == kBegin && data.U16(own + kNumberSize) == 0 &&
      (data.U8(own - 1) & kClassFlag) != 0)
    return entity;
  return std::nullopt;
}

// @param at Behind the time of the feature.
// @return An axis or a point. Unknown if the numbers are not found.
MateReferenceKind FindAxisOrPoint(const MateBytes& data, std::size_t at,
                                  std::size_t end) {
  constexpr std::size_t kVersionZeros = 14, kPlace = 5;
  constexpr double kMaxError = 1e-9;
  auto kind = MateReferenceKind::kUnknown;
  for (; at + kNumberSize + kVersionZeros < end; ++at) {
    if (!IsVersion(data.U16(at)) ||
        !HasZeros(data, at + kNumberSize, kVersionZeros))
      continue;
    std::size_t numbers = at + kNumberSize + kVersionZeros;
    if (data.U32(numbers) == kNone) numbers += kLongSize;
    std::array<double, 3> direction{};
    for (std::size_t i = 0; i < direction.size(); ++i)
      direction[i] = data.F64(numbers + (kPlace + i) * kDoubleSize);
    const double length = std::hypot(direction[0], direction[1], direction[2]);
    if (std::abs(length - 1) < kMaxError) return MateReferenceKind::kAxis;
    kind = MateReferenceKind::kPoint;
  }
  return kind;
}

// @param at Behind the time of the feature.
MateReferenceKind FindFeatureKind(const MateBytes& data, std::size_t at,
                                  std::size_t end) {
  constexpr uint32_t kMaxPlane = 3;
  constexpr double kMaxError = 1e-9;
  const uint32_t first = data.U32(at + kNumberSize);
  const uint32_t second = data.U32(at + kNumberSize + kLongSize);
  if (data.U16(at) == 0) {
    // The first row of the rotation has the length one.
    const auto value = [&](std::size_t index) {
      return data.F64(at + kNumberSize + index * kDoubleSize);
    };
    if (std::abs(std::hypot(value(0), value(1), value(2)) - 1) < kMaxError)
      return MateReferenceKind::kCoordinateSystem;
    if (first <= kMaxPlane && second == 1) return MateReferenceKind::kPlane;
    if (first == 1 && second == 0) return FindAxisOrPoint(data, at, end);
    return MateReferenceKind::kUnknown;
  }
  const auto sketch = ReadClass(data, at);
  return sketch && data.U32(sketch->end + kNumberSize) == kNone
             ? MateReferenceKind::kSketch
             : MateReferenceKind::kUnknown;
}

// @param at Behind the zeros and the version.
// @return False if this is no face, edge or vertex.
bool ReadShape(const MateBytes& data, std::size_t at, MateEntity& entity) {
  constexpr uint32_t kText = 0xfffeff, kTextMask = 0xffffff;
  constexpr uint32_t kLongText = 0xff;
  const uint8_t has_text = data.U8(at++);
  if (has_text > 1) return false;
  if (has_text == 1) {
    const uint32_t units = data.U8(at + 3);
    if ((data.U32(at) & kTextMask) != kText || units == kLongText) return false;
    at += kLongSize + 2 * units;
  }
  auto shape = ReadClass(data, at);
  if (!shape) return false;
  const uint32_t first = data.U32(shape->end);
  const uint32_t second = data.U32(shape->end + kLongSize);
  if (first == kNone && second == kNone) {
    entity.kind = MateReferenceKind::kVertex;
    return true;
  }
  if (first != 1 || second != 0) return false;
  entity.shape_class = std::move(shape->name);
  return true;
}

std::optional<uint32_t> FeatureWithTime(const MateBytes& data, std::size_t at) {
  constexpr uint32_t kMaxFeature = 1 << 20;
  // From 1995, when SolidWorks was released, to 2029.
  constexpr uint32_t kMinTime = 0x30000000, kMaxTime = 0x70000000;
  const uint32_t feature = data.U32(at), time = data.U32(at + kLongSize);
  if (feature == 0 || feature >= kMaxFeature || time < kMinTime ||
      time >= kMaxTime)
    return std::nullopt;
  return feature;
}

// @param at Behind the zeros.
// @param end Where the next entity is.
void ReadReference(const MateBytes& data, std::size_t at, std::size_t end,
                   MateEntity& entity) {
  const bool has_version = IsVersion(data.U32(at));
  entity.feature_id = FeatureWithTime(data, at);
  if (!entity.feature_id && has_version) {
    at += kLongSize;
    entity.feature_id = FeatureWithTime(data, at);
  }
  if (entity.feature_id)
    entity.kind = FindFeatureKind(data, at + 2 * kLongSize, end);
  else
    ReadShape(data, at, entity);
}

}  // namespace

std::vector<MateEntity> ReadMateEntities(std::span<const uint8_t> record) {
  static const std::string kMark =
      std::string(kOnes, '\xff') + std::string(kZeros, '\0');
  const MateBytes data(record);
  const auto text = data.Text(0, data.size());
  std::vector<std::size_t> marks;
  for (auto at = text.find(kMark); at != text.npos;
       at = text.find(kMark, at + kMark.size()))
    marks.push_back(at);
  std::vector<MateEntity> result;
  for (std::size_t i = 0; i < marks.size(); ++i) {
    auto entity = ReadOwner(data, marks[i]);
    if (!entity) continue;
    ReadReference(data, marks[i] + kMark.size(),
                  i + 1 < marks.size() ? marks[i + 1] : data.size(), *entity);
    result.push_back(std::move(*entity));
  }
  return result;
}

}  // namespace openswx::internal
