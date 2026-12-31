// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SHELL_H_
#define OPENSWFEAT_SHELL_H_

/// @file
/// @brief Shells, which hollow out a body. Lengths are in metres.
#include <optional>
#include <vector>

#include "openswfeat/parent_reference.h"

namespace openswfeat {

/// Where the walls of a shell are.
enum class ShellDirection {
  /// Not certain.
  kUnknown,
  /// Inside of the body, which keeps its size.
  kInward,
  /// Outside of the body, which becomes the hollow.
  kOutward,
};

/// A face whose wall has a thickness of its own.
struct ShellWall {
  /// Always of ParentType::kFace. See IsComplete().
  ParentReference face;
  double thickness = 0;
  bool operator==(const ShellWall&) const = default;
};

struct Shell {
  /// Of all walls that are not in `walls`. Absent if it is not certain.
  std::optional<double> thickness;
  ShellDirection direction = ShellDirection::kUnknown;
  /// Always of ParentType::kFace. Empty if the hollow is closed. Absent if they
  /// are not certain.
  std::optional<std::vector<ParentReference>> removed_faces;
  /// Empty if all walls have the same thickness. Absent if this is not certain.
  std::optional<std::vector<ShellWall>> walls;
  bool operator==(const Shell&) const = default;
};

/// @return Whether everything about the shell is known.
[[nodiscard]] bool IsComplete(const Shell& shell);

[[nodiscard]] const char* ToString(ShellDirection direction) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_SHELL_H_
