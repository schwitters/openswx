// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_COMPONENT_REFERENCE_H_
#define OPENSWFEAT_COMPONENT_REFERENCE_H_

/// @file
/// @brief Names a component of an assembly.
#include <string>

#include "openswfeat/feature_id.h"

namespace openswfeat {

/// A part or subassembly that is directly in the assembly. Its number is unique
/// among the features and components of the assembly.
struct ComponentReference {
  FeatureId id;
  /// Such as "bolt-3".
  std::string name;
  bool operator==(const ComponentReference&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_COMPONENT_REFERENCE_H_
