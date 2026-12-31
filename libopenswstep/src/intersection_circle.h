// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_INTERSECTION_CIRCLE_H_
#define OPENSWSTEP_SRC_INTERSECTION_CIRCLE_H_
#include <array>
#include <set>
#include <vector>

#include "openparasolid/brep.h"
namespace openswstep::internal {
// Writer-local analytic/spline curve and natural intervals. The source Model
// and chart units are unchanged; the EDGE identity is used only as a
// writer-local curve key.
struct IntersectionCurveRecovery {
  openparasolid::NodeId edge;
  openparasolid::GeometryPayload geometry;
  std::vector<openparasolid::FinParameterInterval> uses;
  // Set if the faces do not meet within the tolerance of the body, but only
  // within this one. Then every use has a curve of its own, in the same order,
  // which its interval belongs to; it lies on the face of the use and proves
  // its boundary. `geometry` is written as the edge.
  double tolerance = 0;
  std::vector<openparasolid::GeometryPayload> own{};
  std::array<double, 2> interval{};  // of `geometry`, along the edge
};
// Recognizes complete sphere/plane rings and supported polynomial swept/plane
// intersections. Source supports determine the curve; no points are fitted.
// `skipped_edges` already have a curve. Traced curves may miss their vertices
// by the tolerances of these up to `max_vertex_tolerance`.
[[nodiscard]] openparasolid::Result<std::vector<IntersectionCurveRecovery>>
RecoverIntersectionCurves(const openparasolid::Model& model,
                          const openparasolid::BodyGeometryBinding& body,
                          double tolerance, uint64_t& remaining_checks,
                          const std::set<uint32_t>& skipped_edges = {},
                          double max_vertex_tolerance = 0);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_INTERSECTION_CIRCLE_H_
