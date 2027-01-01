// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "sketch_use.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

#include "face_reader.h"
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
// Guide curves follow behind the path or the last section, whose reference is
// followed by the number of guide curves:
//
//   up to 36 bytes, f64 one, u8 that is one if a body follows, u32 ffffffff
//   twice, 6 zeros, u16 number of guide curves
//
// If a loft has no guide curves, the number of its centre lines follows as u16,
// which is zero or one, and then the centre line. The path of a sweep can also
// be an edge of a body, which has a list of faces instead of the FeatureId.
//
// Such a body has u8 zero, u32 size and its data. In sweeps, the guide curves
// are only references. In lofts, each has a contact in front of its reference.
//
// The fields of sweeps and lofts are known from the notes of
// https://github.com/cadmpeg/cadmpeg.
//
// Extrusions and others have their sketch as the first input. If its number
// fits to several sketches, it is the one directly in front of the feature. In
// all known files where that one fits, it is the right one. A hole of the hole
// wizard has two sketches inside: first the one with its positions and then its
// section. Its threads are inputs, too, and can be in between. The position
// sketch can have a group of dimensions behind it.

namespace openswfeat::internal {
namespace {

constexpr std::string_view kSketchClass = "moProfileFeature_c";
constexpr std::string_view kSpatialSketchClass = "mo3DProfileFeature_c";
constexpr std::string_view kWizardHoleClass = "moHoleWzd_c";
constexpr std::string_view kSimpleHoleClass = "moSketchHole";
constexpr std::string_view kSketchedBendClass = "moSM3dBend_c";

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

// @return The place directly in front of the feature if it is a sketch.
std::optional<std::size_t> FindSketchInFront(
    const std::vector<Feature>& features,
    const std::vector<FeaturePlace>& places, std::size_t position) {
  if (position == 0 ||
      features[places[position - 1].feature_index].class_name != kSketchClass)
    return std::nullopt;
  return position - 1;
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

std::vector<std::size_t> FindContacts(std::span<const uint8_t> data,
                                      std::size_t begin) {
  std::vector<std::size_t> result;
  for (std::size_t at = begin; at < data.size(); ++at)
    if (IsContact(Cursor(data, at))) result.push_back(at);
  return result;
}

struct CurveCounts {
  std::size_t guides = 0;
  /// Only has a meaning for a loft without guide curves.
  std::size_t center_lines = 0;
};

// Reads the numbers of curves behind the reference to the path or to the last
// section.
std::optional<CurveCounts> ReadCurveCounts(std::span<const uint8_t> data,
                                           std::size_t reference) {
  constexpr std::size_t kReferenceSize = 40, kMaxUnknown = 48, kZeros = 6;
  constexpr uint32_t kNone = 0xffffffff;
  const std::size_t begin = reference + kReferenceSize;
  for (std::size_t skipped = 0; skipped <= kMaxUnknown; ++skipped) {
    Cursor in(data, begin + skipped);
    if (in.F64() != 1) continue;
    const uint8_t has_body = in.U8();
    if (has_body > 1) continue;
    if (has_body == 1) {
      in.Zeros(1);
      in.Skip(in.U32());
    }
    if (in.U32() != kNone || in.U32() != kNone) continue;
    in.Zeros(kZeros);
    CurveCounts counts;
    counts.guides = in.U16();
    if (!in.ok()) continue;
    counts.center_lines = in.U16();
    return counts;
  }
  return std::nullopt;
}

std::vector<std::size_t> FindEdges(std::span<const uint8_t> data,
                                   std::size_t begin, std::size_t end) {
  std::vector<std::size_t> result;
  const auto part = data.first(end);
  for (std::size_t at = begin;;) {
    const auto found = std::ranges::search(part.subspan(at), kFacesMark);
    if (found.empty()) return result;
    result.push_back(static_cast<std::size_t>(found.begin() - part.begin()));
    at = result.back() + kFacesMark.size();
  }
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
  const auto contacts = FindContacts(data, begin);
  if (contacts.size() != 1) return {{}, true};
  UsedSketches result;
  const auto references = FindReferences(data, begin);
  const auto path =
      std::ranges::find_if(references, [&](const Reference& reference) {
        return reference.begin > contacts.front();
      });
  const auto add = [&](FeatureId id, SketchRole role) {
    if (const auto used = features.Find(id, role))
      result.sketches.push_back(*used);
    else
      result.is_incomplete = true;
  };
  if (path - references.begin() > 1) return {{}, true};
  if (path != references.begin())
    add(references.front().id, SketchRole::kProfile);
  if (path == references.end()) {
    result.is_incomplete = !FindPathEdge(data.subspan(begin));
    return result;
  }
  // The path is an edge, and the reference belongs to a guide curve.
  if (!FindEdges(data, contacts.front(), path->begin).empty()) {
    result.is_incomplete = true;
    return result;
  }
  const auto guides = std::ranges::subrange(path + 1, references.end());
  // Without the number, the path can consist of several curves.
  const auto counts = ReadCurveCounts(data, path->begin);
  if (!counts) {
    result.is_incomplete = true;
    return result;
  }
  add(path->id, SketchRole::kPath);
  // Edges are no references to features.
  if (guides.size() != counts->guides) {
    result.is_incomplete = true;
    return result;
  }
  for (const auto& guide : guides) add(guide.id, SketchRole::kGuide);
  return result;
}

// Adds the guide curves or the centre line of a loft.
//
// @param last The reference to the last section.
void ReadLoftCurves(std::span<const uint8_t> data,
                    const std::vector<Reference>& references, std::size_t last,
                    const ReferencedFeatures& features, UsedSketches& result) {
  const auto contacts = FindContacts(data, references[last].begin);
  const auto counts = ReadCurveCounts(data, references[last].begin);
  if (!counts || counts->guides != contacts.size()) {
    result.is_incomplete = true;
    return;
  }
  if (counts->guides == 0 && counts->center_lines != 0) {
    const auto used =
        counts->center_lines == 1 && last + 2 == references.size()
            ? features.Find(references[last + 1].id, SketchRole::kCenterLine)
            : std::nullopt;
    if (used)
      result.sketches.push_back(*used);
    else
      result.is_incomplete = true;
    return;
  }
  for (std::size_t i = 0; i < contacts.size(); ++i) {
    const std::size_t end =
        i + 1 < contacts.size() ? contacts[i + 1] : data.size();
    const auto guide =
        std::ranges::find_if(references, [&](const Reference& reference) {
          return reference.begin > contacts[i] && reference.begin < end;
        });
    const auto used = guide != references.end()
                          ? features.Find(guide->id, SketchRole::kGuide)
                          : std::nullopt;
    if (used)
      result.sketches.push_back(*used);
    else
      result.is_incomplete = true;
  }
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
  ReadLoftCurves(data, references, sections->count - 1, features, result);
  return result;
}

// Skips what can be stored between the sketches of a hole.
std::size_t SkipPartsOfHole(const std::vector<Feature>& features,
                            const std::vector<FeaturePlace>& places,
                            std::size_t position, std::size_t max_threads) {
  for (; position < places.size(); ++position) {
    const std::string_view name =
        features[places[position].feature_index].class_name;
    if (name == "moAlignGroup_c") continue;
    if (!name.ends_with("CosmeticThread_c") || max_threads == 0) break;
    --max_threads;
  }
  return position;
}

}  // namespace

bool UsesSketches(std::string_view class_name) {
  constexpr std::array<std::string_view, 17> kNames{"moExtrusion_c",
                                                    "moExtruThin_c",
                                                    "moBoss_c",
                                                    "moBossThin_c",
                                                    "moCut_c",
                                                    "moCutThin_c",
                                                    "moICE_c",
                                                    "moRevolution_c",
                                                    "moRevolutionThin_c",
                                                    "moRevCut_c",
                                                    "moRib_c",
                                                    "moSMBaseFlange_c",
                                                    "moHelix_c",
                                                    kWizardHoleClass,
                                                    kSimpleHoleClass,
                                                    kSketchedBendClass,
                                                    "moSMMiteredFlange_c"};
  return std::ranges::find(kNames, class_name) != kNames.end() ||
         IsSweep(class_name) || IsLoft(class_name);
}

std::optional<std::size_t> FindPathEdge(std::span<const uint8_t> feature) {
  const auto contacts = FindContacts(feature, 0);
  if (contacts.size() != 1) return std::nullopt;
  const std::size_t begin = contacts.front();
  if (!FindReferences(feature, begin).empty()) return std::nullopt;
  const auto edges = FindEdges(feature, begin, feature.size());
  if (edges.size() != 1) return std::nullopt;
  return edges.front();
}

UsedSketches ReadUsedSketches(std::span<const uint8_t> data,
                              const std::vector<Feature>& features,
                              const std::vector<FeaturePlace>& places,
                              std::size_t position, FeatureNumbers& numbers) {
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
        numbers.Find(*input->number, place.begin, &FeaturePlace::can_be_sketch,
                     FindSketchInFront(features, places, position));
    if (!index) return unknown;
    return {
        {used(feature.class_name == kSketchedBendClass ? SketchRole::kBendLines
                                                       : SketchRole::kProfile,
              *index)}};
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
  constexpr std::size_t kSketches = 2;
  if (input->count < kSketches) return unknown;
  const std::size_t threads = input->count - kSketches;
  const auto second =
      sketch_at(SkipPartsOfHole(features, places, position + 2, threads));
  if (!second) return unknown;
  return {{used(SketchRole::kPosition, *first),
           used(SketchRole::kProfile, *second)}};
}

}  // namespace openswfeat::internal
