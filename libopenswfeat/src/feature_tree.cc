// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/feature_tree.h"

#include <algorithm>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "affected_component_stream.h"
#include "configuration_states.h"
#include "dimension_stream.h"
#include "equation_stream.h"
#include "feature_stream.h"
#include "internal/cmgrhdr_reader.h"
#include "internal/stream_store.h"
#include "visual_properties.h"

namespace openswfeat {
namespace {

const std::vector<uint8_t>* FindStream(
    const openswx::ContainerInspection& inspection, std::string_view name) {
  for (const auto& stream : inspection.streams)
    if (stream.name == name && stream.selected_as_primary &&
        stream.status == openswx::StreamDecodeStatus::kDecoded)
      return &stream.decoded_data;
  return nullptr;
}

std::vector<ConfigurationFeatures> ReadConfigurations(
    const openswx::ContainerInspection& inspection) {
  int version = 0;
  for (const auto& stream : inspection.streams)
    version = std::max(version,
                       openswx::internal::VersionFromStreamName(stream.name));
  std::vector<std::pair<uint32_t, ConfigurationFeatures>> found;
  for (const std::string_view name :
       {"Contents/CMgrHdr2", "Contents/CMgrHdr"}) {
    const auto* data = FindStream(inspection, name);
    if (data == nullptr) continue;
    for (const auto& [index, entry] :
         openswx::internal::ParseCMgrHdr2(*data, version)) {
      if (index < 0) continue;
      ConfigurationFeatures configuration;
      configuration.configuration = entry.name;
      configuration.index = static_cast<uint32_t>(index);
      found.push_back({entry.position, std::move(configuration)});
    }
    if (!found.empty()) break;
  }
  std::sort(found.begin(), found.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
  std::vector<ConfigurationFeatures> result;
  for (auto& [position, configuration] : found)
    result.push_back(std::move(configuration));
  return result;
}

void AddDimensions(const std::vector<internal::FeatureDimension>& dimensions,
                   std::vector<Feature>& features) {
  for (const auto& [id, dimension] : dimensions) {
    const auto feature = std::ranges::find(features, id, &Feature::id);
    if (feature == features.end()) continue;
    const auto& known = feature->dimensions;
    const auto& unreadable = feature->unreadable_dimensions;
    if (std::ranges::find(known, dimension.name, &Dimension::name) ==
            known.end() &&
        std::ranges::find(unreadable, dimension.name) == unreadable.end())
      feature->dimensions.push_back(dimension);
  }
}

// Adds the numbers and spacings of linear patterns that are not stored in the
// pattern, because an equation uses them. SolidWorks always gives these
// dimensions the same names. Other values of the pattern are kept.
void CompletePatterns(std::vector<Feature>& features) {
  for (auto& feature : features) {
    if (!feature.linear_pattern || feature.class_name != "moLPattern_c")
      continue;
    const auto complete = [&](LinearDirection& direction,
                              std::string_view count_name,
                              std::string_view spacing_name) {
      for (const auto& dimension : feature.dimensions) {
        const auto* count = std::get_if<Count>(&dimension.value);
        const auto* spacing = std::get_if<Length>(&dimension.value);
        if (dimension.name == count_name && count != nullptr &&
            !direction.count)
          direction.count = count->value;
        if (dimension.name == spacing_name && spacing != nullptr &&
            !direction.spacing)
          direction.spacing = spacing->metres;
      }
    };
    complete(feature.linear_pattern->first, "D1", "D3");
    if (feature.linear_pattern->second)
      complete(*feature.linear_pattern->second, "D2", "D4");
  }
}

bool HasIncompletePattern(const std::vector<Feature>& features) {
  return std::ranges::any_of(features, [](const Feature& feature) {
    const auto lacks = [](const auto& value) {
      return !value || !IsComplete(*value);
    };
    const auto& name = feature.class_name;
    if (name == "moLPattern_c") return lacks(feature.linear_pattern);
    if (name == "moCirPattern_c") return lacks(feature.circular_pattern);
    if (name == "moSketchPattern_c") return lacks(feature.sketch_pattern);
    if (name == "moAPattern_c") return lacks(feature.fill_pattern);
    if (name == "moMirrorPattern_c" || name == "moMirrorSolid_c")
      return lacks(feature.mirror);
    return false;
  });
}

// Has to follow ReadFeatures().
void ReadEquationsOf(const openswx::ContainerInspection& inspection,
                     ConfigurationFeatures& configuration,
                     std::vector<Limitation>& limitations) {
  const auto* data = FindStream(
      inspection, "Contents/Config-" + std::to_string(configuration.index));
  if (data == nullptr) return;
  auto stream = internal::ReadEquations(
      *data, configuration.features
                 ? std::span<const Feature>(*configuration.features)
                 : std::span<const Feature>());
  if (!stream) {
    limitations.push_back(
        {LimitationCode::kUnreadableEquations, configuration.index});
    return;
  }
  configuration.equations = std::move(stream->equations);
  if (!configuration.features) return;
  AddDimensions(stream->dimensions, *configuration.features);
  CompletePatterns(*configuration.features);
  if (!HasIncompletePattern(*configuration.features))
    std::erase_if(limitations, [&](const Limitation& limitation) {
      return limitation.code == LimitationCode::kIncompletePatterns &&
             limitation.configuration_index == configuration.index;
    });
}

void ReadShared(const openswx::ContainerInspection& inspection,
                ConfigurationFeatures& configuration,
                std::vector<Limitation>& limitations) {
  const auto* data = FindStream(
      inspection, "Contents/Config-" + std::to_string(configuration.index));
  if (data == nullptr) return;
  auto parameters = internal::ReadSharedDimensions(*data);
  if (!parameters) {
    limitations.push_back(
        {LimitationCode::kUnreadableSharedDimensions, configuration.index});
    return;
  }
  if (!parameters->is_complete)
    limitations.push_back(
        {LimitationCode::kUnreadableSharedDimensions, configuration.index});
  for (auto& parameter : parameters->parameters)
    if (!parameter.has_default_name)
      configuration.shared_dimensions.push_back(std::move(parameter.dimension));
}

// The components that each feature has changed, by its number.
using ChangesByFeature = std::map<FeatureId, std::vector<ChangedComponent>>;

ChangesByFeature GroupByFeature(const std::vector<ChangedBody>& bodies) {
  ChangesByFeature result;
  for (const auto& body : bodies)
    for (const auto feature : body.features) {
      auto& components = result[feature];
      const auto known = std::ranges::find(components, body.component,
                                           &ChangedComponent::path);
      if (known == components.end())
        components.push_back({body.component, 1});
      else
        ++known->body_count;
    }
  return result;
}

// Whether the scope of a feature has no component.
bool IsEmpty(const AffectedComponents& scope) {
  return !scope.includes_all &&
         std::ranges::none_of(scope.components, &AffectedComponent::can_change);
}

// Sets Feature::changed_components.
//
// @param data The table of changed bodies, or null.
// @return Whether it is known for all features that need it.
bool SetChangedComponents(const std::vector<uint8_t>* data,
                          std::vector<Feature>& features) {
  const auto bodies = data == nullptr ? std::nullopt : ReadChangedBodies(*data);
  const auto changes = bodies ? GroupByFeature(*bodies) : ChangesByFeature{};
  bool is_complete = true;
  for (auto& feature : features) {
    const auto& scope = feature.affected_components;
    if (!scope && !internal::ChangesComponents(feature.class_name)) continue;
    if (scope && scope->propagates_to_parts) continue;
    const auto found = changes.find(feature.id);
    if (found != changes.end())
      feature.changed_components = found->second;
    else if (scope && (bodies || IsEmpty(*scope)))
      feature.changed_components.emplace();
    else
      is_complete = false;  // it can propagate to the parts
  }
  return is_complete;
}

void ReadFeatures(const openswx::ContainerInspection& inspection,
                  ConfigurationFeatures& configuration,
                  std::vector<Limitation>& limitations) {
  const std::string name =
      "Contents/Config-" + std::to_string(configuration.index);
  const auto* data = FindStream(inspection, name + "-ResolvedFeatures");
  if (data == nullptr) return;
  const auto* configuration_data = FindStream(inspection, name);
  auto stream = internal::ReadFeatureStream(
      *data, configuration_data == nullptr
                 ? std::span<const uint8_t>{}
                 : std::span<const uint8_t>(*configuration_data));
  if (!stream) {
    limitations.push_back(
        {LimitationCode::kUnreadableFeatures, configuration.index});
    return;
  }
  configuration.features = std::move(stream->features);
  if (stream->features_without_place > 0)
    limitations.push_back(
        {LimitationCode::kFeaturesWithoutPlace, configuration.index});
  if (stream->dimensions_without_feature > 0)
    limitations.push_back(
        {LimitationCode::kDimensionsWithoutFeature, configuration.index});
  if (stream->unreadable_extrusions > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableExtrusions, configuration.index});
  if (stream->unreadable_holes > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableHoles, configuration.index});
  if (stream->incomplete_holes > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteHoles, configuration.index});
  if (stream->unreadable_threads > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableThreads, configuration.index});
  if (stream->unreadable_revolutions > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableRevolutions, configuration.index});
  if (stream->unreadable_edges > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableEdges, configuration.index});
  if (stream->incomplete_fillets > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteFillets, configuration.index});
  if (stream->unreadable_patterns > 0)
    limitations.push_back(
        {LimitationCode::kUnreadablePatterns, configuration.index});
  if (stream->incomplete_patterns > 0)
    limitations.push_back(
        {LimitationCode::kIncompletePatterns, configuration.index});
  if (stream->incomplete_component_patterns > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteComponentPatterns, configuration.index});
  if (stream->incomplete_sheet_metal > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteSheetMetal, configuration.index});
  if (stream->incomplete_shells > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteShells, configuration.index});
  if (stream->incomplete_scales > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteScales, configuration.index});
  if (stream->incomplete_helices > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteHelices, configuration.index});
  if (stream->unreadable_point_curves > 0)
    limitations.push_back(
        {LimitationCode::kUnreadablePointCurves, configuration.index});
  if (stream->incomplete_wraps > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteWraps, configuration.index});
  if (stream->incomplete_form_tools > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteFormTools, configuration.index});
  if (stream->incomplete_sweeps > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteSweeps, configuration.index});
  if (stream->incomplete_simple_holes > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteSimpleHoles, configuration.index});
  if (stream->incomplete_body_operations > 0)
    limitations.push_back(
        {LimitationCode::kIncompleteBodyOperations, configuration.index});
  if (stream->unreadable_reference_geometry > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableReferenceGeometry, configuration.index});
  if (stream->unreadable_parents > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableParents, configuration.index});
  if (stream->unreadable_bodies > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableBodies, configuration.index});
  if (stream->unreadable_affected_components > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableAffectedComponents, configuration.index});
  if (stream->is_assembly &&
      !SetChangedComponents(FindStream(inspection, name + "-Attachment"),
                            *configuration.features))
    limitations.push_back(
        {LimitationCode::kUnreadableChangedComponents, configuration.index});
  if (stream->unreadable_sketch_uses > 0)
    limitations.push_back(
        {LimitationCode::kUnknownFeatureSketches, configuration.index});
  if (stream->unreadable_sketches > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableSketches, configuration.index});
  if (stream->unreadable_constraints > 0)
    limitations.push_back(
        {LimitationCode::kUnreadableSketchConstraints, configuration.index});
  if (stream->sketches_without_geometry > 0)
    limitations.push_back(
        {LimitationCode::kSketchesWithoutGeometry, configuration.index});
}

