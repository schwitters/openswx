// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENPARASOLID_SRC_EVALUATE_INTERNAL_H_
#define OPENPARASOLID_SRC_EVALUATE_INTERNAL_H_

#include <array>
#include <optional>

#include "openparasolid/evaluate.h"

namespace openparasolid::internal {
[[nodiscard]] std::optional<ParseError> ValidateIntersectionOptions(
    const IntersectionEvaluationOptions& options);
// Evaluates with a chart that EvaluateIntersectionChart returned for the same
// curve and options. The caller has validated the parameter and the options.
[[nodiscard]] Result<IntersectionCurveEvaluation> EvaluatePreparedIntersection(
    const Model& model, NodeId curve, const IntersectionChartEvaluation& chart,
    double parameter, const IntersectionEvaluationOptions& options);
// Whether the curve can be continued beyond this end of its chart: it is
// neither closed nor ends in a terminator.
[[nodiscard]] bool IntersectionContinues(
    const IntersectionCurveGeometry& curve,
    const IntersectionChartEvaluation& chart, bool at_end);
// Continues the intersection of the two surfaces beyond an end of its chart by
// up to this multiple of the length of the chart. The parameter goes on at the
// rate of the last chord.
inline constexpr double kIntersectionReach = 4;
[[nodiscard]] Result<CurveEvaluation> EvaluateIntersectionBeyond(
    const Model& model, const IntersectionCurveGeometry& curve,
    const IntersectionChartEvaluation& chart, double parameter,
    const IntersectionEvaluationOptions& options);
// Validates axis/controls and reads the actual expanded-knot domain.
[[nodiscard]] Result<std::array<double, 2>> NurbsCurveDomain(
    const NurbsCurveGeometry& curve);
// Certifies a positive projected derivative, using derivative control signs or
// outward-rounded local blossom extraction and bounded Bernstein subdivision
// on every original knot span (up to degree seven). Rational curves certify
// the positive A'W-AW' numerator, with arbitrary valid interior multiplicities.
[[nodiscard]] Result<bool> CertifyMonotoneNurbsProjection(
    const NurbsCurveGeometry& curve, std::array<long double, 3> direction);
struct NurbsFoot {
  double parameter;
  Vector3 position;
};
// The place of a point on an open, clamped 3D curve that can turn by any angle.
// The curve is divided into parts that each advance along their own chord; it
// is unsupported if a part is not regular or if several places are within the
// tolerance. With `sweep`, distances along this direction do not count.
[[nodiscard]] Result<NurbsFoot> InvertTurningNurbsCurve(
    const NurbsCurveGeometry& curve, Vector3 point,
    std::optional<Vector3> sweep, double tolerance);
// Rational curves require degree <= 7 and a positive Bernstein numerator
// A'W-AW' on every span, within a fixed work budget.
// Recovers one parameter of an open, clamped 3D curve. Bounded bisection along
// its endpoint chord preserves original knot units and verifies 3D membership.
// Without a certified strictly positive derivative along the chord it uses
// InvertTurningNurbsCurve.
[[nodiscard]] Result<double> InvertOpenNurbsCurve(
    const NurbsCurveGeometry& curve, Vector3 point, double tolerance);
// Bounds are u-low, u-high, v-low, v-high; validates before extracting knots.
[[nodiscard]] Result<std::array<double, 4>> NurbsSurfaceDomain(
    const NurbsSurfaceGeometry& surface);
[[nodiscard]] Result<SurfaceParameters> InvertNurbsSurface(
    const NurbsSurfaceGeometry& surface, Vector3 point, double tolerance,
    std::optional<SurfaceParameterSeed> seed);
[[nodiscard]] Result<Vector3> UnitCrossProduct(Vector3 first, Vector3 second,
                                              bool reverse);
[[nodiscard]] Result<Vector3> UnitSurfaceNormal(
    const SurfaceEvaluation& sample, bool reverse);
// Applies all offsets to an analytic basis. A B-surface has no exact offset of
// its own kind, and blends depend on the model: if `remaining` is given, such a
// basis itself is returned together with the sum of the distances along its
// natural normal. `basis` receives the node of the basis.
[[nodiscard]] Result<GeometryPayload> ResolveOffsetSurface(
    const Model& model, NodeId surface,
    std::optional<SurfaceParameterSeed> parameters = std::nullopt,
    double* remaining = nullptr, NodeId* basis = nullptr);
// Moves an analytic surface along its natural normal.
[[nodiscard]] std::optional<ParseError> ShiftAnalyticSurface(
    GeometryPayload& surface, double distance);
struct SurfaceCurvature {
  SurfaceEvaluation first;
  Vector3 uu, uv, vv;  // second derivatives
};
// Beyond the domain the surface continues as a straight line along the
// derivative at the end; intersection charts of transmitted models agree with
// this to the last digit, unlike with the polynomial of the end piece.
[[nodiscard]] Result<SurfaceCurvature> EvaluateNurbsCurvature(
    const NurbsSurfaceGeometry& surface, double u, double v);
// Like the public functions without this suffix, but a B-surface and a surface
// swept or spun from a B-curve continue beyond their domain. Curves in the
// parameter space of a surface can leave it within the edge tolerance, and
// stored intersections run much farther beyond the used parts of their
// surfaces.
[[nodiscard]] Result<SurfaceEvaluation> EvaluateSurfaceBeyond(
    const Model& model, NodeId surface, double u, double v);
[[nodiscard]] Result<Vector3> EvaluateSurfaceNormalBeyond(const Model& model,
                                                          NodeId surface,
                                                          double u, double v);
[[nodiscard]] Result<SurfaceParameters> InvertSurfaceBeyond(
    const Model& model, NodeId surface, Vector3 point, double tolerance,
    std::optional<SurfaceParameterSeed> seed = std::nullopt);
// The point of a B-surface moved along its natural normal, with exact partials.
// XT allows out-of-range evaluations: spines of blends run beyond the surface.
[[nodiscard]] Result<SurfaceEvaluation> EvaluateNurbsOffset(
    const NurbsSurfaceGeometry& surface, double distance, double u, double v);
// Finds a foot point by a grid of starting points on every knot span and damped
// Gauss-Newton steps, or from the seed alone if possible. It may lie up to four
// lengths of the domain beyond the ends of an axis that is not closed.
[[nodiscard]] Result<SurfaceParameters> InvertNurbsOffset(
    const NurbsSurfaceGeometry& surface, double distance, Vector3 point,
    double tolerance, std::optional<SurfaceParameterSeed> seed);
// The surface that is swept from a B-curve as a B-surface with the same
// parameters. It continues along the sweep, so that its extent there does not
// matter. Empty for other sections.
[[nodiscard]] std::optional<NurbsSurfaceGeometry> SweptSpline(
    const Model& model, const SweptSurfaceGeometry& swept);
// InvertNurbsOffset() for the result of SweptSpline() and its unit direction.
[[nodiscard]] Result<SurfaceParameters> InvertSweptSplineOffset(
    const NurbsSurfaceGeometry& surface, Vector3 sweep, double distance,
    Vector3 point, double tolerance, std::optional<SurfaceParameterSeed> seed);
// A surface spun from a B-curve. `profile` is the curve swept along the axis,
// as a B-surface, and `range` the part of it that is spun. Without stored
// bounds, the profile continues as a straight line beyond the ends of the
// curve, up to four lengths of its domain; intersection charts of transmitted
// models agree with this to the last digit.
struct SpunSpline {
  SpunSurfaceGeometry surface;
  NurbsSurfaceGeometry profile;
  std::array<double, 2> range;
};
// Empty for other profiles and for bounds outside the curve.
[[nodiscard]] std::optional<SpunSpline> ReadSpunSpline(
    const Model& model, const SpunSurfaceGeometry& spun);
// The surface parallel to it at a distance along its natural normal, with the
// same parameters. These may be beside stored bounds by a rounding error.
[[nodiscard]] Result<SurfaceEvaluation> EvaluateSpunOffset(
    const SpunSpline& surface, double distance, double u, double v);
[[nodiscard]] Result<SurfaceParameters> InvertSpunOffset(
    const SpunSpline& surface, double distance, Vector3 point, double tolerance,
    std::optional<SurfaceParameterSeed> seed);
// The surface parallel to a blend at a distance along its natural normal has
// the same spine and another radius. Boundaries of blends have no offsets.
[[nodiscard]] Result<SurfaceEvaluation> EvaluateBlend(const Model& model,
                                                      NodeId surface, double u,
                                                      double v,
                                                      double distance = 0);
[[nodiscard]] Result<SurfaceParameters> InvertBlend(
    const Model& model, NodeId surface, Vector3 point, double tolerance,
    std::optional<SurfaceParameterSeed> seed = std::nullopt,
    double distance = 0);
[[nodiscard]] Result<SurfaceParameters> InvertSweptSurface(
    const Model& model, NodeId surface, Vector3 point, double tolerance,
    std::optional<SurfaceParameterSeed> seed = std::nullopt);
[[nodiscard]] Result<SurfaceParameters> InvertSpunSurface(
    const Model& model, NodeId surface, Vector3 point, double tolerance,
    std::optional<SurfaceParameterSeed> seed = std::nullopt);
[[nodiscard]] Result<SurfaceParameters> InvertOffsetSurface(
    const Model& model, NodeId surface, Vector3 point, double tolerance,
    std::optional<SurfaceParameterSeed> seed = std::nullopt);
[[nodiscard]] Result<SurfaceEvaluation> EvaluateOffsetSurface(
    const Model& model, NodeId surface, double u, double v);
// The public dispatchers validate that all parameters are finite.
[[nodiscard]] Result<CurveEvaluation> EvaluateNurbsCurve(
    const NurbsCurveGeometry& curve, double parameter);
[[nodiscard]] Result<SurfaceEvaluation> EvaluateNurbsSurface(
    const NurbsSurfaceGeometry& surface, double u, double v);
[[nodiscard]] Result<SurfaceEvaluation> EvaluateSpunProfile(
    const SpunSurfaceGeometry& surface, const CurveEvaluation& profile,
    double v);
[[nodiscard]] Result<SurfaceEvaluation> EvaluateSweptSection(
    const SweptSurfaceGeometry& surface, const CurveEvaluation& section,
    double v);
}  // namespace openparasolid::internal

#endif  // OPENPARASOLID_SRC_EVALUATE_INTERNAL_H_
