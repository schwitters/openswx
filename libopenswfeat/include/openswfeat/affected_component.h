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
  /// The names of these can be empty if they are not known. The first
  /// component can have been removed from the assembly. Never empty.
  std::vector<ComponentReference> path;
  /// False if the feature leaves the part as it is, which only files of
  /// SolidWorks 2005 tell. True does not mean that it has changed the part: it
  /// may not reach it.
  bool can_change = false;
  bool operator==(const AffectedComponent&) const = default;
};

/// The scope of a feature of an assembly, as in IAssemblyDoc::GetFeatureScope.
struct AffectedComponents {
  /// Whether the feature can change each component of the assembly, also those
  /// that the user adds later. Otherwise the user or SolidWorks has selected
  /// some of them.
  bool includes_all = false;
  /// Whether the parts have the feature in their own files, too.
  bool propagates_to_parts = false;
  /// Empty if none is selected.
  std::vector<AffectedComponent> components;
  bool operator==(const AffectedComponents&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_AFFECTED_COMPONENT_H_
