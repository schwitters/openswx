// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "class_proof.h"

#include <algorithm>
#include <array>
#include <optional>
#include <set>

#include "extrusion_stream.h"
#include "revolution_stream.h"
#include "sketch_stream.h"
#include "thread_stream.h"

// Only features with a sketch have lists of points and lines. Only extrusions
// and revolutions have ends, each their own kind.
//
// Threads and sketches can be stored inside the feature in front of them. Its
// ends then follow them. The ends thus only belong to the last feature if the
// one in front has its own ends or cannot have any. The data of a thread are
// directly in its own feature.
//
// The geometry of a sketch for positions can follow an alignment group, which
// is directly behind the empty sketch. No other group has geometry.
//
// The tree of a part begins with folders and an origin that are only there
// once. No later feature has their classes. Only a form tool brings its own
// tree with it. The folders with the defaults of all sheets and flat patterns
// are also only there once.

namespace openswfeat::internal {
namespace {

using IsClass = bool (*)(std::string_view);

bool HasGeometry(std::string_view name) {
  constexpr std::array<std::string_view, 5> kNames{
      "moAlignGroup_c", "moOneBend_c", "moSketchBend_c", "moSketchBlockDef_c",
      "moSketchBlockInst_c"};
  return name.ends_with("ProfileFeature_c") ||
         std::ranges::find(kNames, name) != kNames.end();
}

// Also those of which it is only likely.
bool HasExtrusionEnds(std::string_view name) {
  constexpr std::array<std::string_view, 7> kNames{
      "moBoss_c", "moBossThin_c", "moCut_c",     "moCutThin_c",
      "moICE_c",  "moRib_c",      "moSketchHole"};
  return name.find("Extru") != std::string_view::npos ||
         std::ranges::find(kNames, name) != kNames.end();
}
bool HasRevolutionEnds(std::string_view name) {
  return name.starts_with("moRev");
}

// Whether a feature can have ends behind the features inside of it.
bool HasSomeEnds(std::string_view name) {
  return HasExtrusionEnds(name) || HasRevolutionEnds(name) ||
         name == "moHoleWzd_c";
}
bool CanBeInside(std::string_view name) {
  return name.ends_with("ProfileFeature_c") ||
         name.ends_with("CosmeticThread_c") || name == "moAlignGroup_c";
}

// Whether a part can have several features of a class.
bool IsRepeatable(std::string_view name) {
  constexpr std::array<std::string_view, 15> kNames{"moFavoriteFolder_c",
                                                    "moHistoryFolder_c",
                                                    "moSelectionSetFolder_c",
                                                    "moSensorFolder_c",
                                                    "moDocsFolder_c",
                                                    "moDetailCabinet_c",
                                                    "moInkMarkupFolder_c",
                                                    "moSolidBodyFolder_c",
                                                    "moSurfaceBodyFolder_c",
                                                    "moCommentsFolder_c",
                                                    "moEqnFolder_c",
                                                    "moMaterialFolder_c",
                                                    "moOriginProfileFeature_c",
                                                    "moTemplateFlatPattern_c",
                                                    "moTemplateSheetMetal_c"};
  return std::ranges::find(kNames, name) == kNames.end();
}

bool IsAlignGroup(std::string_view name) { return name == "moAlignGroup_c"; }
bool IsNoAlignGroup(std::string_view name) { return !IsAlignGroup(name); }

bool IsOpen(const FeatureClasses& feature) { return feature.names.size() > 1; }

// Whether some of the classes that are left can be excluded.
bool Separates(IsClass is_class, const FeatureClasses& feature) {
  return IsOpen(feature) && std::ranges::any_of(feature.names, is_class) &&
         !std::ranges::all_of(feature.names, is_class);
}

class ClassProof {
 public:
  ClassProof(std::span<const uint8_t> data, const StreamClasses& stream_classes,
             const std::vector<FeatureClasses>& features)
      : data_(data),
        features_(features),
        has_one_tree_(!CanHaveFormTool(stream_classes)),
        extrusions_(FindOwners(FindExtrusionEnds(data, stream_classes))),
        revolutions_(FindOwners(FindRevolutionEnds(data, stream_classes))) {}

