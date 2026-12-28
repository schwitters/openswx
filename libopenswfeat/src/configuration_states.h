// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_CONFIGURATION_STATES_H_
#define OPENSWFEAT_SRC_CONFIGURATION_STATES_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "openswfeat/feature_tree.h"

namespace openswfeat::internal {

/// Reads `Contents/CnfgObjs`, which lists the objects of each configuration.
///
/// @param configurations How many there must be.
/// @return Nothing if a part of the stream is not understood, because then the
/// rest cannot be found either.
[[nodiscard]] std::optional<std::vector<std::vector<ObjectState>>>
ReadConfigurationStates(std::span<const uint8_t> data,
                        std::size_t configurations);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_CONFIGURATION_STATES_H_
