// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

#include "evaluate_internal.h"

namespace openparasolid::internal {
Result<SurfaceEvaluation> EvaluateSweptSection(
    const SweptSurfaceGeometry& surface, const CurveEvaluation& section,
    double v) {
  constexpr double kDirectionTolerance = 1e-10;
  const auto& d = surface.sweep;
  if (!std::isfinite(d.x) || !std::isfinite(d.y) || !std::isfinite(d.z) ||
      std::abs(std::hypot(d.x, d.y, d.z) - 1) > kDirectionTolerance) {
    return Result<SurfaceEvaluation>::Err(
        {ErrorCode::kInvalidRecord, 0,
         "Swept surface direction must be finite and unit length"});
  }
  const std::array<double, 3> p{section.position.x, section.position.y,
                                section.position.z};
  const std::array<double, 3> sweep{d.x, d.y, d.z};
  std::array<double, 3> position{};
  for (std::size_t i = 0; i < position.size(); ++i) {
    const long double value = std::fma(static_cast<long double>(v),
                                       static_cast<long double>(sweep[i]),
                                       static_cast<long double>(p[i]));
    if (!std::isfinite(value) ||
        std::abs(value) > std::numeric_limits<double>::max()) {
      return Result<SurfaceEvaluation>::Err(
          {ErrorCode::kInvalidRecord, 0,
           "Swept surface position is not representable"});
    }
    position[i] = static_cast<double>(value);
  }
  return Result<SurfaceEvaluation>::Ok(
      {{position[0], position[1], position[2]}, section.first_derivative, d});
}
std::optional<NurbsSurfaceGeometry> SweptSpline(
    const Model& model, const SweptSurfaceGeometry& swept) {
  const auto* node = model.FindNode(swept.section);
  const auto* section = node && node->geometry
                            ? std::get_if<NurbsCurveGeometry>(
                                  &model.geometry()[*node->geometry].payload)
                            : nullptr;
  const std::size_t n = section ? section->controls.dimension : 0;
  if (!section || n != (section->controls.rational ? 4 : 3) ||
      section->controls.values.empty() ||
      section->controls.values.size() % n != 0)
    return std::nullopt;
  NurbsSurfaceGeometry out;
  out.u = section->axis;
  out.controls.dimension = section->controls.dimension;
  out.controls.rational = section->controls.rational;
  const auto& p = section->controls.values;
  double size = 0;
  for (std::size_t i = 0; i < p.size(); i += n)
    size = std::max(size,
                    std::hypot(p[i] - p[0], p[i + 1] - p[1], p[i + 2] - p[2]));
  out.v.degree = 1;
  out.v.control_count = 2;
  out.v.knots = {0, size > 0 ? size : 1};
  out.v.multiplicities = {2, 2};
  out.controls.values.reserve(2 * p.size());
  for (std::size_t i = 0; i < p.size(); i += n)
    for (const double v : out.v.knots) {
      const double weight = out.controls.rational ? p[i + 3] : 1;
      out.controls.values.push_back(p[i] + weight * v * swept.sweep.x);
      out.controls.values.push_back(p[i + 1] + weight * v * swept.sweep.y);
      out.controls.values.push_back(p[i + 2] + weight * v * swept.sweep.z);
      if (out.controls.rational) out.controls.values.push_back(weight);
    }
  return out;
}
Result<SurfaceParameters> InvertSweptSplineOffset(
    const NurbsSurfaceGeometry& surface, Vector3 sweep, double distance,
    Vector3 point, double tolerance, std::optional<SurfaceParameterSeed> seed) {
  // Look for the foot within the extent of the section.
  const auto& p = surface.controls.values;
  const double weight = surface.controls.rational ? p[3] : 1;
  const double along = (point.x - p[0] / weight) * sweep.x +
                       (point.y - p[1] / weight) * sweep.y +
                       (point.z - p[2] / weight) * sweep.z;
  if (seed) seed->v -= along;
  auto foot =
      InvertNurbsOffset(surface, distance,
                        {point.x - along * sweep.x, point.y - along * sweep.y,
                         point.z - along * sweep.z},
                        tolerance, seed);
  if (!foot.ok()) return foot;
  return Result<SurfaceParameters>::Ok(
      {foot.value().u, foot.value().v + along, foot.value().residual});
}
}  // namespace openparasolid::internal
