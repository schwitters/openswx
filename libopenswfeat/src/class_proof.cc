// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "class_proof.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <optional>
#include <set>

#include "extrusion_stream.h"
#include "hole_stream.h"
#include "object_stream.h"
#include "point_curve_stream.h"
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
//
// The fields behind the name of a feature also tell its class:
//
//   u32 state, u32 flags, u32 number, u32 zero, text, u32 zero, object number,
//   u16 number of inputs, the inputs, u32 zero, u16 whether it is suppressed,
//   6 bytes, u32 number of the operation, u32 flags
//
// What is made from sketches has them as inputs, others have none. An input can
// be stored inside of the feature, and the other fields are behind it then. All
// features that change a body have a number of their own, which is greater than
// the one that the others share. Only some classes have the flag of sketches
// that are folded or unfolded, and threads always have one of their own. The
// flags in front differ between chamfers and fillets, and between bosses and
// cuts.
//
// The dimensions of a feature without inputs are directly behind it, unless it
// is a part of another feature. The sizes of a fillet are radii, and bodies of
// sheet metal always have dimensions.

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

template <std::size_t kSize>
bool Contains(const std::array<std::string_view, kSize>& names,
              std::string_view name) {
  return std::ranges::find(names, name) != names.end();
}

// Whether a class has at least one input in every file.
bool AlwaysHasInputs(std::string_view name) {
  static constexpr std::array<std::string_view, 24> kNames{
      "moBoss_c",         "moBossThin_c",
      "moCut_c",          "moCutThin_c",
      "moEdgeFlange_c",   "moExtruThin_c",
      "moExtrusion_c",    "moFlatPattern_c",
      "moFlattenBends_c", "moHoleWzd_c",
      "moICE_c",          "moLibraryFeature_c",
      "moMirrorStock_c",  "moProcessBends_c",
      "moRevCut_c",       "moRevolutionThin_c",
      "moRevolution_c",   "moSM3dBend_c",
      "moSMBaseFlange_c", "moSMMiteredFlange_c",
      "moSketchHole",     "moStock_c",
      "moSweep_c",        "moTemplateFlatPattern_c"};
  return Contains(kNames, name);
}
bool CanHaveNoInputs(std::string_view name) { return !AlwaysHasInputs(name); }

// Whether a class can have inputs. Those that never have any are listed.
bool CanHaveInputs(std::string_view name) {
  static constexpr std::array<std::string_view, 15> kNames{
      "Fillet_c",
      "mo3DProfileFeature_c",
      "moAlignGroup_c",
      "moCornerFeat_c",
      "moCosmeticThread_c",
      "moFeatSolidBodyFolder_c",
      "moFeatSurfaceBodyFolder_c",
      "moFtrFolder_c",
      "moOneBend_c",
      "moRefAxisFtrFolder_c",
      "moRefPlaneFtrFolder_c",
      "moSheetMetal_c",
      "moSketchBend_c",
      "moTemplateSheetMetal_c",
      "moUiBend_c"};
  return !Contains(kNames, name);
}

// The sketch with the positions of a hole is another input than its profile.
bool CanHaveOneInput(std::string_view name) {
  return CanHaveInputs(name) && name != "moHoleWzd_c";
}

// Whether the names of the dimensions of a hole can follow.
bool CanHaveHoleNames(std::string_view name) {
  return name == "moHoleWzd_c" || CanBeInside(name);
}

// Whether a class can have the number that is no operation. Those that always
// change or make a body are listed.
bool CanBeNoOperation(std::string_view name) {
  static constexpr std::array<std::string_view, 26> kNames{
      "Chamfer_c",          "Fillet_c",
      "moBaseBody_c",       "moBossThin_c",
      "moBoss_c",           "moBreakCornerFeat_c",
      "moCirPattern_c",     "moCornerFeat_c",
      "moCutThin_c",        "moCut_c",
      "moExtruThin_c",      "moExtrusion_c",
      "moFold_c",           "moICE_c",
      "moLPattern_c",       "moLibraryFeature_c",
      "moMirrorPattern_c",  "moMoveCopyBody_c",
      "moRefSurface_c",     "moRevCut_c",
      "moRevolutionThin_c", "moRevolution_c",
      "moSMBaseFlange_c",   "moSketchPattern_c",
      "moSweep_c",          "moUnFold_c"};
  return !Contains(kNames, name);
}

