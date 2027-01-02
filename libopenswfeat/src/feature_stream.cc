// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "feature_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "affected_component_stream.h"
#include "body_operation_stream.h"
#include "body_stream.h"
#include "class_numbers.h"
#include "class_proof.h"
#include "closed_corner_stream.h"
#include "component_pattern_stream.h"
#include "component_stream.h"
#include "contour_stream.h"
#include "corner_break_stream.h"
#include "dimension_stream.h"
#include "edge_stream.h"
#include "equation_stream.h"
#include "extrusion_stream.h"
#include "face_reader.h"
#include "feature_numbers.h"
#include "fillet_stream.h"
#include "form_tool_stream.h"
#include "helix_stream.h"
#include "hole_stream.h"
#include "object_search.h"
#include "object_stream.h"
#include "parent_stream.h"
#include "pattern_settings_stream.h"
#include "pattern_stream.h"
#include "point_curve_stream.h"
#include "reference_geometry_stream.h"
#include "revolution_stream.h"
#include "rip_stream.h"
#include "scale_stream.h"
#include "sheet_metal_stream.h"
#include "shell_stream.h"
#include "simple_hole.h"
#include "sketch_block_stream.h"
#include "sketch_relation_stream.h"
#include "sketch_stream.h"
#include "sketch_use.h"
#include "sweep_stream.h"
#include "thread_copies.h"
#include "thread_stream.h"
#include "wrap_stream.h"

// The bodies of most objects are not understood, so the stream cannot be read
// from front to back. The features are found by the object that holds the name:
// it follows the start of the feature directly. Parameters are found in the
// same way.

namespace openswfeat::internal {
namespace {

constexpr std::string_view kHoleClass = "moHoleWzd_c";
constexpr std::string_view kSimpleHoleClass = "moSketchHole";
constexpr std::string_view kCombineClass = "moCombineBodies_c";
constexpr std::string_view kMoveCopyClass = "moMoveCopyBody_c";
constexpr std::string_view kDeleteBodyClass = "moDeleteBody_c";
constexpr std::string_view kInsertedPartClass = "moStock_c";
constexpr std::string_view kShellClass = "moShell_c";
constexpr std::string_view kScaleClass = "moScale_c";
constexpr std::string_view kHelixClass = "moHelix_c";
constexpr std::string_view kPointCurveClass = "moCurveInFile_c";
constexpr std::string_view kMiteredFlangeClass = "moSMMiteredFlange_c";
constexpr std::string_view kRipClass = "moRip_c";
constexpr std::string_view kCornerBreakClass = "moBreakCornerFeat_c";
constexpr std::string_view kCrossBreakClass = "moCrossBreak_c";
constexpr std::string_view kWrapClass = "moEmboss_c";
constexpr std::string_view kFormToolClass = "moFormToolInstance_c";
constexpr std::string_view kSketchPatternClass = "moSketchPattern_c";
constexpr std::string_view kFlatPatternClass = "moFlatPattern_c";
constexpr std::string_view kSketchClass = "moProfileFeature_c";
constexpr std::string_view kSpatialSketchClass = "mo3DProfileFeature_c";
constexpr std::size_t kFlagsSize = 4;     // of a feature, not interpreted
constexpr std::size_t kReservedSize = 4;  // in front of the text of a feature

struct Node {
  KnownObject object;
  Feature feature;
};

struct StoredFeature {
  std::size_t begin = 0;
  std::size_t feature_index = 0;  // in the result
  std::size_t name_text = 0;
};

// Whether such features can be between a hole and its other parts.
bool IsStoredInHole(std::string_view class_name) {
  return class_name == kSketchClass || class_name == kSpatialSketchClass ||
         class_name == "moAlignGroup_c" ||
         class_name.ends_with("CosmeticThread_c");
}

struct NamedObjects {
  std::vector<Node> features;
  std::vector<Parameter> parameters;
};

// The number of the class of the objects that hold a name. The class itself is
// declared in another stream. There are always folders at the start.
std::optional<uint32_t> FindNameTag(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations) {
  std::map<uint32_t, uint32_t> uses;
  for (const auto& declaration : declarations)
    if (declaration.name.ends_with("Folder_c") &&
        HasTextAt(data, declaration.end + kTagSize)) {
      const uint32_t tag = U16At(data, declaration.end);
      if ((tag & kClassFlag) != 0 && tag != kNewClass) ++uses[tag];
    }
  const auto most = std::max_element(
      uses.begin(), uses.end(),
      [](const auto& a, auto& b) { return a.second < b.second; });
  if (most == uses.end()) return {};
  return most->first;
}

// Reads the flag that follows the text and the inputs of a feature.
Suppression ReadSuppression(Cursor in) {
  constexpr uint32_t kMaxInputs = 64;
  constexpr std::size_t kZeros = 4;
  const auto inputs = ReadInputCount(in);
  if (!inputs || *inputs > kMaxInputs) return Suppression::kUnknown;
  // An input that is stored here and not elsewhere has an unknown size.
  for (uint32_t i = 0; i < *inputs; ++i)
    if (!ReadStoredNumber(in)) return Suppression::kUnknown;
  in.Zeros(kZeros);
  const uint32_t flag = in.U16();
  if (!in.ok() || flag > 1) return Suppression::kUnknown;
  return flag == 1 ? Suppression::kSuppressed : Suppression::kActive;
}

struct InputsInside {
  std::size_t begin = 0;  // of the first one
  std::size_t count = 0;  // at most
};

// Finds the inputs of a feature that are stored inside of it. The size of each
// is unknown, so that those behind the first one can also be stored elsewhere.
//
// @param name_text Where the text with the name of the feature is.
std::optional<InputsInside> FindInputsInside(std::span<const uint8_t> data,
                                             std::size_t name_text) {
  constexpr std::size_t kStateSize = 4, kIdSize = 4;
  Cursor in(data, name_text);
  static_cast<void>(in.Text());
  in.Skip(kStateSize + kFlagsSize + kIdSize + kReservedSize);
  const auto inputs = ReadInputCount(in);
  if (!inputs) return {};
  for (uint32_t i = 0; i < *inputs; ++i) {
    const std::size_t begin = in.at();
    if (!ReadStoredNumber(in)) return InputsInside{begin, *inputs - i};
  }
  return {};
}

bool HasInputAt(std::span<const uint8_t> data, std::size_t name_text,
                std::size_t at) {
  const auto inside = FindInputsInside(data, name_text);
  return inside && inside->begin == at;
}

// Reads the feature that has its name at `name_at`.
std::optional<Node> ReadNode(std::span<const uint8_t> data,
                             const TagFinder& tags, std::size_t name_at) {
  constexpr uint32_t kMaxId = 100'000'000;
  constexpr uint32_t kRolledBack = 1;
  constexpr uint32_t kMaxState = 0xff;  // the other bits are not known
  const auto object = tags.EndingAt(name_at);
  if (!object) return {};
  Node node;
  node.object = *object;
  Cursor in(data, name_at + kTagSize);
  auto& feature = node.feature;
  feature.name = in.Text();
  const uint32_t state = in.U32();
  in.Skip(kFlagsSize);
  feature.id = FeatureId{in.U32()};
  if (!in.ok() || state > kMaxState || feature.id.value > kMaxId) return {};
  node.object.kind = ObjectKind::kFeature;
  node.object.name_object = name_at;
  node.object.end = in.at();
  feature.rolled_back = (state & kRolledBack) != 0;
  feature.is_folder_end = feature.name.ends_with("___EndTag___");
  feature.source_offset = name_at + kTagSize;
  in.Skip(kReservedSize);
  feature.suppression = ReadSuppression(in);
  if (feature.suppression != Suppression::kUnknown)
    feature.suppression_source = SuppressionSource::kConfiguration;
  return node;
}

NamedObjects FindNamedObjects(std::span<const uint8_t> data,
                              const TagFinder& tags, uint32_t name_tag) {
  NamedObjects result;
  for (std::size_t at = kTagSize; at + kTagSize <= data.size(); ++at) {
    if (U16At(data, at) != name_tag || !HasTextAt(data, at + kTagSize))
      continue;
    if (auto node = ReadNode(data, tags, at))
      result.features.push_back(std::move(*node));
    else if (auto parameter = ReadParameter(data, tags, at))
      result.parameters.push_back(std::move(*parameter));
  }
  return result;
}

// Also sets the kinds of the declarations.
std::vector<KnownObject> CollectObjects(
    const NamedObjects& named, std::vector<ClassDeclaration>& declarations) {
  std::vector<KnownObject> result;
  for (auto& declaration : declarations)
    if (IsDimensionClass(declaration.name))
      declaration.kind = ObjectKind::kDimension;
  const auto add = [&](const KnownObject& object) {
    if (object.class_number == 0)
      declarations[object.declaration].kind = object.kind;
    result.push_back(object);
  };
  for (const auto& node : named.features) add(node.object);
  for (const auto& parameter : named.parameters) {
    if (parameter.dimension) add(*parameter.dimension);
    add(parameter.object);
  }
  return result;
}

void SetClass(Node& node, const std::vector<std::string_view>& names) {
  if (names.size() == 1)
    node.feature.class_name = names.front();
  else
    node.feature.possible_classes.assign(names.begin(), names.end());
}

bool IsExtrusionClass(std::string_view name) {
  constexpr std::array<std::string_view, 7> kNames{
      "moExtrusion_c", "moExtruThin_c", "moBoss_c", "moBossThin_c",
      "moCut_c",       "moCutThin_c",   "moICE_c"};
  return std::find(kNames.begin(), kNames.end(), name) != kNames.end();
}

bool IsRevolutionClass(std::string_view name) {
  return name == "moRevolution_c" || name == "moRevolutionThin_c" ||
         name == "moRevCut_c";
}

// Those of wizard holes belong to the sketches inside.
bool HasNoDimensions(std::string_view class_name) {
  constexpr std::array<std::string_view, 6> kClasses{
      "moAlignGroup_c",  "moDesignTableFeature_c",
      "moFlatPattern_c", "moHoleWzd_c",
      "moRefAxis_c",     "moTemplateFlatPattern_c"};
  return std::ranges::find(kClasses, class_name) != kClasses.end();
}

DimensionOwner ToOwner(const Node& node, std::size_t feature_index) {
  const auto& feature = node.feature;
  DimensionOwner owner;
  owner.begin = node.object.begin;
  owner.id = feature.id;
  owner.feature_index = feature_index;
  owner.is_folder =
      feature.is_folder_end || feature.class_name.ends_with("Folder_c");
  owner.is_sketch = feature.class_name == kSketchClass ||
                    feature.class_name == kSpatialSketchClass;
  owner.is_shell = feature.class_name == kShellClass;
  owner.is_revolution = IsRevolutionClass(feature.class_name);
  owner.is_mitered_flange = feature.class_name == kMiteredFlangeClass;
  owner.is_thread = IsThreadClass(feature.class_name);
  owner.is_component_pattern = RepeatsComponents(feature.class_name);
  owner.has_no_dimensions = HasNoDimensions(feature.class_name);
  return owner;
}

// Marks the features with ends directly behind them.
void MarkEnds(std::span<const uint8_t> data, const StreamClasses& classes,
              std::vector<DimensionOwner>& owners) {
  for (const auto& ends :
       {FindExtrusionEnds(data, classes), FindRevolutionEnds(data, classes)})
    for (const std::size_t position : ends) {
      const auto next = std::ranges::upper_bound(owners, position, {},
                                                 &DimensionOwner::begin);
      if (next != owners.begin()) std::prev(next)->has_ends = true;
    }
}

// Whether features of a class store their ends like an extrusion.
bool HasExtrusion(std::string_view name) {
  return IsExtrusionClass(name) || name == kSimpleHoleClass;
}

// Whether a feature can be stored inside the hole in front of it. Something
// that can be the next hole is never a part.
bool CanBePartOfHole(const Feature& feature) {
  const auto is_part = [](std::string_view name) {
    return name.ends_with("ProfileFeature_c") ||
           name.ends_with("CosmeticThread_c") || name == "moAlignGroup_c";
  };
  if (!feature.class_name.empty()) return is_part(feature.class_name);
  const auto& possible = feature.possible_classes;
  return std::any_of(possible.begin(), possible.end(), is_part) &&
         std::find(possible.begin(), possible.end(), kHoleClass) ==
             possible.end();
}

// @param is_owner Whether features of a class have the objects.
ObjectOwner ToObjectOwner(const Node& node, std::size_t feature_index,
                          bool (*is_owner)(std::string_view)) {
  const auto& feature = node.feature;
  const auto& possible = feature.possible_classes;
  ObjectOwner owner;
  owner.begin = node.object.begin;
  owner.feature_index = feature_index;
  owner.can_own =
      feature.class_name.empty()
          ? possible.empty() ||
                std::any_of(possible.begin(), possible.end(), is_owner)
          : is_owner(feature.class_name);
  owner.is_inside = feature.class_name.ends_with("CosmeticThread_c");
  return owner;
}

// Marks the sketches inside of simple holes. The end of the hole and its
// dimensions follow them.
//
// @param stored,ends,dimensions The same features in the order of the stream.
void MarkSketchesOfSimpleHoles(const std::vector<Feature>& features,
                               const std::vector<StoredFeature>& stored,
                               std::vector<ObjectOwner>& ends,
                               std::vector<DimensionOwner>& dimensions) {
  // A thread has dimensions of its own.
  const auto is_sketch = [](std::string_view name) {
    return name.ends_with("ProfileFeature_c") || name == "moAlignGroup_c";
  };
  std::optional<std::size_t> hole;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    if (features[index].class_name == kSimpleHoleClass) {
      hole = index;
    } else if (hole && is_sketch(features[index].class_name)) {
      ends[i].is_inside = true;
      dimensions[i].outer = hole;
    } else {
      hole.reset();
    }
  }
}

// Marks the sketches that are stored as an input of the feature in front of
// them. The other data of that feature follow them.
//
// @param stored,ends,dimensions The same features in the order of the stream.
void MarkSketchesInside(
    std::span<const uint8_t> data, const std::vector<Feature>& features,
    const std::vector<StoredFeature>& stored,
    std::initializer_list<std::vector<ObjectOwner>*> all_ends,
    std::vector<DimensionOwner>& dimensions) {
  for (std::size_t i = 1; i < stored.size(); ++i) {
    const auto& sketch = features[stored[i].feature_index];
    if (sketch.class_name != kSketchClass ||
        !HasInputAt(data, stored[i - 1].name_text, stored[i].begin))
      continue;
    for (auto* ends : all_ends) (*ends)[i].is_inside = true;
    dimensions[i].outer = stored[i - 1].feature_index;
  }
}

// A feature can only refer to features in front of it. Other numbers were not
// read correctly.
void RemoveUnknownReference(std::span<const Feature> known,
                            std::optional<LimitReference>& reference) {
  if (!reference || !reference->feature_id) return;
  for (auto& step : reference->face)
    if (const auto found =
            std::ranges::find(known, step.feature_id, &Feature::id);
        found != known.end())
      step.feature_index = static_cast<std::size_t>(found - known.begin());
  if (std::ranges::find(known, *reference->feature_id, &Feature::id) !=
      known.end())
    return;
  reference->feature_id.reset();
  reference->face.clear();
  if (!reference->point) reference.reset();
}

// Whether the line of a revolution can be in this feature.
bool CanHaveAxis(const Feature& feature) {
  const std::string_view name = feature.class_name;
  return name.empty() || name.ends_with("ProfileFeature_c") ||
         name == "moRefAxis_c";
}

void RemoveUnknownReferences(std::vector<Feature>& features,
                             std::size_t index) {
  auto& feature = features[index];
  const auto known = std::span(features).first(index);
  if (auto& extrusion = feature.extrusion)
    for (auto* reference :
         {&extrusion->end_reference, &extrusion->second_end_reference,
          &extrusion->start_reference})
      RemoveUnknownReference(known, *reference);
  if (feature.extrusion && feature.extrusion->direction)
    RemoveUnknownReference(known, feature.extrusion->direction->reference);
  if (auto& revolution = feature.revolution) {
    RemoveUnknownReference(known, revolution->end_reference);
    if (auto& axis = revolution->axis; axis && axis->feature_id) {
      const auto source =
          std::ranges::find(known, *axis->feature_id, &Feature::id);
      if (source == known.end() || !CanHaveAxis(*source))
        axis->feature_id.reset();
    }
  }
  if (feature.hole) RemoveUnknownReference(known, feature.hole->end_reference);
}

// Completes extrusions and revolutions with what is stored elsewhere. Simple
// holes are read as extrusions and get their own type here.
void Complete(Feature& feature) {
  // The class also tells whether there is a wall.
  const auto check_wall = [&](ThinWall& wall) {
    if (wall.type == WallType::kNone && feature.class_name.ends_with("Thin_c"))
      wall.type = WallType::kUnknown;
  };
  if (auto& extrusion = feature.extrusion) {
    check_wall(extrusion->wall);
    SetSizes(feature.dimensions, *extrusion);
  }
  if (auto& revolution = feature.revolution) {
    check_wall(revolution->wall);
    SetSizes(feature.dimensions, *revolution);
  }
  if (feature.class_name == kSimpleHoleClass) {
    feature.simple_hole =
        feature.extrusion ? ToSimpleHole(*feature.extrusion, feature.dimensions)
                          : SimpleHole{};
    feature.extrusion.reset();
  }
}

// The holes whose specification is known, by the index of their feature.
using HoleSpecifications = std::map<std::size_t, HoleSpecification>;

// Reads the ends of the holes of the hole wizard. A feature can be stored
// several times.
//
// @param stored The features in the order of the stream.
HoleSpecifications ReadHoles(std::span<const uint8_t> data,
                             const std::vector<ClassDeclaration>& declarations,
                             const ResolvedClasses& classes,
                             const FaceReader& faces,
                             const std::vector<StoredFeature>& stored,
                             FeatureStream& result) {
  std::map<std::size_t, std::vector<std::optional<StoredHole>>> holes;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const auto& [begin, index, name_text] = stored[i];
    if (result.features[index].class_name != kHoleClass) continue;
    const auto next = std::find_if(
        stored.begin() + static_cast<std::ptrdiff_t>(i) + 1, stored.end(),
        [&](const StoredFeature& other) {
          return !CanBePartOfHole(result.features[other.feature_index]);
        });
    const std::size_t end = next == stored.end() ? data.size() : next->begin;
    holes[index].push_back(
        ReadHole(data, declarations, classes, faces, begin, end));
  }
  HoleSpecifications specifications;
  for (const auto& [index, read] : holes) {
    const auto& first = read.front();
    if (!first || !std::ranges::all_of(read, [&](const auto& other) {
          return other && other->hole.end == first->hole.end;
        })) {
      ++result.unreadable_holes;
      continue;
    }
    auto& hole = result.features[index].hole;
    hole = first->hole;
    if (!std::ranges::all_of(read, [&](const auto& other) {
          return other->hole == first->hole;
        }))
      hole->end_reference.reset();
    if (first->specification &&
        std::ranges::all_of(read, [&](const auto& other) {
          return other->specification == first->specification;
        }))
      specifications.emplace(index, *first->specification);
    RemoveUnknownReferences(result.features, index);
  }
  return specifications;
}

