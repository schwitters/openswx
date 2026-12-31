// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "parent_stream.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include "affected_component_stream.h"
#include "edge_stream.h"
#include "reference_stream.h"

// The references have the fields that are described in reference_stream.cc. The
// class of the feature tells whether it is a sketch. Two objects tell what part
// of a body is meant. One is the second tag of the reference, such as
// moCompFace_c. The other one is in front of the list of faces:
//
//   tag, such as moFaceRef_c, u32, 16 bytes, kFacesMark
//
// The u32 is one for a face and an edge, and 0xffffffff for a vertex. All three
// must agree, but the number of a class can leave several ones possible.

namespace openswfeat::internal {
namespace {

using ParentTypes = std::set<ParentType>;
using ParentClass = std::pair<std::string_view, ParentType>;

constexpr std::array<ParentClass, 6> kComponentClasses{{
    {"moCompFace_c", ParentType::kFace},
    {"moCompEdge_c", ParentType::kEdge},
    {"moCompVertex_c", ParentType::kVertex},
    {"moCompRefPlane_c", ParentType::kFeature},
    {"moCompRefAxis_c", ParentType::kFeature},
    {"moCompSketchEntHandle_c", ParentType::kSketchGeometry},
}};
constexpr std::array<ParentClass, 3> kListClasses{{
    {"moFaceRef_c", ParentType::kFace},
    {"moEdgeRef_c", ParentType::kEdge},
    {"moVertexRef_c", ParentType::kVertex},
}};

// All classes of these objects, also of those that are not known here.
bool IsComponentClass(std::string_view name) {
  return name.starts_with("moComp");
}
bool IsListClass(std::string_view name) { return name.ends_with("Ref_c"); }

// @return All types that the class of the object can mean. Empty if nothing is
// known about it.
ParentTypes FindTypes(const StreamClasses& classes,
                      const std::optional<KnownObject>& object,
                      std::span<const ParentClass> known,
                      bool (*is_possible)(std::string_view)) {
  ParentTypes types;
  if (!object) return types;
  for (const auto name : PossibleClasses(classes, *object)) {
    if (!is_possible(name)) continue;
    const auto found = std::ranges::find(known, name, &ParentClass::first);
    types.insert(found == known.end() ? ParentType::kUnknown : found->second);
  }
  return types;
}

// The types that the number in front of a list of faces allows.
ParentTypes FindTypesByNumber(uint32_t number) {
  constexpr uint32_t kNoNumber = 0xffffffff;
  if (number == 1)
    return {ParentType::kFace, ParentType::kEdge, ParentType::kUnknown};
  if (number == kNoNumber) return {ParentType::kVertex, ParentType::kUnknown};
  return {ParentType::kUnknown};
}

ParentTypes Common(const ParentTypes& a, const ParentTypes& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  ParentTypes both;
  std::ranges::set_intersection(a, b, std::inserter(both, both.end()));
  // They contradict each other.
  if (both.empty()) both.insert(ParentType::kUnknown);
  return both;
}

// The types that the second tag of a reference allows.
ParentTypes FindTypesByComponent(const StreamClasses& classes,
                                 const TagFinder& tags,
                                 const StoredReference& stored) {
  if (stored.is_in_component)
    return FindTypes(classes, tags.EndingAt(stored.component_at),
                     kComponentClasses, IsComponentClass);
  const auto last = tags.EndingAt(stored.fields_end - kReferenceFieldsSize);
  const auto component = last ? tags.EndingAt(last->begin) : std::nullopt;
  return FindTypes(classes, component, kComponentClasses, IsComponentClass);
}

ParentType OnlyType(const ParentTypes& types) {
  return types.size() == 1 ? *types.begin() : ParentType::kUnknown;
}

ParentType FindTypeOnBody(std::span<const uint8_t> data,
                          const StreamClasses& classes, const TagFinder& tags,
                          const StoredReference& stored) {
  constexpr std::size_t kNumberOffset = 20;  // back from the mark
  const std::size_t number = *stored.faces_mark - kNumberOffset;
  const auto by_component = FindTypesByComponent(classes, tags, stored);
  const auto by_list =
      FindTypes(classes, tags.EndingAt(number), kListClasses, IsListClass);
  if (by_component.empty() && by_list.empty()) return ParentType::kUnknown;
  return OnlyType(Common(Common(by_component, by_list),
                         FindTypesByNumber(U32At(data, number))));
}

const Feature* FindFeature(std::span<const Feature> known, FeatureId id) {
  const auto found = std::ranges::find(known, id, &Feature::id);
  return found == known.end() ? nullptr : &*found;
}

// Sets FaceStep::feature_index.
//
// @return False if the feature that made the face is not known. Then it was
// not read correctly.
bool ResolveFace(std::span<const Feature> known, std::vector<FaceStep>& face) {
  for (auto& step : face)
    if (const auto* feature = FindFeature(known, step.feature_id))
      step.feature_index = static_cast<std::size_t>(feature - known.data());
  return !face.empty() && face.front().feature_index.has_value();
}

enum class FeatureOwner { kUnknown, kAssembly, kComponent };

// Whether steps of faces have the number of this feature with another time. In
// front of the number is that of the document.
bool HasOtherTime(std::span<const uint8_t> data, const FaceStep& step) {
  constexpr std::size_t kTagAndDocument = 4;
  constexpr std::chrono::sys_seconds kFirst =
      std::chrono::sys_days{std::chrono::year{1993} / 1 / 1};
  constexpr std::chrono::sys_seconds kLast =
      std::chrono::sys_days{std::chrono::year{2100} / 1 / 1};
  for (std::size_t at = 0; at + kTagAndDocument < data.size(); ++at) {
    Cursor in(data, at);
    const uint32_t tag = in.U16(), document = in.U16();
    if (tag <= kClassFlag || tag == kNewClass || document == 0 ||
        document > kClassFlag || in.U32() != step.feature_id.value)
      continue;
    const std::chrono::sys_seconds time{std::chrono::seconds{in.U32()}};
    if (in.ok() && time >= kFirst && time < kLast && time != step.time)
      return true;
  }
  return false;
}

// Finds out whose feature has made a face of a component. The number does not
// tell it, because both documents count their own features. The assembly has
// only made the face if it can change the component.
FeatureOwner FindOwner(std::span<const uint8_t> data,
                       std::span<const Feature> known, const FaceStep& step,
                       const ComponentPath& component) {
  const auto* feature = FindFeature(known, step.feature_id);
  if (feature == nullptr) return FeatureOwner::kComponent;
  if (!feature->affected_components) {
    const auto& name = feature->class_name;
    const bool can_change = name.empty() || ChangesComponents(name) ||
                            name.find("Pattern") != std::string::npos;
    return can_change ? FeatureOwner::kUnknown : FeatureOwner::kComponent;
  }
  const bool is_in_scope = std::ranges::any_of(
      feature->affected_components->components,
      [&component](const AffectedComponent& affected) {
        return affected.path.size() <= component.size() &&
               std::equal(affected.path.begin(), affected.path.end(),
                          component.begin());
      });
  if (!is_in_scope) return FeatureOwner::kComponent;
  return HasOtherTime(data, step) ? FeatureOwner::kUnknown
                                  : FeatureOwner::kAssembly;
}

// The types that the class of a feature allows.
ParentTypes FindTypesByFeature(const Feature& feature) {
  const auto to_type = [](std::string_view name) {
    if (HasParents(name)) return ParentType::kFeature;
    return name.ends_with("ProfileFeature_c") ? ParentType::kSketchGeometry
                                              : ParentType::kUnknown;
  };
  if (!feature.class_name.empty()) return {to_type(feature.class_name)};
  ParentTypes types;
  for (const auto& name : feature.possible_classes) types.insert(to_type(name));
  return types;
}

// A reference to a feature or to something in a sketch.
//
// @param by_component See FindTypesByComponent().
ParentReference ToFeatureReference(std::span<const Feature> known,
                                   const StoredReference& stored,
                                   const ParentTypes& by_component) {
  ParentReference result;
  if (!stored.feature_number) return result;
  const auto* feature = FindFeature(known, FeatureId{*stored.feature_number});
  if (feature == nullptr) return result;
  result.feature_id = feature->id;
  result.type = OnlyType(Common(FindTypesByFeature(*feature), by_component));
  return result;
}

ParentReference ToFaceReference(std::span<const Feature> known,
                                StoredReference stored) {
  ParentReference result;
  result.type = ParentType::kFace;
  if (stored.feature_number)
    if (const auto* feature =
            FindFeature(known, FeatureId{*stored.feature_number}))
      result.feature_id = feature->id;
  if (ResolveFace(known, stored.face)) {
    // The number is further behind if the document of the feature is stored
    // here. The first step always has the same one.
    if (!result.feature_id) result.feature_id = stored.face.front().feature_id;
    result.face = std::move(stored.face);
  }
  return result;
}

}  // namespace

bool HasParents(std::string_view class_name) {
  constexpr std::array<std::string_view, 4> kNames{
      "moRefPlane_c", "moRefAxis_c", "moRefPoint_c", "moCoordSys_c"};
  return std::ranges::find(kNames, class_name) != kNames.end();
}

ParentReader::ParentReader(std::span<const uint8_t> data,
                           const StreamClasses& classes,
                           const FaceReader& faces,
                           const ComponentChains* chains)
    : data_(data),
      classes_(classes),
      faces_(faces),
      chains_(chains),
      tags_(data, classes.declarations) {}

ParentType ParentReader::FindType(const StoredReference& stored) const {
  return FindTypeOnBody(data_, classes_, tags_, stored);
}

ParentReference ParentReader::ToFace(std::span<const Feature> known,
                                     const StoredReference& stored) {
  return ToFaceReference(known, stored);
}

ParentReference ParentReader::ToParent(std::span<const Feature> known,
                                       StoredReference stored,
                                       std::size_t end) const {
  if (!stored.is_on_body)
    return ToFeatureReference(known, stored,
                              FindTypesByComponent(classes_, tags_, stored));
  ParentReference parent;
  parent.type = FindTypeOnBody(data_, classes_, tags_, stored);
  if (parent.type == ParentType::kFace)
    return ToFaceReference(known, std::move(stored));
  if (parent.type == ParentType::kEdge) {
    parent.edge = ReadEdge(data_.first(std::min(end, data_.size())), faces_,
                           *stored.faces_mark);
    if (parent.edge && (!ResolveFace(known, parent.edge->first_face) ||
                        !ResolveFace(known, parent.edge->second_face)))
      parent.edge.reset();
  } else if (parent.type == ParentType::kVertex) {
    parent.point = stored.point;
  }
  return parent;
}

std::vector<ParentReference> ParentReader::Read(std::span<const Feature> known,
                                                std::size_t begin,
                                                std::size_t end) const {
  std::vector<ParentReference> result;
  for (auto& stored : FindReferences(data_, faces_, begin, end))
    result.push_back(ToParent(known, std::move(stored), end));
  return result;
}

// The features of a component are not known here. So a face needs its steps,
// and a plane the class of its reference.
std::optional<ParentReference> ParentReader::ToPlaneOfComponent(
    std::span<const Feature> known, StoredReference stored,
    bool is_face) const {
  if (!stored.component || stored.component->empty()) return {};
  ParentReference result;
  if (is_face) {
    if (stored.face.empty()) return {};
    const auto owner =
        FindOwner(data_, known, stored.face.front(), *stored.component);
    if (owner == FeatureOwner::kUnknown) return {};
    if (owner == FeatureOwner::kAssembly && !ResolveFace(known, stored.face))
      return {};
    result.type = ParentType::kFace;
    result.is_feature_in_component = owner == FeatureOwner::kComponent;
    result.feature_id = stored.face.front().feature_id;
    result.face = std::move(stored.face);
  } else {
    if (stored.is_on_body || !stored.feature_number ||
        OnlyType(FindTypesByComponent(classes_, tags_, stored)) !=
            ParentType::kFeature)
      return {};
    result.type = ParentType::kFeature;
    result.is_feature_in_component = true;
    result.feature_id = FeatureId{*stored.feature_number};
  }
  result.component = std::move(*stored.component);
  return result;
}

// The references of a sketch to other geometry come first. A sketch on a face
// then has one without a feature and one to the face. One on a plane has only
// that to the plane.
std::optional<ParentReference> ParentReader::ReadSketchPlane(
    std::span<const Feature> known, std::size_t begin, std::size_t end) const {
  auto references = FindReferences(data_, faces_, begin, end, chains_);
  if (references.empty()) return {};
  auto& last = references.back();
  const auto is_mark = [](const StoredReference& reference) {
    constexpr uint32_t kNoFeature = 0xffffffff;
    return !reference.is_on_body &&
           reference.feature_number.value_or(kNoFeature) == kNoFeature;
  };
  const auto* mark =
      references.size() > 1 && is_mark(references[references.size() - 2])
          ? &references[references.size() - 2]
          : nullptr;
  if (mark != nullptr) {
    if (!last.is_on_body) return {};
    // Of a body, only a face can have a sketch. The type is often not certain.
    const auto type = FindTypeOnBody(data_, classes_, tags_, last);
    if (type != ParentType::kFace && type != ParentType::kUnknown) return {};
  }
  if (last.is_in_component) {
    // The mark can be for the assembly.
    if (mark != nullptr && mark->is_in_component &&
        mark->component != last.component)
      return {};
    return ToPlaneOfComponent(known, std::move(last), mark != nullptr);
  }
  if (mark != nullptr) {
    auto face = ToFaceReference(known, std::move(last));
    if (!face.feature_id) return {};
    return face;
  }
  const auto parent = ToParent(known, std::move(last), end);
  if (parent.type != ParentType::kFeature || !IsComplete(parent)) return {};
  const auto* feature = FindFeature(known, *parent.feature_id);
  if (feature == nullptr || feature->class_name != "moRefPlane_c") return {};
  return parent;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const ParentReference& parent) {
  switch (parent.type) {
    case ParentType::kUnknown:
      return false;
    case ParentType::kFeature:
    case ParentType::kSketchGeometry:
      return parent.feature_id.has_value();
    case ParentType::kFace:
      return parent.feature_id && !parent.face.empty();
    case ParentType::kEdge:
      return parent.edge.has_value();
    case ParentType::kVertex:
      return parent.point.has_value();
  }
  return false;
}

const char* ToString(ParentType type) noexcept {
  switch (type) {
    case ParentType::kUnknown:
      return "unknown";
    case ParentType::kFeature:
      return "feature";
    case ParentType::kSketchGeometry:
      return "sketch geometry";
    case ParentType::kFace:
      return "face";
    case ParentType::kEdge:
      return "edge";
    case ParentType::kVertex:
      return "vertex";
  }
  return "unknown";
}

}  // namespace openswfeat