// Has to follow ReadFeatures().
void ReadColours(const openswx::ContainerInspection& inspection,
                 ConfigurationFeatures& configuration,
                 std::vector<Limitation>& limitations) {
  const auto* data = FindStream(
      inspection, "Contents/Config-" + std::to_string(configuration.index));
  if (data == nullptr) return;
  configuration.colour = ReadPartColour(*data);
  if (!configuration.features) return;
  const auto colours = internal::ReadFeatureColours(*data);
  if (!colours) {
    limitations.push_back(
        {LimitationCode::kUnreadableColours, configuration.index});
    return;
  }
  for (const auto& [id, colour] : *colours)
    for (auto& feature : *configuration.features)
      if (feature.id == id) feature.colour = colour;
}

// The list of the document replaces what the configuration has stored.
void ApplyStates(ConfigurationFeatures& configuration) {
  if (!configuration.features || !configuration.states) return;
  std::map<FeatureId, Suppression> states;
  for (const auto& state : *configuration.states)
    states[state.id] = state.suppression;
  for (auto& feature : *configuration.features) {
    const auto state = states.find(feature.id);
    if (state == states.end() || state->second == Suppression::kUnknown)
      continue;
    feature.suppression = state->second;
    feature.suppression_source = SuppressionSource::kDocument;
  }
}

}  // namespace