constexpr std::string_view kThreadDiameter = "D2";

// Whether the diameter that SolidWorks draws is that of the dimension D2. Both
// can contradict each other if the hole or shaft was changed later.
bool AgreesWithDimensions(const Thread& thread,
                          const std::vector<Dimension>& dimensions) {
  constexpr double kTolerance = 1e-6;
  const auto found =
      std::ranges::find(dimensions, kThreadDiameter, &Dimension::name);
  if (found == dimensions.end()) return true;
  const auto* length = std::get_if<Length>(&found->value);
  if (length == nullptr) return true;
  const double drawn = thread.side == ThreadSide::kInternal
                           ? thread.major_diameter
                           : thread.minor_diameter;
  return std::abs(length->metres - drawn) <= kTolerance;
}

// Reads a cosmetic thread that has other features inside. Its edge can refer to
// them if they are not stored before, such as a chamfer. The data behind them
// are its own if there is no other thread and if they fit to its diameter.
std::optional<Thread> ReadThreadAroundOthers(
    std::span<const uint8_t> data, const std::vector<StoredFeature>& stored,
    const std::vector<Feature>& features, std::size_t position) {
  const auto& dimensions = features[stored[position].feature_index].dimensions;
  if (std::ranges::find(dimensions, kThreadDiameter, &Dimension::name) ==
      dimensions.end())
    return std::nullopt;
  const auto next = std::find_if(
      stored.begin() + static_cast<std::ptrdiff_t>(position) + 1, stored.end(),
      [&](const StoredFeature& other) {
        const auto& feature = features[other.feature_index];
        return IsThreadClass(feature.class_name) ||
               std::ranges::any_of(feature.possible_classes, IsThreadClass);
      });
  const std::size_t end = next == stored.end() ? data.size() : next->begin;
  return ReadThread(data, stored[position].begin, end);
}

// Reads the cosmetic threads. Those that are stored several times must agree.
//
// @param stored The features in the order of the stream.
void ReadThreads(std::span<const uint8_t> data, const FaceReader& faces,
                 const std::vector<StoredFeature>& stored,
                 FeatureStream& result) {
  std::set<std::size_t> read, unreadable;
  std::map<std::size_t, Edge> edges;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    auto& feature = result.features[index];
    const bool is_certain = IsThreadClass(feature.class_name);
    if (!is_certain &&
        std::ranges::none_of(feature.possible_classes, IsThreadClass))
      continue;
    const std::size_t end =
        i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    auto thread = ReadThread(data, stored[i].begin, end);
    if (!thread)
      thread = ReadThreadAroundOthers(data, stored, result.features, i);
    if (thread && !AgreesWithDimensions(*thread, feature.dimensions))
      thread.reset();
    const bool is_new = read.insert(index).second;
    if (!is_new && feature.thread != thread) thread.reset();
    if (!thread && is_certain) unreadable.insert(index);
    if (is_new || !thread) feature.thread = std::move(thread);
    auto edge = ReadFirstEdge(data, faces, stored[i].begin, end);
    if (is_new && edge)
      edges.emplace(index, *std::move(edge));
    else if (const auto known = edges.find(index);
             known != edges.end() && edge != known->second)
      edges.erase(known);
  }
  FindThreadOriginals(edges, result.features);
  result.unreadable_threads = unreadable.size();
}

// Whether the feature is stored inside another one, of which the other parts
// follow it. Nothing if the class is not certain enough to tell.
std::optional<bool> IsInsideOther(const Feature& feature) {
  constexpr std::array<std::string_view, 3> kInside = {
      kSketchClass, "mo3DProfileFeature_c", "moCosmeticThread_c"};
  const auto is_inside = [&](std::string_view name) {
    return std::ranges::find(kInside, name) != kInside.end();
  };
  if (!feature.class_name.empty()) return is_inside(feature.class_name);
  const auto& classes = feature.possible_classes;
  if (classes.empty()) return std::nullopt;
  if (std::ranges::all_of(classes, is_inside)) return true;
  if (std::ranges::none_of(classes, is_inside)) return false;
  return std::nullopt;
}

bool HasUnreadableBodies(const Feature& feature) {
  if (feature.bodies) return feature.bodies->unreadable > 0;
  return feature.suppression != Suppression::kSuppressed &&
         (feature.extrusion || feature.revolution || feature.hole ||
          feature.simple_hole);
}

// Reads the bodies of all features. Those that are stored several times must
// agree.
//
// @param stored The features in the order of the stream.
BodyReader ReadBodies(std::span<const uint8_t> data,
                      const std::vector<StoredFeature>& stored,
                      FeatureStream& result) {
  // Lists that are this close to a name are those of the feature, as a sketch
  // or thread has other data there.
  constexpr std::size_t kMaxOwnDistance = 400;
  BodyReader reader(data);
  std::set<std::size_t> read;
  // The feature that sketches and threads are inside of, until its lists are
  // found.
  std::optional<std::size_t> owner;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const auto& [begin, index, name_text] = stored[i];
    const auto is_inside = IsInsideOther(result.features[index]);
    if (is_inside != true) owner = index;
    const std::size_t end =
        i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    const auto lists = reader.Find(name_text, end);
    if (!lists || !owner) continue;
    const bool is_certain =
        is_inside || lists->position < name_text + kMaxOwnDistance;
    if (!is_certain) {
      owner.reset();
      continue;
    }
    auto& feature = result.features[*owner];
    std::optional<FeatureBodies> bodies =
        reader.Resolve(*lists, {feature.id, *owner});
    if (!read.insert(*owner).second && feature.bodies != bodies) bodies.reset();
    feature.bodies = std::move(bodies);
    owner.reset();
  }
  if (result.is_assembly) return reader;
  result.unreadable_bodies = static_cast<std::size_t>(
      std::ranges::count_if(result.features, HasUnreadableBodies));
  return reader;
}

bool IsBodyOperation(const Feature& feature) {
  const std::string_view name = feature.class_name;
  return name == kCombineClass || name == kMoveCopyClass ||
         name == kDeleteBodyClass;
}

bool HasIncompleteBodyOperation(const Feature& feature) {
  const auto is_incomplete = [](const auto& value) {
    return value && !IsComplete(*value);
  };
  return is_incomplete(feature.combine_bodies) ||
         is_incomplete(feature.move_copy_bodies) ||
         is_incomplete(feature.delete_bodies);
}

// An inserted part has its folders and threads behind it, and then the feature
// that moves it.
//
// @param position Of the feature that moves bodies in `stored`.
std::optional<FeatureId> FindInsertedPart(
    const std::vector<StoredFeature>& stored,
    const std::vector<Feature>& features, std::size_t position) {
  while (position-- > 0) {
    const auto& feature = features[stored[position].feature_index];
    if (feature.class_name == kInsertedPartClass) return feature.id;
    if (!feature.class_name.ends_with("Folder_c") &&
        !feature.class_name.ends_with("CosmeticThread_c"))
      break;
  }
  return std::nullopt;
}

// Reads what features do with whole bodies. Those that are stored several times
// must agree.
//
// @param stored The features in the order of the stream.
void ReadBodyOperations(std::span<const uint8_t> data,
                        const StreamClasses& classes, const FaceReader& faces,
                        const BodyReader& bodies,
                        const std::vector<StoredFeature>& stored,
                        FeatureStream& result) {
  if (std::ranges::none_of(result.features, IsBodyOperation)) return;
  const auto is_mate = [&](std::size_t i) {
    return i < stored.size() &&
           result.features[stored[i].feature_index].class_name.starts_with(
               "moMate");
  };
  const auto keep_same = [](auto& known, const auto& value) {
    if (known && *known != value)
      known.emplace();
    else
      known = value;
  };
  const BodyOperationReader reader(data, classes, faces, bodies);
  for (std::size_t i = 0; i < stored.size(); ++i) {
    auto& feature = result.features[stored[i].feature_index];
    if (!IsBodyOperation(feature)) continue;
    // Mates that place the bodies are stored inside of the feature.
    std::size_t last = i;
    while (is_mate(last + 1)) ++last;
    const BodyOperationPlace place{
        stored[last].name_text,
        last + 1 < stored.size() ? stored[last + 1].begin : data.size(),
        last > i, FindInsertedPart(stored, result.features, i)};
    if (feature.class_name == kCombineClass)
      keep_same(feature.combine_bodies, reader.ReadCombine(feature, place));
    else if (feature.class_name == kMoveCopyClass)
      keep_same(feature.move_copy_bodies, reader.ReadMove(feature, place));
    else
      keep_same(feature.delete_bodies, reader.ReadDeletion(place));
  }
  result.incomplete_body_operations = static_cast<std::size_t>(
      std::ranges::count_if(result.features, HasIncompleteBodyOperation));
}

// Reads where the reference geometry is. What is stored several times must
// agree.
//
// @param stored The features in the order of the stream.
void ReadReferenceGeometry(std::span<const uint8_t> data,
                           const StreamClasses& classes,
                           const std::vector<StoredFeature>& stored,
                           FeatureStream& result) {
  const ReferenceGeometryReader reader(data, classes);
  std::set<std::size_t> unreadable;
  const auto keep_same = [&](std::size_t index, auto& known, const auto& read) {
    if (unreadable.contains(index)) return;
    if (!read || (known && *known != *read)) {
      known.reset();
      unreadable.insert(index);
    } else {
      known = read;
    }
  };
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const auto& [begin, index, name_text] = stored[i];
    auto& feature = result.features[index];
    const std::size_t end =
        i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    if (feature.class_name == "moRefPlane_c")
      keep_same(index, feature.reference_plane,
                reader.FindPlane(name_text, end));
    if (feature.class_name == "moRefAxis_c")
      keep_same(index, feature.reference_axis, reader.FindAxis(name_text, end));
    if (feature.class_name == "moRefPoint_c")
      keep_same(index, feature.reference_point,
                reader.FindPoint(name_text, end));
    if (feature.class_name == "moCoordSys_c")
      keep_same(index, feature.coordinate_system,
                reader.FindCoordinateSystem(name_text, end));
  }
  result.unreadable_reference_geometry = unreadable.size();
}

