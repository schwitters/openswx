// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_ANALYTIC_PATCH_H_
#define OPENSWSTEP_SRC_ANALYTIC_PATCH_H_
#include "convex_boundary.h"
#include "sweep_bounds.h"
namespace openswstep::internal {
struct AnalyticPatch {
  // Oriented boundary integral of (p-origin).n dA, multiplied by six/three.
  sweep_bounds::Interval volume6;
  openparasolid::Vector3 origin;
};
// One simple contractible loop in an injective regular cylinder/cone/torus
// parameter chart. Bernstein hulls enclose source curves; interval inverses
// certify simplicity and interval boundary integration bounds signed volume.
[[nodiscard]] openparasolid::Result<AnalyticPatch> ValidateAnalyticPatch(
    std::span<const PlanarCurve> curves,
    const openparasolid::GeometryPayload& surface, bool natural_sense,
    openparasolid::Vector3 volume_origin, double tolerance, uint64_t& checks);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_ANALYTIC_PATCH_H_
