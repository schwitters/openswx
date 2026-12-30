// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "sketch_use.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

#include "object_stream.h"

// The inputs of a feature are behind its name. Each is either the number of an
// object that is stored already or the object itself. The size of such an
// object is not known, so that only the inputs up to the first one are read.
//
// Sweeps and lofts are read from the references behind their inputs. Each
// reference to a whole sketch or curve has the number of the FeatureId:
//
//   u32 number, u32 time, u32, u32 zero, u32, u32 zero, u32, u32 zero, the
//   mark cfc7 ffff twice
//
// A sweep has its profile, the point where both meet and its path. Without a
// profile, the section is a circle with a dimension. A loft has the number of
// its sections as u32 and u16 and then the sections.
//
// The fields of sweeps and lofts are known from the notes of
// https://github.com/cadmpeg/cadmpeg.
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

bool IsSweep(std::string_view class_name) {
  return class_name == "moSweep_c" || class_name == "moSweepCut_c";
}
bool IsLoft(std::string_view class_name) {
  return class_name == "moBlend_c" || class_name == "moBlendCut_c";
}

/// A reference to a whole feature.
struct Reference {
  std::size_t begin = 0;
  FeatureId id;
};

std::optional<FeatureId> ReadReference(Cursor in) {
  // From 1995, when SolidWorks was released, to 2029.
  constexpr uint32_t kMinTime = 0x30000000, kMaxTime = 0x70000000;
  constexpr uint32_t kMark = 0xffffcfc7;
  constexpr std::size_t kUnknown = 4, kZeros = 4;
  const FeatureId id{in.U32()};
  const uint32_t time = in.U32();
  if (id.value == 0 || time < kMinTime || time >= kMaxTime) return std::nullopt;
  for (int i = 0; i < 3; ++i) {
    in.Skip(kUnknown);
    in.Zeros(kZeros);
  }
  if (in.U32() != kMark || in.U32() != kMark || !in.ok()) return std::nullopt;
  return id;
}

std::vector<Reference> FindReferences(std::span<const uint8_t> data,
                                      std::size_t begin) {
  std::vector<Reference> result;
  for (std::size_t at = begin; at < data.size(); ++at)
    if (const auto id = ReadReference(Cursor(data, at)))
      result.push_back({at, *id});
  return result;
}

// The point where the profile of a sweep meets its path.
bool IsContact(Cursor in) {
  constexpr double kMaxCoordinate = 1e4;  // metres
  constexpr uint32_t kDimension = 2;
  for (int i = 0; i < 3; ++i)
    if (!(std::abs(in.F64()) < kMaxCoordinate)) return false;
  return in.U32() == 0 && in.U32() == 1 && in.U32() == 0xffffffff &&
         in.U16() == kDimension && in.ok();
}

// Where the sections of a loft begin.
struct Sections {
  std::size_t begin = 0;
  uint32_t count = 0;
};

// Returns the last number of sections in front of the first reference.
std::optional<Sections> FindSections(std::span<const uint8_t> data,
                                     std::size_t begin, std::size_t end) {
  constexpr uint32_t kMinCount = 2, kMaxCount = 1000;
  std::optional<Sections> result;
  for (std::size_t at = begin; at < end; ++at) {
    Cursor in(data, at);
    const uint32_t count = in.U32();
    if (count < kMinCount || count > kMaxCount || in.U16() != count) continue;
    // A section is an object that is stored here.
    if ((in.U16() & kClassFlag) == 0 || !in.ok()) continue;
    result = {at, count};
  }
  return result;
}

class ReferencedFeatures {
 public:
  ReferencedFeatures(const std::vector<Feature>& features,
                     const std::vector<FeaturePlace>& places,
                     std::size_t position)
      : features_(features), places_(places), position_(position) {}

  // Finds the only feature with this number in front of the position.
  [[nodiscard]] std::optional<UsedSketch> Find(FeatureId id,
                                               SketchRole role) const {
    std::optional<std::size_t> found;
    for (std::size_t i = 0; i < position_; ++i) {
      const auto& place = places_[i];
      if (place.id != id || found == place.feature_index) continue;
      if (found) return std::nullopt;
      if (role == SketchRole::kProfile && !place.can_be_sketch)
        return std::nullopt;
      found = place.feature_index;
    }
    if (!found) return std::nullopt;
    return UsedSketch{role, features_[*found].id, *found};
  }

