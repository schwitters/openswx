// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "nurbs_region.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>

#include "nurbs_wire.h"
#include "openparasolid/evaluate.h"
#include "simple_boundary.h"
#include "surface_curve.h"

namespace openswstep::internal {
namespace {
using namespace openparasolid;
namespace b = sweep_bounds;
using I = b::Interval;
ParseError Failure(const char* message) {
  return {ErrorCode::kUnsupportedFormat, 0, message};
}
ParseError Limit() {
  return {ErrorCode::kResourceLimit, 0,
          "Spline region certificate work budget exhausted"};
}
double Length(Vector3 a) { return std::hypot(a.x, a.y, a.z); }
I Hull(I a, I c) { return {std::min(a.low, c.low), std::max(a.high, c.high)}; }

// --- Edges as splines -------------------------------------------------------
struct Edge {
  NurbsCurveGeometry curve;
  bool reversed;
};
void Append(NurbsCurveGeometry& c, Vector3 p) {
  c.controls.values.insert(c.controls.values.end(), {p.x, p.y, p.z});
}
void Finish(NurbsCurveGeometry& c) {
  c.axis.degree = 3;
  c.axis.multiplicities.assign(c.axis.knots.size(), 3);
  c.axis.multiplicities.front() = c.axis.multiplicities.back() = 4;
  c.controls.dimension = 3;
  c.axis.control_count = static_cast<uint32_t>(c.controls.values.size() / 3);
}
// The cubic Hermite interpolant of a conic has at most the error r h^4 / 384
// with the largest radius r and the angle h of a span.
Result<Edge> SplineEdge(const PlanarCurve& c, double allowance,
                        uint64_t& checks) {
  using Return = Result<Edge>;
  if (!c.geometry || !std::isfinite(c.start) || !std::isfinite(c.end) ||
      c.start == c.end)
    return Return::Err(Failure("Spline region edge interval is invalid"));
  const double low = std::min(c.start, c.end), high = std::max(c.start, c.end);
  Edge out{{}, c.start > c.end};
  if (const auto* spline = std::get_if<NurbsCurveGeometry>(c.geometry)) {
    auto part = RestrictNurbsWire(*spline, low, high, checks);
    if (!part.ok()) return Return::Err(part.error());
    out.curve = std::move(part).value();
    return Return::Ok(std::move(out));
  }
  const auto* circle = std::get_if<CircleGeometry>(c.geometry);
  const auto* ellipse = std::get_if<EllipseGeometry>(c.geometry);
  unsigned count = 1;
  if (circle || ellipse) {
    const double radius = circle ? circle->radius : ellipse->major_radius,
                 angle = std::sqrt(std::sqrt(384 * allowance / radius));
    if (!(angle > 0) || !(high - low <= 2 * std::numbers::pi + 1e-12))
      return Return::Err(Failure("Spline region conic is invalid"));
    constexpr double kMaxSpans = 10000;
    const double spans = std::ceil((high - low) / std::min(angle, .5));
    if (spans > kMaxSpans) return Return::Err(Limit());
    count = static_cast<unsigned>(spans);
  } else if (!std::holds_alternative<LineGeometry>(*c.geometry)) {
    return Return::Err(Failure("Spline region edge basis is unsupported"));
  }
  if (!b::Spend(checks, 16 * uint64_t{count})) return Return::Err(Limit());
  for (unsigned i = 0; i <= count; ++i) {
    const double t = i == count
                         ? high
                         : std::lerp(low, high, static_cast<double>(i) / count);
    const auto at = EvaluateCurve(*c.geometry, t);
    if (!at.ok()) return Return::Err(at.error());
    const auto &p = at.value().position, &d = at.value().first_derivative;
    const double h = (high - low) / count / 3;
    if (i) Append(out.curve, {p.x - h * d.x, p.y - h * d.y, p.z - h * d.z});
    Append(out.curve, p);
    if (i < count)
      Append(out.curve, {p.x + h * d.x, p.y + h * d.y, p.z + h * d.z});
    out.curve.axis.knots.push_back(t);
  }
  Finish(out.curve);
  return Return::Ok(std::move(out));
}

// --- Volume -----------------------------------------------------------------
// One cubic piece in the parameter plane, in the direction of its loop.
using Cubic = std::array<std::array<double, 2>, 4>;
std::array<Cubic, 2> Halves(Cubic c) {
  std::array<Cubic, 2> out;
  for (unsigned level = 0; level < 4; ++level) {
    out[0][level] = c[0];
    out[1][3 - level] = c[3 - level];
    for (unsigned i = 0; i + level < 3; ++i)
      for (unsigned k = 0; k < 2; ++k)
        c[i][k] = std::midpoint(c[i][k], c[i + 1][k]);
  }
  return out;
}
// Encloses the integral of d = (S - origin) . (dS/du x dS/dv) over the region
// left of the loops. With F(u, v), the integral of d along U from the left side
// of the rectangle, it equals the boundary integral of F dv.
class Flux {
 public:
  static constexpr unsigned kCells = 32;
  static Result<Flux> Prepare(const NurbsSurfaceGeometry& surface,
                              const std::array<double, 4>& r, Vector3 origin,
                              uint64_t& checks) {
    using Return = Result<Flux>;
    Flux out;
    for (unsigned k = 0; k < 2; ++k) {
      const auto& knots = k ? surface.v.knots : surface.u.knots;
      for (unsigned i = 0; i <= kCells; ++i) {
        double at = i == kCells ? r[2 * k + 1]
                                : std::lerp(r[2 * k], r[2 * k + 1],
                                            static_cast<double>(i) / kCells);
        // Cuts just beside a knot would leave spans of almost no length.
        for (const double knot : knots)
          if (std::abs(at - knot) <= 1e-12 * (knots.back() - knots.front()))
            at = knot;
        out.lines_[k][i] = at;
      }
    }
    // Each strip has few spans left, so that its cells are cheap.
    for (unsigned i = 0; i < kCells; ++i) {
      const auto& u = out.lines_[0];
      const auto strip =
          RestrictNurbsSurface(surface, {u[i], u[i + 1], r[2], r[3]}, checks);
      if (!strip.ok()) return Return::Err(strip.error());
      for (unsigned j = 0; j < kCells; ++j) {
        const auto& v = out.lines_[1];
        const auto cell = EncloseNurbsSurface(
            strip.value(), {u[i], u[i + 1], v[j], v[j + 1]}, origin, checks);
        if (!cell.ok()) return Return::Err(cell.error());
        const auto& c = cell.value();
        out.density_[j][i] = b::Dot(c.position, b::Cross(c.u, c.v));
        if (i)
          out.before_[j][i] =
              b::Add(out.before_[j][i - 1],
                     b::Mul(out.density_[j][i - 1],
                            b::Sub(b::Exact(u[i]), b::Exact(u[i - 1]))));
      }
    }
    return Return::Ok(std::move(out));
  }
  bool Add(const Cubic& whole, uint64_t& checks) {
    const double cell_u = (lines_[0][kCells] - lines_[0][0]) / kCells,
                 cell_v = (lines_[1][kCells] - lines_[1][0]) / kCells;
    std::vector<std::pair<Cubic, unsigned>> pending{{whole, 0}};
    while (!pending.empty()) {
      const auto [c, depth] = pending.back();
      pending.pop_back();
      if (!b::Spend(checks, 32)) return false;
      std::array<I, 2> box{b::Exact(c[0][0]), b::Exact(c[0][1])};
      long double path = 0;  // bound of the total variation of v
      for (unsigned i = 1; i < 4; ++i) {
        for (unsigned k = 0; k < 2; ++k)
          box[k] = Hull(box[k], b::Exact(c[i][k]));
        path += std::abs(static_cast<long double>(c[i][1]) - c[i - 1][1]);
      }
      constexpr unsigned kMaxDepth = 12;
      if (depth < kMaxDepth && (box[0].high - box[0].low > cell_u / 2 ||
                                box[1].high - box[1].low > cell_v / 2)) {
        const auto halves = Halves(c);
        pending.push_back({halves[0], depth + 1});
        pending.push_back({halves[1], depth + 1});
        continue;
      }
      const auto f = Potential(box);
      const auto middle = std::midpoint(f.low, f.high),
                 error = (f.high - f.low) / 2 * path * (1 + 1e-12L);
      sum_ = b::Add(sum_,
                    b::Add(b::Mul(b::Exact(middle),
                                  b::Sub(b::Exact(c[3][1]), b::Exact(c[0][1]))),
                           b::Enclose(-error, error)));
    }
    return true;
  }
  I sum() const { return sum_; }

