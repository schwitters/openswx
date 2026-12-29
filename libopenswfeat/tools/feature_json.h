// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_TOOLS_FEATURE_JSON_H_
#define OPENSWFEAT_TOOLS_FEATURE_JSON_H_

#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "openswfeat/feature_tree.h"
#include "openswx/document.h"
#include "part_faces.h"

namespace swx_features {

/// Keeps the order of the members, so that a reader finds the name first.
using Json = nlohmann::ordered_json;

/// The faces of a configuration. Absent if its features are not stored.
using ConfigurationFaces =
    std::optional<openswx::Result<std::vector<PartFace>>>;

/// Everything that is read from a part. What is absent or not known is null.
/// @param faces One entry for each configuration of the tree.
[[nodiscard]] Json PartToJson(const std::string& file,
                              const openswfeat::FeatureTree& tree,
                              std::span<const ConfigurationFaces> faces);

/// A part that cannot be read.
[[nodiscard]] Json ErrorToJson(const std::string& file,
                               const std::string& message);

/// @param files Results of PartToJson and ErrorToJson.
[[nodiscard]] Json DocumentToJson(std::vector<Json> files);

/// Indented text for people, with what fits on a line on a single line. Bytes
/// that are not UTF-8 are replaced.
[[nodiscard]] std::string PrettyPrint(const Json& value);

}  // namespace swx_features
#endif  // OPENSWFEAT_TOOLS_FEATURE_JSON_H_
