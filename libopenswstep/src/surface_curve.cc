// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "surface_curve.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include "nurbs_wire.h"
#include "openparasolid/evaluate.h"

namespace openswstep::internal {
namespace {
using namespace openparasolid;
namespace b = sweep_bounds;
using I = b::Interval;
// Bernstein coefficients of one coordinate over a parameter interval.
using Cubic = std::array<I, 4>;
ParseError Failure(const char* message) {
  return {ErrorCode::kUnsupportedFormat, 0, message};
}
ParseError Limit() {
  return {ErrorCode::kResourceLimit, 0,
          "Surface curve certificate work budget exhausted"};
}
double Dot(Vector3 a, Vector3 c) { return a.x * c.x + a.y * c.y + a.z * c.z; }
I Range(const Cubic& c, unsigned count = 4) {
  I out = c[0];
  for (unsigned i = 1; i < count; ++i)
    out = {std::min(out.low, c[i].low), std::max(out.high, c[i].high)};
  return out;
}
std::array<Cubic, 2> Halves(Cubic c) {
  std::array<Cubic, 2> out;
  for (unsigned level = 0; level < 4; ++level) {
    out[0][level] = c[0];
    out[1][3 - level] = c[3 - level];
    for (unsigned i = 0; i + level < 3; ++i)
      c[i] = b::Mul(b::Add(c[i], c[i + 1]), b::Exact(.5));
  }
  return out;
}
// Bounds of the derivative, for an interval of the given length.
I Slope(const Cubic& c, I length) {
  Cubic d{};
  for (unsigned i = 0; i < 3; ++i) d[i] = b::Sub(c[i + 1], c[i]);
  return b::Div(b::Mul(b::Exact(3), Range(d, 3)), length);
}
struct Sample {
  double u, v, du, dv;
};
// Point and direction in the parameter space for a point of the curve.
Result<Sample> Locate(const NurbsSurfaceGeometry& surface,
                      const CurveEvaluation& at, double tolerance,
                      std::optional<Sample> seed) {
  using Return = Result<Sample>;
  const GeometryPayload payload{surface};
  const auto invert = [&](double limit) {
    return seed ? InvertSurface(payload, at.position, limit,
                                SurfaceParameterSeed{seed->u, seed->v})
                : InvertSurface(payload, at.position, limit);
  };
  // A coarse limit may stop far from the foot point. Points beside the surface
  // need it, however. The certificate decides in both cases.
  auto uv = invert(tolerance / 1024);
  if (!uv.ok()) uv = invert(tolerance);
  if (!uv.ok()) return Return::Err(uv.error());
  const auto s = EvaluateSurface(payload, uv.value().u, uv.value().v);
  if (!s.ok()) return Return::Err(s.error());
  const auto &a = s.value().u_derivative, &c = s.value().v_derivative,
             &d = at.first_derivative;
  const double aa = Dot(a, a), ac = Dot(a, c), cc = Dot(c, c),
               determinant = aa * cc - ac * ac;
  if (!(determinant > 1e-12 * aa * cc))
    return Return::Err(Failure("Surface curve passes a singular point"));
  return Return::Ok({uv.value().u, uv.value().v,
                     (Dot(a, d) * cc - Dot(c, d) * ac) / determinant,
                     (Dot(c, d) * aa - Dot(a, d) * ac) / determinant});
}
// One part of both curves over the same parameter interval.
struct Part {
  std::array<Cubic, 3> curve;
  std::array<Cubic, 2> uv;
  double low, high;
  unsigned depth;
};
double Middle(I x) { return static_cast<double>(std::midpoint(x.low, x.high)); }
// A rectangle around a part in the parameter space, inside the domain. Returns
// nothing if the part leaves the domain.
std::optional<std::array<double, 4>> Box(const Part& part,
                                         const std::array<double, 4>& domain) {
  std::array<double, 4> box{};
  for (unsigned k = 0; k < 2; ++k) {
    const auto range = Range(part.uv[k]);
    const double low = domain[2 * k], high = domain[2 * k + 1],
                 size = high - low;
    if (range.low < low - 1e-14 * size || range.high > high + 1e-14 * size)
      return std::nullopt;
    box[2 * k] = std::max(low, static_cast<double>(range.low) - 1e-9 * size);
    box[2 * k + 1] =
        std::min(high, static_cast<double>(range.high) + 1e-9 * size);
  }
  return box;
}
std::array<double, 4> Domain(const NurbsSurfaceGeometry& s) {
  return {s.u.knots.front(), s.u.knots.back(), s.v.knots.front(),
          s.v.knots.back()};
}
// With D = S(q) - C, |D| <= |D(middle)| + half the length * max |D'|. Returns
// false if the bound does not hold even for short parts.
Result<bool> Certified(const NurbsSurfaceGeometry& complete, const Part& whole,
                       double allowance, uint64_t& checks) {
  using Return = Result<bool>;
  const auto domain = Domain(complete);
  const auto around = Box(whole, domain);
  if (!around) return Return::Ok(false);
  // Only the surroundings matter; large nets would dominate the work.
  auto near = RestrictNurbsSurface(complete, *around, checks);
  if (!near.ok()) return Return::Err(near.error());
  const GeometryPayload payload{std::move(near).value()};
  const auto& surface = std::get<NurbsSurfaceGeometry>(payload);
  std::vector<Part> pending{whole};
  while (!pending.empty()) {
    const auto part = pending.back();
    pending.pop_back();
    if (!b::Spend(checks, 64)) return Return::Err(Limit());
    const auto inside = Box(part, domain);
    if (!inside) return Return::Ok(false);
    auto box = *inside;
    for (unsigned k = 0; k < 2; ++k) {
      box[2 * k] = std::max(box[2 * k], (*around)[2 * k]);
      box[2 * k + 1] = std::min(box[2 * k + 1], (*around)[2 * k + 1]);
    }
    const auto bounds = EncloseNurbsSurface(surface, box, {}, checks);
    if (!bounds.ok()) return Return::Err(bounds.error());
    const auto length = b::Sub(b::Exact(part.high), b::Exact(part.low));
    const auto du = Slope(part.uv[0], length), dv = Slope(part.uv[1], length);
    b::Vector change{};
    for (unsigned k = 0; k < 3; ++k)
      change[k] = b::Sub(b::Add(b::Mul(bounds.value().u[k], du),
                                b::Mul(bounds.value().v[k], dv)),
                         Slope(part.curve[k], length));
    std::array<std::array<Cubic, 2>, 3> curve;
    for (unsigned k = 0; k < 3; ++k) curve[k] = Halves(part.curve[k]);
    const auto u = Halves(part.uv[0]), v = Halves(part.uv[1]);
    const auto middle = EvaluateSurface(
        payload, std::clamp(Middle(u[1][0]), (*around)[0], (*around)[1]),
        std::clamp(Middle(v[1][0]), (*around)[2], (*around)[3]));
    if (!middle.ok()) return Return::Err(middle.error());
    const auto& p = middle.value().position;
    const std::array<double, 3> point{p.x, p.y, p.z};
    b::Vector gap{};
    double size = 0;
    for (unsigned k = 0; k < 3; ++k) {
      gap[k] = b::Sub(b::Exact(point[k]), curve[k][1][0]);
      size = std::max(size, std::abs(point[k]));
    }
    // The evaluation of the middle point is not an interval computation.
    const auto rounding = 256 * std::numeric_limits<double>::epsilon() * size;
    const auto at_middle = b::Length(gap) + rounding;
    const auto distance = b::Add(
        b::Exact(at_middle),
        b::Mul(b::Mul(b::Exact(.5), length), b::Exact(b::Length(change))));
    if (b::Valid(distance) && distance.high <= allowance) continue;
    constexpr unsigned kMaxDepth = 14;
    if (at_middle > allowance || part.depth >= kMaxDepth)
      return Return::Ok(false);
    const double mid = std::midpoint(part.low, part.high);
    for (unsigned half : {0u, 1u}) {
      Part next{{},
                {u[half], v[half]},
                half ? mid : part.low,
                half ? part.high : mid,
                part.depth + 1};
      for (unsigned k = 0; k < 3; ++k) next.curve[k] = curve[k][half];
      pending.push_back(next);
    }
  }
  return Return::Ok(true);
}
}  // namespace

Result<NurbsCurveGeometry> FitSurfaceCurve(const NurbsSurfaceGeometry& surface,
                                           const NurbsCurveGeometry& curve,
                                           double allowance, uint64_t& checks) {
  using Return = Result<NurbsCurveGeometry>;
  const auto& axis = curve.axis;
  if (!std::isfinite(allowance) || allowance <= 0 || axis.degree != 3 ||
      curve.controls.rational || curve.controls.dimension != 3 ||
      axis.periodic || surface.u.periodic || surface.v.periodic ||
      surface.u.knots.size() < 2 || surface.v.knots.size() < 2)
    return Return::Err(
        Failure("Surface curves require a cubic polynomial spline on an open "
                "B-surface"));
  NurbsCurveGeometry out;
  out.axis.degree = 3;
  out.controls.dimension = 2;
  auto& values = out.controls.values;
  const auto evaluate = [&](double t) {
    return EvaluateCurve(GeometryPayload{curve}, t);
  };
  const auto start = evaluate(axis.knots.front());
  if (!start.ok()) return Return::Err(start.error());
  auto left = Locate(surface, start.value(), allowance, std::nullopt);
  if (!left.ok()) return Return::Err(left.error());
  values = {left.value().u, left.value().v};
  out.axis.knots = {axis.knots.front()};
  out.axis.multiplicities = {4};
  for (std::size_t i = 0; i + 1 < axis.knots.size(); ++i) {
    const auto span =
        RestrictNurbsWire(curve, axis.knots[i], axis.knots[i + 1], checks);
    if (!span.ok()) return Return::Err(span.error());
    const auto& net = span.value().controls.values;
    if (net.size() != 12)
      return Return::Err(Failure("Surface curve span is not cubic"));
    struct Piece {
      std::array<Cubic, 3> curve;
      double low, high;
      unsigned depth;
    };
    Piece first{{}, axis.knots[i], axis.knots[i + 1], 0};
    for (unsigned j = 0; j < 4; ++j)
      for (unsigned k = 0; k < 3; ++k)
        first.curve[k][j] = b::Exact(net[3 * j + k]);
    std::vector<Piece> pending{first};
    while (!pending.empty()) {
      const auto piece = pending.back();
      pending.pop_back();
      if (!b::Spend(checks, 256)) return Return::Err(Limit());
      const auto at = evaluate(piece.high);
      if (!at.ok()) return Return::Err(at.error());
      const auto right = Locate(surface, at.value(), allowance, left.value());
      if (!right.ok()) return Return::Err(right.error());
      const double h = (piece.high - piece.low) / 3;
      const auto &l = left.value(), &r = right.value();
      const std::array<std::array<double, 4>, 2> q{
          {{l.u, l.u + h * l.du, r.u - h * r.du, r.u},
           {l.v, l.v + h * l.dv, r.v - h * r.dv, r.v}}};
      Part part{piece.curve, {}, piece.low, piece.high, 0};
      for (unsigned k = 0; k < 2; ++k)
        for (unsigned j = 0; j < 4; ++j) part.uv[k][j] = b::Exact(q[k][j]);
      const auto certified = Certified(surface, part, allowance, checks);
      if (!certified.ok()) return Return::Err(certified.error());
      if (certified.value()) {
        for (unsigned j = 1; j < 4; ++j)
          values.insert(values.end(), {q[0][j], q[1][j]});
        out.axis.knots.push_back(piece.high);
        out.axis.multiplicities.push_back(3);
        left = right;
        continue;
      }
      const double mid = std::midpoint(piece.low, piece.high);
      constexpr unsigned kMaxDepth = 12;
      if (piece.depth >= kMaxDepth || mid == piece.low || mid == piece.high)
        return Return::Err(
            Failure("Edge does not follow its B-surface within the tolerance"));
      Piece near{{}, piece.low, mid, piece.depth + 1},
          far{{}, mid, piece.high, piece.depth + 1};
      for (unsigned k = 0; k < 3; ++k) {
        const auto halves = Halves(piece.curve[k]);
        near.curve[k] = halves[0];
        far.curve[k] = halves[1];
      }
      pending.push_back(far);
      pending.push_back(near);
    }
  }
  out.axis.multiplicities.back() = 4;
  out.axis.control_count = static_cast<uint32_t>(values.size() / 2);
  return Return::Ok(std::move(out));
}
}  // namespace openswstep::internal
