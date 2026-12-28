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

struct Options {
  bool help = false;
  /// Print the features of each face, too.
  bool faces = false;
  /// Not empty unless `help` is set.
  std::vector<std::filesystem::path> files;
};

/// @param arguments Without the name of the program. They take precedence over
/// the environment.
/// @param faces Value of the environment variable `kFacesVariable`, if it is
/// set.
[[nodiscard]] openswx::Result<Options> ParseOptions(
    std::span<const std::string_view> arguments,
    std::optional<std::string_view> faces);

}  // namespace swx_features
#endif  // OPENSWFEAT_TOOLS_OPTIONS_H_
