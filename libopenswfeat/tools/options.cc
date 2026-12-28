// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "options.h"

#include <string>
#include <utility>

namespace swx_features {
namespace {

std::optional<bool> ParseSwitch(std::string_view value) {
  if (value == "1") return true;
  if (value == "0") return false;
  return std::nullopt;
}

}  // namespace

openswx::Result<Options> ParseOptions(
    std::span<const std::string_view> arguments,
    std::optional<std::string_view> faces) {
  using Return = openswx::Result<Options>;
  constexpr std::string_view kFaces = "--faces", kFacesValue = "--faces=";
  Options options;
  if (faces) {
    const auto value = ParseSwitch(*faces);
    if (!value)
      return Return::Err(std::string(kFacesVariable) + " must be 0 or 1");
    options.faces = *value;
  }
  for (const auto argument : arguments) {
    if (argument == "--help" || argument == "-h") {
      options.help = true;
    } else if (argument == kFaces) {
      options.faces = true;
    } else if (argument.starts_with(kFacesValue)) {
      const auto value = ParseSwitch(argument.substr(kFacesValue.size()));
      if (!value) return Return::Err("--faces must be 0 or 1");
      options.faces = *value;
    } else if (argument.starts_with("-")) {
      return Return::Err("Unknown option: " + std::string(argument));
    } else {
      options.files.emplace_back(argument);
    }
  }
  if (options.files.empty() && !options.help)
    return Return::Err("No file given");
  return Return::Ok(std::move(options));
}

}  // namespace swx_features
