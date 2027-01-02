// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_FORM_TOOL_H_
#define OPENSWFEAT_FORM_TOOL_H_

/// @file
/// @brief Form tools that are pressed into sheet metal. Lengths are in metres,
/// angles in radians.
#include <optional>
#include <string>

#include "openswfeat/extrusion.h"

namespace openswfeat {

/// What the flat pattern shows of a form tool.
struct FormToolDisplay {
  bool punch = false;
  bool profile = false;
  bool center = false;
  bool operator==(const FormToolDisplay&) const = default;
};

struct FormToolSettings {
  /// Of the document of the tool.
  std::string configuration;
  double angle = 0;
  /// Where the user has clicked on the face. The tool is elsewhere if its
  /// sketch was changed later.
  Point pick_point;
  /// Absent if the settings of the document apply.
  std::optional<FormToolDisplay> display;
  /// Whether the feature follows changes of the tool. Absent if it is not
  /// certain.
  std::optional<bool> is_linked;
  bool operator==(const FormToolSettings&) const = default;
};

/// Its places are the points of the sketch with SketchRole::kPosition in
/// Feature::sketches.
struct FormTool {
  /// Without its folder, which can have private names.
  std::string file_name;
  /// Absent if they are not certain, such as in older files.
  std::optional<FormToolSettings> settings;
  bool operator==(const FormTool&) const = default;
};

/// @return Whether everything about the feature is known.
[[nodiscard]] bool IsComplete(const FormTool& tool) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_FORM_TOOL_H_
