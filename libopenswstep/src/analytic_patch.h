// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_ANALYTIC_PATCH_H_
#define OPENSWSTEP_SRC_ANALYTIC_PATCH_H_
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "convex_boundary.h"
#include "spun_ellipse.h"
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
// The bounds only have to decide the orientation of a closed shell. They are
// narrower with a greater `refinement`, also below.
[[nodiscard]] openparasolid::Result<AnalyticPatch> ValidateAnalyticPatch(
    std::span<const PlanarCurve> curves,
    const openparasolid::GeometryPayload& surface, bool natural_sense,
    openparasolid::Vector3 volume_origin, double tolerance, uint64_t& checks,
    unsigned refinement = 1);
struct AnalyticRegion {
  AnalyticPatch patch;
  // The enclosing loop; absent for a band between two loops around the axis and
  // for a whole surface with holes.
  std::optional<std::size_t> outer_loop;
};
// A connected region with any number of holes in the same charts: either inside
// one contractible loop, or between two loops that wind once around the axis,
// or between two loops that wind once around the tube of a ring. A given
// elliptic ring replaces the surface. All loops are simple and separated, also
// from their periodic copies. Bands around the tube have no holes. Crossing
// parity on the certified boxes proves how they are nested. With `apex`, the
// region of a cone reaches its apex, which then takes the place of one of the
// two loops around the axis. A torus whose tube crosses the axis has two such
// poles; the sign of `apex` selects the one in the direction of its axis or the
// other. The region of a sphere can be a cap around a pole with only one of
// them, or the whole sphere apart from several holes. The region of a ring can
// be the whole ring apart from any number of holes. Closed edges within a loop
// are holes that touch it at their vertex: only at circles around the axis, and
// only from one side. The pairs of loops in `touching` meet in one common
// vertex.
[[nodiscard]] openparasolid::Result<AnalyticRegion> ValidateAnalyticRegion(
    std::span<const std::vector<PlanarCurve>> loops,
    const openparasolid::GeometryPayload& surface, bool natural_sense,
    openparasolid::Vector3 volume_origin, double tolerance, uint64_t& checks,
    const EllipticRing* ring = nullptr, int apex = 0, unsigned refinement = 1,
    std::span<const std::pair<std::size_t, std::size_t>> touching = {});
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_ANALYTIC_PATCH_H_
