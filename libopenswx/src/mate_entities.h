// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWX_SRC_MATE_ENTITIES_H_
#define OPENSWX_SRC_MATE_ENTITIES_H_

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "openswx/mates.h"

namespace openswx::internal {

/// What was selected for one side of a mate. Unlike the texts with the
/// components, the file has this for every side.
struct MateEntity {
  enum class Owner {
    kAssembly,
    /// The component is the object with the number MateEntity::component.
    kNumbered,
    /// The component appears for the first time, without a number.
    kNew,
  };
  Owner owner = Owner::kAssembly;
  uint32_t component = 0;
  /// Unknown for a face or an edge, as only the class tells which one it is.
  MateReferenceKind kind = MateReferenceKind::kUnknown;
  /// Class of a face or an edge: its name if it is declared here, or else its
  /// number. Empty for everything else.
  std::string shape_class;
  /// Absent for a face, an edge or a vertex.
  std::optional<uint32_t> feature_id;
};

/// Finds the entities of a mate in the order of the file.
///
/// @param record The mate without its name.
[[nodiscard]] std::vector<MateEntity> ReadMateEntities(
    std::span<const uint8_t> record);

}  // namespace openswx::internal
#endif  // OPENSWX_SRC_MATE_ENTITIES_H_