// The end of a folder never has the class of its begin if that is a special
// one.
bool CanBeFolderEnd(std::string_view name) {
  static constexpr std::array<std::string_view, 4> kNames{
      "moBrokenDerivedPartFolder_c", "moFtrFolder_c", "moNotesAreaFtrFolder_c",
      "moPosGroupFolder_c"};
  return Contains(kNames, name);
}

// Whether a class can be without the flag of folded sketches.
bool CanLackFoldFlag(std::string_view name) {
  return name != "moFoldUpDownSketchFolder_c";
}
bool CanHaveFoldFlag(std::string_view name) {
  static constexpr std::array<std::string_view, 4> kNames{
      "moOneBend_c", "moSheetMetal_c", "moSketchBend_c", "moUiBend_c"};
  return !Contains(kNames, name);
}

bool IsNoThread(std::string_view name) { return name != "moCosmeticThread_c"; }

// The flags directly behind the name.
namespace state_flags {
constexpr uint32_t kEdge = 0x1, kBoss = 0x40, kCut = 0x8e, kBossOrCut = 0x1ff;
constexpr uint32_t kHigh = 0x80000000;
// The only values of a moICE_c, which can be both.
constexpr uint32_t kNewBoss = 0x140, kNewCut = 0x1ca;
}  // namespace state_flags

bool CanHaveEdgeFlag(std::string_view name) {
  static constexpr std::array<std::string_view, 14> kNames{
      "Fillet_c",           "moBaseBody_c",
      "moBoss_c",           "moCirPattern_c",
      "moCosmeticThread_c", "moCut_c",
      "moExtrusion_c",      "moICE_c",
      "moLPattern_c",       "moLibraryFeature_c",
      "moProfileFeature_c", "moRefSurface_c",
      "moRevCut_c",         "moRevolution_c"};
  return !Contains(kNames, name);
}
bool CanLackEdgeFlag(std::string_view name) { return name != "Chamfer_c"; }
bool CanHaveCutFlags(std::string_view name) {
  return name != "moBoss_c" && name != "moExtrusion_c";
}
bool CanHaveBossFlag(std::string_view name) { return name != "moCut_c"; }
bool IsNoIce(std::string_view name) { return name != "moICE_c"; }
bool CanHaveHighFlag(std::string_view name) { return name != "moBaseBody_c"; }

// Whether a class can have several inputs, all stored elsewhere, but no ends.
bool CanHaveOnlyInputs(std::string_view name) {
  static constexpr std::array<std::string_view, 6> kNames{
      "moBoss_c", "moCut_c",    "moExtrusion_c",
      "moICE_c",  "moRevCut_c", "moRevolution_c"};
  return !Contains(kNames, name);
}

bool CanLackDimensions(std::string_view name) {
  return name != "moSheetMetal_c";
}
// Whether a class can have dimensions, but no radius.
bool CanLackRadius(std::string_view name) { return name != "Fillet_c"; }
// Whether a class can have a radius. Those that are never a part of another
// feature and never have one are listed.
bool CanHaveRadius(std::string_view name) {
  static constexpr std::array<std::string_view, 6> kNames{
      "Chamfer_c",    "moCirPattern_c",    "moFold_c",
      "moLPattern_c", "moSketchPattern_c", "moUnFold_c"};
  return !Contains(kNames, name);
}
// Whether a class can have a number as a dimension.
bool CanHaveCount(std::string_view name) {
  return name != "Chamfer_c" && name != "Fillet_c";
}
// Whether a class can have a distance as a dimension.
bool CanHaveDistance(std::string_view name) {
  return name != "moMirrorSolid_c" && name != "moPLine_c";
}
// Whether features of a class are never stored inside of others.
bool IsNeverInside(std::string_view name) {
  static constexpr std::array<std::string_view, 10> kNames{
      "Chamfer_c",         "Fillet_c",     "moCirPattern_c",  "moCornerFeat_c",
      "moFold_c",          "moLPattern_c", "moMirrorSolid_c", "moPLine_c",
      "moSketchPattern_c", "moUnFold_c"};
  return Contains(kNames, name);
}

// What the fields behind the name of a feature tell.
struct Header {
  struct Operation {
    uint32_t number = 0;
    uint32_t flags = 0;
  };
  uint32_t state_flags = 0;
  uint32_t inputs = 0;
  /// Nothing if an input is stored inside or if the fields are not as expected.
  std::optional<Operation> operation;
};

