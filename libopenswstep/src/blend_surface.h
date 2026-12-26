// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_BLEND_SURFACE_H_
#define OPENSWSTEP_SRC_BLEND_SURFACE_H_
#include <array>
#include <optional>
#include <span>
#include <vector>

#include "convex_boundary.h"

namespace openswstep::internal {
// Builds a rolling ball blend with the spine parameters range[0]..range[1] as a
// B-surface with the same U. Every section at a knot is the exact arc between
// the contact points, V from 0 to 1; between the knots, a cubic interpolates
// the arcs and their derivatives. Knots are added until samples inside every
// span are within an eighth of `allowance` of the blend. dS/du x dS/dv has the
// same direction as for the blend, opposite to its natural normal.
[[nodiscard]] openparasolid::Result<openparasolid::NurbsSurfaceGeometry>
FitBlendSurface(const openparasolid::Model& model, openparasolid::NodeId blend,
                std::array<double, 2> range, double allowance,
                uint64_t& checks);
struct BlendFace {
  openparasolid::NurbsSurfaceGeometry surface;
  // Plane splines with the parameters of the boundary curves, only for those
  // that are cubic polynomial splines.
  std::vector<std::optional<openparasolid::NurbsCurveGeometry>> pcurves;
};
// The B-surface of a blend face with the given boundary curves. The curves with
// a parameter curve are proven to stay within a quarter of the tolerance of the
// surface; the others are only sampled.
[[nodiscard]] openparasolid::Result<BlendFace> BuildBlendFace(
    const openparasolid::Model& model, openparasolid::NodeId blend,
    std::span<const PlanarCurve> boundary, double tolerance, uint64_t& checks);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_BLEND_SURFACE_H_
