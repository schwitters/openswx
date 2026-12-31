// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "face_reader.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <iterator>
#include <optional>
#include <set>
#include <utility>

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
     {"moSurfaceIdRep_c", kUnknownKind, 0, false}}};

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

std::chrono::sys_seconds ReadTime(Cursor& in) {
  return std::chrono::sys_seconds{std::chrono::seconds{in.U32()}};
}

// Skips the path or the name of a document.
void SkipTextObject(Cursor& in, std::span<const uint8_t> data,
                    StoredObjects* objects) {
  if (SkipOtherEntry(in)) return;
  if (!SkipClass(in, data, objects)) in.Fail();
  static_cast<void>(in.Text());
}

// Skips the document that a step belongs to. It is mostly stored earlier.
// Otherwise this is a moExtObject_c:
//
//   tag, path, name, u16, u8, u32 time, up to three texts, u8 zero, u8 that is
//   missing in older files, 16 bytes, name of the configuration, 12 bytes, and
//   4 more in some files
//
// The path and the name are a moCStringHandle_c each.
void SkipDocument(Cursor& in, std::span<const uint8_t> data,
                  StoredObjects* objects) {
  constexpr std::size_t kTypeAndTime = 7, kMaxTexts = 3, kFields = 17,
                        kBehindName = 12, kMoreFields = 4;
  if (SkipOtherEntry(in)) return;
  if (!SkipClass(in, data, objects)) in.Fail();
  SkipTextObject(in, data, objects);
  SkipTextObject(in, data, objects);
  in.Skip(kTypeAndTime);
  for (std::size_t i = 0; i < kMaxTexts && IsText(in); ++i)
    static_cast<void>(in.Text());
  in.Skip(kFields);
  if (!IsText(in)) in.Skip(1);
  static_cast<void>(in.Text());
  in.Skip(kBehindName);
  // The number and the time of the feature follow.
  Cursor feature = in;
  feature.Skip(kNumberSize);
  if (ReadTime(feature) < kFirstTime) in.Skip(kMoreFields);
}

// Reads what follows the class of a step, up to its time.
//
// @param objects If given, the objects behind the first tag are added to it.
std::optional<FaceStep> ReadStep(Cursor& in, std::span<const uint8_t> data,
                                 StoredObjects* objects = nullptr) {
  if (!SkipOtherEntry(in) || !SkipClass(in, data, objects)) return std::nullopt;
  SkipDocument(in, data, objects);
  FaceStep step;
  step.feature_id = FeatureId{in.U32()};
  step.time = ReadTime(in);
  if (!in.ok()) return std::nullopt;
  return step;
}

// The number of entries of a list. Nothing if it has another layout.
//
// @param at Position behind the mark of the list.
std::optional<uint32_t> FaceCount(std::span<const uint8_t> data,
                                  std::size_t at) {
  constexpr std::size_t kCountOffset = kFacesMark.size() + 12;
  constexpr uint32_t kMaxCount = 64;
  if (at < kCountOffset) return std::nullopt;
  const uint32_t count = U32At(data, at - kCountOffset);
  if (count == 0 || count > kMaxCount) return std::nullopt;
  return count;
}

// Each declaration takes a number for the class and one for its first object.
void LimitByOrder(std::vector<ClassNumberRange>& ranges) {
  constexpr int64_t kClassAndObject = 2;
  for (std::size_t i = 1; i < ranges.size(); ++i)
    ranges[i].low =
        std::max(ranges[i].low, ranges[i - 1].low + kClassAndObject);
  for (std::size_t i = ranges.size(); i-- > 1;)
    ranges[i - 1].high =
        std::min(ranges[i - 1].high, ranges[i].high - kClassAndObject);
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

bool SkipClass(Cursor& in, std::span<const uint8_t> data,
               StoredObjects* objects) {
  Cursor declaration = in;
  if (declaration.U16() != kNewClass) {
    if (objects != nullptr) ++objects->count;
    return SkipTag(in);
  }
  if (objects != nullptr) {
    objects->classes.push_back({in.at(), objects->count});
    objects->count += 2;
  }
  declaration.Skip(2);
  declaration.Skip(declaration.U16());
  in = declaration;
  return in.ok() && in.at() < data.size();
}

FaceReader::FaceReader(std::span<const uint8_t> data,
                       const StreamClasses& classes,
                       std::span<const uint8_t> configuration_data)
    : data_(data) {
  // Without the number of the first class, nothing is known.
  if (classes.numbers.ranges.empty()) return;
  CollectDeclarations(classes);
  Survey();
  if (!has_contradiction_) FindFaces(classes, configuration_data);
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
  const std::boyer_moore_searcher searcher(kFacesMark.begin(),
                                           kFacesMark.end());
  for (auto at = data_.begin();;) {
    at = std::search(at, data_.end(), searcher);
    if (at == data_.end()) break;
    at += kFacesMark.size();
    lists_.push_back(static_cast<std::size_t>(at - data_.begin()));
  }
  for (int round = 0; round < kMaxRounds; ++round) {
    const auto old = by_number_;
    for (const std::size_t at : lists_)
      // Other layouts all have a first face.
      SurveyFaces(Cursor(data_, at + kFacesOffset),
                  FaceCount(data_, at).value_or(1));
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
      const auto layout = CommonLayout(candidates);
      if (!layout) return;
      numbers += layout->numbers;
      if (!layout->has_next) break;
    }
    in.Skip(kNumberSize * numbers);
  }
}

