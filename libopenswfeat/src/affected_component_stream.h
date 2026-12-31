// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_AFFECTED_COMPONENT_STREAM_H_
#define OPENSWFEAT_SRC_AFFECTED_COMPONENT_STREAM_H_

// The features of an assembly have the components that they can change:
//
//   tag of moAsmFeatData_c, u32 one, tag of a list, u16 count, for each: object
//   moChainComponent_c, see component_chain.h
//   tag of a list, u16 zero, tag of a list, u16 count, for each: u16 zero if
//   the feature leaves the component as it is, else one
//   u32 zero if it can change all components, else one, u32 one if it is
//   propagated to the parts, else zero

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "class_numbers.h"
#include "component_chain.h"
#include "component_stream.h"
#include "openswfeat/affected_component.h"

namespace openswfeat::internal {

/// Whether each feature of the class has such a list in an assembly.
[[nodiscard]] bool ChangesComponents(std::string_view class_name);

struct AffectedList {
  std::size_t begin = 0;
  /// Absent if one of the components is not certain.
  std::optional<AffectedComponents> affected;
};

/// Finds the lists. Those of some patterns are empty and mean nothing.
///
/// @param configuration The stream `Contents/Config-N`.
/// @param features The stream behind it.
[[nodiscard]] std::vector<AffectedList> ReadAffectedComponents(
    const NumberedStream& features, const ComponentChains* chains);

/// @return Number of the class moChainComponent_c. Nothing if no list has a
/// component.
[[nodiscard]] std::optional<uint32_t> FindChainClass(
    const NumberedStream& features);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_AFFECTED_COMPONENT_STREAM_H_
