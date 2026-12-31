// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "body_operation_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include "object_stream.h"

namespace openswfeat::internal {
namespace {

constexpr std::size_t kNumberSize = 4;
constexpr std::size_t kCountSize = 2;
constexpr std::size_t kWordsBehindIds = 3;

struct StoredTransform {
  BodyTransform transform;
  std::optional<uint32_t> copies;
};

bool MovesNothing(const BodyTransform& transform) {
  constexpr BodyTransform kNothing{
      .rotation = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}, .translation = {}};
  return transform == kNothing;
}

bool IsRotation(const std::array<std::array<double, 3>, 3>& rows) {
  constexpr double kTolerance = 1e-6;
  for (std::size_t i = 0; i < rows.size(); ++i)
    for (std::size_t j = 0; j <= i; ++j) {
      double product = 0;
      for (std::size_t k = 0; k < rows.size(); ++k)
        product += rows[i][k] * rows[j][k];
      if (!(std::abs(product - (i == j ? 1 : 0)) <= kTolerance)) return false;
    }
  return true;
}

// Reads the fields behind the bodies of a feature that moves or copies them:
//
//   9 f64 rotation, 2 u32, 3 f64 translation, f64 one, 8 zeros,
//   3 f64 centre, 4 zeros, 3 f64 angles, 3 f64 distances,
//   u32 one for a copy, u32 number of copies
//
// The centre, the angles and the distances are what the user has entered. They
// can be zero if something else gives the place.
std::optional<StoredTransform> ReadTransform(std::span<const uint8_t> data,
                                             std::size_t at) {
  constexpr std::size_t kUnitOffset = 104, kUnitZeros = 8;
  constexpr std::size_t kCenterSize = 24, kCenterZeros = 4, kEnteredSize = 48;
  constexpr double kMaxCoordinate = 1e4;  // metres
  // Checked first, as this fails at most positions.
  Cursor in(data, at + kUnitOffset);
  if (in.F64() != 1) return std::nullopt;
  in.Zeros(kUnitZeros);
  in.Skip(kCenterSize);
  in.Zeros(kCenterZeros);
  in.Skip(kEnteredSize);
  const uint32_t is_copy = in.U32();
  const uint32_t copies = in.U32();
  if (!in.ok() || is_copy > 1 || (is_copy == 1 && copies == 0))
    return std::nullopt;

  // The stream multiplies the point from the left, so its rows are columns.
  std::array<std::array<double, 3>, 3> stored{};
  in = Cursor(data, at);
  for (auto& row : stored)
    for (double& value : row) value = in.F64();
  if (!IsRotation(stored)) return std::nullopt;
  in.Skip(2 * kNumberSize);
  StoredTransform result;
  for (std::size_t i = 0; i < stored.size(); ++i)
    for (std::size_t j = 0; j < stored.size(); ++j)
      result.transform.rotation[i][j] = stored[j][i];
  const Point translation{in.F64(), in.F64(), in.F64()};
  for (const double value : {translation.x, translation.y, translation.z})
    if (!(std::abs(value) <= kMaxCoordinate)) return std::nullopt;
  result.transform.translation = translation;
  if (is_copy == 1) result.copies = copies;
  return result;
}

// Reads the ids whose entry ends at `end`.
std::optional<std::vector<uint32_t>> ReadIdsBefore(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end) {
  constexpr std::size_t kZeros = 8, kMaxIds = 1000;
  for (std::size_t count = 1; count <= kMaxIds; ++count) {
    const std::size_t size =
        kZeros + kNumberSize * (1 + count + kWordsBehindIds);
    if (end < begin + size) break;
    Cursor in(data.first(end), end - size);
    in.Zeros(kZeros);
    if (in.U32() != count || !in.ok()) continue;
    std::vector<uint32_t> ids(count);
    for (auto& id : ids) id = in.U32();
    if (std::ranges::find(ids, 0U) == ids.end()) return ids;
  }
  return std::nullopt;
}

// Finds where the entry of the last body ends if its ids have the usual mark.
std::optional<std::size_t> FindEntryEnd(std::span<const uint8_t> data,
                                        std::size_t begin, std::size_t end) {
  constexpr uint32_t kMark = 0xffffffff;
  constexpr std::size_t kSize = kWordsBehindIds * kNumberSize;
  for (std::size_t at = begin; at + kSize <= end; ++at)
    if (U32At(data, at) == kMark && ReadIdsBefore(data, begin, at + kSize))
      return at + kSize;
  return std::nullopt;
}

CombineOperation ToOperation(uint32_t value) {
  switch (value) {
    case 0:
      return CombineOperation::kAdd;
    case 1:
      return CombineOperation::kSubtract;
    case 2:
      return CombineOperation::kCommon;
    default:
      return CombineOperation::kUnknown;
  }
}

DeleteMode ToMode(uint32_t value) {
  switch (value) {
    case 0:
      return DeleteMode::kDelete;
    case 1:
      return DeleteMode::kKeep;
    default:
      return DeleteMode::kUnknown;
  }
}

}  // namespace

BodyOperationReader::BodyOperationReader(std::span<const uint8_t> data,
                                         const StreamClasses& classes,
                                         const FaceReader& faces,
                                         const BodyReader& bodies)
    : data_(data),
      faces_(faces),
      bodies_(bodies),
      tags_(data, classes.declarations) {}

SelectedBodies BodyOperationReader::Resolve(const std::vector<Ids>& ids) const {
  SelectedBodies result;
  for (const auto& of_body : ids) {
    if (const auto body = bodies_.FindId(of_body.front()))
      result.bodies.push_back(*body);
    else
      ++result.unreadable;
  }
  return result;
}