// How many parents a plane has. Nothing if this is not known.
std::optional<std::size_t> CountParents(PlaneConstruction construction) {
  switch (construction) {
    case PlaneConstruction::kUnknown:
      return std::nullopt;
    case PlaneConstruction::kStandard:
      return 0;
    case PlaneConstruction::kOffset:
    case PlaneConstruction::kCoincident:
      return 1;
    case PlaneConstruction::kThreePoints:
      return 3;
    case PlaneConstruction::kAngle:
    case PlaneConstruction::kLineAndPoint:
    case PlaneConstruction::kParallelThroughPoint:
    case PlaneConstruction::kPerpendicularToCurve:
    case PlaneConstruction::kMidPlane:
    case PlaneConstruction::kPerpendicularThroughLine:
    case PlaneConstruction::kParallelThroughLine:
    case PlaneConstruction::kTangentAndParallel:
    case PlaneConstruction::kTangentAndPerpendicular:
    case PlaneConstruction::kTangentAtAngle:
      return 2;
  }
  return std::nullopt;
}

// The same for an axis.
std::optional<std::size_t> CountParents(AxisConstruction construction) {
  switch (construction) {
    case AxisConstruction::kUnknown:
      return std::nullopt;
    case AxisConstruction::kLine:
    case AxisConstruction::kRoundFace:
      return 1;
    case AxisConstruction::kTwoPlanes:
    case AxisConstruction::kTwoPoints:
    case AxisConstruction::kPointAndPlane:
      return 2;
  }
  return std::nullopt;
}

// Whether all parents are known, as far as this can be told.
bool HasAllParents(const Feature& feature) {
  std::optional<std::size_t> count;
  if (const auto& plane = feature.reference_plane)
    count = CountParents(plane->construction);
  if (const auto& axis = feature.reference_axis)
    count = CountParents(axis->construction);
  return (!count || *count == feature.parents.size()) &&
         std::ranges::all_of(
             feature.parents,
             [](const ParentReference& parent) { return IsComplete(parent); });
}

// Reads what the reference geometry refers to. What is stored several times
// must agree.
void ReadParents(std::span<const uint8_t> data, const StreamClasses& classes,
                 const FaceReader& faces,
                 const std::vector<StoredFeature>& stored,
                 FeatureStream& result) {
  const ParentReader reader(data, classes, faces);
  std::set<std::size_t> read, unreadable;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const auto& [begin, index, name_text] = stored[i];
    auto& feature = result.features[index];
    if (!HasParents(feature.class_name)) continue;
    const std::size_t end =
        i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    auto parents =
        reader.Read(std::span(result.features).first(index), name_text, end);
    const bool is_new = read.insert(index).second;
    if (!is_new && feature.parents != parents) {
      parents.clear();
      unreadable.insert(index);
    }
    feature.parents = std::move(parents);
    if (!HasAllParents(feature)) unreadable.insert(index);
  }
  result.unreadable_parents = unreadable.size();
}

// Finds the end of a sketch. Groups of dimensions are stored within it.
std::size_t FindSketchEnd(std::span<const uint8_t> data,
                          const std::vector<StoredFeature>& stored,
                          std::size_t position, const FeatureStream& stream) {
  constexpr std::string_view kDimensionGroup = "moAlignGroup_c";
  for (std::size_t i = position + 1; i < stored.size(); ++i)
    if (stream.features[stored[i].feature_index].class_name != kDimensionGroup)
      return stored[i].begin;
  return data.size();
}

// A block is stored within the sketch, too: the feature that inserts it, and
// then its definition.
//
// @param position Of the sketch in `stored`.
std::optional<StoredSketchBlock> FindSketchBlock(
    std::span<const uint8_t> data, const std::vector<StoredFeature>& stored,
    std::size_t position, const FeatureStream& stream) {
  const std::size_t instance = position + 1, definition = position + 2;
  const auto has_class = [&](std::size_t i, std::string_view name) {
    return stream.features[stored[i].feature_index].class_name == name;
  };
  if (definition >= stored.size() ||
      !has_class(instance, "moSketchBlockInst_c") ||
      !has_class(definition, "moSketchBlockDef_c"))
    return {};
  return StoredSketchBlock{
      .instance = stream.features[stored[instance].feature_index].id,
      .range = {stored[definition].begin,
                FindSketchEnd(data, stored, definition, stream)}};
}

void SetPlacement(const std::optional<FoundPlacement>& found,
                  StoredSketch& sketch) {
  sketch.sketch->placement.reset();
  sketch.layout.placement_end.reset();
  if (!found) return;
  sketch.sketch->placement = found->placement;
  sketch.layout.placement_end = found->end;
}

// The objects of the stream of the configuration.
struct ConfigurationObjects {
  std::vector<ClassDeclaration> declarations;
  ResolvedClasses classes;
  std::vector<Parameter> parameters;
};

ConfigurationObjects ReadConfigurationObjects(std::span<const uint8_t> data) {
  ConfigurationObjects result;
  result.declarations = FindDeclarations(data);
  const TagFinder tags(data, result.declarations);
  NamedObjects named;
  for (std::size_t at = 0; at + kTagSize < data.size(); ++at)
    if (HasTextAt(data, at + kTagSize))
      if (auto parameter = ReadParameter(data, tags, at))
        named.parameters.push_back(std::move(*parameter));
  const auto objects = CollectObjects(named, result.declarations);
  result.classes =
      ResolveConfigurationClasses(data, result.declarations, objects);
  result.parameters = std::move(named.parameters);
  return result;
}

// What is needed to read the components that an assembly refers to.
class AssemblyObjects {
 public:
  /// The parameters have to outlive the object.
  ///
  /// @param name_tag That of the objects with a name.
  AssemblyObjects(const NumberedStream& features,
                  std::span<const uint8_t> configuration_data,
                  uint32_t name_tag);
  AssemblyObjects(const AssemblyObjects&) = delete;
  AssemblyObjects& operator=(const AssemblyObjects&) = delete;

  /// Null in a part, and if nothing is known about them.
  [[nodiscard]] const ComponentChains* chains() const {
    return chains_ ? &*chains_ : nullptr;
  }

 private:
  std::vector<ClassDeclaration> declarations_;
  ResolvedClasses classes_;
  std::vector<StoredComponent> components_;
  std::optional<ComponentChains> chains_;
};

AssemblyObjects::AssemblyObjects(const NumberedStream& features,
                                 std::span<const uint8_t> configuration_data,
                                 uint32_t name_tag) {
  const auto chain_class = FindChainClass(features);
  if (!chain_class) return;
  declarations_ = FindDeclarations(configuration_data);
  const auto named =
      std::ranges::find(declarations_, "moNodeName_c", &ClassDeclaration::name);
  // Each class in front of that of the names has one object.
  const auto before = 2 * (named - declarations_.begin());
  const uint32_t name_class = name_tag & ~kClassFlag;
  if (named != declarations_.end() && name_class > before) {
    const TagFinder tags(configuration_data, declarations_);
    const auto objects = CollectObjects(
        FindNamedObjects(configuration_data, tags, name_tag), declarations_);
    classes_ =
        ResolveConfigurationClasses(configuration_data, declarations_, objects,
                                    static_cast<uint32_t>(name_class - before));
  }
  components_ = ReadComponents(configuration_data, {});
  chains_.emplace(NumberedStream{configuration_data, declarations_, classes_},
                  features, components_, *chain_class);
}

// Finds what the features of an assembly change.
//
// @param chains Null if nothing refers to a component.
// @param stored The features in the order of the stream.
void ReadComponentsOfFeatures(const NumberedStream& stream,
                              const ComponentChains* chains,
                              const std::vector<StoredFeature>& stored,
                              FeatureStream& result) {
  if (!result.is_assembly) return;
  const auto lists = ReadAffectedComponents(stream, chains);
  std::map<std::size_t, std::vector<const AffectedList*>> by_feature;
  for (const auto& list : lists) {
    auto next =
        std::ranges::upper_bound(stored, list.begin, {}, &StoredFeature::begin);
    // The sketches and threads of a hole are stored inside it.
    while (next != stored.begin()) {
      const auto& feature = result.features[(--next)->feature_index];
      if (IsStoredInHole(feature.class_name)) continue;
      // Some patterns have an empty list, but change components.
      if (!ChangesComponents(feature.class_name) && list.affected &&
          list.affected->components.empty())
        break;
      by_feature[next->feature_index].push_back(&list);
      break;
    }
  }
  for (std::size_t i = 0; i < result.features.size(); ++i) {
    auto& feature = result.features[i];
    const auto found = by_feature.find(i);
    if (found == by_feature.end()) {
      if (ChangesComponents(feature.class_name))
        ++result.unreadable_affected_components;
      continue;
    }
    const auto& first = found->second.front()->affected;
    // A feature that is stored several times has the same list.
    if (first && std::ranges::all_of(found->second, [&](const auto* list) {
          return list->affected == first;
        }))
      feature.affected_components = first;
    else
      ++result.unreadable_affected_components;
    // What the value means for a pattern is not known.
    if (feature.affected_components && !ChangesComponents(feature.class_name))
      for (auto& component : feature.affected_components->components)
        component.can_change = true;
  }
}

// Reads the sketches that SolidWorks stores with the equations.
class EquationSketchReader {
 public:
  EquationSketchReader(std::span<const uint8_t> configuration_data,
                       const std::vector<Node>& nodes)
      : data_(configuration_data) {
    if (data_.empty()) return;
    std::vector<Feature> features;
    for (const auto& node : nodes) features.push_back(node.feature);
    places_ = FindEquationSketches(data_, features);
    if (!places_.empty()) objects_ = ReadConfigurationObjects(data_);
  }

  /// Whether an equation can have the geometry of a sketch.
  [[nodiscard]] bool CanHave(FeatureId feature) const {
    return std::ranges::find(places_, feature, &EquationSketch::feature_id) !=
           places_.end();
  }

  /// @return The sketch without its placement and selection, which are stored
  /// with the feature.
  [[nodiscard]] StoredSketch Read(FeatureId feature, SketchKind kind) const {
    StoredSketch result;
    for (const auto& place : places_) {
      if (place.feature_id != feature) continue;
      auto found = ReadSketch(data_, place.begin, place.end, kind);
      if (!found.has_geometry) continue;
      // Two sketches for the same feature. Neither of them is certain.
      if (result.has_geometry)
        return {.has_geometry = true, .sketch = {}, .layout = {}};
      result = std::move(found);
    }
    if (result.sketch)
      result.sketch->constraints =
          ReadSketchConstraints(data_, objects_.declarations, objects_.classes,
                                objects_.parameters, result.layout);
    return result;
  }

 private:
  std::span<const uint8_t> data_;
  std::vector<EquationSketch> places_;
  ConfigurationObjects objects_;
};

// Finds the classes of the features.
class FeatureClassifier {
 public:
  /// @param nodes In the order of the stream.
  FeatureClassifier(std::span<const uint8_t> data,
                    const std::vector<ClassDeclaration>& declarations,
                    const std::vector<KnownObject>& objects,
                    std::span<const uint8_t> configuration_data,
                    const std::vector<Node>& nodes, StreamKind kind)
      : data_(data),
        kind_(kind),
        declarations_(declarations),
        objects_(objects),
        earlier_(FindDeclarations(configuration_data)),
        nodes_(nodes),
        numbers_(ResolveNumbers()) {
    FindEarlierClasses(configuration_data);
  }

  /// Excludes classes by the contents of the features. What is proved helps to
  /// find the other numbers, and these can prove more.
  void Prove(const EquationSketchReader& of_equations) {
    for (;;) {
      const auto features = List();
      auto proved = ProveClasses(data_, {declarations_, numbers_, earlier_},
                                 objects_, features);
      AddEquationSketches(of_equations, features, proved);
      if (proved.empty()) return;
      for (auto& [number, names] : proved) allowed_[number] = std::move(names);
      auto numbers = ResolveNumbers();
      // The numbers would exclude each other.
      if (numbers.ranges.empty()) return;
      numbers_ = std::move(numbers);
    }
  }

  [[nodiscard]] const ResolvedClasses& numbers() const { return numbers_; }

  /// @return For each node the classes that it can have.
  [[nodiscard]] std::vector<FeatureClasses> List() const {
    std::vector<FeatureClasses> result;
    for (const auto& node : nodes_) {
      const uint32_t number = node.object.class_number;
      FeatureClasses entry{.begin = node.object.begin,
                           .class_number = number,
                           .names = {},
                           .name_text = {},
                           .is_folder_end = node.feature.is_folder_end};
      if (const auto name_at = node.object.name_object)
        entry.name_text = *name_at + kTagSize;
      result.push_back(std::move(entry));
      auto& names = result.back().names;
      if (number == 0) {
        names.push_back(declarations_[node.object.declaration].name);
        continue;
      }
      if (const auto found = numbers_.by_number.find(number);
          found != numbers_.by_number.end())
        for (const std::size_t i : found->second)
          names.push_back(declarations_[i].name);
      else if (const auto earlier = earlier_names_.find(number);
               earlier != earlier_names_.end())
        names.push_back(earlier->second);
      const auto allowed = allowed_.find(number);
      if (allowed == allowed_.end()) continue;
      std::erase_if(names, [&](std::string_view name) {
        return !allowed->second.contains(name);
      });
      if (names.empty())
        names.assign(allowed->second.begin(), allowed->second.end());
    }
    return result;
  }

 private:
  [[nodiscard]] ResolvedClasses ResolveNumbers() const {
    return kind_ == StreamKind::kConfiguration
               ? ResolveConfigurationClasses(data_, declarations_, objects_,
                                             kFirstNumberOfPart, allowed_)
               : ResolveClassNumbers(data_, declarations_, objects_, allowed_);
  }
  // The stream of the configuration can declare classes of features, too. They
  // have numbers in front of the first one of this stream.
  void FindEarlierClasses(std::span<const uint8_t> configuration_data) {
    std::set<uint32_t> numbers;
    for (const auto& node : nodes_)
      if (numbers_.IsOfOtherStream(node.object.class_number))
        numbers.insert(node.object.class_number);
    numbers.erase(0);
    if (numbers.empty() || configuration_data.empty()) return;
    const auto objects = ReadConfigurationObjects(configuration_data);
    const auto& ranges = objects.classes.ranges;
    for (const uint32_t number : numbers) {
      const auto fits = [number](const ClassNumberRange& range) {
        return range.low <= number && number <= range.high;
      };
      if (std::ranges::count_if(ranges, fits) != 1) continue;
      const auto index = std::ranges::find_if(ranges, fits) - ranges.begin();
      earlier_names_[number] =
          objects.declarations[static_cast<std::size_t>(index)].name;
    }
  }

