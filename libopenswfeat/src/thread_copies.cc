// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "thread_copies.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include "face_reader.h"
#include "openswfeat/face_history.h"

// A thread starts from an edge between the face of the hole and the one that
// the hole is in. The steps of these faces tell where the copies come from:
//
// - In a pattern or mirror, the face of the hole has the steps of the original
//   one behind that of the pattern.
// - The holes of a hole wizard only differ in the numbers of their last step.
//   All of them have the same size.

namespace openswfeat::internal {
namespace {

using Face = std::vector<FaceStep>;

bool HasText(const Thread& thread) {
  return !thread.standard.empty() || !thread.type.empty() ||
         !thread.size.empty() || !thread.callout.empty();
}

bool HaveSameSize(const Thread& a, const Thread& b) {
  constexpr double kTolerance = 1e-7;  // metres
  return a.side == b.side &&
         std::abs(a.major_diameter - b.major_diameter) <= kTolerance &&
         std::abs(a.minor_diameter - b.minor_diameter) <= kTolerance;
}

// Whether the same feature made both faces before they were copied.
bool HaveSameMaker(const Face& a, const Face& b) {
  if (a.empty() || b.empty()) return false;
  const FaceStep& first = a.back();
  const FaceStep& second = b.back();
  return first.feature_id == second.feature_id && first.time == second.time &&
         first.kind == second.kind;
}

bool IsFromHoleWizard(const Face& face) {
  return FindStepKind("moWzdHoleSurfIdRep_c") == face.back().kind;
}

bool IsRepeated(const Face& copy, const Face& original) {
  return copy.size() > original.size();
}

// A face that is not repeated can be another one of the same feature. Copies
// around a block, for example, start from its different sides.
bool Fits(const Face& copy, const Face& original) {
  return !IsRepeated(copy, original) ||
         IsSameFace(std::span(copy).last(original.size()), original);
}

bool IsCopy(const Edge& copy, const Edge& original) {
  if (!HaveSameMaker(copy.first_face, original.first_face) ||
      !HaveSameMaker(copy.second_face, original.second_face))
    return false;
  if (IsFromHoleWizard(copy.first_face) || IsFromHoleWizard(copy.second_face))
    return true;
  return (IsRepeated(copy.first_face, original.first_face) ||
          IsRepeated(copy.second_face, original.second_face)) &&
         Fits(copy.first_face, original.first_face) &&
         Fits(copy.second_face, original.second_face);
}

// Nothing if the possible originals have different designations.
std::optional<ThreadOriginal> FindOriginal(
    const Thread& thread, const Edge& edge,
    const std::map<std::size_t, Edge>& edges,
    const std::vector<Feature>& features) {
  std::optional<ThreadOriginal> result;
  for (const auto& [index, other_edge] : edges) {
    const auto& other = features[index].thread;
    if (!other || !HasText(*other) || !HaveSameSize(thread, *other) ||
        !IsCopy(edge, other_edge))
      continue;
    auto designation = ThreadDesignation(*other);
    if (designation.empty()) continue;
    if (!result)
      result = {features[index].id, index, std::move(designation),
                other->pitch};
    else if (result->designation != designation)
      return std::nullopt;
  }
  return result;
}

}  // namespace

void FindThreadOriginals(const std::map<std::size_t, Edge>& edges,
                         std::vector<Feature>& features) {
  for (const auto& [index, edge] : edges) {
    auto& thread = features[index].thread;
    if (thread && !HasText(*thread))
      thread->original = FindOriginal(*thread, edge, edges, features);
  }
}

}  // namespace openswfeat::internal
