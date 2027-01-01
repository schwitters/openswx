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
//
// Some holes have an entry with a text in front of the zeros. Then there are
// only 14 of them.
//
// In an assembly, the components that the hole can change are in front of the
// end, see affected_component_stream.h. The last two fields of them are part of
// the 18 zeros, but they are one if the components are selected and if their
// parts get the hole.
// The object is on a component there, so that a moChainComponent_c is stored in
// it, see component_chain.h. Newer files also keep a packed copy of its shape,
// which has no limit in size.

namespace openswfeat::internal {
namespace {

constexpr std::size_t kEndSize = 4;
constexpr std::size_t kLengthSize = 8;
constexpr uint32_t kMaxCondition = 32;
constexpr std::string_view kFaceClass = "moSingleFaceRef_w";
constexpr std::string_view kPointClass = "moPointRef_w";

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
//
// @param text_end Where the last text in front of it ends.
// @param has_components Whether components can be in front of it.
bool HasEndAt(std::span<const uint8_t> data, std::size_t at,
              std::size_t text_end, bool has_components) {
  constexpr std::size_t kZerosBefore = 18, kOptions = 2, kOptionSize = 4;
  constexpr std::size_t kZerosBehindText = 14;
  if (at == text_end + kZerosBehindText) {
    Cursor in(data, text_end);
    in.Zeros(kZerosBehindText);
    const uint32_t end = in.U32();
    return in.ok() && end <= kMaxCondition;
  }
  if (at < kZerosBefore) return false;
  Cursor in(data, at - kZerosBefore);
  const uint32_t max_option = has_components ? 1 : 0;
  for (std::size_t i = 0; i < kOptions; ++i)
    if (in.U32() > max_option) return false;
  in.Zeros(kZerosBefore - kOptions * kOptionSize);
  const uint32_t end = in.U32();
  return in.ok() && end <= kMaxCondition;
}

// Whether the fields at the start of a reference follow.
//
// @param has_components Whether it can be to a component.
bool HasReferenceAt(std::span<const uint8_t> data, std::size_t at,
                    std::string_view class_name, bool has_components) {
  constexpr uint32_t kKind = 2;
  Cursor in(data, at);
  // The number of the chain of components is in front of the other fields.
  const auto has_kind = [&in, has_components] {
    return in.U16() == kKind && (in.U16() == 0 || has_components) && in.ok();
  };
  const auto has_object = [&in] {
    const uint32_t tag = in.U16();
    return tag > kClassFlag && tag != kNewClass;
  };
  if (class_name == kFaceClass)
    return has_object() && has_object() && has_kind();
  // The first object in a reference to a point can declare its class.
  const uint32_t tag = in.U16();
  if (tag == kNewClass) {
    in.Skip(kTagSize);
    in.Skip(in.U16());
  } else if (tag <= kClassFlag) {
    return false;
  }
  return has_object() && has_kind();
}

// Positions of the end conditions in front of the references of a class.
void FindEnds(std::span<const uint8_t> data,
              const std::vector<ClassDeclaration>& declarations,
              const ResolvedClasses& classes, std::string_view class_name,
              std::size_t begin, std::size_t end, bool has_components,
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
    if (HasEndAt(data, at - kEndSize, begin, has_components) &&
        HasReferenceAt(data, fields, class_name, has_components))
      result.insert(at - kEndSize);
  }
}

}  // namespace

bool HasHoleNames(std::span<const uint8_t> data, std::size_t begin,
                  std::size_t end) {
  constexpr std::size_t kCountSize = 4;
  for (std::size_t at = begin; at + kCountSize < std::min(end, data.size());
       ++at)
    if (HasTextAt(data, at + kCountSize) && HasNamesAt(data, at)) return true;
  return false;
}

std::optional<StoredHole> ReadHole(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const FaceReader& faces, std::size_t begin,
    std::size_t end) {
  constexpr double kMaxLength = 1000;  // metres
  constexpr std::size_t kMaxReferenceSize = 2000;
  end = std::min(end, data.size());
  const bool has_components =
      std::ranges::any_of(declarations, [](const auto& declaration) {
        return declaration.name == "moAsmFeatData_c";
      });
  for (std::size_t at = begin + kLengthSize + kTagSize + kEndSize; at < end;
       ++at) {
    if (!HasNamesAt(data, at)) continue;
    const std::size_t length_at = at - kLengthSize;
    const double length = Cursor(data, length_at).F64();
    if (!(std::abs(length) < kMaxLength)) continue;
    const std::size_t reference_begin =
        has_components
            ? begin
            : std::max(begin,
                       length_at - std::min(length_at, kMaxReferenceSize));
    const std::size_t search_begin =
        AfterLastText(data, reference_begin, length_at);
    std::set<std::size_t> ends;
    for (const auto class_name : {kFaceClass, kPointClass})
      FindEnds(data, declarations, classes, class_name, search_begin, length_at,
               has_components, ends);
    const std::size_t without_reference = length_at - kTagSize - kEndSize;
    if (HasEndAt(data, without_reference, search_begin, has_components) &&
        U16At(data, length_at - kTagSize) == 0)
      ends.insert(without_reference);
    if (ends.size() != 1) return {};
    StoredHole result{{ToEndCondition(U32At(data, *ends.begin()))},
                      ReadHoleSpecification(data, at)};
    auto& hole = result.hole;
    if (!HasReference(hole.end)) return result;
    const auto references =
        FindReferences(data, faces, *ends.begin() + kEndSize, length_at);
    if (references.size() == 1)
      hole.end_reference = ToReference(references.front(), hole.end);
    return result;
  }
  return {};
}

}  // namespace openswfeat::internal