openswx::Result<FeatureTree> ReadFeatureTree(
    const openswx::ContainerInspection& inspection) {
  using Return = openswx::Result<FeatureTree>;
  FeatureTree tree;
  tree.configurations = ReadConfigurations(inspection);
  if (tree.configurations.empty())
    return Return::Err("The file does not list its configurations");

  if (const auto* data = FindStream(inspection, "Contents/CnfgObjs")) {
    auto states =
        internal::ReadConfigurationStates(*data, tree.configurations.size());
    if (states)
      for (std::size_t i = 0; i < states->size(); ++i)
        tree.configurations[i].states = std::move((*states)[i]);
    else
      tree.limitations.push_back({LimitationCode::kUnreadableStates, {}});
  } else {
    tree.limitations.push_back({LimitationCode::kNoStates, {}});
  }

  bool has_features = false;
  for (auto& configuration : tree.configurations) {
    ReadFeatures(inspection, configuration, tree.limitations);
    ReadShared(inspection, configuration, tree.limitations);
    ReadEquationsOf(inspection, configuration, tree.limitations);
    ReadColours(inspection, configuration, tree.limitations);
    has_features = has_features || configuration.features;
    ApplyStates(configuration);
  }
  if (!has_features)
    return Return::Err("The features of no configuration can be read");
  return Return::Ok(std::move(tree));
}

