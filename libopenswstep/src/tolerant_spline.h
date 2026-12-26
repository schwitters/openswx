// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_TOLERANT_SPLINE_H_
#define OPENSWSTEP_SRC_TOLERANT_SPLINE_H_
#include <optional>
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
// B-surfaces and cylinders. Other straight curves on a cylinder are helices;
// cubic pieces replace them with a proven error of at most `allowance`. Returns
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
[[nodiscard]] openparasolid::Result<std::vector<IntersectionCurveRecovery>>
RecoverTolerantSplines(const openparasolid::Model& model,
                       const openparasolid::BodyGeometryBinding& body,
                       double tolerance, uint64_t& remaining_checks);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_TOLERANT_SPLINE_H_
