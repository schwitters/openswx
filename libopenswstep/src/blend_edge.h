// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_BLEND_EDGE_H_
#define OPENSWSTEP_SRC_BLEND_EDGE_H_
#include <set>
#include <vector>

#include "intersection_circle.h"

namespace openswstep::internal {
// Edges of rolling ball blends and other intersections of a B-surface with an
// analytic surface. The curve is a cubic spline through points of the source
// intersection. For faces on B-surfaces it is proven to stay within a quarter
// of the tolerance. The checks of analytic and blend faces must prove the same
// for their side; here the distance between the points is only sampled.
// Other edges and `skipped_edges` are left out of the result.
[[nodiscard]] openparasolid::Result<std::vector<IntersectionCurveRecovery>>
RecoverBlendEdges(const openparasolid::Model& model,
                  const openparasolid::BodyGeometryBinding& body,
                  double tolerance, uint64_t& remaining_checks,
                  const std::set<uint32_t>& skipped_edges);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_BLEND_EDGE_H_
