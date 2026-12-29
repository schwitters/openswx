// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_TOOLS_PART_FACES_H_
#define OPENSWFEAT_TOOLS_PART_FACES_H_

#include <cstdint>
#include <string>
#include <vector>

#include "openswfeat/face_history.h"
#include "openswfeat/feature_tree.h"
#include "openswx/container.h"

namespace swx_features {

/// A face of the bodies that are saved for a configuration.
struct PartFace {
  /// Number of the face in the Parasolid data.
  uint32_t node = 0;
  /// Empty if the face does not name its features.
  std::vector<openswfeat::FaceHistory> histories;
};

/// @param features Those of the same configuration.
[[nodiscard]] openswx::Result<std::vector<PartFace>> ReadFaces(
    const openswx::ContainerInspection& inspection,
    const std::string& configuration,
    const std::vector<openswfeat::Feature>& features);

}  // namespace swx_features
#endif  // OPENSWFEAT_TOOLS_PART_FACES_H_