  /// @return What tells the class of the feature, if its contents do.
  [[nodiscard]] std::vector<IsClass> Prove(std::size_t index) const {
    std::vector<IsClass> result;
    if (has_one_tree_ && Separates(IsRepeatable, features_[index]))
      result.push_back(IsRepeatable);
    if (Separates(HasGeometry, features_[index]) && ContainsGeometry(index))
      result.push_back(HasGeometry);
    if (Separates(IsNoAlignGroup, features_[index]) &&
        ContainsGeometry(index) && !CanFollowEmptySketch(index))
      result.push_back(IsNoAlignGroup);
    if (Separates(IsThreadClass, features_[index]) && ContainsThread(index))
      result.push_back(IsThreadClass);
    if (extrusions_.contains(index) && OwnsEnds(index))
      result.push_back(HasExtrusionEnds);
    if (revolutions_.contains(index) && OwnsEnds(index))
      result.push_back(HasRevolutionEnds);
    return result;
  }

 private:
  static bool CanHaveFormTool(const StreamClasses& classes) {
    static constexpr std::string_view kFormTool = "moFormToolInstance_c";
    const auto declares = [](const std::vector<ClassDeclaration>& all) {
      return std::ranges::find(all, kFormTool, &ClassDeclaration::name) !=
             all.end();
    };
    return declares(classes.declarations) ||
           declares(classes.earlier_declarations);
  }
  // Finds the last feature in front of each position.
  [[nodiscard]] std::set<std::size_t> FindOwners(
      const std::vector<std::size_t>& positions) const {
    std::set<std::size_t> result;
    for (const std::size_t position : positions) {
      const auto next = std::ranges::upper_bound(features_, position, {},
                                                 &FeatureClasses::begin);
      if (next != features_.begin())
        result.insert(static_cast<std::size_t>(next - features_.begin()) - 1);
    }
    return result;
  }
  [[nodiscard]] std::size_t FindEnd(std::size_t index) const {
    return index + 1 < features_.size() ? features_[index + 1].begin
                                        : data_.size();
  }
  [[nodiscard]] bool ContainsThread(std::size_t index) const {
    return ReadThread(data_, features_[index].begin, FindEnd(index))
        .has_value();
  }
  [[nodiscard]] bool ContainsGeometry(std::size_t index) const {
    const std::size_t end = FindEnd(index);
    // The geometry begins in the same way in both kinds of sketches.
    return ReadSketch(data_, features_[index].begin, end, SketchKind::kPlane)
        .has_geometry;
  }
  // Whether what is in front can be an empty sketch or an alignment group.
  [[nodiscard]] bool CanFollowEmptySketch(std::size_t index) const {
    if (index == 0) return true;
    const auto& names = features_[index - 1].names;
    if (names.empty() || std::ranges::any_of(names, IsAlignGroup)) return true;
    return std::ranges::any_of(names, HasGeometry) &&
           !ContainsGeometry(index - 1);
  }
  // Whether the ends behind a feature are not those of one in front of it.
  [[nodiscard]] bool OwnsEnds(std::size_t index) const {
    while (index > 0) {
      --index;
      if (extrusions_.contains(index) || revolutions_.contains(index))
        return true;
      const auto& names = features_[index].names;
      if (names.empty() || std::ranges::any_of(names, HasSomeEnds))
        return false;
      if (!std::ranges::all_of(names, CanBeInside)) return true;
    }
    return true;
  }

  std::span<const uint8_t> data_;
  const std::vector<FeatureClasses>& features_;
  bool has_one_tree_ = false;
  // The features directly in front of the ends.
  std::set<std::size_t> extrusions_, revolutions_;
};

}  // namespace

AllowedClasses ProveClasses(std::span<const uint8_t> data,
                            const StreamClasses& stream_classes,
                            const std::vector<FeatureClasses>& features) {
  AllowedClasses result;
  if (std::ranges::none_of(features, IsOpen)) return result;
  const ClassProof proof(data, stream_classes, features);
  for (std::size_t i = 0; i < features.size(); ++i) {
    const auto& feature = features[i];
    if (!IsOpen(feature)) continue;
    for (const IsClass is_class : proof.Prove(i)) {
      const auto known = result.try_emplace(
          feature.class_number, feature.names.begin(), feature.names.end());
      std::erase_if(known.first->second, [is_class](std::string_view name) {
        return !is_class(name);
      });
    }
  }
  std::erase_if(result, [&](const auto& entry) {
    const auto feature =
        std::ranges::find(features, entry.first, &FeatureClasses::class_number);
    return entry.second.empty() || entry.second.size() == feature->names.size();
  });
  return result;
}

}  // namespace openswfeat::internal
