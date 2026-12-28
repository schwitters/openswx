// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_FEATURE_TREE_H_
#define OPENSWFEAT_FEATURE_TREE_H_

/// @file
/// @brief Reads the feature tree of a SolidWorks part.
///
/// Everything here comes from the binary object streams. The XML summary that
/// SolidWorks stores as well is not used, because it can be outdated.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "openswx/container.h"
#include "openswx/document.h"

namespace openswfeat {

enum class Suppression {
  kUnknown,
  kActive,
  kSuppressed,
};

/// Where the suppression was read.
enum class SuppressionSource {
  kNone,
  /// The list of the document. It is up to date for every configuration.
  kDocument,
  /// The features of the configuration as they were last computed. This can be
  /// outdated if the configuration was changed while another one was active.
  kConfiguration,
};

/// One entry of the tree. This includes folders, planes and sketches.
struct Feature {
  /// Object number, the same in all configurations.
  uint32_t id = 0;
  /// Name that the user sees.
  std::string name;
  /// Class name used by SolidWorks, such as "moExtrusion_c". Empty if the file
  /// does not show it unambiguously.
  std::string class_name;
  /// The classes that are possible if `class_name` is empty. Can be empty too.
  std::vector<std::string> possible_classes;
  /// This entry only marks the end of a folder. SolidWorks stores it right
  /// after the folder, so it does not tell what the folder contains.
  bool is_folder_end = false;
  /// The entry is below the rollback bar.
  bool rolled_back = false;
  Suppression suppression = Suppression::kUnknown;
  SuppressionSource suppression_source = SuppressionSource::kNone;
  /// Position of the name in the stream of the configuration.
  uint64_t source_offset = 0;
};

/// Suppression of an object of which only the number is known.
struct ObjectState {
  uint32_t id = 0;
  Suppression suppression = Suppression::kUnknown;
};

struct ConfigurationFeatures {
  std::string configuration;
  /// The N of the streams "Config-N-...".
  uint32_t index = 0;
  /// In the order of the tree. Absent if SolidWorks has not stored the features
  /// of this configuration, as usual if it has never been active, or if they
  /// cannot be read.
  std::optional<std::vector<Feature>> features;
  /// The list of the document, in its order. It also exists for configurations
  /// without `features`. Absent if it cannot be read.
  std::optional<std::vector<ObjectState>> states;
};

struct FeatureTree {
  /// In the order in which SolidWorks stores the configurations.
  std::vector<ConfigurationFeatures> configurations;
  /// What could not be read, in plain words.
  std::vector<std::string> limitations;
};

/// Reads the feature tree of a part.
///
/// @param inspection Complete result of openswx::InspectContainer().
/// @return An error if the file does not list its configurations or if the
/// features of no configuration can be read.
[[nodiscard]] openswx::Result<FeatureTree> ReadFeatureTree(
    const openswx::ContainerInspection& inspection);

}  // namespace openswfeat
#endif  // OPENSWFEAT_FEATURE_TREE_H_