const char* ToString(Suppression suppression) noexcept {
  switch (suppression) {
    case Suppression::kUnknown:
      return "unknown";
    case Suppression::kActive:
      return "active";
    case Suppression::kSuppressed:
      return "suppressed";
  }
  return "invalid";
}

const char* ToString(SuppressionSource source) noexcept {
  switch (source) {
    case SuppressionSource::kNone:
      return "none";
    case SuppressionSource::kDocument:
      return "document";
    case SuppressionSource::kConfiguration:
      return "configuration";
  }
  return "invalid";
}

const char* ToString(SketchRole role) noexcept {
  switch (role) {
    case SketchRole::kProfile:
      return "profile";
    case SketchRole::kPosition:
      return "position";
    case SketchRole::kPath:
      return "path";
    case SketchRole::kBendLines:
      return "bend lines";
    case SketchRole::kOrientation:
      return "orientation";
    case SketchRole::kCenterLine:
      return "center line";
    case SketchRole::kGuide:
      return "guide";
  }
  return "invalid";
}

const char* ToString(ThreadSide side) noexcept {
  return side == ThreadSide::kInternal ? "internal" : "external";
}

const char* ToString(ThreadEnd end) noexcept {
  switch (end) {
    case ThreadEnd::kBlind:
      return "blind";
    case ThreadEnd::kUpToNext:
      return "up to next";
    case ThreadEnd::kThrough:
      return "through";
    case ThreadEnd::kTwoDiameters:
      return "two diameters";
  }
  return "";
}