 private:
  // Bounds of F over a box.
  I Potential(const std::array<I, 2>& box) const {
    const auto cells = [&](unsigned k) {
      std::array<unsigned, 2> out{0, kCells - 1};
      while (out[0] < out[1] && lines_[k][out[0] + 1] < box[k].low) ++out[0];
      while (out[1] > out[0] && lines_[k][out[1]] > box[k].high) --out[1];
      return out;
    };
    const auto u = cells(0), v = cells(1);
    I out{b::kInfinity, -b::kInfinity};
    for (unsigned j = v[0]; j <= v[1]; ++j)
      for (unsigned i = u[0]; i <= u[1]; ++i) {
        const auto left = b::Exact(lines_[0][i]);
        const I to{
            std::clamp<long double>(box[0].low, lines_[0][i], lines_[0][i + 1]),
            std::clamp<long double>(box[0].high, lines_[0][i],
                                    lines_[0][i + 1])};
        out = Hull(out, b::Add(before_[j][i],
                               b::Mul(density_[j][i], b::Sub(to, left))));
      }
    return out;
  }
  std::array<std::array<double, kCells + 1>, 2> lines_{};
  std::array<std::array<I, kCells>, kCells> density_{}, before_{};
  I sum_{};
};
}  // namespace

Result<NurbsRegion> ValidateNurbsRegion(
    std::span<const std::vector<PlanarCurve>> loops,
    const NurbsSurfaceGeometry& source, bool natural_sense,
    Vector3 volume_origin, double tolerance, uint64_t& checks) {
  using Return = Result<NurbsRegion>;
  auto prepared = PrepareNurbsSurface(source, tolerance);
  if (!prepared.ok()) return Return::Err(prepared.error());
  auto surface = std::move(prepared).value();
  // The loops must close without crossing a seam.
  surface.u.periodic = surface.v.periodic = false;
  surface.u.closed = surface.v.closed = false;
  const double conic = tolerance / 64;
  struct Curve {
    NurbsCurveGeometry uv;
    bool reversed;
  };
  std::vector<std::vector<Curve>> curves;
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  std::array<double, 4> r{kInfinity, -kInfinity, kInfinity, -kInfinity};
  for (const auto& loop : loops) {
    if (loop.empty())
      return Return::Err(Failure("Spline region loop is empty"));
    curves.emplace_back();
    for (const auto& c : loop) {
      const auto edge = SplineEdge(c, conic, checks);
      if (!edge.ok()) return Return::Err(edge.error());
      auto uv = FitSurfaceCurve(surface, edge.value().curve,
                                tolerance / 4 - conic, checks);
      if (!uv.ok()) return Return::Err(uv.error());
      const auto& values = uv.value().controls.values;
      for (std::size_t i = 0; i < values.size(); ++i) {
        const unsigned k = i % 2 ? 2 : 0;
        r[k] = std::min(r[k], values[i]);
        r[k + 1] = std::max(r[k + 1], values[i]);
      }
      curves.back().push_back({std::move(uv).value(), edge.value().reversed});
    }
  }
  // Edges that meet in a collapsed side have different parameters there. The
  // side itself connects them.
  if (const auto side = CollapsedSide(surface, tolerance)) {
    const auto& u = surface.u.knots;
    const auto& v = surface.v.knots;
    const GeometryPayload payload{surface};
    const auto apex = EvaluateSurface(
        payload, *side == 1 || *side == 2 ? u.back() : u.front(),
        *side == 2 || *side == 3 ? v.back() : v.front());
    if (!apex.ok()) return Return::Err(apex.error());
    const auto reaches = [&](const std::array<double, 2>& uv) {
      const auto at = EvaluateSurface(payload, uv[0], uv[1]);
      if (!at.ok()) return false;
      const auto &p = at.value().position, &q = apex.value().position;
      return std::hypot(p.x - q.x, p.y - q.y, p.z - q.z) <= tolerance;
    };
    const auto end = [](const Curve& c, bool last) {
      const auto& values = c.uv.controls.values;
      return last != c.reversed
                 ? std::array<double, 2>{values[values.size() - 2],
                                         values[values.size() - 1]}
                 : std::array<double, 2>{values[0], values[1]};
    };
    for (auto& loop : curves)
      for (std::size_t i = 0; i < loop.size(); ++i) {
        const auto a = end(loop[i], true),
                   c = end(loop[(i + 1) % loop.size()], false);
        if (a == c || !reaches(a) || !reaches(c)) continue;
        Curve line{{}, false};
        line.uv.axis.degree = 3;
        line.uv.axis.control_count = 4;
        line.uv.axis.knots = {0, 1};
        line.uv.axis.multiplicities = {4, 4};
        line.uv.controls.dimension = 2;
        for (const double t : {0., 1. / 3, 2. / 3, 1.})
          for (unsigned k = 0; k < 2; ++k)
            line.uv.controls.values.push_back(std::lerp(a[k], c[k], t));
        ++i;
        loop.insert(loop.begin() + static_cast<std::ptrdiff_t>(i),
                    std::move(line));
      }
  }
  const std::array<double, 4> domain{
      surface.u.knots.front(), surface.u.knots.back(), surface.v.knots.front(),
      surface.v.knots.back()};
  if (curves.empty() || !(r[0] < r[1]) || !(r[2] < r[3]))
    return Return::Err(Failure("Spline region has no extent"));
  for (unsigned k = 0; k < 4; k += 2) {
    const double margin = 1e-6 * (r[k + 1] - r[k]);
    r[k] = std::max(domain[k], r[k] - margin);
    r[k + 1] = std::min(domain[k + 1], r[k + 1] + margin);
  }
  // The parameter plane with lengths similar to those on the surface.
  const auto center =
      EvaluateSurface(GeometryPayload{surface}, std::midpoint(r[0], r[1]),
                      std::midpoint(r[2], r[3]));
  if (!center.ok()) return Return::Err(center.error());
  const std::array<double, 2> scale{Length(center.value().u_derivative),
                                    Length(center.value().v_derivative)};
  if (!(scale[0] > 0) || !(scale[1] > 0))
    return Return::Err(Failure("Spline region is singular"));
  std::vector<std::vector<GeometryPayload>> plane;
  std::vector<std::vector<PlanarCurve>> boundary;
  for (const auto& loop : curves) {
    auto& lifted = plane.emplace_back();
    for (const auto& c : loop) {
      auto curve = c.uv;
      curve.controls.dimension = 3;
      curve.controls.values.clear();
      for (std::size_t i = 0; i < c.uv.controls.values.size(); i += 2)
        Append(curve, {scale[0] * (c.uv.controls.values[i] - r[0]),
                       scale[1] * (c.uv.controls.values[i + 1] - r[2]), 0});
      lifted.emplace_back(std::move(curve));
    }
    auto& directed = boundary.emplace_back();
    for (std::size_t i = 0; i < loop.size(); ++i) {
      const auto& knots = loop[i].uv.axis.knots;
      directed.push_back({&lifted[i],
                          loop[i].reversed ? knots.back() : knots.front(),
                          loop[i].reversed ? knots.front() : knots.back()});
    }
  }
  const PlaneGeometry uv_plane{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};
  const auto region = ValidateSimplePlanarRegion(
      boundary, uv_plane, natural_sense, 4 * tolerance, checks);
  if (!region.ok()) return Return::Err(region.error());
  const auto regular =
      CertifyRegularNurbsSurface(surface, r, tolerance, checks);
  if (!regular.ok()) return Return::Err(regular.error());
  auto flux = Flux::Prepare(surface, r, volume_origin, checks);
  if (!flux.ok()) return Return::Err(flux.error());
  auto integral = std::move(flux).value();
  for (const auto& loop : curves) {
    std::vector<Cubic> pieces;
    for (const auto& c : loop) {
      const auto& v = c.uv.controls.values;
      const std::size_t spans = c.uv.axis.knots.size() - 1;
      for (std::size_t i = 0; i < spans; ++i) {
        const auto first = 3 * (c.reversed ? spans - 1 - i : i);
        Cubic piece;
        for (std::size_t k = 0; k < 4; ++k) {
          const auto at = first + (c.reversed ? 3 - k : k);
          piece[k] = {v[2 * at], v[2 * at + 1]};
        }
        pieces.push_back(piece);
      }
    }
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      // Straight connections close the gaps between the edges.
      const auto &a = pieces[i][3], &c = pieces[(i + 1) % pieces.size()][0];
      if (!integral.Add(pieces[i], checks) ||
          !integral.Add({a, a, c, c}, checks))
        return Return::Err(Limit());
    }
  }
  if (!b::Valid(integral.sum()))
    return Return::Err(Failure("Spline region volume is unrepresentable"));
  // The region lies to the right of its loops if the face is reversed.
  NurbsRegion out{{std::move(surface),
                   b::Mul(integral.sum(), b::Exact(natural_sense ? 2 : -2))},
                  region.value().outer_loop};
  return Return::Ok(std::move(out));
}
}  // namespace openswstep::internal
