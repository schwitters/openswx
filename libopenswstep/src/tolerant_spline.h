// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_TOLERANT_SPLINE_H_
#define OPENSWSTEP_SRC_TOLERANT_SPLINE_H_
#include <vector>

#include "intersection_circle.h"
namespace openswstep::internal {
// Tolerant edges have no curve of their own, only one curve in the parameter
// space of each face. Lofts are usually bounded by such edges. Handles edges
// whose faces all lie on planes or B-surfaces, where the curves on a B-surface
// are straight parameter lines: all of them are then exact splines in space.
// One of them, a line if possible, becomes the curve of the edge. Every other
// one is proven to follow it within the tolerance. An additional curve stored
// with the edge is not needed. Other tolerant edges are left out of the result;
// nothing is fitted.
[[nodiscard]] openparasolid::Result<std::vector<IntersectionCurveRecovery>>
RecoverTolerantSplines(const openparasolid::Model& model,
                       const openparasolid::BodyGeometryBinding& body,
                       double tolerance, uint64_t& remaining_checks);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_TOLERANT_SPLINE_H_
