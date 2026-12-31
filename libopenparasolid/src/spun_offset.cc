// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "evaluate_internal.h"

namespace openparasolid::internal {
namespace {
using Vector = std::array<long double, 3>;
ParseError Invalid(const char* message) {
  return {ErrorCode::kInvalidRecord, 0, message};
}
Vector Read(Vector3 p) { return {p.x, p.y, p.z}; }
Vector3 Write(const Vector& p) {
  return {static_cast<double>(p[0]), static_cast<double>(p[1]),
          static_cast<double>(p[2])};
}
long double Dot(const Vector& a, const Vector& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
Vector Cross(const Vector& a, const Vector& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
          a[0] * b[1] - a[1] * b[0]};
}
long double Length(const Vector& a) { return std::hypot(a[0], a[1], a[2]); }
Vector Sum(const Vector& a, long double f, const Vector& b) {
  return {a[0] + f * b[0], a[1] + f * b[1], a[2] + f * b[2]};
}
// The profile moved along the natural normal of the spun surface. The parallel
// surface is spun from it.
Result<CurveEvaluation> OffsetProfile(const SpunSpline& surface,
                                      double distance, double u) {
  using Return = Result<CurveEvaluation>;
  const double inside = std::clamp(u, surface.range[0], surface.range[1]);
  const auto at = EvaluateNurbsCurvature(surface.profile, inside, 0);
  if (!at.ok()) return Return::Err(at.error());
  const auto tangent = Read(at.value().first.u_derivative),
             axis = Read(surface.surface.axis);
  // A tenth of the resolution of Parasolid.
  constexpr double kMaximumShiftM = 1e-9;
  if (!(std::abs(u - inside) * Length(tangent) <= kMaximumShiftM))
    return Return::Err({ErrorCode::kInvalidOptions, 0,
                        "Spun surface parameter is outside its profile"});
  if (distance == 0)
    return Return::Ok(
        {at.value().first.position, at.value().first.u_derivative});
  const auto position = Read(at.value().first.position);
  const auto around =
      Cross(axis, Sum(position, -1, Read(surface.surface.base)));
  const auto normal = Cross(tangent, around);
  const auto length = Length(normal);
  if (!std::isfinite(length) || length == 0)
    return Return::Err(Invalid("Spun offset has no normal at this point"));
  const auto change = Sum(Cross(Read(at.value().uu), around), 1,
                          Cross(tangent, Cross(axis, tangent)));
  const Vector zero{};
  const auto unit = Sum(zero, 1 / length, normal);
  const auto turned =
      Sum(zero, 1 / length, Sum(change, -Dot(change, unit), unit));
  return Return::Ok({Write(Sum(position, distance, unit)),
                     Write(Sum(tangent, distance, turned))});
}
// A point in the half plane of distances from the axis and along it.
struct HalfPlanePoint {
  long double radius, height;
  Vector radial;
};
HalfPlanePoint InHalfPlane(const SpunSurfaceGeometry& spun, Vector3 p) {
  const auto axis = Read(spun.axis);
  const auto d = Sum(Read(p), -1, Read(spun.base));
  const auto height = Dot(d, axis);
  const auto radial = Sum(d, -height, axis);
  return {Length(radial), height, radial};
}
}  // namespace

std::optional<SpunSpline> ReadSpunSpline(const Model& model,
                                         const SpunSurfaceGeometry& spun) {
  auto profile = SweptSpline(model, {spun.profile, spun.axis, std::nullopt});
  if (!profile) return std::nullopt;
  const auto domain = NurbsSurfaceDomain(*profile);
  if (!domain.ok()) return std::nullopt;
  constexpr double kReach = 4;
  const auto& r = domain.value();
  const double length = r[1] - r[0];
  const std::array<double, 2> range{
      spun.start_parameter ? std::max(r[0], *spun.start_parameter)
                           : r[0] - kReach * length,
      spun.end_parameter ? std::min(r[1], *spun.end_parameter)
                         : r[1] + kReach * length};
  if (!(range[0] < range[1])) return std::nullopt;
  return SpunSpline{spun, std::move(*profile), range};
}
Result<SurfaceEvaluation> EvaluateSpunOffset(const SpunSpline& surface,
                                             double distance, double u,
                                             double v) {
  const auto profile = OffsetProfile(surface, distance, u);
  if (!profile.ok()) return Result<SurfaceEvaluation>::Err(profile.error());
  return EvaluateSpunProfile(surface.surface, profile.value(), v);
}
Result<SurfaceParameters> InvertSpunOffset(
    const SpunSpline& surface, double distance, Vector3 point, double tolerance,
    std::optional<SurfaceParameterSeed> seed) {
  using Return = Result<SurfaceParameters>;
  if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
      !std::isfinite(point.z) || !std::isfinite(tolerance) || tolerance < 0)
    return Return::Err({ErrorCode::kInvalidOptions, 0,
                        "Spun offset inversion requires a finite point and "
                        "tolerance"});
  const auto target = InHalfPlane(surface.surface, point);
  const auto [low, high] = surface.range;
  struct Sample {
    double u;
    CurveEvaluation profile;
    HalfPlanePoint at;
    long double error;
  };
  const auto sample = [&](double u) -> Result<Sample> {
    const auto profile = OffsetProfile(surface, distance, u);
    if (!profile.ok()) return Result<Sample>::Err(profile.error());
    const auto at = InHalfPlane(surface.surface, profile.value().position);
    return Result<Sample>::Ok(
        {u, profile.value(), at,
         std::hypot(at.radius - target.radius, at.height - target.height)});
  };
  // Damped Gauss-Newton steps along the profile.
  const auto solve = [&](Sample now) -> std::optional<SurfaceParameters> {
    constexpr unsigned kSteps = 40, kTrials = 12;
    for (unsigned step = 0; step < kSteps && now.at.radius > 0; ++step) {
      const auto change = Read(now.profile.first_derivative);
      const auto outwards = Dot(change, now.at.radial) / now.at.radius,
                 upwards = Dot(change, Read(surface.surface.axis)),
                 size = outwards * outwards + upwards * upwards;
      if (!std::isfinite(size) || size <= 0) break;
      const auto du = (outwards * (target.radius - now.at.radius) +
                       upwards * (target.height - now.at.height)) /
                      size;
      bool better = false;
      long double factor = 1;
      for (unsigned trial = 0; trial < kTrials && !better;
           ++trial, factor /= 2) {
        const double u =
            std::clamp(static_cast<double>(now.u + factor * du), low, high);
        if (u == now.u) break;
        const auto next = sample(u);
        if (!next.ok() || !(next.value().error < now.error)) continue;
        now = next.value();
        better = true;
      }
      if (!better) break;
    }
    const auto axis = Read(surface.surface.axis);
    const auto v = static_cast<double>(
        std::atan2(Dot(Cross(now.at.radial, target.radial), axis),
                   Dot(now.at.radial, target.radial)));
    const auto found = EvaluateSpunProfile(surface.surface, now.profile, v);
    if (!found.ok()) return std::nullopt;
    const auto residual = static_cast<double>(
        Length(Sum(Read(found.value().position), -1, Read(point))));
    if (!(residual <= tolerance)) return std::nullopt;
    return SurfaceParameters{now.u, v, residual};
  };
  if (seed && std::isfinite(seed->u)) {
    const auto start = sample(std::clamp(seed->u, low, high));
    if (start.ok())
      if (const auto found = solve(start.value())) return Return::Ok(*found);
  }
  constexpr std::size_t kMaxSamples = 16384, kMaxStarts = 8;
  const auto& axis = surface.profile.u;
  const std::size_t parts = std::size_t{4} * (axis.degree + 1);
  if (axis.knots.size() > kMaxSamples / parts)
    return Return::Err({ErrorCode::kResourceLimit, 0,
                        "Spun offset profile has too many pieces"});
  std::vector<Sample> all;
  std::optional<ParseError> failure;
  const auto add = [&](double u) {
    const auto at = sample(u);
    if (at.ok())
      all.push_back(at.value());
    else
      failure = at.error();
  };
  const double begin = std::max(low, axis.knots.front());
  add(begin);
  for (std::size_t i = 0; i + 1 < axis.knots.size(); ++i) {
    const double a = std::max(axis.knots[i], low),
                 c = std::min(axis.knots[i + 1], high);
    if (!(a < c)) continue;
    for (std::size_t k = 1; k <= parts; ++k)
      add(k == parts
              ? c
              : std::lerp(a, c,
                          static_cast<double>(k) / static_cast<double>(parts)));
  }
  if (all.empty()) return Return::Err(*failure);
  // The places where the profile comes close to the point, the closest first.
  std::vector<Sample> starts;
  for (std::size_t i = 0; i < all.size(); ++i)
    if ((i == 0 || all[i].error <= all[i - 1].error) &&
        (i + 1 == all.size() || all[i].error <= all[i + 1].error))
      starts.push_back(all[i]);
  std::stable_sort(
      starts.begin(), starts.end(),
      [](const Sample& a, const Sample& b) { return a.error < b.error; });
  if (starts.size() > kMaxStarts) starts.resize(kMaxStarts);
  for (const auto& start : starts)
    if (const auto found = solve(start)) return Return::Ok(*found);
  return Return::Err(Invalid("Point is not on the spun surface"));
}
}  // namespace openparasolid::internal
