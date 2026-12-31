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
  /// Absent if one of them is not certain.
  std::optional<std::vector<AffectedComponent>> components;
};

/// Finds the lists that are not empty.
///
/// @param configuration The stream `Contents/Config-N`.
/// @param features The stream behind it.
[[nodiscard]] std::vector<AffectedList> ReadAffectedComponents(
    const NumberedStream& configuration, const NumberedStream& features,
    const std::vector<StoredComponent>& components);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_AFFECTED_COMPONENT_STREAM_H_
