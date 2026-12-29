// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "reference_stream.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <string>
#include <string_view>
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
// The first tag of a face is the class of its first step, which tells how the
// numbers continue. A pattern, a mirror, a shell or the like first has the next
// step as an object of the same form, without the u16 zero in front, and then
// its own numbers.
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

// The classes of the steps with the kinds that the attribute FACE_ID_2001 of a
// face has for them. Only those that were found with both.
struct StepClass {
  std::string_view name;
  uint32_t kind;
  std::size_t numbers;
  bool has_next;
};
constexpr uint32_t kSketchSideKind = 83;
constexpr std::array<StepClass, 21> kStepClasses{
    {{"moBendEndSurfIdRep_c", 39, 2, false},
     {"moEndFaceSurfIdRep_c", 40, 2, false},
     {"moRadiateSurfIdRep_c", 44, 2, false},
     {"moSweepSideSurfIdRep_c", 46, 2, false},
     {"moThinClosingSurfIdRep_c", 47, 2, false},
     {"moUnBendSurfIdRep_c", 48, 2, false},
     {"moWzdHoleSurfIdRep_c", 49, 2, false},
     {"moCirPatternSurfIdRep_c", 52, 1, true},
     {"moDerivedSurfIdRep_c", 55, 0, true},
     {"moLPatternSurfIdRep_c", 57, 2, true},
     {"moMirPatternSurfIdRep_c", 59, 0, true},
     {"moBendModifiedSurfIdRep_c", 61, 1, true},
     {"moPLineSurfIdRep_c", 62, 1, true},
     {"moShellSurfIdRep_c", 65, 0, true},
     {"moSketchPatternSurfIdRep_c", 66, 1, true},
     {"moFilletSurfIdRep_c", 72, 1, false},
     {"moFromSktEntSurfIdRep_c", 74, 1, false},
     {"moSimpleSurfIdRep_c", 77, 1, false},
     {"moThinOffsetSurfIdRep_c", 78, 1, false},
     {"moEndFace3IntSurfIdRep_c", 81, 3, false},
     {"moFromSktEnt3IntSurfIdRep_c", kSketchSideKind, 3, false}}};

const StepClass* FindStepClass(std::string_view name) {
  const auto found = std::ranges::find(kStepClasses, name, &StepClass::name);
  return found == kStepClasses.end() ? nullptr : &*found;
}

// Skips the tag of an object, also of one that declares its class.
bool SkipClass(Cursor& in, std::span<const uint8_t> data) {
  Cursor declaration = in;
  if (declaration.U16() != kNewClass) return SkipTag(in);
  declaration.Skip(2);
  declaration.Skip(declaration.U16());
  in = declaration;
  return in.ok() && in.at() < data.size();
}

class FaceReader {
 public:
  FaceReader(std::span<const uint8_t> data, const StreamClasses& classes)
      : data_(data), classes_(classes) {}

  // Reads the face with its first tag at the position.
  std::vector<FaceStep> Read(std::size_t at) const {
    constexpr std::size_t kMaxSteps = 32;
    Cursor in(data_, at);
    std::vector<FaceStep> steps;
    std::vector<const StepClass*> step_classes;
    std::size_t outer_numbers = 0;
    do {
      if (steps.size() == kMaxSteps) return {};
      auto candidates = FindClasses(in);
      in.Skip(2);
      if (!SkipTag(in)) return {};
      in.Skip(2);
      FaceStep step;
      step.feature_id = FeatureId{in.U32()};
      step.time = std::chrono::sys_seconds{std::chrono::seconds{in.U32()}};
      const auto* step_class =
          SelectClass(std::move(candidates), in.at(), outer_numbers);
      if (!in.ok() || step_class == nullptr) return {};
      step.kind = step_class->kind;
      steps.push_back(std::move(step));
      step_classes.push_back(step_class);
      outer_numbers += step_class->numbers;
    } while (step_classes.back()->has_next);
    for (std::size_t i = steps.size(); i-- > 0;)
      for (std::size_t n = 0; n < step_classes[i]->numbers; ++n)
        steps[i].numbers.push_back(in.U32());
    if (!in.ok()) return {};
    return steps;
  }

 private:
  // Null stands for a class with unknown numbers.
  using Candidates = std::vector<const StepClass*>;

