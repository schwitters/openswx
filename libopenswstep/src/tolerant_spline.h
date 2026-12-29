// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_TOLERANT_SPLINE_H_
#define OPENSWSTEP_SRC_TOLERANT_SPLINE_H_
#include <cstdint>
#include <optional>
#include <set>
#include <vector>

#include "intersection_circle.h"
namespace openswstep::internal {
// A curve in space that runs against its fin if `backward` is set.
struct LiftedCurve {
  openparasolid::NurbsCurveGeometry curve;
  bool backward;
};
// Maps the curve of a fin from the parameter space of its surface into space.
// The result is exact for every curve on a plane and for parameter lines of
// B-surfaces and cylinders. Cubic pieces replace other curves on a cylinder
// up to the third degree, straight ones being helices, with a proven error of
// at most `allowance`. Returns
// nothing for other curves.
[[nodiscard]] openparasolid::Result<std::optional<LiftedCurve>>
LiftParameterCurve(const openparasolid::Model& model,
                   const openparasolid::BoundFinGeometry& fin, double allowance,
                   uint64_t& checks);
// Tolerant edges have no curve of their own, only one curve in the parameter
// space of each face. Lofts are usually bounded by such edges. Handles edges
// whose curves can all be lifted. One of the exact ones, a line if possible,
// becomes the curve of the edge. Every other one is proven to follow it within
// the tolerance. An additional curve stored with the edge is not needed. Other
// tolerant edges are left out of the result; nothing is fitted.
//
// With `traced_edges`, only these edges are handled. A curve that cannot be
// lifted is then replaced by cubic pieces whose distance is only sampled. It
// can also become the curve of the edge; the checks of the faces must prove
// that it stays on their surfaces.
//
// An edge that cannot be recovered within `tolerance` may be as inaccurate as
// the tolerance that is stored with it, if that is at most
// `max_edge_tolerance`. The ends must meet the vertices within `tolerance` or,
// up to the same maximum, the tolerance that is stored with the vertex.
//
// With `replace_splines`, a parameter line of a B-surface that is not supported
// as the bound of a plane becomes the curve only if no other one can.
[[nodiscard]] openparasolid::Result<std::vector<IntersectionCurveRecovery>>
RecoverTolerantSplines(const openparasolid::Model& model,
                       const openparasolid::BodyGeometryBinding& body,
                       double tolerance, uint64_t& remaining_checks,
                       const std::set<uint32_t>* traced_edges = nullptr,
                       double max_edge_tolerance = 0,
                       bool replace_splines = false);
// Replaces an open intersection of any two surfaces by cubic pieces within
// `allowance`, which is only sampled. The checks of the faces must prove that
// the curve stays on their surfaces. Returns nothing if this fails.
[[nodiscard]] openparasolid::Result<
    std::optional<openparasolid::NurbsCurveGeometry>>
TraceIntersection(const openparasolid::Model& model,
                  const openparasolid::BoundFinGeometry& fin, double allowance,
                  uint64_t& checks);
// Accurate edges can store their curve in the parameter space of a surface,
// which need not belong to one of their faces. Replaces it by a curve in space
// within a small part of the tolerance. The checks of the faces must prove that
// it stays on their surfaces. Edges whose curve cannot be replaced are left
// out. With `replace_splines`, cubic pieces also replace the splines that most
// checks of faces do not support: of a higher degree, and rational ones around
// planes.
[[nodiscard]] openparasolid::Result<std::vector<IntersectionCurveRecovery>>
RecoverSurfaceCurves(const openparasolid::Model& model,
                     const openparasolid::BodyGeometryBinding& body,
                     double tolerance, uint64_t& remaining_checks,
                     bool replace_splines = false,
                     double max_vertex_tolerance = 0);
// Whether the body has edges that `replace_splines` can make a difference for.
[[nodiscard]] bool HasUnsupportedSplines(
    const openparasolid::Model& model,
    const openparasolid::BodyGeometryBinding& body);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_TOLERANT_SPLINE_H_