// Which kinds of dimensions are directly behind a feature.
struct DimensionKinds {
  bool has_any = false;
  bool has_radius = false;
  bool has_count = false;
  bool has_distance = false;
  /// Whether there is one that can be a radius, but that is not certain.
  bool can_have_radius = false;
};

// What the flags directly behind the name tell.
std::vector<IsClass> ProveByStateFlags(uint32_t flags) {
  using namespace state_flags;  // NOLINT: only the names of the flags
  std::vector<IsClass> result{(flags & kEdge) != 0 ? CanHaveEdgeFlag
                                                   : CanLackEdgeFlag};
  const uint32_t kind = flags & kBossOrCut;
  if ((kind & kCut) != 0)
    result.push_back(CanHaveCutFlags);
  else if ((kind & kBoss) != 0)
    result.push_back(CanHaveBossFlag);
  if (kind != kNewBoss && kind != kNewCut) result.push_back(IsNoIce);
  if ((flags & kHigh) != 0) result.push_back(CanHaveHighFlag);
  return result;
}

// @return Nothing if the inputs cannot be read.
std::optional<Header> ReadHeader(std::span<const uint8_t> data,
                                 std::size_t name_text) {
  constexpr std::size_t kState = 4, kFieldsBehindFlags = 8, kZeros = 4,
                        kUnknown = 6;
  constexpr uint32_t kMaxInputs = 1000;
  Cursor in(data, name_text);
  static_cast<void>(in.Text());
  in.Skip(kState);
  const uint32_t state_flags = in.U32();
  in.Skip(kFieldsBehindFlags);
  const auto inputs = ReadInputCount(in);
  if (!inputs || *inputs > kMaxInputs) return std::nullopt;
  Header result{.state_flags = state_flags, .inputs = *inputs, .operation = {}};
  for (uint32_t i = 0; i < *inputs; ++i)
    if (!ReadStoredNumber(in)) return result;
  in.Zeros(kZeros);
  const bool is_flag = in.U16() <= 1;
  in.Skip(kUnknown);
  Header::Operation operation;
  operation.number = in.U32();
  operation.flags = in.U32();
  if (in.ok() && is_flag) result.operation = operation;
  return result;
}

bool IsAlignGroup(std::string_view name) { return name == "moAlignGroup_c"; }
bool IsNoAlignGroup(std::string_view name) { return !IsAlignGroup(name); }

bool IsPointCurve(std::string_view name) { return name == "moCurveInFile_c"; }

bool IsOpen(const FeatureClasses& feature) { return feature.names.size() > 1; }

// Whether some of the classes that are left can be excluded.
bool Separates(IsClass is_class, const FeatureClasses& feature) {
  return IsOpen(feature) && std::ranges::any_of(feature.names, is_class) &&
         !std::ranges::all_of(feature.names, is_class);
}

class ClassProof {
 public:
  ClassProof(std::span<const uint8_t> data, const StreamClasses& stream_classes,
             const std::vector<KnownObject>& objects,
             const std::vector<FeatureClasses>& features)
      : data_(data),
        stream_classes_(stream_classes),
        features_(features),
        has_one_tree_(!CanHaveFormTool(stream_classes)),
        extrusions_(FindOwners(FindExtrusionEnds(data, stream_classes))),
        revolutions_(FindOwners(FindRevolutionEnds(data, stream_classes))) {
    for (const auto& object : objects)
      if (object.kind == ObjectKind::kDimension) dimensions_.push_back(object);
    std::ranges::sort(dimensions_, {}, &KnownObject::begin);
  }

