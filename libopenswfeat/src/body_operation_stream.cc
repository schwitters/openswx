// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "body_operation_stream.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "object_stream.h"
#include "vector.h"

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

bool AreNear(const BodyTransform& a, const BodyTransform& b) {
  constexpr double kTolerance = 1e-9;
  const auto are_near = [](double x, double y) {
    return std::abs(x - y) <= kTolerance;
  };
  for (std::size_t i = 0; i < a.rotation.size(); ++i)
    if (!std::ranges::equal(a.rotation[i], b.rotation[i], are_near))
      return false;
  return are_near(a.translation.x, b.translation.x) &&
         are_near(a.translation.y, b.translation.y) &&
         are_near(a.translation.z, b.translation.z);
}

// Reads 9 f64 rotation, 2 u32, 3 f64 translation.
std::optional<BodyTransform> ReadPlace(Cursor& in) {
  constexpr double kMaxCoordinate = 1e4;  // metres
  // The stream multiplies the point from the left, so its rows are columns.
  Rotation stored{};
  for (auto& row : stored)
    for (double& value : row) value = in.F64();
  if (!in.ok() || !IsRotation(stored)) return std::nullopt;
  in.Skip(2 * kNumberSize);
  BodyTransform result;
  for (std::size_t i = 0; i < stored.size(); ++i)
    for (std::size_t j = 0; j < stored.size(); ++j)
      result.rotation[i][j] = stored[j][i];
  result.translation = {in.F64(), in.F64(), in.F64()};
  const auto& [x, y, z] = result.translation;
  for (const double value : {x, y, z})
    if (!(std::abs(value) <= kMaxCoordinate)) return std::nullopt;
  if (!in.ok()) return std::nullopt;
  return result;
}

// Reads the place of the component that mates move instead of an inserted part:
//
//   9 f64 rotation, 2 u32, 3 f64 translation, f64 one, 8 zeros, u32,
//   u32 1, 4, 16, 1, 1
std::optional<BodyTransform> ReadComponentPlace(std::span<const uint8_t> data,
                                                std::size_t at) {
  constexpr std::size_t kUnitOffset = 104, kUnitZeros = 8;
  Cursor in(data, at + kUnitOffset);
  if (in.F64() != 1) return std::nullopt;
  in.Zeros(kUnitZeros);
  in.Skip(kNumberSize);
  for (const uint32_t expected : {1U, 4U, 16U, 1U, 1U})
    if (in.U32() != expected) return std::nullopt;
  in = Cursor(data, at);
  return ReadPlace(in);
}

// @return Nothing if there is none, or if there are several that differ.
std::optional<BodyTransform> FindComponentPlace(std::span<const uint8_t> data,
                                                std::size_t begin) {
  std::optional<BodyTransform> found;
  for (std::size_t at = begin; at < data.size(); ++at) {
    const auto place = ReadComponentPlace(data, at);
    if (!place) continue;
    if (found && !AreNear(*found, *place)) return std::nullopt;
    found = place;
  }
  return found;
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

  in = Cursor(data, at);
  const auto place = ReadPlace(in);
  if (!place) return std::nullopt;
  StoredTransform result;
  result.transform = *place;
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

// Finds where the entry of the last body ends. Its ids have the usual mark, or
// only the mode and four zeros are between them and the end of the stream.
std::optional<std::size_t> FindEntryEnd(std::span<const uint8_t> data,
                                        std::size_t begin, std::size_t end) {
  constexpr uint32_t kMark = 0xffffffff;
  constexpr std::size_t kSize = kWordsBehindIds * kNumberSize;
  for (std::size_t at = begin; at + kSize <= end; ++at)
    if (U32At(data, at) == kMark && ReadIdsBefore(data, begin, at + kSize))
      return at + kSize;
  constexpr std::size_t kRest = 2 * kNumberSize;
  if (end != data.size() || end < begin + kRest) return std::nullopt;
  const std::size_t ids_end = end - kRest;
  if (U32At(data, ids_end + kNumberSize) != 0 ||
      !ReadIdsBefore(data, begin, ids_end))
    return std::nullopt;
  return ids_end;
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
  return ReadMoveOfPart(place);
}

// The bodies are not listed. The fields are
//
//   tag of moMoveCopyBodyData_c, 14 zeros, u16 zero bodies, transform
//
// and behind them there can be the component that the mates move. The transform
// does not always have their result, but this component does.
MoveCopyBodies BodyOperationReader::ReadMoveOfPart(
    const BodyOperationPlace& place) const {
  constexpr std::size_t kZeros = 16;
  const auto data = data_.first(place.end);
  std::optional<StoredTransform> stored;
  std::size_t stored_at = 0;
  for (std::size_t at = place.begin + kZeros; at < place.end; ++at) {
    const auto found = ReadTransform(data, at);
    if (!found) continue;
    Cursor in(data, at - kZeros);
    in.Zeros(kZeros);
    if (!in.ok() || !tags_.EndingAt(at - kZeros)) continue;
    if (stored) return {};
    stored = found;
    stored_at = at;
  }
  if (!stored) return {};
  MoveCopyBodies move;
  move.inserted_part = place.inserted_part;
  const auto component = FindComponentPlace(data, stored_at);
  if (MovesNothing(stored->transform)) {
    if (component)
      stored->transform = *component;
    else if (place.has_mates)
      return move;
  } else if (component && !AreNear(*component, stored->transform)) {
    return move;
  }
  move.transform = stored->transform;
  move.copies = stored->copies;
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
  return move.transform && (move.inserted_part || IsComplete(move.bodies));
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
