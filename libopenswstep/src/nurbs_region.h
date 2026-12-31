// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_NURBS_REGION_H_
#define OPENSWSTEP_SRC_NURBS_REGION_H_
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "nurbs_patch.h"

namespace openswstep::internal {
struct NurbsRegion {
  // The surface and the enclosure of its volume integral.
  NurbsPatch patch;
  // The enclosing loop; absent for a band.
  std::optional<std::size_t> outer_loop = 0;
};
// Faces on B-surfaces inside one loop of any edges, with or without holes. The
// edges may be lines, circles, ellipses or splines up to degree three. Proves
// - with a parameter curve that every edge stays within a quarter of the
//   tolerance of the surface, or else within the tolerance;
// - in the parameter plane that all loops are simple, separate, not nested and
//   run in the direction of the face normal;
// - that the surface is regular and does not intersect itself over the
//   parameter rectangle around the loops.
// The volume is enclosed by interval bounds on a grid, which is coarse: it only
// has to decide the orientation of a closed shell. `refinement` divides its
// cells further along both parameters if that does not suffice; zero starts
// with a much coarser grid. Proofs of the surface that are already in `proven`
// are skipped, and new ones are added.
[[nodiscard]] openparasolid::Result<NurbsRegion> ValidateNurbsRegion(
    std::span<const std::vector<PlanarCurve>> loops,
    const openparasolid::NurbsSurfaceGeometry& surface, bool natural_sense,
    openparasolid::Vector3 volume_origin, double tolerance, uint64_t& checks,
    unsigned refinement = 1, ProvenSurfaces* proven = nullptr);
// The part of a closed B-surface around loops that do not wind around it, but
// may cross its seam. It is open and has the same points.
[[nodiscard]] openparasolid::Result<openparasolid::NurbsSurfaceGeometry>
MoveNurbsSeam(std::span<const std::vector<PlanarCurve>> loops,
              const openparasolid::NurbsSurfaceGeometry& surface,
              double tolerance, uint64_t& checks);
// Parasolid continues a B-surface in straight lines beyond its sides, and faces
// can reach there. Returns the surface with as much of this continuation as the
// loops need. It has exactly the same points, and the same parameters on the
// given part. Fails if the loops do not leave the surface, or do so across one
// of its corners.
[[nodiscard]] openparasolid::Result<openparasolid::NurbsSurfaceGeometry>
ExtendNurbsSurface(std::span<const std::vector<PlanarCurve>> loops,
                   const openparasolid::NurbsSurfaceGeometry& surface,
                   double tolerance, uint64_t& checks);
// Faces on a closed B-surface, such as a coiled wire, between two loops that
// wind once around it in opposite directions. Other loops are windows in the
// band. It is cut along a parameter line beside all windows and unrolled, so
// that both loops and both sides of the cut form a single loop with the proofs
// above. The surface must also be regular and free of
// intersections across the cut. It keeps its complete domain.
[[nodiscard]] openparasolid::Result<NurbsRegion> ValidateNurbsBand(
    std::span<const std::vector<PlanarCurve>> loops,
    const openparasolid::NurbsSurfaceGeometry& surface, bool natural_sense,
    openparasolid::Vector3 volume_origin, double tolerance, uint64_t& checks,
    unsigned refinement = 1, ProvenSurfaces* proven = nullptr);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_NURBS_REGION_H_