  // Reads a tag and finds the classes that it can mean.
  Candidates FindClasses(Cursor& in) const {
    const std::size_t begin = in.at();
    if (Cursor tag = in; tag.U16() == kNewClass) {
      const auto declared = std::ranges::find(classes_.declarations, begin,
                                              &ClassDeclaration::begin);
      if (declared == classes_.declarations.end()) return {};
      in.Skip(declared->end - begin);
      return {FindStepClass(declared->name)};
    }
    uint32_t number = in.U16();
    if (number == kLongIndex)
      number = in.U32() & ~kLongClassFlag;
    else if ((number & kClassFlag) != 0)
      number &= ~kClassFlag;
    else
      return {};
    return FindClasses(number, begin);
  }

  Candidates FindClasses(uint32_t number, std::size_t at) const {
    constexpr std::string_view kStepSuffix = "IdRep_c";
    Candidates result;
    // Without the number of the first class, nothing is known.
    const auto& ranges = classes_.numbers.ranges;
    if (ranges.empty()) return result;
    if (number < U32At(data_, 0)) {
      for (const auto& declaration : classes_.earlier_declarations)
        if (declaration.name.ends_with(kStepSuffix))
          result.push_back(FindStepClass(declaration.name));
      return result;
    }
    for (std::size_t i = 0; i < ranges.size(); ++i) {
      const auto& declaration = classes_.declarations[i];
      if (declaration.name.ends_with(kStepSuffix) && declaration.begin < at &&
          number >= ranges[i].low && number <= ranges[i].high)
        result.push_back(FindStepClass(declaration.name));
    }
    return result;
  }

  // Whether a step begins here.
  bool IsStep(std::size_t at) const {
    Cursor in(data_, at);
    if (!SkipClass(in, data_)) return false;
    in.Skip(2);
    return SkipTag(in) && in.ok();
  }

  // Selects the only class that fits to what follows the time of the step.
  // Null if there is none or if several fit.
  const StepClass* SelectClass(Candidates candidates, std::size_t at,
                               std::size_t outer_numbers) const {
    constexpr uint32_t kNoNumber = 0xffffffff;
    constexpr std::size_t kNumberSize = 4;
    if (std::ranges::find(candidates, nullptr) != candidates.end())
      return nullptr;
    const bool has_next = IsStep(at);
    std::erase_if(candidates, [&](const auto* candidate) {
      return candidate->has_next != has_next;
    });
    const auto is_followed = [&](const StepClass* candidate) {
      return IsStep(at + kNumberSize * (candidate->numbers + outer_numbers));
    };
    if (!has_next && std::ranges::any_of(candidates, is_followed))
      std::erase_if(candidates, [&](const auto* candidate) {
        return !is_followed(candidate);
      });
    // The second number of a face from a sketch entity is never another one.
    // The reverse does not hold: the end of an extrusion can have it, too.
    if (at + 2 * kNumberSize <= data_.size() &&
        U32At(data_, at + kNumberSize) != kNoNumber)
      std::erase_if(candidates, [](const auto* candidate) {
        return candidate->kind == kSketchSideKind;
      });
    return candidates.size() == 1 ? candidates.front() : nullptr;
  }

  std::span<const uint8_t> data_;
  const StreamClasses& classes_;
};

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
                                            const StreamClasses& classes,
                                            std::size_t begin,
                                            std::size_t end) {
  constexpr std::size_t kMaxFacesOffset = 100;
  constexpr std::array<uint8_t, 16> kFaces{0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49,
                                           0xb2, 0x54, 0x7d, 0xc3, 0x94, 0x25,
                                           0xad, 0x49, 0xb2, 0x54};
  data = data.first(std::min(end, data.size()));
  const FaceReader reader(data, classes);
  begin = std::min(begin, data.size());
  data = data.subspan(begin);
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
    if (reference.is_on_body) {
      // Behind a u16 zero.
      const auto first =
          static_cast<std::size_t>(faces.end() - fields.begin()) + 2;
      reference.feature_number = ReadFeatureOfFace(fields, first);
      reference.face = reader.Read(begin + ends[i] + first);
    } else {
      reference.feature_number = ReadFeature(fields, 0);
    }
    reference.point = ReadPoint(fields);
    result.push_back(reference);
  }
  return result;
}

}  // namespace openswfeat::internal
