// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "sketch_use.h"

#include <algorithm>
#include <array>
#include <optional>

#include "object_stream.h"

// The inputs of a feature are behind its name. Each is either the number of an
// object that is stored already or the object itself. The size of such an
// object is not known, so that only the inputs up to the first one are read.
//
// Extrusions and others have their sketch as the first input. A hole of the
// hole wizard has two sketches inside: first the one with its positions and
// then its section.

namespace openswfeat::internal {
namespace {

constexpr std::string_view kSketchClass = "moProfileFeature_c";
constexpr std::string_view kSpatialSketchClass = "mo3DProfileFeature_c";
constexpr std::string_view kWizardHoleClass = "moHoleWzd_c";
constexpr std::string_view kSimpleHoleClass = "moSketchHole";

struct FirstInput {
  std::size_t count = 0;  // of all inputs
  std::size_t begin = 0;
  /// Absent if the object is stored here.
  std::optional<uint32_t> number;
};

std::optional<FirstInput> ReadFirstInput(std::span<const uint8_t> data,
                                         std::size_t name_text) {
  constexpr std::size_t kFieldsBehindName = 16;
  Cursor in(data, name_text);
  static_cast<void>(in.Text());
  in.Skip(kFieldsBehindName);
  const auto count = ReadInputCount(in);
  if (!count || *count == 0) return std::nullopt;
  FirstInput result{*count, in.at(), std::nullopt};
  result.number = ReadNumber(in);
  return result;
}

bool IsSketch(const Feature& feature) {
  return feature.class_name == kSketchClass ||
         feature.class_name == kSpatialSketchClass;
}

}  // namespace

bool UsesSketches(std::string_view class_name) {
  constexpr std::array<std::string_view, 12> kNames{
      "moExtrusion_c",    "moExtruThin_c",  "moBoss_c",       "moCut_c",
      "moICE_c",          "moRevolution_c", "moRevCut_c",     "moRib_c",
      "moSMBaseFlange_c", "moHelix_c",      kWizardHoleClass, kSimpleHoleClass};
  return std::ranges::find(kNames, class_name) != kNames.end();
}

std::vector<UsedSketch> ReadUsedSketches(
    std::span<const uint8_t> data, const std::vector<Feature>& features,
    const std::vector<FeaturePlace>& places, std::size_t position,
    const FeatureNumbers& numbers) {
  const auto& place = places[position];
  const auto& feature = features[place.feature_index];
  const auto input = ReadFirstInput(data, place.name_text);
  if (!input) return {};
  const auto used = [&](SketchRole role, std::size_t index) {
    return UsedSketch{role, features[index].id, index};
  };
  if (input->number) {
    const auto index =
        numbers.Find(*input->number, place.begin, &FeaturePlace::can_be_sketch);
    if (!index) return {};
    return {used(SketchRole::kProfile, *index)};
  }
  // The sketch is the next feature if it is stored here.
  const auto sketch_at = [&](std::size_t i) -> std::optional<std::size_t> {
    if (i >= places.size() || !IsSketch(features[places[i].feature_index]))
      return std::nullopt;
    return places[i].feature_index;
  };
  const auto first = sketch_at(position + 1);
  if (!first || places[position + 1].begin != input->begin) return {};
  if (feature.class_name != kWizardHoleClass)
    return {used(SketchRole::kProfile, *first)};
  const auto second = sketch_at(position + 2);
  if (input->count < 2 || !second) return {};
  return {used(SketchRole::kPosition, *first),
          used(SketchRole::kProfile, *second)};
}

}  // namespace openswfeat::internal