  // A feature is a sketch if an equation has its geometry.
  void AddEquationSketches(const EquationSketchReader& of_equations,
                           const std::vector<FeatureClasses>& features,
                           AllowedClasses& proved) const {
    for (std::size_t i = 0; i < features.size(); ++i) {
      const auto& names = features[i].names;
      if (names.size() < 2) continue;
      const bool is_plane = std::ranges::count(names, kSketchClass) > 0;
      const bool is_spatial =
          std::ranges::count(names, kSpatialSketchClass) > 0;
      // It has to be clear which kind of sketch it is.
      if (is_plane == is_spatial) continue;
      const auto kind = is_plane ? SketchKind::kPlane : SketchKind::kSpatial;
      if (of_equations.Read(nodes_[i].feature.id, kind).has_geometry)
        proved[features[i].class_number] = {is_plane ? kSketchClass
                                                     : kSpatialSketchClass};
    }
  }

  std::span<const uint8_t> data_;
  StreamKind kind_;
  const std::vector<ClassDeclaration>& declarations_;
  const std::vector<KnownObject>& objects_;
  std::vector<ClassDeclaration> earlier_;
  const std::vector<Node>& nodes_;
  AllowedClasses allowed_;
  ResolvedClasses numbers_;
  // Classes of the other stream, by their number.
  std::map<uint32_t, std::string_view> earlier_names_;
};

// A feature that is stored in the stream of the configuration, because an
// equation there needs it. Its place in the tree only has its number.
struct MovedFeature {
  std::size_t next_node = 0;  // of the stream with the features
  Feature feature;            // without what its class makes readable
};

// The numbers that the object of a feature can have.
struct NumberedFeature {
  std::size_t begin = 0;
  ClassNumberRange numbers;
  Feature feature;
};

std::vector<NumberedFeature> ListFeaturesOfConfiguration(
    std::span<const uint8_t> data) {
  auto declarations = FindDeclarations(data);
  // A feature that an equation needs has a sketch or is one.
  if (std::ranges::find(declarations, kSketchClass, &ClassDeclaration::name) ==
      declarations.end())
    return {};
  const auto name_tag = FindNameTag(data, declarations);
  if (!name_tag) return {};
  auto named = FindNamedObjects(data, TagFinder(data, declarations), *name_tag);
  auto& nodes = named.features;
  const auto objects = CollectObjects(named, declarations);
  FeatureClassifier classifier(data, declarations, objects, {}, nodes,
                               StreamKind::kConfiguration);
  classifier.Prove(EquationSketchReader(data, nodes));
  const auto& classes = classifier.numbers();
  if (classes.ranges.empty()) return {};
  const auto names = classifier.List();
  std::vector<NumberedFeature> result;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    auto& node = nodes[i];
    SetClass(node, names[i].names);
    const auto before = classes.taken.CountBetween(declarations.front().begin,
                                                   node.object.begin);
    // A class takes the number in front of its first object.
    const int64_t first =
        kFirstNumberOfPart + (node.object.class_number == 0 ? 1 : 0);
    result.push_back({node.object.begin,
                      {first + before.low, first + before.high},
                      std::move(node.feature)});
  }
  return result;
}

// Assigns numbers to the features that can have them. Only what is the same in
// every possible assignment is certain.
class NumberAssignment {
 public:
  // @param numbers In ascending order.
  // @param features In the order of the stream.
  NumberAssignment(const std::vector<uint32_t>& numbers,
                   const std::vector<NumberedFeature>& features)
      : numbers_(numbers), features_(features), chosen_(numbers.size()) {
    Assign(0, 0);
  }

  // @return For each number the index of its feature.
  [[nodiscard]] std::vector<std::optional<std::size_t>> Get() const {
    if (attempts_ > kMaxAttempts || !result_)
      return std::vector<std::optional<std::size_t>>(numbers_.size());
    return *result_;
  }

 private:
  [[nodiscard]] bool Fits(std::size_t number, std::size_t feature) const {
    const auto& range = features_[feature].numbers;
    if (numbers_[number] < range.low || numbers_[number] > range.high)
      return false;
    if (number == 0) return true;
    // What is stored between two features limits the distance of their numbers.
    const auto& last = features_[chosen_[number - 1]].numbers;
    const int64_t distance = int64_t{numbers_[number]} - numbers_[number - 1];
    return distance >= range.low - last.low &&
           distance <= range.high - last.high;
  }
  void Assign(std::size_t number, std::size_t first_feature) {
    if (++attempts_ > kMaxAttempts) return;
    if (number == numbers_.size()) {
      AddResult();
      return;
    }
    for (std::size_t i = first_feature; i < features_.size(); ++i) {
      if (!Fits(number, i)) continue;
      chosen_[number] = i;
      Assign(number + 1, i + 1);
    }
  }
  void AddResult() {
    if (!result_) {
      result_.emplace(chosen_.begin(), chosen_.end());
      return;
    }
    for (std::size_t i = 0; i < chosen_.size(); ++i)
      if ((*result_)[i] != chosen_[i]) (*result_)[i].reset();
  }

  static constexpr int kMaxAttempts = 100'000;
  const std::vector<uint32_t>& numbers_;
  const std::vector<NumberedFeature>& features_;
  std::vector<std::size_t> chosen_;
  std::optional<std::vector<std::optional<std::size_t>>> result_;
  int attempts_ = 0;
};

struct MovedFeatures {
  std::vector<MovedFeature> features;  // in the order of the tree
  std::size_t without_place = 0;
};

// Whether something in the stream of the configuration is in no feature tree.
bool IsNoFeatureOfTree(const Feature& feature) {
  const std::string_view name = feature.class_name;
  return feature.is_folder_end || name.ends_with("Folder_c") ||
         name.ends_with("Light_c") || name.ends_with("Camera_c");
}

// Finds the features whose number is in front of a feature of `data`.
//
// @param nodes,classes Of `data`.
MovedFeatures FindMovedFeatures(std::span<const uint8_t> data,
                                const std::vector<Node>& nodes,
                                const ResolvedClasses& classes,
                                std::span<const uint8_t> configuration_data) {
  auto features = ListFeaturesOfConfiguration(configuration_data);
  std::erase_if(features, [&](const NumberedFeature& feature) {
    if (IsNoFeatureOfTree(feature.feature)) return true;
    return std::ranges::any_of(nodes, [&](const Node& node) {
      return node.feature.id == feature.feature.id;
    });
  });
  if (features.empty()) return {};
  struct Place {
    std::size_t next_node = 0;
    uint32_t number = 0;
  };
  const auto can_be_feature = [&](uint32_t number) {
    return classes.IsOfOtherStream(number) &&
           std::ranges::any_of(features, [&](const NumberedFeature& feature) {
             return feature.numbers.low <= number &&
                    number <= feature.numbers.high;
           });
  };
  std::vector<Place> places;
  for (std::size_t i = 1; i < nodes.size(); ++i) {
    std::vector<Place> found;
    for (std::size_t at = nodes[i].object.begin;
         at >= nodes[i - 1].object.end + kTagSize; at -= kTagSize) {
      const uint32_t number = U16At(data, at - kTagSize);
      if (!can_be_feature(number)) break;
      found.push_back({i, number});
    }
    places.insert(places.end(), found.rbegin(), found.rend());
  }
  std::vector<uint32_t> numbers;
  for (const auto& place : places) numbers.push_back(place.number);
  std::ranges::sort(numbers);
  if (std::ranges::adjacent_find(numbers) != numbers.end())
    return {{}, features.size()};
  const auto assigned = NumberAssignment(numbers, features).Get();
  MovedFeatures result;
  for (const auto& [next_node, number] : places) {
    const auto position =
        std::ranges::lower_bound(numbers, number) - numbers.begin();
    if (const auto& index = assigned[static_cast<std::size_t>(position)])
      result.features.push_back(
          {next_node, std::move(features[*index].feature)});
  }
  result.without_place = features.size() - result.features.size();
  return result;
}

// Reads the contents of the features that FindMovedFeatures has found.
//
// @param indices Of these features in the result.
void ReadMovedFeatures(std::span<const uint8_t> configuration_data,
                       const std::set<std::size_t>& indices,
                       FeatureStream& result) {
  auto read = ReadFeatureStream(configuration_data, {},
                                StreamKind::kConfiguration, result.features);
  if (!read) return;
  for (const std::size_t index : indices)
    result.features[index] = std::move(read->features[index]);
  // What dimensions of the stream belong to is mostly not known. They are those
  // of equations.
  for (const auto count :
       {&FeatureStream::unreadable_extrusions,
        &FeatureStream::unreadable_revolutions,
        &FeatureStream::unreadable_edges, &FeatureStream::incomplete_fillets,
        &FeatureStream::unreadable_bodies,
        &FeatureStream::unreadable_sketch_uses,
        &FeatureStream::unreadable_threads, &FeatureStream::unreadable_sketches,
        &FeatureStream::unreadable_constraints,
        &FeatureStream::sketches_without_geometry})
    result.*count += (*read).*count;
}

// Corrects the dimensions of a sketch with its constraints, which tell the
// current ones. SolidWorks also keeps those that the user has deleted, and
// earlier states. They keep the order of the stream.
void CorrectDimensions(Feature& sketch) {
  auto& unreadable = sketch.unreadable_dimensions;
  if (!sketch.sketch || !sketch.sketch->constraints) return;
  const auto& constraints = *sketch.sketch->constraints;
  const auto& current = constraints.dimensions;
  const auto is_deleted = [&](const std::string& name) {
    return std::ranges::none_of(current,
                                [&](const SketchDimension& constraint) {
                                  return constraint.dimension.name == name;
                                }) &&
           std::ranges::find(constraints.unreadable_dimensions, name) ==
               constraints.unreadable_dimensions.end();
  };
  std::erase_if(unreadable, is_deleted);
  std::erase_if(sketch.dimensions, [&](const Dimension& dimension) {
    return is_deleted(dimension.name);
  });
  if (std::ranges::none_of(current, [&](const auto& constraint) {
        return std::ranges::find(unreadable, constraint.dimension.name) !=
               unreadable.end();
      }))
    return;
  std::vector<Dimension> result;
  auto known = std::move(sketch.dimensions);
  for (const auto& constraint : current) {
    const auto& dimension = constraint.dimension;
    const auto same =
        std::ranges::find(known, dimension.name, &Dimension::name);
    if (same != known.end()) {
      result.push_back(std::move(*same));
      known.erase(same);
    } else if (std::erase(unreadable, dimension.name) > 0) {
      result.push_back(dimension);
    }
  }
  std::ranges::move(known, std::back_inserter(result));
  sketch.dimensions = std::move(result);
}

// Whether a copy of a feature counts instead of an earlier one. The copy from a
// model that was rolled back to a point in front of the feature is outdated.
bool Replaces(const Feature& copy, const Feature& earlier,
              bool is_configuration) {
  if (copy.rolled_back != earlier.rolled_back) return earlier.rolled_back;
  return is_configuration;
}

// Adds the sketches of outdated flat patterns. Each copy of a flat pattern is
// followed by the sketch with the bend lines and the one with the frame. Only
// the frame tells whether they are outdated. Of the other copies, the last one
// counts.
//
// @param outdated Where the copies begin that do not count.
void AddOutdatedFlatPatterns(const std::vector<StoredFeature>& stored,
                             const std::vector<bool>& is_rolled_back,
                             const std::vector<Feature>& features,
                             std::set<std::size_t>& outdated) {
  constexpr std::size_t kSketches = 2;
  const auto has_class = [&](std::size_t i, std::string_view name) {
    return features[stored[i].feature_index].class_name == name;
  };
  std::set<std::size_t> with_current;  // frames
  for (std::size_t i = stored.size(); i-- > 0;) {
    if (i + kSketches >= stored.size() || !has_class(i, kFlatPatternClass) ||
        !has_class(i + 1, kSketchClass) || !has_class(i + 2, kSketchClass))
      continue;
    const auto& lines = stored[i + 1];
    const auto& frame = stored[i + 2];
    const bool is_last = !is_rolled_back[i + 2] &&
                         with_current.insert(frame.feature_index).second;
    // Without any current copy, it is not known which one counts.
    if (is_last || (is_rolled_back[i + 2] && !outdated.contains(frame.begin)))
      continue;
    outdated.insert(lines.begin);
    outdated.insert(frame.begin);
  }
}

// Leaves out the other copies if exactly one of a sketch has the flag of the
// current one. Several can have it, and then it does not tell them apart.
void AddUnmarkedCopies(std::span<const uint8_t> data,
                       const std::vector<StoredFeature>& stored,
                       std::set<std::size_t>& outdated) {
  constexpr uint32_t kIsCurrent = 0x80000000;
  constexpr std::size_t kZeros = 4;
  std::map<std::size_t, std::vector<std::size_t>> marked;
  for (const auto& [begin, index, name_text] : stored) {
    Cursor in(data, name_text);
    static_cast<void>(in.Text());
    in.Skip(kZeros);
    const uint32_t flags = in.U32();
    if (in.ok() && (flags & kIsCurrent) != 0) marked[index].push_back(begin);
  }
  for (const auto& copy : stored) {
    const auto current = marked.find(copy.feature_index);
    if (current == marked.end() || current->second.size() != 1) continue;
    const std::size_t begin = current->second.front();
    if (copy.begin != begin && !outdated.contains(begin))
      outdated.insert(copy.begin);
  }
}

// @param is_rolled_back For each of the stored features, whether it is from a
// model that was rolled back to a point in front of it.
// @return Where the copies of sketches begin that do not count, as there is a
// current one.
std::set<std::size_t> FindOutdatedCopies(
    std::span<const uint8_t> data, const std::vector<StoredFeature>& stored,
    const std::vector<bool>& is_rolled_back,
    const std::vector<Feature>& features) {
  std::set<std::size_t> with_current, result;
  for (std::size_t i = 0; i < stored.size(); ++i)
    if (!is_rolled_back[i]) with_current.insert(stored[i].feature_index);
  for (std::size_t i = 0; i < stored.size(); ++i)
    if (is_rolled_back[i] && with_current.contains(stored[i].feature_index))
      result.insert(stored[i].begin);
  AddOutdatedFlatPatterns(stored, is_rolled_back, features, result);
  AddUnmarkedCopies(data, stored, result);
  return result;
}

NumberedDimensions NumberShared(std::span<const uint8_t> data,
                                const StreamClasses& classes,
                                const std::vector<Parameter>& parameters,
                                const SharedParameters& shared) {
  if (shared.parameters.empty()) return {};
  auto result = NumberSharedDimensions(classes, parameters, shared.parameters);
  if (!result.empty()) return result;
  return NumberSharedDimensionsByUse(
      shared, FindSharedDimensionUses(data, classes.declarations));
}

