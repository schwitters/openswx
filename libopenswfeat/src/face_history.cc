// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/face_history.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

#include "face_reader.h"

namespace openswfeat {
namespace {

// A list holds for each step its kind, the feature, the time, zero and some
// numbers. Their count only depends on the kind.
struct Kind {
  uint32_t number;
  std::size_t numbers;
  bool has_next;  // the step repeats or changes a face of another feature
};
// Found in 867 parts of SolidWorks 2020 to 2025, whose lists end exactly.
constexpr std::array<Kind, 29> kKinds{
    {{36, 0, false}, {39, 2, false}, {40, 2, false}, {42, 2, false},
     {44, 2, false}, {45, 2, false}, {46, 2, false}, {47, 2, false},
     {48, 2, false}, {49, 2, false}, {52, 1, true},  {54, 2, true},
     {55, 0, true},  {56, 0, true},  {57, 2, true},  {59, 0, true},
     {61, 1, true},  {62, 1, true},  {65, 0, true},  {66, 1, true},
     {69, 1, false}, {72, 1, false}, {74, 1, false}, {77, 1, false},
     {78, 1, false}, {81, 3, false}, {82, 3, false}, {83, 3, false},
     {124, 2, true}}};
// Used for derived parts, but also for some bends.
constexpr uint32_t kCopy = 55;

// Bends copy a face of the same part.
constexpr std::string_view kBendClass = "moSM3dBend_c";

std::optional<std::size_t> FindFeature(std::span<const Feature> features,
                                       FeatureId id) {
  const auto found =
      std::find_if(features.begin(), features.end(),
                   [&](const auto& feature) { return feature.id == id; });
  if (found == features.end()) return {};
  return static_cast<std::size_t>(found - features.begin());
}

// Whether the steps behind this one belong to another part. A bend whose class
// is not known counts as one, because a wrong feature is worse than none.
bool LeadsToSourcePart(const FaceStep& step,
                       std::span<const Feature> features) {
  return step.kind == kCopy &&
         !(step.feature_index &&
           features[*step.feature_index].class_name == kBendClass);
}

}  // namespace

FaceHistory ReadFaceHistory(std::span<const uint32_t> face_id,
                            std::span<const Feature> features) {
  constexpr std::size_t kHead = 4;
  FaceHistory result;
  bool in_source_part = false;
  while (face_id.size() >= kHead && face_id[3] == 0) {
    FaceStep step;
    step.kind = face_id[0];
    step.feature_id = FeatureId{face_id[1]};
    step.time = std::chrono::sys_seconds{std::chrono::seconds{face_id[2]}};
    step.in_source_part = in_source_part;
    if (!in_source_part)
      step.feature_index = FindFeature(features, step.feature_id);
    face_id = face_id.subspan(kHead);

    const auto kind =
        std::find_if(kKinds.begin(), kKinds.end(),
                     [&](const auto& k) { return k.number == step.kind; });
    if (kind == kKinds.end()) {
      result.steps.push_back(std::move(step));
      result.status = FaceHistoryStatus::kUnknownKind;
      return result;
    }
    if (face_id.size() < kind->numbers) return result;
    const auto numbers = face_id.first(kind->numbers);
    step.numbers.assign(numbers.begin(), numbers.end());
    face_id = face_id.subspan(kind->numbers);
    in_source_part = in_source_part || LeadsToSourcePart(step, features);
    result.steps.push_back(std::move(step));
    if (!kind->has_next) {
      if (face_id.empty()) result.status = FaceHistoryStatus::kComplete;
      return result;
    }
  }
  return result;
}

bool IsSameFace(std::span<const FaceStep> first,
                std::span<const FaceStep> second) noexcept {
  return !first.empty() &&
         std::ranges::equal(
             first, second, [](const FaceStep& a, const FaceStep& b) {
               return a.kind == b.kind && a.feature_id == b.feature_id &&
                      a.time == b.time && a.numbers == b.numbers;
             });
}

bool IsMatedFace(std::span<const FaceStep> history,
                 const openswx::MateFace& mated) noexcept {
  return !history.empty() &&
         std::ranges::equal(
             history, mated,
             [](const FaceStep& step, const openswx::MateFaceStep& other) {
               return internal::FindStepKind(other.class_name) == step.kind &&
                      step.feature_id.value == other.feature_id &&
                      step.numbers == other.numbers;
             });
}

const char* ToString(FaceHistoryStatus status) noexcept {
  switch (status) {
    case FaceHistoryStatus::kComplete:
      return "complete";
    case FaceHistoryStatus::kUnknownKind:
      return "unknown kind of step";
    case FaceHistoryStatus::kMalformed:
      return "malformed";
  }
  return "invalid";
}

}  // namespace openswfeat