// The fields of the step if they do not depend on which class it is.
std::optional<FaceReader::Layout> FaceReader::CommonLayout(
    const Candidates& candidates) const {
  std::optional<Layout> result;
  for (const std::size_t i : candidates) {
    const auto* step = FindStepClass(declared_[i].name);
    if (step == nullptr) return std::nullopt;
    const Layout layout{step->numbers, step->has_next};
    if (result && *result != layout) return std::nullopt;
    result = layout;
  }
  return result;
}

// Finds out which numbers the faces have, here and in the configuration.
void FaceReader::FindFaces(const StreamClasses& classes,
                           std::span<const uint8_t> configuration_data) {
  std::vector<FaceList> lists;
  std::set<uint32_t> feature_classes;
  for (const std::size_t at : lists_) {
    lists.push_back(ReadList(at));
    feature_classes.merge(lists.back().feature_classes);
  }
  // Where classes with a known number are declared.
  std::map<std::size_t, uint32_t> own, earlier;
  for (const auto& [number, candidates] : by_number_)
    if (candidates.size() == 1) {
      const auto& declared = declared_[candidates.front()];
      (declared.is_earlier ? earlier : own)[declared.begin] = number;
    }
  if (feature_classes.size() == 1) {
    constexpr std::string_view kFeatureClass = "moFR_c";
    for (const auto* declarations :
         {&classes.declarations, &classes.earlier_declarations})
      if (const auto found = std::ranges::find(*declarations, kFeatureClass,
                                               &ClassDeclaration::name);
          found != declarations->end()) {
        (declarations == &classes.declarations ? own : earlier)[found->begin] =
            *feature_classes.begin();
        break;
      }
  }
  const auto set_known = [](const std::vector<ClassDeclaration>& declarations,
                            const std::map<std::size_t, uint32_t>& known,
                            std::vector<ClassNumberRange>& ranges) {
    for (std::size_t i = 0; i < ranges.size(); ++i)
      if (const auto found = known.find(declarations[i].begin);
          found != known.end())
        ranges[i] = {found->second, found->second};
  };
  auto ranges = classes.numbers.ranges;
  first_number_ = ranges.front().low;
  set_known(classes.declarations, own, ranges);
  known_ = FindFaceNumbers(data_, classes.declarations, ranges, lists);
  if (configuration_data.empty() || classes.earlier_declarations.empty())
    return;
  // The number of the first class is not known there.
  ResolvedClasses numbers;
  numbers.ranges.assign(classes.earlier_declarations.size(),
                        {1, first_number_ - 1});
  set_known(classes.earlier_declarations, earlier, numbers.ranges);
  LimitByOrder(numbers.ranges);
  configuration_ = std::make_unique<const FaceReader>(
      configuration_data,
      StreamClasses{classes.earlier_declarations, numbers, {}});
  UseClassesOfConfiguration();
}

// The lists there can show the numbers of classes that are used here.
void FaceReader::UseClassesOfConfiguration() {
  for (const auto& [number, begin] : configuration_->known_.classes)
    for (auto& declared : declared_)
      if (declared.is_earlier && declared.begin == begin)
        declared.range = {number, number};
  for (auto& [number, candidates] : by_number_) {
    auto left = candidates;
    std::erase_if(left, [&](std::size_t i) {
      const auto& range = declared_[i].range;
      return number < range.low || number > range.high;
    });
    // Otherwise something was not understood.
    if (!left.empty()) candidates = std::move(left);
  }
}