std::vector<FeaturePlace> ToPlaces(std::span<const uint8_t> data,
                                   const std::vector<StoredFeature>& stored,
                                   const std::vector<Feature>& features) {
  std::vector<FeaturePlace> places;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const auto& [begin, index, name_text] = stored[i];
    auto place = ToFeaturePlace(features[index]);
    place.begin = begin;
    place.end = i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    place.name_text = name_text;
    place.feature_index = index;
    places.push_back(place);
  }
  return places;
}

// Reads the further uses of sketches that several features use. Those that are
// stored several times must agree.
//
// @param layouts Of the sketches that have been read.
// @return The sketches, or nothing for those whose original is not certain.
std::map<std::size_t, std::optional<Sketch>> ReadFurtherUses(
    std::span<const uint8_t> data, const StreamClasses& classes,
    const FaceReader& faces, const std::vector<StoredFeature>& stored,
    const std::map<std::size_t, SketchLayout>& layouts,
    const std::vector<Feature>& features) {
  std::vector<std::pair<std::size_t, StoredUse>> uses;
  for (const auto& copy : stored) {
    const auto& name = features[copy.feature_index].class_name;
    if (name != kSketchClass && name != kSpatialSketchClass) continue;
    if (const auto use = FindUse(data, copy.name_text))
      uses.emplace_back(copy.feature_index, *use);
  }
  std::map<std::size_t, std::optional<Sketch>> result;
  if (uses.empty()) return result;
  FeatureNumbers numbers(data, classes.declarations, classes.numbers,
                         ToPlaces(data, stored, features));
  for (const auto& [index, use] : uses) {
    std::optional<Sketch> sketch;
    const auto original =
        numbers.Find(use.original, use.begin, &FeaturePlace::can_be_sketch);
    const auto layout = original ? layouts.find(*original) : layouts.end();
    if (layout != layouts.end() &&
        features[*original].class_name == features[index].class_name) {
      sketch = features[*original].sketch;
      if (sketch) {
        sketch->original = features[*original].id;
        sketch->selection = ReadContourSelectionOfUse(
            data, use.end, classes, faces, layout->second.curve_numbers,
            features[index].id);
      }
    }
    const auto [known, is_new] = result.emplace(index, sketch);
    if (!is_new && known->second != sketch) known->second.reset();
  }
  return result;
}

// Reads the plane sketches. Those that are stored several times must agree,
// except for copies that are not current.
//
// @param stored The features in the order of the stream.
// @param limits Where a sketch inside of a feature ends at the latest, in
// ascending order.
// @param outdated Where the copies begin that do not count.
// @param shared Dimensions that several sketches and features use.
void ReadSketches(std::span<const uint8_t> data, const StreamClasses& classes,
                  const FaceReader& faces,
                  const std::vector<Parameter>& parameters,
                  const std::vector<StoredFeature>& stored,
                  const EquationSketchReader& of_equations,
                  const std::vector<std::size_t>& limits,
                  const std::set<std::size_t>& outdated,
                  const NumberedDimensions& shared, FeatureStream& result) {
  std::set<std::size_t> all, with_geometry, unreadable, not_empty;
  std::map<std::size_t, StoredSketch> empty;
  std::map<std::size_t, SketchLayout> layouts;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const auto& [begin, index, name_text] = stored[i];
    auto& feature = result.features[index];
    const bool is_spatial = feature.class_name == kSpatialSketchClass;
    if (feature.class_name != kSketchClass && !is_spatial) continue;
    all.insert(index);
    if (outdated.contains(begin)) continue;
    std::size_t end = FindSketchEnd(data, stored, i, result);
    if (const auto limit = std::ranges::upper_bound(limits, begin);
        limit != limits.end())
      end = std::min(end, *limit);
    const auto kind = is_spatial ? SketchKind::kSpatial : SketchKind::kPlane;
    auto found = ReadSketch(data, begin, end, kind);
    const auto block = FindSketchBlock(data, stored, i, result);
    if (block && !is_spatial && !found.has_geometry) {
      found = ReadSketchOfBlock(data, classes.declarations, *block);
      end = block->range.end;
    }
    if (found.sketch) {
      found.sketch->constraints =
          ReadSketchConstraints(data, classes.declarations, classes.numbers,
                                parameters, found.layout, shared);
    } else if (!found.has_geometry) {
      found = of_equations.Read(feature.id, kind);
      if (found.sketch && !is_spatial)
        SetPlacement(FindPlacement(data, begin, end), found);
    }
    if (!found.has_geometry) {
      if (!IsEmptySketch(data, name_text) || of_equations.CanHave(feature.id)) {
        not_empty.insert(index);
        continue;
      }
      auto& sketch = empty[index];
      sketch.sketch.emplace().kind = kind;
      sketch.sketch->constraints.emplace();
      if (!is_spatial) SetPlacement(FindPlacement(data, begin, end), sketch);
      continue;
    }
    if (found.sketch) {
      found.sketch->selection = ReadContourSelection(
          data.first(end), classes, faces, found.layout, feature.id);
    }
    if (!found.sketch || (feature.sketch && feature.sketch != found.sketch))
      unreadable.insert(index);
    with_geometry.insert(index);
    feature.sketch = std::move(found.sketch);
    layouts[index] = std::move(found.layout);
  }
  for (const std::size_t index : unreadable)
    result.features[index].sketch.reset();
  // A sketch can be stored several times, and only the first time without its
  // geometry.
  for (auto& [index, sketch] : empty)
    if (!with_geometry.contains(index) && !not_empty.contains(index)) {
      with_geometry.insert(index);
      result.features[index].sketch = std::move(sketch.sketch);
    }
  for (auto& [index, sketch] :
       ReadFurtherUses(data, classes, faces, stored, layouts, result.features))
    if (sketch && with_geometry.insert(index).second)
      result.features[index].sketch = std::move(sketch);
  for (const std::size_t index : all) CorrectDimensions(result.features[index]);
  result.unreadable_sketches = unreadable.size();
  result.unreadable_constraints = static_cast<std::size_t>(
      std::ranges::count_if(result.features, [](const Feature& feature) {
        return feature.sketch && !feature.sketch->constraints;
      }));
  result.sketches_without_geometry = all.size() - with_geometry.size();
}

// @return Nothing if the hole does not have exactly one such sketch.
const Feature* FindSketch(const std::vector<Feature>& features,
                          const Feature& hole, SketchRole role) {
  if (std::ranges::count(hole.sketches, role, &UsedSketch::role) != 1)
    return nullptr;
  return &features[std::ranges::find(hole.sketches, role, &UsedSketch::role)
                       ->index];
}

// Reads the face or plane of a sketch. What is stored several times must agree.
std::optional<ParentReference> ReadSketchPlane(
    std::span<const uint8_t> data, const ParentReader& reader,
    std::span<const Feature> known, const std::vector<StoredFeature>& stored,
    std::size_t sketch_index) {
  std::optional<ParentReference> result;
  bool is_first = true;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    if (stored[i].feature_index != sketch_index) continue;
    // The groups of dimensions behind it have references, too.
    const std::size_t end =
        i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    auto plane = reader.ReadSketchPlane(known, stored[i].name_text, end);
    if (!is_first && plane != result) return {};
    result = std::move(plane);
    is_first = false;
  }
  return result;
}

// Completes the simple holes with their sketches.
void CompleteSimpleHoles(FeatureStream& result) {
  for (auto& feature : result.features) {
    if (!feature.simple_hole) continue;
    const auto* profile =
        FindSketch(result.features, feature, SketchRole::kProfile);
    if (profile != nullptr && profile->sketch)
      feature.simple_hole->diameter = FindDiameter(*profile->sketch);
    if (!IsComplete(*feature.simple_hole)) ++result.incomplete_simple_holes;
  }
}

// Completes the holes with what is stored in their sketches.
void CompleteHoles(std::span<const uint8_t> data, const StreamClasses& classes,
                   const FaceReader& faces,
                   const HoleSpecifications& specifications,
                   const ComponentChains* chains,
                   const std::vector<StoredFeature>& stored,
                   FeatureStream& result) {
  const ParentReader reader(data, classes, faces, chains);
  for (std::size_t index = 0; index < result.features.size(); ++index) {
    auto& feature = result.features[index];
    if (!feature.hole) continue;
    auto& hole = *feature.hole;
    if (const auto found = specifications.find(index);
        found != specifications.end()) {
      const auto& specification = found->second;
      hole.type = ToHoleType(specification);
      hole.standard = specification.standard;
      hole.fastener = specification.fastener;
      hole.size = specification.size;
      const auto* profile =
          FindSketch(result.features, feature, SketchRole::kProfile);
      if (profile != nullptr && profile->unreadable_dimensions.empty())
        hole.dimensions =
            ToHoleDimensions(specification, hole.end, profile->dimensions);
    }
    const auto* position =
        FindSketch(result.features, feature, SketchRole::kPosition);
    const bool is_spatial =
        position != nullptr && position->class_name == kSpatialSketchClass;
    if (position != nullptr && !is_spatial)
      hole.start = ReadSketchPlane(
          data, reader, std::span(result.features).first(index), stored,
          static_cast<std::size_t>(position - result.features.data()));
    const bool has_start = hole.start && IsComplete(*hole.start);
    if (!hole.dimensions || (!has_start && !is_spatial))
      ++result.incomplete_holes;
  }
}

// Sets FaceStep::feature_index of the steps of both faces.
//
// @return Whether `known` has the features that made the faces.
bool ResolveFaces(std::span<const Feature> known, Edge& edge) {
  const auto resolve = [&](std::vector<FaceStep>& face) {
    for (auto& step : face)
      if (const auto found =
              std::ranges::find(known, step.feature_id, &Feature::id);
          found != known.end())
        step.feature_index = static_cast<std::size_t>(found - known.begin());
    return face.front().feature_index.has_value();
  };
  const bool has_first = resolve(edge.first_face);
  return resolve(edge.second_face) && has_first;
}

// The same for all edges. A feature can only replace edges between faces that
// itself or a feature in front of it has made. Others were not read correctly.
void ResolveFaces(const std::vector<Feature>& features, std::size_t index,
                  StoredEdges& stored) {
  const auto known = std::span(features).first(index + 1);
  StoredEdges resolved{{.edges = {}, .unreadable = stored.replaced.unreadable},
                       {}};
  for (std::size_t i = 0; i < stored.marks.size(); ++i) {
    auto& edge = stored.replaced.edges[i];
    if (ResolveFaces(known, edge)) {
      resolved.replaced.edges.push_back(std::move(edge));
      resolved.marks.push_back(stored.marks[i]);
    } else {
      ++resolved.replaced.unreadable;
    }
  }
  stored = std::move(resolved);
}

// StoredEdges::marks, by the index in the stored features.
using EdgeMarks = std::map<std::size_t, std::vector<std::size_t>>;

// Reads the edges of fillets and chamfers. Those that are stored several times
// must agree.
//
// @param stored The features in the order of the stream.
// @param[out] unreadable The features of which edges are missing.
EdgeMarks ReadEdges(std::span<const uint8_t> data, const TagFinder& tags,
                    const FaceReader& faces,
                    const std::vector<StoredFeature>& stored,
                    std::vector<Feature>& features,
                    std::set<std::size_t>& unreadable) {
  EdgeMarks marks;
  std::set<std::size_t> read;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const auto& [begin, index, name_text] = stored[i];
    auto& feature = features[index];
    if (!ReplacesEdges(feature.class_name)) continue;
    const std::size_t end =
        i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    std::optional<ReplacedEdges> edges;
    if (auto found = ReadReplacedEdges(data, tags, faces, begin, end)) {
      ResolveFaces(features, index, *found);
      edges = std::move(found->replaced);
      marks[i] = std::move(found->marks);
    }
    const bool is_new = read.insert(index).second;
    if (!edges || edges->unreadable > 0 ||
        (!is_new && feature.replaced_edges != edges))
      unreadable.insert(index);
    if (is_new)
      feature.replaced_edges = std::move(edges);
    else if (feature.replaced_edges != edges)
      feature.replaced_edges.reset();
  }
  return marks;
}

bool StartsFromEdges(const Feature& feature) {
  if (feature.fillet)
    return feature.fillet->type == FilletType::kConstantRadius ||
           feature.fillet->type == FilletType::kVariableRadius;
  return !feature.chamfer || feature.chamfer->mode != ChamferMode::kVertex;
}

// Reads the edges, types and sizes of fillets and chamfers. Those that are
// stored several times must agree.
//
// @param stored The features in the order of the stream.
void ReadFillets(std::span<const uint8_t> data, const StreamClasses& classes,
                 const FaceReader& faces,
                 const std::vector<Parameter>& parameters,
                 const std::vector<StoredFeature>& stored,
                 FeatureStream& result) {
  const TagFinder tags(data, classes.declarations);
  const FilletReader reader(data, classes, faces, parameters);
  std::set<std::size_t> read, incomplete, without_edges;
  auto marks =
      ReadEdges(data, tags, faces, stored, result.features, without_edges);
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    auto& feature = result.features[index];
    if (!ReplacesEdges(feature.class_name)) continue;
    const FilletPlace place{
        stored[i].name_text,
        i + 1 < stored.size() ? stored[i + 1].begin : data.size(),
        std::move(marks[i])};
    const auto features = std::span(result.features).first(index + 1);
    const bool is_new = read.insert(index).second;
    const auto keep_same = [&](auto& known, const auto& value) {
      if (is_new) known = value;
      if (known != value) known.reset();
      if (!known || !IsComplete(*known)) incomplete.insert(index);
    };
    if (feature.class_name == "Chamfer_c")
      keep_same(feature.chamfer, reader.ReadChamfer(features, place));
    else
      keep_same(feature.fillet, reader.ReadFillet(features, place));
  }
  result.incomplete_fillets = incomplete.size();
  result.unreadable_edges = static_cast<std::size_t>(
      std::ranges::count_if(without_edges, [&](std::size_t index) {
        return StartsFromEdges(result.features[index]);
      }));
}

// Finds the last of the cosmetic threads and bends that are stored inside a
// pattern or mirror. They are copies, or the thread that it repeats.
//
// @param position Of the pattern.
// @return `position` if there are none or if other inputs are inside.
std::size_t FindLastCopy(std::span<const uint8_t> data,
                         const std::vector<StoredFeature>& stored,
                         const std::vector<Feature>& features,
                         std::size_t position) {
  const auto inside = FindInputsInside(data, stored[position].name_text);
  if (!inside || inside->count >= stored.size() - position ||
      stored[position + 1].begin != inside->begin)
    return position;
  const std::size_t last = position + inside->count;
  for (std::size_t i = position + 1; i <= last; ++i) {
    const auto& name = features[stored[i].feature_index].class_name;
    if (!name.ends_with("CosmeticThread_c") && name != "moOneBend_c")
      return position;
  }
  return last;
}