  /// @return What tells the class of the feature, if its contents do.
  [[nodiscard]] std::vector<IsClass> Prove(std::size_t index) const {
    std::vector<IsClass> result;
    if (has_one_tree_ && Separates(IsRepeatable, features_[index]))
      result.push_back(IsRepeatable);
    if (features_[index].is_folder_end &&
        Separates(CanBeFolderEnd, features_[index]))
      result.push_back(CanBeFolderEnd);
    for (const IsClass is_class : ProveByHeader(index))
      if (Separates(is_class, features_[index])) result.push_back(is_class);
    if (Separates(HasGeometry, features_[index]) && ContainsGeometry(index))
      result.push_back(HasGeometry);
    if (Separates(IsNoAlignGroup, features_[index]) &&
        ContainsGeometry(index) && !CanFollowEmptySketch(index))
      result.push_back(IsNoAlignGroup);
    if (Separates(IsThreadClass, features_[index]) && ContainsThread(index))
      result.push_back(IsThreadClass);
    if (Separates(IsPointCurve, features_[index]) &&
        ReadPointCurve(data_, features_[index].begin, FindEnd(index)))
      result.push_back(IsPointCurve);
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
  [[nodiscard]] std::vector<IsClass> ProveByHeader(std::size_t index) const {
    constexpr uint32_t kNoOperation = 101, kFoldFlag = 0x200;
    constexpr uint32_t kThreadFlag = 0x100;
    const auto& feature = features_[index];
    if (!IsOpen(feature) || !feature.name_text) return {};
    const auto header = ReadHeader(data_, *feature.name_text);
    if (!header) return {};
    auto result = ProveByStateFlags(header->state_flags);
    if (header->inputs == 0) {
      std::ranges::copy(ProveByDimensions(index), std::back_inserter(result));
      result.push_back(CanHaveNoInputs);
    } else {
      result.push_back(header->inputs == 1 ? CanHaveOneInput : CanHaveInputs);
      if (HasHoleNames(data_, *feature.name_text, FindEndWithParts(index)))
        result.push_back(CanHaveHoleNames);
    }
    if (const auto& operation = header->operation) {
      if (operation->number == kNoOperation) result.push_back(CanBeNoOperation);
      result.push_back((operation->flags & kFoldFlag) != 0 ? CanHaveFoldFlag
                                                           : CanLackFoldFlag);
      if ((operation->flags & kThreadFlag) == 0) result.push_back(IsNoThread);
      if (header->inputs > 1 && !extrusions_.contains(index) &&
          !revolutions_.contains(index))
        result.push_back(CanHaveOnlyInputs);
    }
    return result;
  }
  // The same as FindEnd(), but behind everything that can be a part of it.
  [[nodiscard]] std::size_t FindEndWithParts(std::size_t index) const {
    const auto is_part = [](const FeatureClasses& feature) {
      return !feature.names.empty() &&
             std::ranges::all_of(feature.names, CanBeInside);
    };
    while (index + 1 < features_.size() && is_part(features_[index + 1]))
      ++index;
    return FindEnd(index);
  }
  // Only for features without inputs.
  [[nodiscard]] std::vector<IsClass> ProveByDimensions(
      std::size_t index) const {
    const auto kinds = FindDimensions(index);
    if (!kinds.has_any) return {CanLackDimensions};
    std::vector<IsClass> result;
    if (!std::ranges::all_of(features_[index].names, IsNeverInside))
      return result;
    if (kinds.has_radius) result.push_back(CanHaveRadius);
    if (kinds.has_distance) result.push_back(CanHaveDistance);
    if (kinds.has_count) result.push_back(CanHaveCount);
    if (!kinds.can_have_radius) result.push_back(CanLackRadius);
    return result;
  }
  [[nodiscard]] DimensionKinds FindDimensions(std::size_t index) const {
    const auto is_radius = [](std::string_view name) {
      return name == "ThreeDRadiusDim_c" || name == "moRevolvedRadiusDim_c" ||
             name == "ThreeDRadialOrDiameterDim_c";
    };
    DimensionKinds result;
    for (auto next = std::ranges::lower_bound(
             dimensions_, features_[index].begin, {}, &KnownObject::begin);
         next != dimensions_.end() && next->begin < FindEnd(index); ++next) {
      const auto names = PossibleClasses(stream_classes_, *next);
      result.has_any = true;
      if (names.empty() || std::ranges::any_of(names, is_radius))
        result.can_have_radius = true;
      if (names.size() != 1) continue;
      result.has_radius |= *names.begin() == "ThreeDRadiusDim_c";
      result.has_distance |= *names.begin() == "ParallelPlaneDistanceDim_c";
      result.has_count |= *names.begin() == "moNumberDim_c";
    }
    return result;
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
  const StreamClasses& stream_classes_;
  const std::vector<FeatureClasses>& features_;
  bool has_one_tree_ = false;
  // In the order of the stream.
  std::vector<KnownObject> dimensions_;
  // The features directly in front of the ends.
  std::set<std::size_t> extrusions_, revolutions_;
};

}  // namespace

AllowedClasses ProveClasses(std::span<const uint8_t> data,
                            const StreamClasses& stream_classes,
                            const std::vector<KnownObject>& objects,
                            const std::vector<FeatureClasses>& features) {
  AllowedClasses result;
  if (std::ranges::none_of(features, IsOpen)) return result;
  const ClassProof proof(data, stream_classes, objects, features);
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
