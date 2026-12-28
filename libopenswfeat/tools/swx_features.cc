// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

// Prints the feature tree of SolidWorks parts as tab-separated text.
#include <cstdio>
#include <string>

#include "openswfeat/feature_tree.h"
#include "openswx/container.h"

namespace {

const char* ToString(openswfeat::Suppression suppression) {
  switch (suppression) {
    case openswfeat::Suppression::kActive:
      return "active";
    case openswfeat::Suppression::kSuppressed:
      return "suppressed";
    case openswfeat::Suppression::kUnknown:
      break;
  }
  return "unknown";
}

const char* ToString(openswfeat::SuppressionSource source) {
  switch (source) {
    case openswfeat::SuppressionSource::kDocument:
      return "document";
    case openswfeat::SuppressionSource::kConfiguration:
      return "configuration";
    case openswfeat::SuppressionSource::kNone:
      break;
  }
  return "-";
}

std::string Class(const openswfeat::Feature& feature) {
  if (!feature.class_name.empty()) return feature.class_name;
  std::string text = "?";
  for (const auto& name : feature.possible_classes)
    text += (text.size() > 1 ? "|" : "") + name;
  return text;
}

bool Print(const char* path) {
  const auto inspection = openswx::InspectContainer(std::string(path));
  if (!inspection.ok()) {
    std::fprintf(stderr, "%s: %s\n", path, inspection.error().c_str());
    return false;
  }
  const auto result = openswfeat::ReadFeatureTree(inspection.value());
  if (!result.ok()) {
    std::fprintf(stderr, "%s: %s\n", path, result.error().c_str());
    return false;
  }
  std::printf("file\t%s\n", path);
  for (const auto& text : result.value().limitations)
    std::printf("limitation\t%s\n", text.c_str());
  for (const auto& configuration : result.value().configurations) {
    std::printf("configuration\t%u\t%s\t%s\n", configuration.index,
                configuration.configuration.c_str(),
                configuration.features ? "features" : "no features");
    if (configuration.features)
      for (const auto& feature : *configuration.features)
        std::printf("feature\t%u\t%s\t%s\t%s\t%s\t%s\n", feature.id,
                    feature.name.c_str(), Class(feature).c_str(),
                    ToString(feature.suppression),
                    ToString(feature.suppression_source),
                    feature.rolled_back ? "rolled back" : "-");
    else if (configuration.states)
      for (const auto& state : *configuration.states)
        std::printf("object\t%u\t%s\n", state.id, ToString(state.suppression));
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "Usage: swx_features PART.SLDPRT...\n");
    return 2;
  }
  bool ok = true;
  for (int i = 1; i < argc; ++i) ok = Print(argv[i]) && ok;
  return ok ? 0 : 1;
}
