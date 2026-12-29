// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "options.h"

#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace swx_features {
namespace {

std::optional<bool> ParseSwitch(std::string_view value) {
  if (value == "1") return true;
  if (value == "0") return false;
  return std::nullopt;
}

// An option that can be given as --name, --name=0 or --name=1.
struct Switch {
  std::string_view name;
  const char* variable;
  std::optional<std::string_view> Environment::* environment;
  bool Options::* option;
};
constexpr std::array kSwitches{
    Switch{"--faces", kFacesVariable, &Environment::faces, &Options::faces},
    Switch{"--dimensions", kDimensionsVariable, &Environment::dimensions,
           &Options::dimensions},
    Switch{"--sketches", kSketchesVariable, &Environment::sketches,
           &Options::sketches},
    Switch{"--json", kJsonVariable, &Environment::json, &Options::json},
};

}  // namespace

openswx::Result<Options> ParseOptions(
    std::span<const std::string_view> arguments,
    const Environment& environment) {
  using Return = openswx::Result<Options>;
  Options options;
  for (const auto& known : kSwitches) {
    const auto& text = environment.*known.environment;
    if (!text) continue;
    const auto value = ParseSwitch(*text);
    if (!value)
      return Return::Err(std::string(known.variable) + " must be 0 or 1");
    options.*known.option = *value;
  }
  for (const auto argument : arguments) {
    if (argument == "--help" || argument == "-h") {
      options.help = true;
      continue;
    }
    if (!argument.starts_with("-")) {
      options.files.emplace_back(argument);
      continue;
    }
    const auto name = argument.substr(0, argument.find('='));
    const auto known = std::find_if(
        kSwitches.begin(), kSwitches.end(),
        [name](const Switch& candidate) { return candidate.name == name; });
    if (known == kSwitches.end())
      return Return::Err("Unknown option: " + std::string(argument));
    const auto value = name == argument
                           ? std::optional(true)
                           : ParseSwitch(argument.substr(name.size() + 1));
    if (!value) return Return::Err(std::string(name) + " must be 0 or 1");
    options.*(known->option) = *value;
  }
  if (options.files.empty() && !options.help)
    return Return::Err("No file given");
  return Return::Ok(std::move(options));
}

}  // namespace swx_features
