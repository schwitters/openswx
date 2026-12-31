// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "simple_hole.h"

#include <cmath>
#include <variant>

#include "reference_stream.h"

namespace openswfeat::internal {
namespace {

// The value of the only dimension that is a length. Its name is D1, but older
// files continue with the numbers of the sketch.
std::optional<double> FindLength(const std::vector<Dimension>& dimensions) {
  std::optional<double> result;
  for (const auto& dimension : dimensions) {
    const auto* length = std::get_if<Length>(&dimension.value);
    if (length == nullptr) continue;
    if (result) return std::nullopt;
    result = length->metres;
  }
  return result;
}

}  // namespace

SimpleHole ToSimpleHole(const Extrusion& extrusion,
                        const std::vector<Dimension>& dimensions) {
  SimpleHole hole{.end = extrusion.end,
                  .end_reference = extrusion.end_reference,
                  .offset = extrusion.end_offset,
                  .is_reversed = extrusion.is_reversed,
                  .draft = extrusion.draft};
  const auto length = FindLength(dimensions);
  if (hole.end == EndCondition::kBlind || hole.end == EndCondition::kMidPlane)
    hole.depth = length;
  else if (hole.end == EndCondition::kOffsetFromSurface)
    hole.offset_distance = length;
  return hole;
}

std::optional<double> FindDiameter(const Sketch& sketch) {
  constexpr double kTolerance = 1e-8;  // metres
  std::optional<double> diameter;
  for (const auto& curve : sketch.curves) {
    if (curve.is_construction) continue;
    const auto* circle = std::get_if<SketchCircle>(&curve.geometry);
    if (circle == nullptr || diameter) return std::nullopt;
    diameter = 2 * circle->radius;
  }
  if (!diameter || !sketch.constraints) return diameter;
  for (const auto& dimension : sketch.constraints->dimensions) {
    if (dimension.type != SketchRelationType::kDiameter) continue;
    const auto* length = std::get_if<Length>(&dimension.dimension.value);
    if (length == nullptr ||
        !(std::abs(length->metres - *diameter) <= kTolerance))
      return std::nullopt;
  }
  return diameter;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const SimpleHole& hole) {
  if (!hole.diameter || hole.draft.type == DraftType::kUnknown ||
      (hole.draft.type != DraftType::kNone && !hole.draft.angle))
    return false;
  switch (hole.end) {
    case EndCondition::kUnknown:
      return false;
    case EndCondition::kBlind:
    case EndCondition::kMidPlane:
      return hole.depth.has_value();
    case EndCondition::kOffsetFromSurface:
      return hole.end_reference && hole.offset_distance && hole.offset;
    default:
      return hole.end_reference || !internal::HasReference(hole.end);
  }
}

}  // namespace openswfeat