std::size_t BodyOperationReader::FindBegin(
    const StoredReference& stored) const {
  return FindReferenceBegin(tags_, stored)
      .value_or(stored.fields_end - kReferenceFieldsSize);
}

std::optional<std::vector<BodyOperationReader::Ids>>
BodyOperationReader::ReadList(std::span<const StoredReference> references,
                              std::size_t last, std::size_t end) const {
  std::vector<Ids> result;
  for (std::size_t i = last + 1; i-- > 0;) {
    if (!references[i].faces_mark) break;
    auto ids = ReadIdsBefore(data_, *references[i].faces_mark, end);
    if (!ids) break;
    result.push_back(std::move(*ids));
    end = FindBegin(references[i]);
    if (U16At(data_, end - kCountSize) == result.size()) {
      std::ranges::reverse(result);
      return result;
    }
  }
  return std::nullopt;
}

// The operation follows the last body:
//
//   u32, u32 zero, u32 operation
CombineBodies BodyOperationReader::ReadCombine(
    const Feature& feature, const BodyOperationPlace& place) const {
  CombineBodies combine;
  const auto references = FindReferences(data_, faces_, place.begin, place.end);
  if (!references.empty() && references.back().numbers_at) {
    Cursor in(data_.first(place.end), *references.back().numbers_at);
    in.Skip(kNumberSize);
    in.Zeros(kNumberSize);
    const uint32_t operation = in.U32();
    if (in.ok()) combine.operation = ToOperation(operation);
  }
  if (!feature.bodies) return combine;
  const auto& [result_count, changed, unreadable] = *feature.bodies;
  if (combine.operation != CombineOperation::kSubtract) {
    combine.tools = {changed, unreadable};
  } else if (unreadable > 0 || changed.empty()) {
    // It is not known which one is the first.
    combine.tools.unreadable = changed.size() + unreadable;
  } else {
    combine.target = changed.front();
    combine.tools.bodies.assign(changed.begin() + 1, changed.end());
  }
  return combine;
}

MoveCopyBodies BodyOperationReader::ReadMove(
    const Feature& feature, const BodyOperationPlace& place) const {
  MoveCopyBodies move;
  const auto data = data_.first(place.end);
  const auto references = FindReferences(data_, faces_, place.begin, place.end);
  for (std::size_t i = 0; i < references.size(); ++i) {
    if (!references[i].faces_mark) continue;
    const std::size_t begin = *references[i].faces_mark + kFacesMark.size();
    const std::size_t end =
        i + 1 < references.size() ? FindBegin(references[i + 1]) : place.end;
    for (std::size_t at = begin; at < end; ++at) {
      const auto stored = ReadTransform(data, at);
      if (!stored || !ReadIdsBefore(data, begin, at)) continue;
      // Mates can also have no result here, for example before they are solved.
      if (!place.has_mates || !MovesNothing(stored->transform)) {
        move.transform = stored->transform;
        move.copies = stored->copies;
      }
      if (const auto ids = ReadList(references, i, at)) {
        move.bodies = Resolve(*ids);
        // Without copies, these are the same bodies in the same order.
        if (const auto& bodies = feature.bodies;
            move.bodies.unreadable > 0 && bodies && bodies->unreadable == 0 &&
            bodies->changed.size() == ids->size())
          move.bodies = {bodies->changed, 0};
      }
      return move;
    }
  }
  return move;
}

// The mode is a u32 behind the last body.
DeleteBodies BodyOperationReader::ReadDeletion(
    const BodyOperationPlace& place) const {
  DeleteBodies deletion;
  const auto references = FindReferences(data_, faces_, place.begin, place.end);
  if (references.empty() || !references.back().faces_mark) return deletion;
  const auto end = FindEntryEnd(
      data_, *references.back().faces_mark + kFacesMark.size(), place.end);
  if (!end) return deletion;
  const auto ids = ReadList(references, references.size() - 1, *end);
  if (!ids) return deletion;
  deletion.bodies = Resolve(*ids);
  Cursor in(data_.first(place.end), *end);
  const uint32_t mode = in.U32();
  if (in.ok()) deletion.mode = ToMode(mode);
  return deletion;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const SelectedBodies& selected) {
  return selected.unreadable == 0 && !selected.bodies.empty();
}

bool IsComplete(const CombineBodies& combine) {
  return combine.operation != CombineOperation::kUnknown &&
         IsComplete(combine.tools) &&
         (combine.target || combine.operation != CombineOperation::kSubtract);
}

bool IsComplete(const MoveCopyBodies& move) {
  return move.transform && IsComplete(move.bodies);
}

bool IsComplete(const DeleteBodies& deletion) {
  return deletion.mode != DeleteMode::kUnknown && IsComplete(deletion.bodies);
}

const char* ToString(CombineOperation operation) noexcept {
  switch (operation) {
    case CombineOperation::kUnknown:
      return "unknown";
    case CombineOperation::kAdd:
      return "add";
    case CombineOperation::kSubtract:
      return "subtract";
    case CombineOperation::kCommon:
      return "common";
  }
  return "unknown";
}

const char* ToString(DeleteMode mode) noexcept {
  switch (mode) {
    case DeleteMode::kUnknown:
      return "unknown";
    case DeleteMode::kDelete:
      return "delete";
    case DeleteMode::kKeep:
      return "keep";
  }
  return "unknown";
}

}  // namespace openswfeat
