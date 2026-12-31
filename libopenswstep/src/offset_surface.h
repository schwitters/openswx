// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_OFFSET_SURFACE_H_
#define OPENSWSTEP_SRC_OFFSET_SURFACE_H_
#include <span>

#include "convex_boundary.h"

namespace openswstep::internal {
// Whether a surface is an OFFSET_SURF, also of other ones, of a B-surface.
[[nodiscard]] bool IsSplineOffset(const openparasolid::Model& model,
                                  openparasolid::NodeId surface);
// A bicubic B-surface with the parameters of the offset of a B-surface. It
// covers a face with the given boundary curves, and the complete period where
// the basis is closed. Points, first and mixed derivatives are those of the
// offset at all knots, which include those of the basis. Knots are added until
// samples inside every cell are within 1/32 of `tolerance` of the offset. The
// boundary only has to be near the surface; the check of the face proves the
// rest.
[[nodiscard]] openparasolid::Result<openparasolid::NurbsSurfaceGeometry>
FitOffsetFace(const openparasolid::Model& model, openparasolid::NodeId surface,
              std::span<const PlanarCurve> boundary, double tolerance,
              uint64_t& checks);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_OFFSET_SURFACE_H_
