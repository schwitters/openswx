// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_SPUN_TORUS_H_
#define OPENSWSTEP_SRC_SPUN_TORUS_H_

#include "openparasolid/model.h"

namespace openswstep::internal {
struct SpunTorus {
  openparasolid::TorusGeometry geometry;
  bool same_normal;
  // The circle crosses the axis, and its bounded arc reaches the axis at both
  // ends. The surface is only one sheet: the outer one if the arc is on the
  // side of its centre, else the inner one, whose major radius is negative.
  bool spindle = false;
};
// Recognizes a complete circular generator in a meridian plane of a regular
// ring torus, or of a horn torus within the tolerance. The normal flag relates
// SPUN's du x dv to the outward torus normal, independently of
// generator/surface sense metadata. An arc between two points of the axis
// generates one sheet of a spindle torus. Other restricted generator domains
// and nonmeridional circles require separate parameter-domain handling.
[[nodiscard]] openparasolid::Result<SpunTorus> RecognizeSpunTorus(
    const openparasolid::SpunSurfaceGeometry& spun,
    const openparasolid::CircleGeometry& circle, double tolerance);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_SPUN_TORUS_H_
