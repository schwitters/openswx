// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENPARASOLID_SRC_BREP_INTERNAL_H_
#define OPENPARASOLID_SRC_BREP_INTERNAL_H_

#include "openparasolid/brep.h"

namespace openparasolid::internal {
// Shared interval inference for real fins and validated primary wire anchors.
// Does not replace subsequent curve/vertex/surface membership checks. Trimmed
// curves of tolerant fins may miss their vertices by the tolerances of these up
// to `max_vertex_tolerance`, if their ends do not match otherwise. Surface
// curves of edges and fins may also extend beyond their vertices, if they pass
// each of them only once.
[[nodiscard]] Result<FinParameterInterval> InferFinInterval(
    const Model& model, const FinUse& use, double tolerance,
    const std::optional<IntersectionEvaluationOptions>& intersection,
    double max_vertex_tolerance = 0);
}  // namespace openparasolid::internal
#endif  // OPENPARASOLID_SRC_BREP_INTERNAL_H_