// Finds what a pattern stores behind the copies inside of it. Its dimensions
// are the last ones there, and nothing of it is in front of those of the copy.
PatternPlace FindOwnPart(std::span<const uint8_t> data,
                         const std::vector<Parameter>& parameters,
                         const std::vector<StoredFeature>& stored,
                         const std::vector<Feature>& features,
                         std::size_t position) {
  const std::size_t last = FindLastCopy(data, stored, features, position);
  PatternPlace place{stored[last].name_text, last + 1 < stored.size()
                                                 ? stored[last + 1].begin
                                                 : data.size()};
  if (last == position) return place;
  const auto& feature = features[stored[position].feature_index];
  const std::size_t own =
      feature.dimensions.size() + feature.unreadable_dimensions.size();
  std::vector<std::size_t> values;
  for (const auto& parameter : parameters)
    if (parameter.object.begin >= place.begin &&
        parameter.object.begin < place.end)
      values.push_back(parameter.value_at);
  if (values.size() > own) place.begin = values[values.size() - own - 1];
  return place;
}

// @param own The part of the pattern behind the copies inside of it.
std::optional<RepeatedFeatures> ReadRepeatedFeatures(
    std::span<const uint8_t> data, const std::vector<Feature>& features,
    const FeaturePlace& place, const PatternPlace& own,
    FeatureNumbers& numbers) {
  const auto pattern = data.subspan(own.begin, own.end - own.begin);
  RepeatedFeatures result;
  const auto list = ReadRepeatedNumbers(pattern);
  if (!list) {
    result.bodies = CountRepeatedBodies(pattern);
    return result.bodies > 0 ? std::optional(result) : std::nullopt;
  }
  std::set<std::size_t> found;
  for (const uint32_t number : *list) {
    const auto index =
        numbers.Find(number, place.begin, &FeaturePlace::can_be_repeated);
    // Each feature is only repeated once.
    if (index && *index < place.feature_index && found.insert(*index).second)
      result.features.push_back({features[*index].id, *index});
    else
      ++result.unreadable;
  }
  return result;
}

// Reads which features and sketches others use. Features that are stored
// several times must agree.
//
// @param stored The features in the order of the stream.
void ReadUsedFeatures(std::span<const uint8_t> data,
                      const std::vector<ClassDeclaration>& declarations,
                      const ResolvedClasses& classes,
                      const std::vector<Parameter>& parameters,
                      const std::vector<StoredFeature>& stored,
                      FeatureStream& result) {
  if (std::ranges::none_of(result.features, [](const Feature& feature) {
        return RepeatsFeatures(feature.class_name) ||
               UsesSketches(feature.class_name);
      }))
    return;
  const auto places = ToPlaces(data, stored, result.features);
  FeatureNumbers numbers(data, declarations, classes, places);
  std::set<std::size_t> read, patterns, users;  // the last two are unreadable
  for (std::size_t i = 0; i < places.size(); ++i) {
    const std::size_t index = places[i].feature_index;
    auto& feature = result.features[index];
    const bool is_new = read.insert(index).second;
    if (RepeatsFeatures(feature.class_name)) {
      auto repeated = ReadRepeatedFeatures(
          data, result.features, places[i],
          FindOwnPart(data, parameters, stored, result.features, i), numbers);
      if (!is_new && feature.repeated_features != repeated) repeated.reset();
      if (!repeated || repeated->unreadable > 0) patterns.insert(index);
      feature.repeated_features = std::move(repeated);
    }
    if (UsesSketches(feature.class_name)) {
      auto [sketches, is_incomplete] =
          ReadUsedSketches(data, result.features, places, i, numbers);
      if (!is_new && feature.sketches != sketches) {
        sketches.clear();
        is_incomplete = true;
      }
      if (is_incomplete) users.insert(index);
      feature.sketches = std::move(sketches);
    }
  }
  result.unreadable_patterns = patterns.size();
  result.unreadable_sketch_uses = users.size();
}

// Sets a sketch pattern and its sketch.
//
// @param is_known It is stored several times. Then all must agree.
// @param index The pattern.
void KeepSketchPattern(const std::optional<StoredSketchPattern>& stored,
                       bool is_known, std::size_t index,
                       std::vector<Feature>& features) {
  std::optional<SketchPattern> pattern;
  std::vector<UsedSketch> sketches;
  if (stored) {
    pattern = stored->pattern;
    const auto known = std::span(features).first(index);
    const auto sketch = std::ranges::find_if(known, [&](const Feature& before) {
      return before.id.value == stored->sketch &&
             before.class_name == kSketchClass;
    });
    if (sketch != known.end())
      sketches.push_back({SketchRole::kPosition, sketch->id,
                          static_cast<std::size_t>(sketch - known.begin())});
  }
  auto& feature = features[index];
  if (is_known && feature.sketch_pattern != pattern) pattern.reset();
  if (is_known && feature.sketches != sketches) sketches.clear();
  feature.sketch_pattern = std::move(pattern);
  feature.sketches = std::move(sketches);
}

// Reads where patterns and mirrors repeat features. Those that are stored
// several times must agree.
//
// @param stored The features in the order of the stream.
void ReadPatterns(std::span<const uint8_t> data, const StreamClasses& classes,
                  const FaceReader& faces,
                  const std::vector<Parameter>& parameters,
                  const std::vector<StoredFeature>& stored,
                  FeatureStream& result) {
  const PatternReader reader(data, classes, faces, parameters);
  std::set<std::size_t> read, incomplete, without_sketch;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    auto& feature = result.features[index];
    const auto place =
        FindOwnPart(data, parameters, stored, result.features, i);
    const auto features = std::span(result.features).first(index + 1);
    const auto keep_same = [&](auto& known, const auto& value) {
      const bool is_new = read.insert(index).second;
      if (is_new) known = value;
      if (known != value) known.reset();
      if (!known || !IsComplete(*known)) incomplete.insert(index);
    };
    if (feature.class_name == "moLPattern_c")
      keep_same(feature.linear_pattern, reader.ReadLinear(features, place));
    else if (feature.class_name == "moCirPattern_c")
      keep_same(feature.circular_pattern, reader.ReadCircular(features, place));
    else if (feature.class_name == "moAPattern_c")
      keep_same(feature.fill_pattern, reader.ReadFill(features, place));
    else if (feature.class_name == "moMirrorPattern_c" ||
             feature.class_name == kBodyMirrorClass)
      keep_same(feature.mirror, reader.ReadMirror(features, place));
    if (feature.class_name != kSketchPatternClass) continue;
    KeepSketchPattern(reader.ReadSketch(place), !read.insert(index).second,
                      index, result.features);
    if (!feature.sketch_pattern || !IsComplete(*feature.sketch_pattern))
      incomplete.insert(index);
    if (feature.sketches.empty()) without_sketch.insert(index);
  }
  result.incomplete_patterns = incomplete.size();
  result.unreadable_sketch_uses += without_sketch.size();
}

// Reads the patterns and mirrors of an assembly. Those that are stored several
// times must agree.
//
// @param stored The features in the order of the stream.
void ReadComponentPatterns(std::span<const uint8_t> data,
                           std::span<const uint8_t> configuration_data,
                           const StreamClasses& classes,
                           const FaceReader& faces,
                           const std::vector<Parameter>& parameters,
                           const std::vector<StoredFeature>& stored,
                           FeatureStream& result) {
  std::vector<FeatureId> ids;
  for (const auto& feature : result.features)
    if (RepeatsComponents(feature.class_name)) ids.push_back(feature.id);
  if (ids.empty()) return;
  const auto components = ReadComponents(configuration_data, ids);
  const ComponentPatternReader reader(data, classes, faces, parameters,
                                      components);
  std::map<std::size_t, ComponentPattern> patterns;
  std::set<std::size_t> incomplete;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    const auto& name = result.features[index].class_name;
    if (!RepeatsComponents(name)) continue;
    const PatternPlace place{stored[i].name_text, i + 1 < stored.size()
                                                      ? stored[i + 1].begin
                                                      : data.size()};
    auto pattern =
        reader.Read(std::span(result.features).first(index + 1), place);
    if (!IsComplete(pattern, name)) incomplete.insert(index);
    const auto [known, is_new] = patterns.try_emplace(index, pattern);
    if (is_new || known->second == pattern) continue;
    known->second = {};
    incomplete.insert(index);
  }
  for (auto& [index, pattern] : patterns) {
    auto& feature = result.features[index];
    feature.repeated_components = std::move(pattern.components);
    feature.linear_pattern = std::move(pattern.linear);
    feature.circular_pattern = std::move(pattern.circular);
    feature.mirror = std::move(pattern.mirror);
  }
  result.incomplete_component_patterns = incomplete.size();
}

constexpr std::string_view kEdgeFlangeClass = "moEdgeFlange_c";
constexpr std::string_view kSheetMetalFolderClass = "moTemplateSheetMetal_c";
constexpr std::string_view kHemClass = "moHem_c";
constexpr std::string_view kSketchedBendClass = "moSM3dBend_c";
constexpr std::string_view kClosedCornerClass = "moCornerFeat_c";

bool HasOutlines(std::string_view class_name) {
  return class_name == kEdgeFlangeClass || class_name == kHemClass;
}

bool HasBendStates(std::string_view class_name) {
  return class_name == "moUnFold_c" || class_name == "moFold_c";
}

bool HasSheetMetalParameters(std::string_view class_name) {
  return class_name == "moSheetMetal_c" || class_name == kSheetMetalFolderClass;
}

bool IsOfSheetMetal(const Feature& feature) {
  const std::string_view name = feature.class_name;
  return !feature.is_folder_end &&
         (HasSheetMetalParameters(name) || HasBendStates(name) ||
          name == kEdgeFlangeClass || name == kMiteredFlangeClass ||
          name == kHemClass || name == kSketchedBendClass ||
          name == kFlatPatternClass || name == kClosedCornerClass ||
          name == kRipClass || name == kCornerBreakClass ||
          name == kCrossBreakClass);
}

bool CanHaveClass(const Feature& feature, bool (*is_class)(std::string_view)) {
  return is_class(feature.class_name) ||
         std::ranges::any_of(feature.possible_classes, is_class);
}

// Finds the last of the sketches and bends that are stored inside a feature of
// sheet metal. The next feature can have sketches as well. The feature thus has
// them only if a bend or a folder follows, which has its number of sketches.
//
// @param position Of the feature.
// @return `position` if there are none.
std::size_t FindLastPart(std::span<const uint8_t> data,
                         const std::vector<StoredFeature>& stored,
                         const std::vector<Feature>& features,
                         const std::vector<Parameter>& parameters,
                         std::size_t position) {
  constexpr std::size_t kFieldsBehindName = 16;
  const auto is_sketch = [](std::string_view name) {
    return name == kSketchClass || name == kSpatialSketchClass ||
           name == "moAlignGroup_c" || name == "moUiBend_c";
  };
  const auto is_bend = [](std::string_view name) {
    return name == "moOneBend_c" || name == "moSketchBend_c";
  };
  const auto is_folder = [](std::string_view name) {
    return name == "moFoldUpDownSketchFolder_c";
  };
  const auto is_at = [&](std::size_t i, bool (*is_class)(std::string_view)) {
    return i < stored.size() &&
           CanHaveClass(features[stored[i].feature_index], is_class);
  };
  // Bends have no allowance.
  const auto has_own_dimensions = [&](std::size_t i) {
    constexpr std::string_view kAllowance = "D3";
    const std::size_t end =
        i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    return std::ranges::any_of(parameters, [&](const Parameter& parameter) {
      return parameter.dimension && parameter.name == kAllowance &&
             parameter.object.begin >= stored[i].begin &&
             parameter.object.begin < end;
    });
  };
  std::size_t next = position + 1;
  while (is_at(next, is_sketch)) ++next;
  // If the class of the folder is not certain, it can also pass for a sketch.
  if (!is_at(next, is_folder) && !is_at(next, is_bend) && next > position + 1 &&
      is_at(next - 1, is_folder))
    --next;
  if (is_at(next, is_folder)) {
    Cursor in(data, stored[next].name_text);
    static_cast<void>(in.Text());
    in.Skip(kFieldsBehindName);
    auto sketches = ReadInputCount(in).value_or(0);
    for (++next; sketches > 0 && is_at(next, is_sketch); ++next)
      if (features[stored[next].feature_index].class_name != "moAlignGroup_c")
        --sketches;
  } else if (!is_at(next, is_bend)) {
    return position;
  }
  while (is_at(next, is_bend)) ++next;
  // An edge flange can have its sketches behind its bends. Its own dimensions
  // are always behind the last part.
  std::size_t last = next - 1;
  while (is_at(last + 1, is_sketch) && !has_own_dimensions(last)) ++last;
  return has_own_dimensions(last) ? last : next - 1;
}

// Finds the sketches with the outlines of an edge flange or a hem. Each bend
// has one.
//
// @param parts The stored parts inside the feature.
// @return Nothing if it is not certain.
std::vector<UsedSketch> FindOutlines(std::span<const StoredFeature> parts,
                                     const std::vector<Feature>& features) {
  std::vector<UsedSketch> result;
  std::ptrdiff_t bends = 0;
  for (const auto& part : parts) {
    const auto& feature = features[part.feature_index];
    if (feature.class_name == "moOneBend_c") ++bends;
    if (feature.class_name == kSketchClass)
      result.push_back({SketchRole::kProfile, feature.id, part.feature_index});
  }
  if (std::ssize(result) != bends) result.clear();
  return result;
}

// A body can use the relief of the folder of the sheet metal.
//
// @param known The features in front of the body.
SheetMetalParameters ToSheetMetal(const StoredSheetMetal& stored,
                                  std::span<const Feature> known) {
  SheetMetalParameters result = stored.parameters;
  const auto folder =
      std::ranges::find(known, kSheetMetalFolderClass, &Feature::class_name);
  if (folder == known.end() || stored.follows_folder == false ||
      result.relief_use == BendReliefUse::kNone)
    return result;
  const auto use = folder->sheet_metal ? folder->sheet_metal->relief_use
                                       : BendReliefUse::kUnknown;
  if (stored.follows_folder && use == BendReliefUse::kLeftToBodies)
    return result;
  result.relief.reset();
  result.relief_use = BendReliefUse::kUnknown;
  if (stored.follows_folder && use == BendReliefUse::kOwn) {
    result.relief = folder->sheet_metal->relief;
    result.relief_use = use;
  }
  return result;
}

// Sets FaceStep::feature_index of the edges at which a feature starts.
void ResolveEdges(std::span<const Feature> known, ReplacedEdges& edges) {
  edges.unreadable += std::erase_if(
      edges.edges, [&](Edge& edge) { return !ResolveFaces(known, edge); });
}