const char* ToString(LimitationCode code) noexcept {
  switch (code) {
    case LimitationCode::kNoStates:
      return "no suppression list";
    case LimitationCode::kUnreadableStates:
      return "unreadable suppression list";
    case LimitationCode::kUnreadableFeatures:
      return "unreadable features";
    case LimitationCode::kDimensionsWithoutFeature:
      return "dimensions without feature";
    case LimitationCode::kUnreadableExtrusions:
      return "unreadable extrusions";
    case LimitationCode::kUnreadableHoles:
      return "unreadable holes";
    case LimitationCode::kIncompleteHoles:
      return "holes without type, dimensions or start";
    case LimitationCode::kUnreadableThreads:
      return "unreadable threads";
    case LimitationCode::kUnreadableRevolutions:
      return "unreadable revolutions";
    case LimitationCode::kUnreadableEdges:
      return "unreadable edges";
    case LimitationCode::kIncompleteFillets:
      return "fillets or chamfers without type or sizes";
    case LimitationCode::kUnreadablePatterns:
      return "unreadable patterns";
    case LimitationCode::kIncompletePatterns:
      return "patterns or mirrors without directions, sizes or options";
    case LimitationCode::kIncompleteComponentPatterns:
      return "component patterns without components, directions, sizes or "
             "options";
    case LimitationCode::kIncompleteSheetMetal:
      return "sheet metal features without sizes, edges, faces or bends";
    case LimitationCode::kIncompleteShells:
      return "shells without faces, thicknesses or direction";
    case LimitationCode::kIncompleteScales:
      return "scaled bodies without factor or centre";
    case LimitationCode::kIncompleteHelices:
      return "incomplete helices";
    case LimitationCode::kUnreadablePointCurves:
      return "unreadable curves through points";
    case LimitationCode::kIncompleteWraps:
      return "wrapped sketches without sketch, faces or direction";
    case LimitationCode::kIncompleteFormTools:
      return "form tools without file, settings or sketches";
    case LimitationCode::kIncompleteSweeps:
      return "sweeps or lofts without options, sizes or path";
    case LimitationCode::kIncompleteSimpleHoles:
      return "simple holes without end, diameter or draft";
    case LimitationCode::kIncompleteBodyOperations:
      return "body operations without bodies, transform or operation";
    case LimitationCode::kUnreadableReferenceGeometry:
      return "unreadable reference geometry";
    case LimitationCode::kUnreadableParents:
      return "unreadable parents of reference geometry";
    case LimitationCode::kUnreadableBodies:
      return "unreadable bodies";
    case LimitationCode::kUnknownFeatureSketches:
      return "unknown sketches of features";
    case LimitationCode::kUnreadableSharedDimensions:
      return "unreadable shared dimensions";
    case LimitationCode::kUnreadableEquations:
      return "unreadable equations";
    case LimitationCode::kUnreadableSketches:
      return "unreadable sketches";
    case LimitationCode::kUnreadableSketchConstraints:
      return "unreadable sketch constraints";
    case LimitationCode::kSketchesWithoutGeometry:
      return "sketches without geometry";
    case LimitationCode::kUnreadableColours:
      return "unreadable colours of features";
    case LimitationCode::kFeaturesWithoutPlace:
      return "features without place in the tree";
    case LimitationCode::kUnreadableAffectedComponents:
      return "unreadable components of assembly features";
    case LimitationCode::kUnreadableChangedComponents:
      return "unreadable changed components of assembly features";
  }
  return "invalid";
}

}  // namespace openswfeat