 private:
  const std::vector<Feature>& features_;
  const std::vector<FeaturePlace>& places_;
  std::size_t position_;
};

UsedSketches ReadSweep(std::span<const uint8_t> data, std::size_t begin,
                       const ReferencedFeatures& features) {
  std::optional<std::size_t> contact;
  for (std::size_t at = begin; at < data.size(); ++at) {
    if (!IsContact(Cursor(data, at))) continue;
    if (contact) return {{}, true};
    contact = at;
  }
  if (!contact) return {{}, true};
  UsedSketches result;
  const auto references = FindReferences(data, begin);
  const auto path = std::ranges::find_if(
      references,
      [&](const Reference& reference) { return reference.begin > *contact; });
  const auto add = [&](FeatureId id, SketchRole role) {
    if (const auto used = features.Find(id, role))
      result.sketches.push_back(*used);
    else
      result.is_incomplete = true;
  };
  if (path - references.begin() > 1) return {{}, true};
  if (path != references.begin())
    add(references.front().id, SketchRole::kProfile);
  if (path != references.end())
    add(path->id, SketchRole::kPath);
  else
    result.is_incomplete = true;
  return result;
}

UsedSketches ReadLoft(std::span<const uint8_t> data, std::size_t begin,
                      const ReferencedFeatures& features) {
  const UsedSketches unknown{{}, true};
  const auto references = FindReferences(data, begin);
  if (references.empty()) return unknown;
  const auto sections = FindSections(data, begin, references.front().begin);
  if (!sections || sections->count > references.size()) return unknown;
  UsedSketches result;
  for (std::size_t i = 0; i < sections->count; ++i) {
    const auto used = features.Find(references[i].id, SketchRole::kProfile);
    // The same sketch twice can mean that a reference inside of a section was
    // taken for the next section.
    if (!used ||
        std::ranges::find(result.sketches, *used) != result.sketches.end())
      return unknown;
    result.sketches.push_back(*used);
  }
  return result;
}

}  // namespace

bool UsesSketches(std::string_view class_name) {
  constexpr std::array<std::string_view, 12> kNames{
      "moExtrusion_c",    "moExtruThin_c",  "moBoss_c",       "moCut_c",
      "moICE_c",          "moRevolution_c", "moRevCut_c",     "moRib_c",
      "moSMBaseFlange_c", "moHelix_c",      kWizardHoleClass, kSimpleHoleClass};
  return std::ranges::find(kNames, class_name) != kNames.end() ||
         IsSweep(class_name) || IsLoft(class_name);
}

UsedSketches ReadUsedSketches(std::span<const uint8_t> data,
                              const std::vector<Feature>& features,
                              const std::vector<FeaturePlace>& places,
                              std::size_t position,
                              const FeatureNumbers& numbers) {
  const auto& place = places[position];
  const auto& feature = features[place.feature_index];
  const UsedSketches unknown{{}, true};
  if (IsSweep(feature.class_name) || IsLoft(feature.class_name)) {
    const auto part = data.first(place.end);
    const ReferencedFeatures referenced(features, places, position);
    return IsLoft(feature.class_name)
               ? ReadLoft(part, place.name_text, referenced)
               : ReadSweep(part, place.name_text, referenced);
  }
  const auto input = ReadFirstInput(data, place.name_text);
  if (!input) return unknown;
  const auto used = [&](SketchRole role, std::size_t index) {
    return UsedSketch{role, features[index].id, index};
  };
  if (input->number) {
    const auto index =
        numbers.Find(*input->number, place.begin, &FeaturePlace::can_be_sketch);
    if (!index) return unknown;
    return {{used(SketchRole::kProfile, *index)}};
  }
  // The sketch is the next feature if it is stored here.
  const auto sketch_at = [&](std::size_t i) -> std::optional<std::size_t> {
    if (i >= places.size() || !IsSketch(features[places[i].feature_index]))
      return std::nullopt;
    return places[i].feature_index;
  };
  const auto first = sketch_at(position + 1);
  if (!first || places[position + 1].begin != input->begin) return unknown;
  if (feature.class_name != kWizardHoleClass)
    return {{used(SketchRole::kProfile, *first)}};
  const auto second = sketch_at(position + 2);
  if (input->count < 2 || !second) return unknown;
  return {{used(SketchRole::kPosition, *first),
           used(SketchRole::kProfile, *second)}};
}

}  // namespace openswfeat::internal
