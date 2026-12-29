// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_TOOLS_OPTIONS_H_
#define OPENSWFEAT_TOOLS_OPTIONS_H_

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "openswx/document.h"

namespace swx_features {

inline constexpr const char* kFacesVariable = "SWX_FEATURES_FACES";
inline constexpr const char* kDimensionsVariable = "SWX_FEATURES_DIMENSIONS";
inline constexpr const char* kSketchesVariable = "SWX_FEATURES_SKETCHES";
inline constexpr const char* kJsonVariable = "SWX_FEATURES_JSON";

/// Values of the environment variables that are set.
struct Environment {
  std::optional<std::string_view> faces;
  std::optional<std::string_view> dimensions;
  std::optional<std::string_view> sketches;
  std::optional<std::string_view> json;
};

struct Options {
  bool help = false;
  /// Print the features of each face, too.
  bool faces = false;
  /// Print the dimensions of each feature, too.
  bool dimensions = false;
  /// Print the geometry of each plane sketch, too.
  bool sketches = false;
  /// Print everything as JSON, whatever the switches above are.
  bool json = false;
  /// Not empty unless `help` is set.
  std::vector<std::filesystem::path> files;
};

/// @param arguments Without the name of the program. They take precedence over
/// the environment.
[[nodiscard]] openswx::Result<Options> ParseOptions(
    std::span<const std::string_view> arguments,
    const Environment& environment);

}  // namespace swx_features
#endif  // OPENSWFEAT_TOOLS_OPTIONS_H_
