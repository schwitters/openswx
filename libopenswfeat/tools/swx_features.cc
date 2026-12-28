// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

// Prints the feature tree of SolidWorks parts as tab-separated text.
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "openparasolid/model.h"
#include "openparasolid/schema.h"
#include "openswfeat/face_history.h"
#include "openswfeat/feature_tree.h"
#include "openswx/container.h"
#include "openswx/saved_geometry.h"
#include "options.h"

namespace {

using openswfeat::ConfigurationFeatures;
using openswfeat::Feature;

constexpr int kError = 1;
constexpr int kUsage = 2;

void PrintUsage(std::ostream& out) {
  out << "Usage: swx_features [--faces[=0|1]] PART.SLDPRT...\n"
         "  --faces  Print the features of each face, too. The environment\n"
         "           variable "
      << swx_features::kFacesVariable << " sets the default.\n";
}

void PrintError(const std::filesystem::path& path, std::string_view message) {
  std::cerr << "Error: " << path.string() << ": " << message << "\n";
}

std::string ClassText(const Feature& feature) {
  if (!feature.class_name.empty()) return feature.class_name;
  std::string text = "?";
  for (const auto& name : feature.possible_classes)
    text += (text.size() > 1 ? "|" : "") + name;
  return text;
}

void PrintFeatures(const std::vector<Feature>& features) {
  for (const auto& feature : features)
    std::cout << "feature\t" << feature.id.value << "\t" << feature.name << "\t"
              << ClassText(feature) << "\t" << ToString(feature.suppression)
              << "\t" << ToString(feature.suppression_source) << "\t"
              << (feature.rolled_back ? "rolled back" : "-") << "\n";
}

std::string_view StepText(const openswfeat::FaceStep& step,
                          const std::vector<Feature>& features) {
  if (step.in_source_part) return "(source part)";
  return step.feature_index
             ? std::string_view(features[*step.feature_index].name)
             : "?";
}

// Prints a line for each list of a face, with its features from the one that
// SolidWorks shows to the one that made the original face.
void PrintFace(const openparasolid::ModelNode& face,
               const std::vector<Feature>& features) {
  if (face.face_ids.empty()) std::cout << "face\t" << face.id.value << "\n";
  for (const auto& face_id : face.face_ids) {
    std::cout << "face\t" << face.id.value;
    const auto history = openswfeat::ReadFaceHistory(face_id, features);
    for (const auto& step : history.steps)
      std::cout << "\t" << step.feature_id.value << " "
                << StepText(step, features);
    if (history.status != openswfeat::FaceHistoryStatus::kComplete)
      std::cout << "\t... " << ToString(history.status);
    std::cout << "\n";
  }
}

openswx::Result<openparasolid::Model> ReadModel(
    const openswx::ParasolidPayload& payload) {
  using Return = openswx::Result<openparasolid::Model>;
  constexpr uint64_t kMaxNodes = 2'000'000, kMaxValues = 20'000'000;
  openparasolid::SchemaLimits limits;
  limits.max_nodes = kMaxNodes;
  limits.max_total_fields = limits.max_values = kMaxValues;
  const auto report =
      openparasolid::SchemaParser::Parse(payload.payload.data, nullptr, limits);
  if (!report.ok()) return Return::Err(report.error().message);
  openparasolid::ModelOptions options;
  options.max_nodes = kMaxNodes;
  options.max_fields = options.max_values = options.max_references = kMaxValues;
  auto model = openparasolid::ModelBuilder::Build(report.value(), options);
  if (!model.ok()) return Return::Err(model.error().message);
  return Return::Ok(std::move(model).value());
}

// Returns the message of an error.
std::optional<std::string> PrintFaces(
    const openswx::ContainerInspection& inspection,
    const std::string& configuration, const std::vector<Feature>& features) {
  constexpr int kFace = 14;  // node type
  const auto geometry =
      openswx::ResolveSavedGeometry(inspection, configuration);
  if (!geometry.ok()) return geometry.error();
  const auto extraction = openswx::ExtractParasolidStreams(inspection);
  for (const auto& candidate : geometry.value().candidates) {
    if (!candidate.selected_body_source) continue;
    const auto model = ReadModel(extraction.payloads[candidate.payload_index]);
    if (!model.ok()) return model.error();
    for (const auto& node : model.value().nodes())
      if (node.node_type == kFace) PrintFace(node, features);
  }
  return std::nullopt;
}

void PrintLimitation(const openswfeat::Limitation& limitation) {
  std::cout << "limitation\t" << ToString(limitation.code) << "\t";
  if (limitation.configuration_index)
    std::cout << *limitation.configuration_index;
  else
    std::cout << "-";
  std::cout << "\n";
}

// Returns the message of an error.
std::optional<std::string> PrintPart(const std::filesystem::path& path,
                                     bool with_faces) {
  const auto inspection = openswx::InspectContainer(path);
  if (!inspection.ok()) return inspection.error();
  const auto tree = openswfeat::ReadFeatureTree(inspection.value());
  if (!tree.ok()) return tree.error();
  std::cout << "file\t" << path.string() << "\n";
  for (const auto& limitation : tree.value().limitations)
    PrintLimitation(limitation);
  for (const auto& configuration : tree.value().configurations) {
    std::cout << "configuration\t" << configuration.index << "\t"
              << configuration.configuration << "\t"
              << (configuration.features ? "features" : "no features") << "\n";
    if (configuration.features) {
      PrintFeatures(*configuration.features);
      if (!with_faces) continue;
      if (auto error =
              PrintFaces(inspection.value(), configuration.configuration,
                         *configuration.features))
        return error;
    } else if (configuration.states) {
      for (const auto& state : *configuration.states)
        std::cout << "object\t" << state.id.value << "\t"
                  << ToString(state.suppression) << "\n";
    }
  }
  return std::nullopt;
}

}  // namespace

int main(int argc, char* argv[]) {
  const std::vector<std::string_view> arguments(argv + 1, argv + argc);
  const char* faces = std::getenv(swx_features::kFacesVariable);
  const auto options = swx_features::ParseOptions(
      arguments,
      faces == nullptr ? std::nullopt : std::optional<std::string_view>(faces));
  if (!options.ok()) {
    std::cerr << "Error: " << options.error() << "\n";
    PrintUsage(std::cerr);
    return kUsage;
  }
  if (options.value().help) {
    PrintUsage(std::cout);
    return 0;
  }
  int result = 0;
  for (const auto& path : options.value().files)
    if (const auto error = PrintPart(path, options.value().faces)) {
      PrintError(path, *error);
      result = kError;
    }
  return result;
}