// @param numbers Finds the bends.
// @param position Where the feature begins.
BendStates ToBendStates(const StoredBendStates& stored,
                        const std::vector<Feature>& features,
                        FeatureNumbers& numbers, std::size_t position) {
  BendStates result;
  result.fixed_face = stored.fixed_face;
  if (!stored.bends) return result;
  std::set<std::size_t> found;
  for (const uint32_t number : *stored.bends) {
    const auto index =
        numbers.Find(number, position, &FeaturePlace::can_be_bend);
    // Each bend is only there once.
    if (index && found.insert(*index).second)
      result.bends.push_back({features[*index].id, *index});
    else
      ++result.unreadable;
  }
  return result;
}

// Whether some values of a feature of sheet metal are not certain.
bool LacksSheetMetal(const Feature& feature) {
  const auto is_complete = [](const auto& value) {
    return value && IsComplete(*value);
  };
  const std::string_view name = feature.class_name;
  if (!IsOfSheetMetal(feature)) return false;
  if (HasSheetMetalParameters(name)) return !is_complete(feature.sheet_metal);
  if (HasBendStates(name)) return !is_complete(feature.bend_states);
  if (name == kEdgeFlangeClass) return !is_complete(feature.edge_flange);
  if (name == kMiteredFlangeClass) return !is_complete(feature.mitered_flange);
  if (name == kHemClass) return !is_complete(feature.hem);
  if (name == kSketchedBendClass) return !is_complete(feature.sketched_bend);
  if (name == kClosedCornerClass) return !is_complete(feature.closed_corner);
  if (name == kRipClass) return !is_complete(feature.rip);
  if (name == kCornerBreakClass) return !is_complete(feature.corner_break);
  if (name == kCrossBreakClass) return !is_complete(feature.cross_break);
  return !is_complete(feature.flat_pattern);
}

// Reads a feature that can have its sketches inside. They are the next features
// then, but those can also belong to another feature behind it. So first the
// part without them is tried.
//
// @param position Of the feature in `stored`.
// @param read Gets the end of the part and returns an optional.
template <typename Read>
auto ReadWithOwnSketches(const std::vector<StoredFeature>& stored,
                         const std::vector<Feature>& features, std::size_t size,
                         std::size_t position, const Read& read)
    -> decltype(read(size)) {
  for (std::size_t next = position + 1;; ++next) {
    const bool is_last = next >= stored.size();
    if (auto found = read(is_last ? size : stored[next].begin)) return found;
    if (is_last ||
        features[stored[next].feature_index].class_name != kSketchClass)
      return std::nullopt;
  }
}

// Reads the features of sheet metal. Those that are stored several times must
// agree.
//
// @param stored The features in the order of the stream.
void ReadSheetMetal(std::span<const uint8_t> data, const StreamClasses& classes,
                    const FaceReader& faces,
                    const std::vector<Parameter>& parameters,
                    const std::vector<StoredFeature>& stored,
                    FeatureStream& result) {
  if (std::ranges::none_of(result.features, IsOfSheetMetal)) return;
  const SheetMetalReader reader(data, classes, faces, parameters);
  const ClosedCornerReader corners(data, classes, faces);
  const TagFinder tags(data, classes.declarations);
  const ParentReader parents(data, classes, faces);
  FeatureNumbers numbers(data, classes.declarations, classes.numbers,
                         ToPlaces(data, stored, result.features));
  std::set<std::size_t> read;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    auto& feature = result.features[index];
    if (!IsOfSheetMetal(feature)) continue;
    const std::size_t last =
        FindLastPart(data, stored, result.features, parameters, i);
    const SheetMetalPlace place{
        stored[i].name_text,
        last == i ? stored[i].name_text : stored[last].begin,
        last + 1 < stored.size() ? stored[last + 1].begin : data.size()};
    const auto known = std::span(result.features).first(index);
    const auto keep_same = [&](auto& before, const auto& value) {
      const bool is_new = read.insert(index).second;
      if (is_new) before = value;
      if (before != value) before.reset();
    };
    const std::string_view name = feature.class_name;
    if (HasOutlines(name)) {
      auto outlines = FindOutlines(std::span(stored).subspan(i + 1, last - i),
                                   result.features);
      if (read.contains(index) && feature.sketches != outlines)
        outlines.clear();
      feature.sketches = std::move(outlines);
    }
    if (HasSheetMetalParameters(name)) {
      std::optional<SheetMetalParameters> sheet;
      if (const auto found = reader.ReadParameters(name, place))
        sheet = name == kSheetMetalFolderClass ? found->parameters
                                               : ToSheetMetal(*found, known);
      keep_same(feature.sheet_metal, sheet);
    } else if (name == kEdgeFlangeClass) {
      auto flange = reader.ReadEdgeFlange(place);
      if (flange) ResolveEdges(known, flange->edges);
      keep_same(feature.edge_flange, flange);
    } else if (name == kMiteredFlangeClass) {
      auto flange = reader.ReadMiteredFlange(place);
      if (flange) ResolveEdges(known, flange->edges);
      keep_same(feature.mitered_flange, flange);
    } else if (name == kHemClass) {
      auto hem = reader.ReadHem(place);
      if (hem) ResolveEdges(known, hem->edges);
      keep_same(feature.hem, hem);
    } else if (name == kSketchedBendClass) {
      keep_same(feature.sketched_bend, reader.ReadSketchedBend(known, place));
    } else if (name == kClosedCornerClass) {
      keep_same(feature.closed_corner,
                corners.Read(known, place.begin, place.end));
    } else if (name == kRipClass) {
      auto rip = ReadRip(data, tags, faces, place.begin, place.end);
      if (rip)
        rip->unreadable += std::erase_if(rip->edges, [&](RippedEdge& ripped) {
          return !ResolveFaces(known, ripped.edge);
        });
      keep_same(feature.rip, rip);
    } else if (name == kCornerBreakClass) {
      keep_same(feature.corner_break,
                ReadCornerBreak(data, tags, parents, faces, known, place.begin,
                                place.end));
    } else if (name == kCrossBreakClass) {
      keep_same(feature.cross_break,
                ReadWithOwnSketches(stored, result.features, data.size(), i,
                                    [&](std::size_t end) {
                                      return ReadCrossBreak(data, parents,
                                                            faces, known,
                                                            place.begin, end);
                                    }));
    } else if (HasBendStates(name)) {
      keep_same(feature.bend_states,
                std::optional(ToBendStates(reader.ReadBendStates(known, place),
                                           result.features, numbers,
                                           stored[i].begin)));
    } else {
      // The copies in front can have a fixed face that was replaced later.
      const auto pattern = reader.ReadFlatPattern(known, place);
      if (!feature.flat_pattern || IsComplete(pattern))
        feature.flat_pattern = pattern;
    }
  }
  result.incomplete_sheet_metal = static_cast<std::size_t>(
      std::ranges::count_if(result.features, LacksSheetMetal));
  result.unreadable_sketch_uses += static_cast<std::size_t>(
      std::ranges::count_if(result.features, [](const Feature& feature) {
        return HasOutlines(feature.class_name) && feature.sketches.empty();
      }));
}

// Reads the shells. Those that are stored several times must agree.
//
// @param stored The features in the order of the stream.
void ReadShells(std::span<const uint8_t> data, const StreamClasses& classes,
                const FaceReader& faces,
                const std::vector<Parameter>& parameters,
                const std::vector<StoredFeature>& stored,
                FeatureStream& result) {
  if (std::ranges::find(result.features, kShellClass, &Feature::class_name) ==
      result.features.end())
    return;
  const ShellReader reader(data, classes, faces, parameters);
  std::set<std::size_t> incomplete;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    auto& feature = result.features[index];
    if (feature.class_name != kShellClass) continue;
    const ShellPlace place{stored[i].name_text, i + 1 < stored.size()
                                                    ? stored[i + 1].begin
                                                    : data.size()};
    const auto shell =
        reader.Read(std::span(result.features).first(index + 1), place);
    if (feature.shell && feature.shell != shell)
      feature.shell = Shell{};
    else
      feature.shell = shell;
    if (!IsComplete(*feature.shell)) incomplete.insert(index);
  }
  result.incomplete_shells = incomplete.size();
}

// Reads the scaled bodies. Those that are stored several times must agree.
//
// @param stored The features in the order of the stream.
void ReadScales(std::span<const uint8_t> data,
                const std::vector<StoredFeature>& stored,
                FeatureStream& result) {
  for (std::size_t i = 0; i < stored.size(); ++i) {
    auto& feature = result.features[stored[i].feature_index];
    if (feature.class_name != kScaleClass) continue;
    const std::size_t begin = stored[i].name_text;
    const std::size_t end =
        i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    const auto scale = ReadScale(data.subspan(begin, end - begin));
    feature.scale = feature.scale && feature.scale != scale ? Scale{} : scale;
  }
  result.incomplete_scales = static_cast<std::size_t>(
      std::ranges::count_if(result.features, [](const Feature& feature) {
        return feature.scale && !IsComplete(*feature.scale);
      }));
}

// Reads the helices. Those that are stored several times must agree.
//
// @param stored The features in the order of the stream.
void ReadHelices(std::span<const uint8_t> data, const StreamClasses& classes,
                 const std::vector<Parameter>& parameters,
                 const std::vector<StoredFeature>& stored,
                 FeatureStream& result) {
  const TagFinder tags(data, classes.declarations);
  std::set<std::size_t> read;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    auto& feature = result.features[index];
    if (feature.class_name != kHelixClass) continue;
    const std::size_t end =
        i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    const auto helix =
        ReadHelix(data, tags, parameters, stored[i].name_text, end);
    if (read.insert(index).second)
      feature.helix = helix;
    else if (feature.helix != helix)
      feature.helix.reset();
  }
  result.incomplete_helices = static_cast<std::size_t>(
      std::ranges::count_if(read, [&](std::size_t index) {
        const auto& helix = result.features[index].helix;
        return !helix || !IsComplete(*helix);
      }));
}

// Nothing if the points or the coordinate system are not certain.
std::optional<PointCurve> ToPointCurve(std::span<const uint8_t> data,
                                       const FaceReader& faces,
                                       const std::vector<Feature>& features,
                                       std::size_t begin, std::size_t end) {
  auto stored = ReadPointCurve(data, begin, end);
  if (!stored) return std::nullopt;
  PointCurve curve{std::move(stored->points), std::nullopt};
  if (!stored->has_coordinate_system) return curve;
  const auto references = FindReferences(data, faces, stored->end, end);
  if (references.size() != 1 || !references.front().feature_number)
    return std::nullopt;
  const FeatureId id{*references.front().feature_number};
  const auto system = std::ranges::find(features, id, &Feature::id);
  if (system == features.end() || system->class_name != "moCoordSys_c")
    return std::nullopt;
  curve.coordinate_system = id;
  return curve;
}

// Reads the curves through points. Those that are stored several times must
// agree.
//
// @param stored The features in the order of the stream.
void ReadPointCurves(std::span<const uint8_t> data, const FaceReader& faces,
                     const std::vector<StoredFeature>& stored,
                     FeatureStream& result) {
  std::set<std::size_t> read;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    auto& feature = result.features[index];
    if (feature.class_name != kPointCurveClass) continue;
    const std::size_t end =
        i + 1 < stored.size() ? stored[i + 1].begin : data.size();
    auto curve =
        ToPointCurve(data, faces, result.features, stored[i].name_text, end);
    if (read.insert(index).second)
      feature.point_curve = std::move(curve);
    else if (feature.point_curve != curve)
      feature.point_curve.reset();
  }
  result.unreadable_point_curves = static_cast<std::size_t>(
      std::ranges::count_if(read, [&](std::size_t index) {
        return !result.features[index].point_curve;
      }));
}

// Finds the sketch of a wrap. It can be inside the wrap or in front of it.
//
// @param position Of the wrap in `stored`.
std::vector<UsedSketch> FindWrappedSketch(
    const StoredWrap& wrap, const std::vector<StoredFeature>& stored,
    const std::vector<Feature>& features, std::size_t position,
    FeatureNumbers& numbers) {
  const auto is_sketch = [&](std::size_t i) {
    return i < stored.size() &&
           features[stored[i].feature_index].class_name == kSketchClass;
  };
  std::optional<std::size_t> likely;
  if (is_sketch(position + 1) && stored[position + 1].begin < wrap.at)
    likely = position + 1;
  else if (position > 0 && is_sketch(position - 1))
    likely = position - 1;
  const auto index = numbers.Find(wrap.sketch_number, wrap.at,
                                  &FeaturePlace::can_be_sketch, likely);
  if (!index || features[*index].class_name != kSketchClass) return {};
  return {{SketchRole::kProfile, features[*index].id, *index}};
}

// Reads the wrapped sketches. Those that are stored several times must agree.
//
// @param stored The features in the order of the stream.
void ReadWraps(std::span<const uint8_t> data, const StreamClasses& classes,
               const FaceReader& faces,
               const std::vector<StoredFeature>& stored,
               FeatureStream& result) {
  if (std::ranges::find(result.features, kWrapClass, &Feature::class_name) ==
      result.features.end())
    return;
  const TagFinder tags(data, classes.declarations);
  const ParentReader parents(data, classes, faces);
  FeatureNumbers numbers(data, classes.declarations, classes.numbers,
                         ToPlaces(data, stored, result.features));
  std::set<std::size_t> read;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    auto& feature = result.features[index];
    if (feature.class_name != kWrapClass) continue;
    const auto known = std::span(result.features).first(index);
    const auto wrap = ReadWithOwnSketches(
        stored, result.features, data.size(), i, [&](std::size_t end) {
          return ReadWrap(data, tags, parents, faces, known,
                          stored[i].name_text, end);
        });
    const auto settings = wrap ? std::optional(wrap->wrap) : std::nullopt;
    auto sketches =
        wrap ? FindWrappedSketch(*wrap, stored, result.features, i, numbers)
             : std::vector<UsedSketch>{};
    if (read.insert(index).second) {
      feature.wrap = settings;
      feature.sketches = std::move(sketches);
      continue;
    }
    if (feature.wrap != settings) feature.wrap.reset();
    if (feature.sketches != sketches) feature.sketches.clear();
  }
  result.incomplete_wraps = static_cast<std::size_t>(
      std::ranges::count_if(read, [&](std::size_t index) {
        const auto& feature = result.features[index];
        return !feature.wrap || !IsComplete(*feature.wrap) ||
               feature.sketches.empty();
      }));
}