// @param at Position behind the mark of the list.
FaceList FaceReader::ReadList(std::size_t at) const {
  FaceList list;
  list.begin = at;
  const auto count = FaceCount(data_, at);
  Cursor in(data_, at + kFacesOffset);
  list.end = in.at();
  for (uint32_t i = 0; i < count.value_or(1); ++i) {
    Cursor stored = in;
    if (const auto number = ReadStoredNumber(stored)) {
      in = stored;
      if (*number != 0) list.references.push_back(*number);
    } else if (auto longer = list; ReadObjects(in, longer)) {
      list = std::move(longer);
    } else {
      return list;
    }
    if (!in.ok()) return list;
    list.end = in.at();
  }
  list.is_complete = count.has_value();
  return list;
}

// Reads a face only for the objects that it consists of.
bool FaceReader::ReadObjects(Cursor& in, FaceList& list) const {
  const std::size_t begin = in.at();
  std::size_t numbers = 0;
  for (std::size_t step = 0; step < kMaxSteps; ++step) {
    Cursor tag = in;
    if (!SkipClass(tag, data_, &list.objects)) return false;
    list.steps.push_back({list.objects.count - 1, std::nullopt});
    if (step == 0) list.steps.back().face = begin;
    uint32_t number = 0;
    auto candidates = ReadClass(in, number);
    Cursor second = in;
    if (!ReadStep(in, data_, &list.objects)) return false;
    static_cast<void>(SkipOtherEntry(second));
    if (const auto feature_class = ReadClassTag(second))
      list.feature_classes.insert(*feature_class);
    RemoveUnfit(candidates, in.at(), numbers);
    const auto layout = CommonLayout(candidates);
    if (!layout) return false;
    numbers += layout->numbers;
    if (layout->has_next) continue;
    in.Skip(kNumberSize * numbers);
    return in.ok();
  }
  return false;
}

// Finds a face that is stored in this stream or in that of the configuration.
std::optional<FaceReader::StoredFace> FaceReader::FindStored(
    uint32_t number) const {
  if (configuration_ && number < first_number_)
    return configuration_->FindStored(number);
  const auto found = known_.faces.find(number);
  if (found == known_.faces.end()) return std::nullopt;
  return StoredFace{this, found->second};
}

std::optional<std::vector<uint32_t>> FaceReader::FindEdgeNumbers(
    const std::vector<std::size_t>& marks,
    std::span<const uint32_t> used) const {
  std::vector<std::size_t> lists;
  for (const std::size_t mark : marks)
    lists.push_back(mark + kFacesMark.size());
  return FindListNumbers(known_, lists, used);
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
  if (Cursor stored = in; const auto number = ReadNumber(stored)) {
    in = stored;
    const auto face = FindStored(*number);
    if (!face) return {};
    Cursor other(face->reader->data_, face->begin);
    return face->reader->Read(other);
  }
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

// The plane of the sketch comes first and has no face on its other side. The
// curves at both ends of the edge follow, and then its own one. A curve has the
// fields of a face. Other entries have been seen, but are not understood.
std::optional<SketchCurveNumber> FaceReader::ReadSketchEdge(Cursor& in) const {
  if (!SkipOtherEntry(in)) {
    if (!SkipClass(in, data_) || !ReadStep(in, data_)) return std::nullopt;
    in.Skip(kNumberSize);
  }
  in.Zeros(kTagSize);
  if (!in.ok() || !ReadSketchCurve(in) || !ReadSketchCurve(in))
    return std::nullopt;
  return ReadSketchCurve(in);
}

// Reads a curve of a sketch, or the number of one that is stored already.
std::optional<SketchCurveNumber> FaceReader::ReadSketchCurve(Cursor& in) const {
  if (Cursor stored = in; const auto number = ReadNumber(stored)) {
    in = stored;
    const auto curve = FindStored(*number);
    if (!curve) return std::nullopt;
    Cursor other(curve->reader->data_, curve->begin);
    return curve->reader->ReadSketchCurve(other);
  }
  uint32_t class_number = 0;
  const auto candidates = ReadClass(in, class_number);
  const auto step = ReadStep(in, data_);
  // The fields are the same for each of these classes.
  if (!step || std::ranges::none_of(candidates, [&](std::size_t i) {
        const auto* step_class = FindStepClass(declared_[i].name);
        return step_class != nullptr && step_class->kind == kEdgeKind;
      }))
    return std::nullopt;
  const uint32_t number = in.U32();
  in.Zeros(kNumberSize);
  if (!in.ok()) return std::nullopt;
  return SketchCurveNumber{step->feature_id, number};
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
  // Without numbers, the next face can directly follow the last step.
  remove([&](const StepClass& step) {
    return step.has_next != has_next && (step.has_next || step.numbers > 0);
  });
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
