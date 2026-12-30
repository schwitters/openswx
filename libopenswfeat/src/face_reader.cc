// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "face_reader.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <iterator>
#include <optional>

namespace openswfeat::internal {
namespace {

constexpr std::size_t kNumberSize = 4;
constexpr std::size_t kMaxSteps = 32;
// SolidWorks did not exist earlier.
constexpr std::chrono::sys_seconds kFirstTime =
    std::chrono::sys_days{std::chrono::year{1993} / 1 / 1};

// The classes of the steps with the kinds that the attribute FACE_ID_2001 of a
// face has for them. Only those that were found with both.
struct StepClass {
  std::string_view name;
  uint32_t kind;
  std::size_t numbers;
  bool has_next;
};
constexpr uint32_t kSketchSideKind = 83;
// Lists of sheet metal parts also have edges. They are no faces, but have the
// same fields.
constexpr uint32_t kEdgeKind = 0;
// The kind of these steps is not known. A face with one cannot be read.
constexpr uint32_t kUnknownKind = 0xffffffff;
// Has a number that the attribute does not have. It is always zero.
constexpr uint32_t kDerivedKind = 55;
constexpr std::array<StepClass, 30> kStepClasses{
    {{"moBendEndSurfIdRep_c", 39, 2, false},
     {"moEndFaceSurfIdRep_c", 40, 2, false},
     {"moRadiateSurfIdRep_c", 44, 2, false},
     {"moSweepSideSurfIdRep_c", 46, 2, false},
     {"moThinClosingSurfIdRep_c", 47, 2, false},
     {"moUnBendSurfIdRep_c", 48, 2, false},
     {"moWzdHoleSurfIdRep_c", 49, 2, false},
     {"moCirPatternSurfIdRep_c", 52, 1, true},
     {"moCurvePatternSurfIdRep_c", 54, 2, true},
     {"moDerivedSurfIdRep_c", kDerivedKind, 1, true},
     {"moIndirectSurfIdRep_c", 56, 0, true},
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
     {"moSideFace3IntSurfIdRep_c", 82, 3, false},
     {"moFromSktEnt3IntSurfIdRep_c", kSketchSideKind, 3, false},
     {"moCirPatternSurfIdRep2_c", 124, 2, true},
     {"moSegmLeftTrimEdgeIdRep_c", kEdgeKind, 2, false},
     {"moSegmRightTrimEdgeIdRep_c", kEdgeKind, 2, false},
     {"moSimpleCavitySurfIdRep_c", kUnknownKind, 1, false},
     {"moSimpleCoreSurfIdRep_c", kUnknownKind, 1, false},
     {"moSurfaceIdRep_c", kUnknownKind, 0, true}}};

const StepClass* FindStepClass(std::string_view name) {
  const auto found = std::ranges::find(kStepClasses, name, &StepClass::name);
  return found == kStepClasses.end() ? nullptr : &*found;
}

bool HasKnownKind(const StepClass* step_class) {
  return step_class != nullptr && step_class->kind != kEdgeKind &&
         step_class->kind != kUnknownKind;
}

// Whether a class can be that of a step.
bool CanBeStep(std::string_view name) {
  return FindStepClass(name) != nullptr ||
         ((name.ends_with("IdRep_c") || name.ends_with("IdRep2_c")) &&
          !name.ends_with("EdgeIdRep_c"));
}

// Whether a text begins here.
bool IsText(Cursor in) {
  return in.U8() == 0xff && in.U8() == 0xfe && in.U8() == 0xff;
}

// Skips the path or the name of a document.
void SkipTextObject(Cursor& in, std::span<const uint8_t> data) {
  if (SkipOtherEntry(in)) return;
  if (!SkipClass(in, data)) in.Fail();
  static_cast<void>(in.Text());
}

// Skips the document that a step belongs to. It is mostly stored earlier.
// Otherwise this is a moExtObject_c:
//
//   tag, path, name, u16, u8, u32 time, up to three texts, u8 zero, u8 that is
//   missing in older files, 16 bytes, name of the configuration, 12 bytes, and
//   4 more if the second u8 is 8
//
// The path and the name are a moCStringHandle_c each.
void SkipDocument(Cursor& in, std::span<const uint8_t> data) {
  constexpr std::size_t kTypeAndTime = 7, kMaxTexts = 3, kFields = 17,
                        kBehindName = 12;
  constexpr uint8_t kHasMore = 8;
  if (SkipOtherEntry(in)) return;
  if (!SkipClass(in, data)) in.Fail();
  SkipTextObject(in, data);
  SkipTextObject(in, data);
  in.Skip(kTypeAndTime);
  for (std::size_t i = 0; i < kMaxTexts && IsText(in); ++i)
    static_cast<void>(in.Text());
  Cursor fields = in;
  in.Skip(kFields);
  bool has_more = false;
  if (!IsText(in)) {
    fields.Skip(1);
    has_more = fields.U8() == kHasMore;
    in.Skip(1);
  }
  static_cast<void>(in.Text());
  in.Skip(kBehindName + (has_more ? 4 : 0));
}

// Reads what follows the class of a step, up to its time.
std::optional<FaceStep> ReadStep(Cursor& in, std::span<const uint8_t> data) {
  if (!SkipOtherEntry(in) || !SkipClass(in, data)) return std::nullopt;
  SkipDocument(in, data);
  FaceStep step;
  step.feature_id = FeatureId{in.U32()};
  step.time = std::chrono::sys_seconds{std::chrono::seconds{in.U32()}};
  if (!in.ok()) return std::nullopt;
  return step;
}

// The number of entries of a list.
//
// @param at Position behind the mark of the list.
uint32_t FaceCount(std::span<const uint8_t> data, std::size_t at) {
  constexpr std::size_t kCountOffset = kFacesMark.size() + 12;
  constexpr uint32_t kMaxCount = 64;
  if (at < kCountOffset) return 1;
  const uint32_t count = U32At(data, at - kCountOffset);
  // Other layouts exist, but they all have a first face.
  return count == 0 || count > kMaxCount ? 1 : count;
}

}  // namespace

std::optional<uint32_t> FindStepKind(std::string_view class_name) {
  const auto* step_class = FindStepClass(class_name);
  if (!HasKnownKind(step_class)) return std::nullopt;
  return step_class->kind;
}

bool SkipTag(Cursor& in) {
  const uint32_t value = in.U16();
  if (value == kLongIndex) return (in.U32() & kLongClassFlag) != 0;
  return (value & kClassFlag) != 0;
}

bool SkipOtherEntry(Cursor& in) {
  Cursor other = in;
  uint32_t number = other.U16();
  uint32_t flag = kClassFlag;
  if (number == kLongIndex) {
    number = other.U32();
    flag = kLongClassFlag;
  }
  if (!other.ok() || (number & flag) != 0) return false;
  in = other;
  return true;
}

bool SkipClass(Cursor& in, std::span<const uint8_t> data) {
  Cursor declaration = in;
  if (declaration.U16() != kNewClass) return SkipTag(in);
  declaration.Skip(2);
  declaration.Skip(declaration.U16());
  in = declaration;
  return in.ok() && in.at() < data.size();
}

FaceReader::FaceReader(std::span<const uint8_t> data,
                       const StreamClasses& classes)
    : data_(data) {
  // Without the number of the first class, nothing is known.
  if (classes.numbers.ranges.empty()) return;
  CollectDeclarations(classes);
  Survey();
}

void FaceReader::CollectDeclarations(const StreamClasses& classes) {
  // Its own classes have greater numbers than those of the configuration.
  const int64_t first = classes.numbers.FirstNumber();
  for (const auto& declaration : classes.earlier_declarations)
    if (CanBeStep(declaration.name))
      declared_.push_back(
          {declaration.name, declaration.begin, true, {0, first - 1}});
  for (std::size_t i = 0; i < classes.declarations.size(); ++i) {
    const auto& declaration = classes.declarations[i];
    if (CanBeStep(declaration.name))
      declared_.push_back({declaration.name, declaration.begin, false,
                           classes.numbers.ranges[i]});
  }
}

// Every use of a number can exclude classes. This can show how many numbers a
// face has and thus where the next one is, which is why it is repeated. If a
// number has no class left, something was not understood. Each face must then
// tell its classes on its own.
void FaceReader::Survey() {
  constexpr int kMaxRounds = 8;
  std::vector<std::size_t> lists;
  const std::boyer_moore_searcher searcher(kFacesMark.begin(),
                                           kFacesMark.end());
  for (auto at = data_.begin();;) {
    at = std::search(at, data_.end(), searcher);
    if (at == data_.end()) break;
    at += kFacesMark.size();
    lists.push_back(static_cast<std::size_t>(at - data_.begin()));
  }
  for (int round = 0; round < kMaxRounds; ++round) {
    const auto old = by_number_;
    for (const std::size_t at : lists)
      SurveyFaces(Cursor(data_, at + kFacesOffset), FaceCount(data_, at));
    Order();
    if (has_contradiction_) {
      by_number_.clear();
      return;
    }
    if (by_number_ == old) break;
  }
}

// Goes through a list of faces as far as it can be read.
void FaceReader::SurveyFaces(Cursor in, uint32_t count) {
  for (; count > 0; --count) {
    if (SkipOtherEntry(in)) continue;
    std::size_t numbers = 0;
    for (std::size_t step = 0;; ++step) {
      uint32_t number = 0;
      auto candidates = ReadClass(in, number);
      if (candidates.empty() || !ReadStep(in, data_) || step == kMaxSteps)
        return;
      RemoveUnfit(candidates, in.at(), numbers);
      has_contradiction_ = has_contradiction_ || candidates.empty();
      if (number != 0) by_number_[number] = candidates;
      if (candidates.empty()) return;
      const auto* first = FindStepClass(declared_[candidates.front()].name);
      for (const std::size_t i : candidates) {
        const auto* other = FindStepClass(declared_[i].name);
        if (first == nullptr || other == nullptr ||
            other->numbers != first->numbers ||
            other->has_next != first->has_next)
          return;
      }
      numbers += first->numbers;
      if (!first->has_next) break;
    }
    in.Skip(kNumberSize * numbers);
  }
}

// A class that is declared later has a greater number.
void FaceReader::Order() {
  std::optional<std::size_t> least;
  for (auto& [number, candidates] : by_number_) {
    if (least)
      std::erase_if(candidates, [&](std::size_t i) { return i <= *least; });
    has_contradiction_ = has_contradiction_ || candidates.empty();
    if (!candidates.empty()) least = candidates.front();
  }
  std::optional<std::size_t> greatest;
  for (auto entry = by_number_.rbegin(); entry != by_number_.rend(); ++entry) {
    auto& candidates = entry->second;
    if (greatest)
      std::erase_if(candidates, [&](std::size_t i) { return i >= *greatest; });
    has_contradiction_ = has_contradiction_ || candidates.empty();
    if (!candidates.empty()) greatest = candidates.back();
  }
}

std::vector<FaceStep> FaceReader::Read(Cursor& in) const {
  std::vector<FaceStep> steps;
  std::vector<const StepClass*> step_classes;
  std::size_t numbers = 0;
  do {
    if (steps.size() == kMaxSteps) return {};
    uint32_t number = 0;
    auto candidates = ReadClass(in, number);
    auto step = ReadStep(in, data_);
    if (!step) return {};
    RemoveUnfit(candidates, in.at(), numbers);
    if (candidates.size() != 1) return {};
    const auto* step_class = FindStepClass(declared_[candidates.front()].name);
    if (!HasKnownKind(step_class)) return {};
    step->kind = step_class->kind;
    steps.push_back(*std::move(step));
    step_classes.push_back(step_class);
    numbers += step_class->numbers;
  } while (step_classes.back()->has_next);
  for (std::size_t i = steps.size(); i-- > 0;)
    for (std::size_t n = 0; n < step_classes[i]->numbers; ++n)
      steps[i].numbers.push_back(in.U32());
  for (auto& step : steps) {
    if (step.kind != kDerivedKind) continue;
    if (step.numbers != std::vector<uint32_t>{0}) return {};
    step.numbers.clear();
  }
  if (!in.ok()) return {};
  return steps;
}

// Reads a tag and finds the classes that it can mean. The number is zero if the
// class is declared here.
FaceReader::Candidates FaceReader::ReadClass(Cursor& in,
                                             uint32_t& number) const {
  const std::size_t begin = in.at();
  if (Cursor tag = in; tag.U16() == kNewClass) {
    number = 0;
    if (!SkipClass(in, data_)) return {};
    for (std::size_t i = 0; i < declared_.size(); ++i)
      if (!declared_[i].is_earlier && declared_[i].begin == begin) return {i};
    return {};
  }
  number = in.U16();
  if (number == kLongIndex)
    number = in.U32() & ~kLongClassFlag;
  else if ((number & kClassFlag) != 0)
    number &= ~kClassFlag;
  else
    return {};
  return FindClasses(number, begin);
}

FaceReader::Candidates FaceReader::FindClasses(uint32_t number,
                                               std::size_t at) const {
  if (const auto known = by_number_.find(number); known != by_number_.end())
    return known->second;
  Candidates result;
  for (std::size_t i = 0; i < declared_.size(); ++i) {
    const auto& declared = declared_[i];
    if (number >= declared.range.low && number <= declared.range.high &&
        (declared.is_earlier || declared.begin < at))
      result.push_back(i);
  }
  return result;
}

// Whether a step begins here.
bool FaceReader::IsStep(std::size_t at) const {
  Cursor in(data_, at);
  if (!SkipClass(in, data_)) return false;
  Cursor object = in;
  const bool has_object = object.U16() != 0;
  // Large numbers behind a step look similar, but have other bytes here.
  if (has_object && object.U16() == kNewClass) return false;
  const auto step = ReadStep(in, data_);
  return step && step->time >= kFirstTime;
}

// Removes the classes that do not fit to what follows the time of the step.
void FaceReader::RemoveUnfit(Candidates& candidates, std::size_t at,
                             std::size_t outer_numbers) const {
  constexpr uint32_t kNoNumber = 0xffffffff;
  // Nothing is known about the fields of other classes.
  std::vector<const StepClass*> classes;
  for (const std::size_t i : candidates)
    classes.push_back(FindStepClass(declared_[i].name));
  if (std::ranges::find(classes, nullptr) != classes.end()) return;
  const auto remove = [&](auto is_unfit) {
    std::erase_if(candidates, [&](std::size_t i) {
      return is_unfit(*FindStepClass(declared_[i].name));
    });
  };
  const bool has_next = IsStep(at);
  remove([&](const StepClass& step) { return step.has_next != has_next; });
  const auto is_followed = [&](const StepClass& step) {
    return IsStep(at + kNumberSize * (step.numbers + outer_numbers));
  };
  if (!has_next && std::ranges::any_of(candidates, [&](std::size_t i) {
        return is_followed(*FindStepClass(declared_[i].name));
      }))
    remove([&](const StepClass& step) { return !is_followed(step); });
  // The second number of a face from a sketch entity is never another one. The
  // reverse does not hold: the end of an extrusion can have it, too.
  if (at + 2 * kNumberSize <= data_.size() &&
      U32At(data_, at + kNumberSize) != kNoNumber)
    remove([](const StepClass& step) { return step.kind == kSketchSideKind; });
}

}  // namespace openswfeat::internal
