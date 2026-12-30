// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "hole_stream.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string_view>

#include "extrusion_stream.h"
#include "object_stream.h"
#include "reference_stream.h"

// The hole wizard stores the end of a hole in front of the names of its
// dimensions:
//
//   18 or more zeros, u32 end condition, object that the hole reaches or none,
//   f64, u32 one, two or more names, u32 type of the hole
//
// The object is a moSingleFaceRef_w or a moPointRef_w. The names depend on the
// language of SolidWorks. The size of the object is not known, so it is
// searched backwards from the names. The end is only certain if there is one
// candidate.

namespace openswfeat::internal {
namespace {

constexpr std::size_t kEndSize = 4;
constexpr std::size_t kLengthSize = 8;
constexpr uint32_t kMaxCondition = 32;
constexpr std::string_view kFaceClass = "moSingleFaceRef_w";
constexpr std::string_view kPointClass = "moPointRef_w";

bool HasTextAt(std::span<const uint8_t> data, std::size_t at) {
  constexpr std::size_t kMarkSize = 3;
  return at + kMarkSize < data.size() && data[at] == 0xff &&
         data[at + 1] == 0xfe && data[at + 2] == 0xff;
}

// Position behind the last text, or `begin`. A reference contains no text.
std::size_t AfterLastText(std::span<const uint8_t> data, std::size_t begin,
                          std::size_t end) {
  for (std::size_t at = end; at > begin; --at) {
    if (!HasTextAt(data, at - 1)) continue;
    Cursor in(data, at - 1);
    in.Text();
    if (in.ok() && in.at() <= end) return in.at();
  }
  return begin;
}

// Whether the names of the dimensions start at `at`, with the number in front.
bool HasNamesAt(std::span<const uint8_t> data, std::size_t at) {
  constexpr uint32_t kMaxType = 1000;
  constexpr int kMinNames = 2;
  Cursor in(data, at);
  if (in.U32() != 1) return false;
  int names = 0;
  while (HasTextAt(data, in.at())) {
    if (in.Text().empty()) return false;
    ++names;
  }
  const uint32_t type = in.U32();
  return in.ok() && names >= kMinNames && type < kMaxType;
}

// Whether an end condition is stored at `at`.
bool HasEndAt(std::span<const uint8_t> data, std::size_t at) {
  constexpr std::size_t kZerosBefore = 18;
  if (at < kZerosBefore) return false;
  Cursor in(data, at - kZerosBefore);
  in.Zeros(kZerosBefore);
  const uint32_t end = in.U32();
  return in.ok() && end <= kMaxCondition;
}

// Whether the fields at the start of a reference follow.
bool HasReferenceAt(std::span<const uint8_t> data, std::size_t at,
                    std::string_view class_name) {
  constexpr uint32_t kKind = 2;
  Cursor in(data, at);
  const auto has_object = [&in] {
    const uint32_t tag = in.U16();
    return tag > kClassFlag && tag != kNewClass;
  };
  if (class_name == kFaceClass)
    return has_object() && has_object() && in.U32() == kKind && in.ok();
  // The first object in a reference to a point can declare its class.
  const uint32_t tag = in.U16();
  if (tag == kNewClass) {
    in.Skip(kTagSize);
    in.Skip(in.U16());
  } else if (tag <= kClassFlag) {
    return false;
  }
  return has_object() && in.U32() == kKind && in.ok();
}

// Positions of the end conditions in front of the references of a class.
void FindEnds(std::span<const uint8_t> data,
              const std::vector<ClassDeclaration>& declarations,
              const ResolvedClasses& classes, std::string_view class_name,
              std::size_t begin, std::size_t end,
              std::set<std::size_t>& result) {
  const auto declaration =
      std::find_if(declarations.begin(), declarations.end(),
                   [class_name](const ClassDeclaration& candidate) {
                     return candidate.name == class_name;
                   });
  if (declaration == declarations.end()) return;
  const auto index =
      static_cast<std::size_t>(declaration - declarations.begin());
  for (std::size_t at = begin + kEndSize; at + kTagSize <= end; ++at) {
    std::size_t fields = at + kTagSize;
    if (at == declaration->begin) {
      fields = declaration->end;
    } else {
      const uint32_t tag = U16At(data, at);
      if (classes.ranges.empty() || tag <= kClassFlag || tag == kNewClass)
        continue;
      const uint32_t number = tag & ~kClassFlag;
      const auto& range = classes.ranges[index];
      if (number < range.low || number > range.high) continue;
    }
    if (HasEndAt(data, at - kEndSize) &&
        HasReferenceAt(data, fields, class_name))
      result.insert(at - kEndSize);
  }
}

}  // namespace

std::optional<Hole> ReadHole(std::span<const uint8_t> data,
                             const std::vector<ClassDeclaration>& declarations,
                             const ResolvedClasses& classes,
                             const FaceReader& faces, std::size_t begin,
                             std::size_t end) {
  constexpr double kMaxLength = 1000;  // metres
  constexpr std::size_t kMaxReferenceSize = 2000;
  end = std::min(end, data.size());
  for (std::size_t at = begin + kLengthSize + kTagSize + kEndSize; at < end;
       ++at) {
    if (!HasNamesAt(data, at)) continue;
    const std::size_t length_at = at - kLengthSize;
    const double length = Cursor(data, length_at).F64();
    if (!(std::abs(length) < kMaxLength)) continue;
    const std::size_t search_begin = AfterLastText(
        data,
        std::max(begin, length_at - std::min(length_at, kMaxReferenceSize)),
        length_at);
    std::set<std::size_t> ends;
    for (const auto class_name : {kFaceClass, kPointClass})
      FindEnds(data, declarations, classes, class_name, search_begin, length_at,
               ends);
    const std::size_t without_reference = length_at - kTagSize - kEndSize;
    if (HasEndAt(data, without_reference) &&
        U16At(data, length_at - kTagSize) == 0)
      ends.insert(without_reference);
    if (ends.size() != 1) return {};
    Hole hole{ToEndCondition(U32At(data, *ends.begin()))};
    if (!HasReference(hole.end)) return hole;
    const auto references =
        FindReferences(data, faces, *ends.begin() + kEndSize, length_at);
    if (references.size() == 1)
      hole.end_reference = ToReference(references.front(), hole.end);
    return hole;
  }
  return {};
}

}  // namespace openswfeat::internal
