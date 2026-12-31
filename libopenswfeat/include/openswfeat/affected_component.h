// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_AFFECTED_COMPONENT_H_
#define OPENSWFEAT_AFFECTED_COMPONENT_H_

/// @file
/// @brief The components that a feature of an assembly can change, such as a
/// hole through several parts.
#include <vector>

#include "openswfeat/component_pattern.h"

namespace openswfeat {

struct AffectedComponent {
  /// From the component that is directly in the assembly down to the part. Each
  /// further number is that of the component in the subassembly in front of it.
  /// The names of these can be empty if they are not known. The first name is
  /// empty if the component is no longer in the assembly. Never empty.
  std::vector<ComponentReference> path;
  /// False if the feature leaves the part as it is. True does not mean that it
  /// has changed the part: it may not reach it.
  bool can_change = false;
  bool operator==(const AffectedComponent&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_AFFECTED_COMPONENT_H_
