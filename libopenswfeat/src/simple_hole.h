// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SIMPLE_HOLE_H_
#define OPENSWFEAT_SRC_SIMPLE_HOLE_H_

#include <optional>
#include <vector>

#include "openswfeat/dimension.h"
#include "openswfeat/extrusion.h"
#include "openswfeat/simple_hole.h"
#include "openswfeat/sketch.h"

namespace openswfeat::internal {

/// Simple holes are stored like extruded cuts.
///
/// @param extrusion Has its references and the angles of its drafts.
/// @param dimensions Those of the feature.
/// @return The hole without its diameter.
[[nodiscard]] SimpleHole ToSimpleHole(const Extrusion& extrusion,
                                      const std::vector<Dimension>& dimensions);

/// @return Nothing if the sketch is not a single circle, or if its dimension
/// has another diameter. Some files have a circle that was not updated.
[[nodiscard]] std::optional<double> FindDiameter(const Sketch& sketch);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SIMPLE_HOLE_H_
