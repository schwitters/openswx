// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_NURBS_PATCH_H_
#define OPENSWSTEP_SRC_NURBS_PATCH_H_
#include <array>
#include <optional>
#include <span>
#include <vector>

#include "convex_boundary.h"
#include "step_writer.h"
#include "sweep_bounds.h"
namespace openswstep::internal {
struct NurbsPatch {
  // The B-surface, clamped to the parameter rectangle of the face.
  openparasolid::NurbsSurfaceGeometry surface;
  // Boundary integral of (p-origin).n dA, multiplied by two, for the natural
  // normal dS/du x dS/dv.
  sweep_bounds::Interval volume6;
};
// Faces on B-surfaces that are bounded by four edges along two U and two V
// parameter lines. One side may be a point if the patch is a cone with this
// apex; it then has no edge. Proves that every edge follows its parameter line
// within the tolerance, that the loop runs in the direction of the face normal,
// and that the patch is regular and does not intersect itself.
[[nodiscard]] openparasolid::Result<NurbsPatch> ValidateNurbsPatch(
    std::span<const PlanarCurve> curves,
    const openparasolid::NurbsSurfaceGeometry& surface, bool natural_sense,
    openparasolid::Vector3 volume_origin, double tolerance, uint64_t& checks);
// Linear splines lose a first or last knot span in which they stop. Such spans
// are rounding errors of a file. Every point moves by at most `allowance`.
[[nodiscard]] openparasolid::NurbsCurveGeometry WithoutStops(
    openparasolid::NurbsCurveGeometry curve, double allowance);
// The parameter line of a B-surface at V=`at` (along U) or U=`at` as a clamped
// spline over the complete domain.
[[nodiscard]] openparasolid::Result<openparasolid::NurbsCurveGeometry>
ParameterLine(const openparasolid::NurbsSurfaceGeometry& surface, bool along_u,
              double at, uint64_t& checks);
// Proves that an edge and a clamped spline, reversed on request, run beside
// each other with a distance below the tolerance and without turning back,
// apart from pieces that are shorter than the tolerance.
[[nodiscard]] openparasolid::Result<bool> FollowsCurve(
    const PlanarCurve& edge, const openparasolid::NurbsCurveGeometry& curve,
    bool reverse, double tolerance, uint64_t& checks);
// The part of an open B-surface over the parameter rectangle {u0, u1, v0, v1}
// as a clamped B-surface with the same parameters.
[[nodiscard]] openparasolid::Result<openparasolid::NurbsSurfaceGeometry>
RestrictNurbsSurface(const openparasolid::NurbsSurfaceGeometry& surface,
                     const std::array<double, 4>& rectangle, uint64_t& checks);
// Bounds of (p-origin) . (dS/du x dS/dv) over the parameter rectangle. They are
// closer than the product of the bounds of each factor.
[[nodiscard]] openparasolid::Result<sweep_bounds::Interval>
EncloseVolumeDensity(const openparasolid::NurbsSurfaceGeometry& surface,
                     const std::array<double, 4>& rectangle,
                     openparasolid::Vector3 origin, uint64_t& checks);
// Bounds of the integral of the same density over the parameter rectangle,
// which are much closer than those from a grid.
[[nodiscard]] openparasolid::Result<sweep_bounds::Interval>
IntegrateVolumeDensity(const openparasolid::NurbsSurfaceGeometry& surface,
                       const std::array<double, 4>& rectangle,
                       openparasolid::Vector3 origin, uint64_t& checks);
// Bounds of the position relative to the origin and of both derivatives.
struct SurfaceBounds {
  sweep_bounds::Vector position, u, v;
};
[[nodiscard]] openparasolid::Result<SurfaceBounds> EncloseNurbsSurface(
    const openparasolid::NurbsSurfaceGeometry& surface,
    const std::array<double, 4>& rectangle, openparasolid::Vector3 origin,
    uint64_t& checks);
// Proves that the surface is regular and does not intersect itself over a
// parameter rectangle. With `closed_u`, the rectangle is one turn of a surface
// whose U sides are the same curve; it must be regular across this seam, too.
// `coils` only tries fine grids instead, for several turns of a thread.
[[nodiscard]] openparasolid::Result<bool> CertifyRegularNurbsSurface(
    const openparasolid::NurbsSurfaceGeometry& surface,
    const std::array<double, 4>& rectangle, double tolerance, uint64_t& checks,
    bool closed_u = false, bool coils = false);
// Surfaces with this proof. A body is prepared again with finer bounds of its
// volume if they do not suffice, and then needs the same proofs again.
class ProvenSurfaces {
 public:
  [[nodiscard]] bool Contains(
      const openparasolid::NurbsSurfaceGeometry& surface,
      const std::array<double, 4>& rectangle, double tolerance,
      bool closed_u) const;
  void Add(const openparasolid::NurbsSurfaceGeometry& surface,
           const std::array<double, 4>& rectangle, double tolerance,
           bool closed_u);

 private:
  struct Entry {
    openparasolid::NurbsSurfaceGeometry surface;
    std::array<double, 4> rectangle;
    double tolerance;
    bool closed_u;
  };
  std::vector<Entry> entries_;
};
// The side of the surface that is a point: V low, U high, V high or U low.
[[nodiscard]] std::optional<unsigned> CollapsedSide(
    const openparasolid::NurbsSurfaceGeometry& surface, double tolerance);
// The same surface on its natural domain with clamped ends. Files store closed
// surfaces with knots beyond that domain. The parameters do not change.
[[nodiscard]] openparasolid::Result<openparasolid::NurbsSurfaceGeometry>
ClampNurbsSurface(const openparasolid::NurbsSurfaceGeometry& source);
// Clamps a source surface, checks that it has a supported size, and removes the
// knot spans in which it stops.
[[nodiscard]] openparasolid::Result<openparasolid::NurbsSurfaceGeometry>
PrepareNurbsSurface(const openparasolid::NurbsSurfaceGeometry& source,
                    double tolerance);
Id WriteNurbsSurface(StepWriter& writer,
                     const openparasolid::NurbsSurfaceGeometry& surface);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_NURBS_PATCH_H_