// The sketches of a form tool are inside. The last one tells how the tool is
// turned. In newer files, one with the positions is in front of it.
//
// @param position Of the form tool in `stored`.
std::vector<UsedSketch> FindFormToolSketches(
    const StoredFormTool& tool, const std::vector<StoredFeature>& stored,
    const std::vector<Feature>& features, std::size_t position) {
  constexpr std::size_t kMaxSketches = 2;
  std::vector<UsedSketch> sketches;
  for (std::size_t i = position + 1;
       i < stored.size() && stored[i].begin < tool.at; ++i) {
    const std::size_t index = stored[i].feature_index;
    if (features[index].class_name != kSketchClass) return {};
    sketches.push_back({SketchRole::kPosition, features[index].id, index});
  }
  if (sketches.empty() || sketches.size() > kMaxSketches) return {};
  sketches.back().role = SketchRole::kOrientation;
  return sketches;
}

// Reads the form tools. Those that are stored several times must agree.
//
// @param stored The features in the order of the stream.
void ReadFormTools(std::span<const uint8_t> data,
                   const std::vector<StoredFeature>& stored,
                   FeatureStream& result) {
  std::set<std::size_t> read;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    auto& feature = result.features[index];
    if (feature.class_name != kFormToolClass) continue;
    const auto found = ReadWithOwnSketches(
        stored, result.features, data.size(), i, [&](std::size_t end) {
          return ReadFormTool(data, stored[i].name_text, end);
        });
    const auto tool = found ? std::optional(found->tool) : std::nullopt;
    auto sketches =
        found ? FindFormToolSketches(*found, stored, result.features, i)
              : std::vector<UsedSketch>{};
    if (read.insert(index).second) {
      feature.form_tool = tool;
      feature.sketches = std::move(sketches);
      continue;
    }
    if (feature.form_tool != tool) feature.form_tool.reset();
    if (feature.sketches != sketches) feature.sketches.clear();
  }
  result.incomplete_form_tools = static_cast<std::size_t>(
      std::ranges::count_if(read, [&](std::size_t index) {
        const auto& feature = result.features[index];
        return !feature.form_tool || !IsComplete(*feature.form_tool) ||
               feature.sketches.empty();
      }));
}

bool IsSweepClass(std::string_view name) {
  return name == "moSweep_c" || name == "moSweepCut_c";
}
bool IsLoftClass(std::string_view name) {
  return name == "moBlend_c" || name == "moBlendCut_c";
}

// @param data Up to the next feature.
// @param begin Where the name of the sweep is.
// @param known The features up to the sweep, which has its sketches already.
std::optional<Sweep> ReadSweep(std::span<const uint8_t> data, std::size_t begin,
                               const FaceReader& faces,
                               std::span<const Feature> known) {
  const auto feature = data.subspan(begin);
  auto sweep = ReadSweepOptions(feature, known.back().dimensions);
  if (!sweep) return std::nullopt;
  const auto mark = FindPathEdge(feature);
  if (!mark) return sweep;
  // The faces depend on the position in the whole stream.
  sweep->path_edge = ReadEdge(data, faces, begin + *mark);
  if (sweep->path_edge && !ResolveFaces(known, *sweep->path_edge))
    sweep->path_edge.reset();
  return sweep;
}

// Whether a sweep or a loft lacks something.
bool LacksSweepOptions(const Feature& feature) {
  if (IsLoftClass(feature.class_name))
    return !feature.loft || !IsComplete(*feature.loft);
  if (!IsSweepClass(feature.class_name)) return false;
  return !feature.sweep || !IsComplete(*feature.sweep) ||
         (!feature.sweep->path_edge &&
          std::ranges::find(feature.sketches, SketchRole::kPath,
                            &UsedSketch::role) == feature.sketches.end());
}

// Reads the options of sweeps and lofts. Those that are stored several times
// must agree.
//
// @param stored The features in the order of the stream.
void ReadSweeps(std::span<const uint8_t> data, const FaceReader& faces,
                const std::vector<StoredFeature>& stored,
                FeatureStream& result) {
  std::set<std::size_t> read;
  for (std::size_t i = 0; i < stored.size(); ++i) {
    const std::size_t index = stored[i].feature_index;
    auto& feature = result.features[index];
    const bool is_sweep = IsSweepClass(feature.class_name);
    if (!is_sweep && !IsLoftClass(feature.class_name)) continue;
    const std::size_t begin = stored[i].name_text;
    const auto part =
        data.first(i + 1 < stored.size() ? stored[i + 1].begin : data.size());
    const auto keep_same = [&](auto& known, const auto& value) {
      if (read.insert(index).second)
        known = value;
      else if (known != value)
        known.reset();
    };
    if (is_sweep)
      keep_same(feature.sweep,
                ReadSweep(part, begin, faces,
                          std::span(result.features).first(index + 1)));
    else
      keep_same(feature.loft,
                ReadLoftOptions(part.subspan(begin), feature.dimensions));
  }
  result.incomplete_sweeps = static_cast<std::size_t>(
      std::ranges::count_if(result.features, LacksSweepOptions));
}

// Form tools contain the document of the tool with all of its features. They do
// not belong to the part, but can have the names and numbers of its features.
std::vector<ByteRange> FindToolDocuments(std::span<const uint8_t> data,
                                         const std::vector<Node>& nodes) {
  std::vector<std::size_t> tools;
  for (const auto& node : nodes)
    if (node.feature.class_name == kFormToolClass)
      tools.push_back(node.feature.source_offset);
  std::vector<ByteRange> documents;
  for (std::size_t i = 0; i < tools.size(); ++i) {
    const std::size_t end = i + 1 < tools.size() ? tools[i + 1] : data.size();
    const auto tool = ReadFormTool(data, tools[i], end);
    if (tool && tool->document) documents.push_back(*tool->document);
  }
  return documents;
}

void RemoveObjectsInside(const std::vector<ByteRange>& ranges,
                         NamedObjects& named) {
  const auto is_inside = [&](const auto& object) {
    return std::ranges::any_of(ranges, [&](const ByteRange& range) {
      return object.object.begin >= range.begin &&
             object.object.begin < range.end;
    });
  };
  std::erase_if(named.features, is_inside);
  std::erase_if(named.parameters, is_inside);
}

// All positions stay the same. Zeros could be read as values, but no number,
// text or object consists only of these bytes.
//
// @return A copy without the contents of the ranges.
std::vector<uint8_t> Blank(std::span<const uint8_t> data,
                           const std::vector<ByteRange>& ranges) {
  constexpr uint8_t kBlank = 0xff;
  std::vector<uint8_t> result(data.begin(), data.end());
  for (const auto& range : ranges)
    std::ranges::fill(
        std::span(result).subspan(range.begin, range.end - range.begin),
        kBlank);
  return result;
}

}  // namespace

std::optional<NamedStream> ReadNamedStream(std::span<const uint8_t> data) {
  constexpr uint32_t kFirstNumber = 1;
  NamedStream result;
  result.declarations = FindDeclarations(data);
  const auto name_tag = FindNameTag(data, result.declarations);
  if (!name_tag) return {};
  auto named =
      FindNamedObjects(data, TagFinder(data, result.declarations), *name_tag);
  const auto objects = CollectObjects(named, result.declarations);
  result.classes = ResolveConfigurationClasses(data, result.declarations,
                                               objects, kFirstNumber);
  for (const auto& node : named.features)
    result.features.push_back(node.object);
  result.parameters = std::move(named.parameters);
  return result;
}

std::optional<FeatureStream> ReadFeatureStream(
    std::span<const uint8_t> data, std::span<const uint8_t> configuration_data,
    StreamKind kind, std::vector<Feature> known) {
  auto declarations = FindDeclarations(data);
  const auto name_tag = FindNameTag(data, declarations);
  if (!name_tag) return {};
  auto named = FindNamedObjects(data, TagFinder(data, declarations), *name_tag);
  auto& nodes = named.features;
  if (nodes.empty()) return {};
  const auto objects = CollectObjects(named, declarations);
  const bool is_configuration = kind == StreamKind::kConfiguration;
  const EquationSketchReader of_equations(
      is_configuration ? data : configuration_data, nodes);
  FeatureClassifier classifier(data, declarations, objects, configuration_data,
                               nodes, kind);
  classifier.Prove(of_equations);
  const auto& classes = classifier.numbers();
  const auto feature_classes = classifier.List();
  for (std::size_t i = 0; i < nodes.size(); ++i)
    SetClass(nodes[i], feature_classes[i].names);
  std::vector<uint8_t> without_tools;
  if (const auto tools = FindToolDocuments(data, nodes); !tools.empty()) {
    RemoveObjectsInside(tools, named);
    without_tools = Blank(data, tools);
    data = without_tools;
  }

  FeatureStream result;
  // Parts do not have it.
  result.is_assembly =
      std::ranges::find(declarations, "moAsmFeatData_c",
                        &ClassDeclaration::name) != declarations.end();
  std::vector<DimensionOwner> owners;
  std::vector<ObjectOwner> extrusion_owners;
  std::vector<ObjectOwner> revolution_owners;
  std::vector<StoredFeature> stored;
  std::vector<bool> is_rolled_back;
  // Flat patterns can be stored several times.
  std::map<std::pair<FeatureId, std::string>, std::size_t> indices;
  for (std::size_t i = 0; i < known.size(); ++i)
    indices.try_emplace({known[i].id, known[i].name}, i);
  result.features = std::move(known);
  std::set<std::size_t> of_configuration;
  auto found =
      is_configuration || result.is_assembly
          ? MovedFeatures{}
          : FindMovedFeatures(data, nodes, classes, configuration_data);
  result.features_without_place = found.without_place;
  auto moved = found.features.begin();
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    auto& node = nodes[i];
    for (; moved != found.features.end() && moved->next_node == i; ++moved) {
      of_configuration.insert(result.features.size());
      result.features.push_back(std::move(moved->feature));
    }
    const auto [place, is_new] = indices.try_emplace(
        {node.feature.id, node.feature.name}, result.features.size());
    const std::size_t index = place->second;
    owners.push_back(ToOwner(node, index));
    owners.back().needs_close_number = is_configuration;
    extrusion_owners.push_back(ToObjectOwner(node, index, HasExtrusion));
    revolution_owners.push_back(ToObjectOwner(node, index, IsRevolutionClass));
    stored.push_back({node.object.begin, index, node.feature.source_offset});
    is_rolled_back.push_back(node.feature.rolled_back);
    if (is_new)
      result.features.push_back(std::move(node.feature));
    else if (Replaces(node.feature, result.features[index], is_configuration))
      result.features[index] = std::move(node.feature);
  }
  MarkSketchesOfSimpleHoles(result.features, stored, extrusion_owners, owners);
  if (is_configuration)
    MarkSketchesInside(data, result.features, stored,
                       {&extrusion_owners, &revolution_owners}, owners);
  const auto earlier = FindDeclarations(configuration_data);
  MarkEnds(data, {declarations, classes, earlier}, owners);
  const auto shared = ReadSharedDimensions(configuration_data);
  auto dimensions = ReadDimensions(
      data, declarations, classes, earlier, named.parameters, owners,
      result.features.size(),
      shared ? std::span<const SharedParameter>(shared->parameters)
             : std::span<const SharedParameter>{});
  result.dimensions_without_feature = dimensions.without_feature;
  const StreamClasses stream_classes{declarations, classes, earlier};
  const FaceReader faces(data, stream_classes, configuration_data);
  const auto extrusions = ReadExtrusions(
      data, stream_classes, faces, extrusion_owners, result.features.size());
  result.unreadable_extrusions = extrusions.without_feature;
  const auto revolutions = ReadRevolutions(
      data, stream_classes, faces, revolution_owners, result.features.size());
  result.unreadable_revolutions = revolutions.without_feature;
  std::set<std::size_t> of_stream;
  for (const auto& feature : stored) of_stream.insert(feature.feature_index);
  for (const std::size_t i : of_stream) {
    auto& [read, unreadable] = dimensions.features[i];
    result.features[i].extrusion = extrusions.features[i];
    if (!extrusions.features[i] &&
        IsExtrusionClass(result.features[i].class_name))
      ++result.unreadable_extrusions;
    result.features[i].revolution = revolutions.features[i];
    RemoveUnknownReferences(result.features, i);
    if (!revolutions.features[i] &&
        IsRevolutionClass(result.features[i].class_name))
      ++result.unreadable_revolutions;
    result.features[i].dimensions = std::move(read);
    result.features[i].unreadable_dimensions = std::move(unreadable);
    Complete(result.features[i]);
  }
  ReadFillets(data, stream_classes, faces, named.parameters, stored, result);
  ReadUsedFeatures(data, declarations, classes, named.parameters, stored,
                   result);
  ReadPatterns(data, stream_classes, faces, named.parameters, stored, result);
  ReadComponentPatterns(data, configuration_data, stream_classes, faces,
                        named.parameters, stored, result);
  ReadSheetMetal(data, stream_classes, faces, named.parameters, stored, result);
  ReadShells(data, stream_classes, faces, named.parameters, stored, result);
  ReadScales(data, stored, result);
  ReadHelices(data, stream_classes, named.parameters, stored, result);
  ReadPointCurves(data, faces, stored, result);
  ReadWraps(data, stream_classes, faces, stored, result);
  ReadFormTools(data, stored, result);
  ReadSweeps(data, faces, stored, result);
  const auto specifications =
      ReadHoles(data, declarations, classes, faces, stored, result);
  ReadThreads(data, faces, stored, result);
  const auto bodies = ReadBodies(data, stored, result);
  ReadBodyOperations(data, stream_classes, faces, bodies, stored, result);
  ReadReferenceGeometry(data, stream_classes, stored, result);
  ReadParents(data, stream_classes, faces, stored, result);
  // Behind the ends of a feature, the sketch of an equation can go on.
  std::vector<std::size_t> sketch_limits;
  if (is_configuration) {
    sketch_limits = FindExtrusionEnds(data, stream_classes);
    std::ranges::copy(FindRevolutionEnds(data, stream_classes),
                      std::back_inserter(sketch_limits));
    std::ranges::sort(sketch_limits);
  }
  ReadSketches(
      data, stream_classes, faces, named.parameters, stored, of_equations,
      sketch_limits,
      FindOutdatedCopies(data, stored, is_rolled_back, result.features),
      shared ? NumberShared(data, stream_classes, named.parameters, *shared)
             : NumberedDimensions{},
      result);
  const NumberedStream numbered{data, declarations, classes};
  const AssemblyObjects assembly(numbered, configuration_data, *name_tag);
  ReadComponentsOfFeatures(numbered, assembly.chains(), stored, result);
  CompleteHoles(data, stream_classes, faces, specifications, assembly.chains(),
                stored, result);
  CompleteSimpleHoles(result);
  if (!of_configuration.empty())
    ReadMovedFeatures(configuration_data, of_configuration, result);
  return result;
}

}  // namespace openswfeat::internal
