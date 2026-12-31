// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "nurbs_region.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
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
  static Result<Flux> Prepare(const NurbsSurfaceGeometry& surface,
                              const std::array<double, 4>& r, Vector3 origin,
                              const std::array<unsigned, 2>& cells,
                              uint64_t& checks) {
    using Return = Result<Flux>;
    Flux out;
    out.cells_ = cells;
    out.density_.assign(cells[1], std::vector<I>(cells[0]));
    out.before_ = out.density_;
    for (unsigned k = 0; k < 2; ++k) {
      const auto& knots = k ? surface.v.knots : surface.u.knots;
      for (unsigned i = 0; i <= cells[k]; ++i) {
        double at = i == cells[k]
                        ? r[2 * k + 1]
                        : std::lerp(r[2 * k], r[2 * k + 1],
                                    static_cast<double>(i) / cells[k]);
        // Cuts just beside a knot would leave spans of almost no length.
        for (const double knot : knots)
          if (std::abs(at - knot) <= 1e-12 * (knots.back() - knots.front()))
            at = knot;
        out.lines_[k].push_back(at);
      }
    }
    // Each strip has few spans left, so that its cells are cheap.
    for (unsigned i = 0; i < cells[0]; ++i) {
      const auto& u = out.lines_[0];
      const auto strip =
          RestrictNurbsSurface(surface, {u[i], u[i + 1], r[2], r[3]}, checks);
      if (!strip.ok()) return Return::Err(strip.error());
      for (unsigned j = 0; j < cells[1]; ++j) {
        const auto& v = out.lines_[1];
        const auto cell = EncloseVolumeDensity(
            strip.value(), {u[i], u[i + 1], v[j], v[j + 1]}, origin, checks);
        if (!cell.ok()) return Return::Err(cell.error());
        out.density_[j][i] = cell.value();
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
    const double cell_u = (lines_[0].back() - lines_[0].front()) / cells_[0],
                 cell_v = (lines_[1].back() - lines_[1].front()) / cells_[1];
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
  // Adds an edge that follows a line along V, with much closer bounds than
  // those of its pieces. The surface and the origin are those of Prepare().
  // @return Whether it is such an edge.
  Result<bool> AddLine(std::span<const Cubic> pieces,
                       const NurbsSurfaceGeometry& surface, Vector3 origin,
                       uint64_t& checks) {
    using Return = Result<bool>;
    // The deviation from the line, as a part of a cell.
    constexpr double kNarrow = 1. / 256;
    if (pieces.empty()) return Return::Ok(false);
    std::array<I, 2> box{b::Exact(pieces[0][0][0]), b::Exact(pieces[0][0][1])};
    long double path = 0;  // bound of the total variation of v
    for (const auto& c : pieces)
      for (unsigned i = 0; i < 4; ++i) {
        for (unsigned k = 0; k < 2; ++k)
          box[k] = Hull(box[k], b::Exact(c[i][k]));
        if (i)
          path += std::abs(static_cast<long double>(c[i][1]) - c[i - 1][1]);
      }
    const double cell_u = (lines_[0].back() - lines_[0].front()) / cells_[0];
    const auto width = box[0].high - box[0].low;
    if (!(width <= kNarrow * cell_u)) return Return::Ok(false);
    const double from = pieces.front()[0][1], to = pieces.back()[3][1],
                 left = lines_[0].front(),
                 at = static_cast<double>(
                     std::midpoint(box[0].low, box[0].high));
    // Moving the edge to the line changes F by the density times the distance.
    long double density = 0;
    const auto rows = Cells(1, box[1]), columns = Cells(0, box[0]);
    for (unsigned j = rows[0]; j <= rows[1]; ++j)
      for (unsigned i = columns[0]; i <= columns[1]; ++i)
        density = std::max({density, std::abs(density_[j][i].low),
                            std::abs(density_[j][i].high)});
    const auto error = density * width * path * (1 + 1e-12L);
    sum_ = b::Add(sum_, b::Enclose(-error, error));
    if (from == to || at <= left) return Return::Ok(true);
    const auto flux = IntegrateVolumeDensity(
        surface, {left, at, std::min(from, to), std::max(from, to)}, origin,
        checks);
    if (!flux.ok()) return Return::Err(flux.error());
    sum_ = from < to ? b::Add(sum_, flux.value()) : b::Sub(sum_, flux.value());
    return Return::Ok(true);
  }
  I sum() const { return sum_; }

 private:
  // The first and the last cell that an interval reaches.
  std::array<unsigned, 2> Cells(unsigned k, const I& range) const {
    std::array<unsigned, 2> out{0, cells_[k] - 1};
    while (out[0] < out[1] && lines_[k][out[0] + 1] < range.low) ++out[0];
    while (out[1] > out[0] && lines_[k][out[1]] > range.high) --out[1];
    return out;
  }
  // Bounds of F over a box.
  I Potential(const std::array<I, 2>& box) const {
    const auto u = Cells(0, box[0]), v = Cells(1, box[1]);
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
  std::array<unsigned, 2> cells_{};
  std::array<std::vector<double>, 2> lines_;
  std::vector<std::vector<I>> density_, before_;
  I sum_{};
};
struct Curve {
  NurbsCurveGeometry uv;
  bool reversed;
};
// The first or last point of a curve in the direction of its loop.
std::array<double, 2> End(const Curve& c, bool last) {
  const auto& values = c.uv.controls.values;
  return last != c.reversed ? std::array<double, 2>{values[values.size() - 2],
                                                    values[values.size() - 1]}
                            : std::array<double, 2>{values[0], values[1]};
}
Curve Straight(const std::array<double, 2>& a, const std::array<double, 2>& c) {
  Curve line{{}, false};
  line.uv.axis.degree = 3;
  line.uv.axis.control_count = 4;
  line.uv.axis.knots = {0, 1};
  line.uv.axis.multiplicities = {4, 4};
  line.uv.controls.dimension = 2;
  for (const double t : {0., 1. / 3, 2. / 3, 1.})
    for (unsigned k = 0; k < 2; ++k)
      line.uv.controls.values.push_back(std::lerp(a[k], c[k], t));
  return line;
}
// With `band`, the surface is one turn of a closed one, and the first two loops
// run from one of its U sides to the other.
Result<NurbsRegion> Validate(std::span<const std::vector<PlanarCurve>> loops,
                             NurbsSurfaceGeometry surface, bool natural_sense,
                             Vector3 volume_origin, double tolerance, bool band,
                             uint64_t& checks, unsigned refinement,
                             ProvenSurfaces* proven, bool coils = false) {
  using Return = Result<NurbsRegion>;
  const double conic = tolerance / 64;
  std::vector<std::vector<Curve>> curves;
  bool accurate = true;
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
                                tolerance / 4 - conic, checks, band);
      // Tolerant edges can lie farther beside the surface, as on other
      // surfaces. Two of them still use up only half of the distance demanded
      // below.
      if (!uv.ok() && checks >= 8) {
        accurate = false;
        uv = FitSurfaceCurve(surface, edge.value().curve, tolerance - conic,
                             checks, band);
      }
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
  if (band) {
    // The ends of the loops lie on opposite sides of the cut.
    auto& first = curves[0];
    auto& second = curves[1];
    const auto there = Straight(End(first.back(), true),
                                End(second.front(), false)),
               back = Straight(End(second.back(), true),
                               End(first.front(), false));
    first.push_back(there);
    first.insert(first.end(), second.begin(), second.end());
    first.push_back(back);
    curves.erase(curves.begin() + 1);
  }
  // Edges that meet in a collapsed side have different parameters there. The
  // side itself connects them.
  if (const auto side =
          band ? std::nullopt : CollapsedSide(surface, tolerance)) {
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
    for (auto& loop : curves)
      for (std::size_t i = 0; i < loop.size(); ++i) {
        const auto a = End(loop[i], true),
                   c = End(loop[(i + 1) % loop.size()], false);
        if (a == c || !reaches(a) || !reaches(c)) continue;
        ++i;
        loop.insert(loop.begin() + static_cast<std::ptrdiff_t>(i),
                    Straight(a, c));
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
  auto region = ValidateSimplePlanarRegion(boundary, uv_plane, natural_sense,
                                           4 * tolerance, checks);
  // Edges that almost touch at a sharp corner. Accurate ones also only use up
  // half of this distance.
  if (!region.ok() && accurate &&
      region.error().code == ErrorCode::kUnsupportedFormat) {
    auto close = ValidateSimplePlanarRegion(boundary, uv_plane, natural_sense,
                                            tolerance, checks);
    if (close.ok() || close.error().code == ErrorCode::kResourceLimit)
      region = std::move(close);
  }
  if (!region.ok()) return Return::Err(region.error());
  const bool known = proven && proven->Contains(surface, r, tolerance, band);
  auto regular =
      known ? Result<bool>::Ok(true)
            : CertifyRegularNurbsSurface(surface, r, tolerance, checks, band);
  // Not for coils, which also need another grid below.
  if (proven && !known && regular.ok())
    proven->Add(surface, r, tolerance, band);
  const bool coiled = !regular.ok() && coils &&
                      regular.error().code != ErrorCode::kResourceLimit;
  if (coiled)
    regular =
        CertifyRegularNurbsSurface(surface, r, tolerance, checks, band, true);
  if (!regular.ok()) return Return::Err(regular.error());
  // Bands and coils can have several turns along V.
  constexpr unsigned kCells = 32, kCoarseCells = 8, kMostCells = 256;
  const auto rows = static_cast<unsigned>(surface.v.knots.size() - 1);
  const unsigned along_v =
      band || coiled ? std::clamp(4 * rows, kCells, kMostCells) : kCells;
  const std::array<unsigned, 2> cells =
      refinement ? std::array{kCells * refinement, along_v * refinement}
                 : std::array{kCoarseCells, along_v / (kCells / kCoarseCells)};
  auto flux = Flux::Prepare(surface, r, volume_origin, cells, checks);
  if (!flux.ok()) return Return::Err(flux.error());
  auto integral = std::move(flux).value();
  for (const auto& loop : curves) {
    std::vector<Cubic> pieces;
    std::vector<std::size_t> edges;  // where each edge begins
    for (const auto& c : loop) {
      edges.push_back(pieces.size());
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
    edges.push_back(pieces.size());
    for (std::size_t e = 0; e + 1 < edges.size(); ++e) {
      const auto edge = std::span<const Cubic>(pieces).subspan(
          edges[e], edges[e + 1] - edges[e]);
      // The bounds of the first attempt suffice for most bodies.
      const auto line =
          refinement ? integral.AddLine(edge, surface, volume_origin, checks)
                     : Result<bool>::Ok(false);
      if (!line.ok()) return Return::Err(line.error());
      if (line.value()) continue;
      for (const auto& piece : edge)
        if (!integral.Add(piece, checks)) return Return::Err(Limit());
    }
    for (std::size_t i = 0; i < pieces.size(); ++i) {
      // Straight connections close the gaps between the pieces.
      const auto &a = pieces[i][3], &c = pieces[(i + 1) % pieces.size()][0];
      if (!integral.Add({a, a, c, c}, checks)) return Return::Err(Limit());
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
// --- Bands ------------------------------------------------------------------
NurbsSurfaceGeometry Transposed(const NurbsSurfaceGeometry& s) {
  auto out = s;
  std::swap(out.u, out.v);
  const std::size_t rows = s.u.control_count, columns = s.v.control_count,
                    dimension = s.controls.dimension;
  for (std::size_t i = 0; i < rows; ++i)
    for (std::size_t j = 0; j < columns; ++j)
      std::copy_n(
          s.controls.values.begin() +
              static_cast<std::ptrdiff_t>((i * columns + j) * dimension),
          dimension,
          out.controls.values.begin() +
              static_cast<std::ptrdiff_t>((j * rows + i) * dimension));
  return out;
}
// Whether both U sides are the same curve with the same weights.
bool ClosedU(const NurbsSurfaceGeometry& s, double allowance) {
  const std::size_t row = std::size_t{s.v.control_count} * s.controls.dimension,
                    last = (s.u.control_count - 1) * row;
  for (std::size_t j = 0; j < row; j += s.controls.dimension) {
    const auto *p = &s.controls.values[j], *q = &s.controls.values[last + j];
    const double w = s.controls.rational ? p[3] : 1,
                 x = s.controls.rational ? q[3] : 1;
    if (std::abs(w - x) > 1e-12 * w ||
        !(Length({p[0] / w - q[0] / x, p[1] / w - q[1] / x,
                  p[2] / w - q[2] / x}) <= allowance))
      return false;
  }
  return true;
}
// Three turns of a surface that is closed in U, so that every loop around it
// has continuous parameters if it starts in the second one.
NurbsSurfaceGeometry ThreeTurns(const NurbsSurfaceGeometry& s) {
  auto out = s;
  const std::size_t row = std::size_t{s.v.control_count} * s.controls.dimension;
  const double period = s.u.knots.back() - s.u.knots.front();
  for (unsigned turn = 1; turn < 3; ++turn) {
    out.u.multiplicities.back() = static_cast<uint16_t>(s.u.degree);
    for (std::size_t i = 1; i < s.u.knots.size(); ++i) {
      out.u.knots.push_back(s.u.knots[i] + turn * period);
      out.u.multiplicities.push_back(s.u.multiplicities[i]);
    }
    out.controls.values.insert(
        out.controls.values.end(),
        s.controls.values.begin() + static_cast<std::ptrdiff_t>(row),
        s.controls.values.end());
    out.u.control_count += s.u.control_count - 1;
  }
  return out;
}
// One edge of a loop with sampled parameters U on three turns of the surface.
struct Track {
  PlanarCurve curve;
  std::vector<std::array<double, 2>> samples;  // curve parameter and U
  SurfaceParameterSeed end;
};
// A closed surface that is repeated three times along U.
struct TurnsOfSurface {
  const GeometryPayload& surface;
  double begin, period, tolerance;

  Result<SurfaceParameters> Locate(const PlanarCurve& c, double t,
                                   std::optional<SurfaceParameterSeed> seed,
                                   uint64_t& checks) const {
    using Located = Result<SurfaceParameters>;
    if (!b::Spend(checks, 4096)) return Located::Err(Limit());
    const auto at = EvaluateCurve(*c.geometry, t);
    if (!at.ok()) return Located::Err(at.error());
    // An exact foot point keeps the cut exact. Edges beside the surface need
    // the coarse limit.
    auto found = Located::Err(Failure("Spline band edge leaves the surface"));
    for (const double limit : {tolerance / 1024, tolerance}) {
      found = seed ? InvertSurface(surface, at.value().position, limit, *seed)
                   : InvertSurface(surface, at.value().position, limit);
      if (found.ok()) break;
    }
    return found;
  }
  // The same point of the surface in the turn that is next to another one.
  double Beside(double u, double other) const {
    return other + std::remainder(u - other, period);
  }
  // Follows a loop from the second turn on.
  Result<std::vector<Track>> Follow(std::span<const PlanarCurve> loop,
                                    uint64_t& checks) const {
    using Return = Result<std::vector<Track>>;
    std::vector<Track> out;
    std::optional<SurfaceParameterSeed> seed;
    for (const auto& c : loop) {
      if (!c.geometry || !std::isfinite(c.start) || !std::isfinite(c.end) ||
          c.start == c.end)
        return Return::Err(Failure("Spline band edge interval is invalid"));
      auto& track = out.emplace_back(Track{c, {}, {}});
      constexpr unsigned kSamples = 32;
      for (unsigned i = 0; i <= kSamples; ++i) {
        const double t =
            i == kSamples
                ? c.end
                : std::lerp(c.start, c.end, static_cast<double>(i) / kSamples);
        auto at = Locate(c, t, seed, checks);
        if (!at.ok()) return Return::Err(at.error());
        double u = at.value().u;
        if (!seed) {
          const double turn = (u - begin) / period;
          u = begin + period * (1 + turn - std::floor(turn));
        } else {
          u = Beside(u, seed->u);
          if (!(std::abs(u - seed->u) < period / 4))
            return Return::Err(
                Failure("Spline band edge jumps around the surface"));
        }
        seed = SurfaceParameterSeed{std::clamp(u, begin, begin + 3 * period),
                                    at.value().v};
        track.samples.push_back({t, u});
      }
      track.end = *seed;
    }
    return Return::Ok(std::move(out));
  }
};
// Fitted surfaces can run back for a moment where two spans meet. Exchanging
// the two lines of control points around such a place lets the surface run
// forward. No point of it moves farther than the lines are apart, which is at
// most `limit`.
bool Unfold(NurbsSurfaceGeometry& s, bool along_u, double limit) {
  if (s.controls.rational) return false;
  const std::size_t rows = s.u.control_count, columns = s.v.control_count,
                    count = along_u ? rows : columns,
                    across = along_u ? columns : rows;
  const auto at = [&](std::size_t line, std::size_t i) {
    return s.controls.values.data() +
           3 * (along_u ? line * columns + i : i * columns + line);
  };
  const auto leg = [&](std::size_t line, std::size_t i) {
    const double *a = at(line, i), *c = at(line + 1, i);
    return Vector3{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
  };
  const auto dot = [](Vector3 a, Vector3 c) {
    return a.x * c.x + a.y * c.y + a.z * c.z;
  };
  bool changed = false;
  for (std::size_t line = 1; line + 2 < count; ++line) {
    bool back = true;
    for (std::size_t i = 0; i < across && back; ++i) {
      const auto d = leg(line, i);
      back = Length(d) <= limit && dot(d, leg(line - 1, i)) < 0 &&
             dot(d, leg(line + 1, i)) < 0;
    }
    if (!back) continue;
    for (std::size_t i = 0; i < across; ++i)
      std::swap_ranges(at(line, i), at(line, i) + 3, at(line + 1, i));
    changed = true;
    ++line;  // Every line moves only once.
  }
  return changed;
}
}  // namespace

Result<NurbsRegion> ValidateNurbsRegion(
    std::span<const std::vector<PlanarCurve>> loops,
    const NurbsSurfaceGeometry& source, bool natural_sense,
    Vector3 volume_origin, double tolerance, uint64_t& checks,
    unsigned refinement, ProvenSurfaces* proven) {
  auto surface = PrepareNurbsSurface(source, tolerance);
  if (!surface.ok()) return Result<NurbsRegion>::Err(surface.error());
  // The loops must close without crossing a seam.
  auto open = std::move(surface).value();
  open.u.periodic = open.v.periodic = false;
  open.u.closed = open.v.closed = false;
  auto smooth = open;
  const bool u = Unfold(smooth, true, tolerance / 4),
             v = Unfold(smooth, false, tolerance / 4);
  // A surface that turns back is not searched thoroughly: without the turns it
  // is better, even if it could be proven as it is.
  auto region =
      Validate(loops, std::move(open), natural_sense, volume_origin, tolerance,
               false, checks, refinement, proven, !u && !v);
  if (region.ok() || region.error().code == ErrorCode::kResourceLimit ||
      (!u && !v))
    return region;
  auto unfolded =
      Validate(loops, std::move(smooth), natural_sense, volume_origin,
               tolerance, false, checks, refinement, proven, true);
  return unfolded.ok() ? std::move(unfolded) : std::move(region);
}
Result<NurbsSurfaceGeometry> MoveNurbsSeam(
    std::span<const std::vector<PlanarCurve>> loops,
    const NurbsSurfaceGeometry& source, double tolerance, uint64_t& checks) {
  using Return = Result<NurbsSurfaceGeometry>;
  auto prepared = PrepareNurbsSurface(source, tolerance);
  if (!prepared.ok()) return prepared;
  auto surface = std::move(prepared).value();
  surface.u.periodic = surface.v.periodic = false;
  surface.u.closed = surface.v.closed = false;
  const bool transposed = !ClosedU(surface, tolerance / 1024);
  const auto closed = transposed ? Transposed(surface) : surface;
  if (transposed && !ClosedU(closed, tolerance / 1024))
    return Return::Err(Failure("Only closed spline surfaces have a seam"));
  const auto turns = ThreeTurns(closed);
  const GeometryPayload payload{turns};
  const double begin = closed.u.knots.front(),
               period = closed.u.knots.back() - begin;
  const TurnsOfSurface turns_of{payload, begin, period, tolerance};
  std::optional<std::array<double, 2>> range;
  for (const auto& loop : loops) {
    const auto tracks = turns_of.Follow(loop, checks);
    if (!tracks.ok()) return Return::Err(tracks.error());
    if (tracks.value().empty())
      return Return::Err(Failure("Spline surface loop has no edges"));
    const double first = tracks.value().front().samples.front()[1];
    if (!(std::abs(tracks.value().back().samples.back()[1] - first) <
          1e-3 * period))
      return Return::Err(Failure("Spline surface loop winds around its seam"));
    double low = first, high = first;
    for (const auto& track : tracks.value())
      for (const auto& sample : track.samples) {
        low = std::min(low, sample[1]);
        high = std::max(high, sample[1]);
      }
    if (!range) {
      range = {low, high};
      continue;
    }
    // Loops start in the same turn, but can belong to its copy.
    const double middle = std::midpoint(low, high),
                 shift = turns_of.Beside(
                             middle, std::midpoint((*range)[0], (*range)[1])) -
                         middle;
    range = {std::min((*range)[0], low + shift),
             std::max((*range)[1], high + shift)};
  }
  if (!range) return Return::Err(Failure("Spline surface has no loops"));
  auto [low, high] = *range;
  const double gap = period - (high - low);
  if (!(gap > period / 64))
    return Return::Err(
        Failure("Spline surface has no place for its seam beside the face"));
  // Leaves a part of the gap out, so that the result is an open surface.
  low -= gap / 4;
  high += gap / 4;
  const double shift = low < begin                 ? period
                       : high > begin + 3 * period ? -period
                                                   : 0;
  auto part =
      RestrictNurbsSurface(turns,
                           {low + shift, high + shift, closed.v.knots.front(),
                            closed.v.knots.back()},
                           checks);
  if (!part.ok() || !transposed) return part;
  return Return::Ok(Transposed(part.value()));
}
namespace {
// Adds a straight piece at an end of U. The homogeneous controls continue
// linearly, which only changes the speed along the straight lines.
std::optional<NurbsSurfaceGeometry> StraightEnd(
    const NurbsSurfaceGeometry& source, bool high, double length) {
  constexpr double kMinWeight = .1;  // of the weight at the end
  auto out = source;
  const std::size_t dimension = source.controls.dimension,
                    row = dimension * source.v.control_count,
                    degree = source.u.degree, count = source.u.control_count;
  const auto& values = source.controls.values;
  auto& knots = out.u.knots;
  auto& multiplicities = out.u.multiplicities;
  const std::size_t end = high ? (count - 1) * row : 0,
                    next = high ? end - row : row;
  const double span =
      high ? knots.back() - knots[knots.size() - 2] : knots[1] - knots[0];
  std::vector<double> added;
  for (std::size_t i = 1; i <= degree; ++i)
    for (std::size_t k = 0; k < row; ++k) {
      const double value =
          values[end + k] + static_cast<double>(i) * length / span *
                                (values[end + k] - values[next + k]);
      if (source.controls.rational && k % dimension == dimension - 1 &&
          !(value > kMinWeight * values[end + k]))
        return std::nullopt;
      added.push_back(value);
    }
  auto& controls = out.controls.values;
  if (high) {
    controls.insert(controls.end(), added.begin(), added.end());
    multiplicities.back() = static_cast<uint16_t>(degree);
    multiplicities.push_back(static_cast<uint16_t>(degree + 1));
    knots.push_back(knots.back() + length);
  } else {
    std::vector<double> rows;
    for (std::size_t i = degree; i > 0; --i)
      rows.insert(rows.end(), added.begin() + (i - 1) * row,
                  added.begin() + i * row);
    controls.insert(controls.begin(), rows.begin(), rows.end());
    multiplicities.front() = static_cast<uint16_t>(degree);
    multiplicities.insert(multiplicities.begin(),
                          static_cast<uint16_t>(degree + 1));
    knots.insert(knots.begin(), knots.front() - length);
  }
  out.u.control_count += source.u.degree;
  return out;
}
// Adds straight pieces of the given lengths, zero for none, at the ends of U
// and V: the low and the high end of each.
std::optional<NurbsSurfaceGeometry> StraightEnds(
    const NurbsSurfaceGeometry& source, const std::array<double, 4>& lengths) {
  std::optional<NurbsSurfaceGeometry> out = source;
  for (unsigned side = 0; side < 4 && out; ++side) {
    if (!(lengths[side] > 0)) continue;
    const bool high = side % 2;
    out = side < 2 ? StraightEnd(*out, high, lengths[side])
                   : StraightEnd(Transposed(*out), high, lengths[side]);
    if (out && side >= 2) out = Transposed(*out);
  }
  return out;
}
}  // namespace
Result<NurbsSurfaceGeometry> ExtendNurbsSurface(
    std::span<const std::vector<PlanarCurve>> loops,
    const NurbsSurfaceGeometry& source, double tolerance, uint64_t& checks) {
  using Return = Result<NurbsSurfaceGeometry>;
  const auto prepared = PrepareNurbsSurface(source, tolerance);
  if (!prepared.ok()) return prepared;
  const auto& surface = prepared.value();
  const auto locate = [&](const GeometryPayload& on, Vector3 point) {
    const auto exact = InvertSurface(on, point, tolerance / 1024);
    return exact.ok() ? exact : InvertSurface(on, point, tolerance);
  };
  constexpr unsigned kSamples = 64;
  std::vector<Vector3> outside;
  const GeometryPayload original{surface};
  for (const auto& loop : loops)
    for (const auto& c : loop) {
      if (!c.geometry)
        return Return::Err(Failure("Spline surface edge has no curve"));
      for (unsigned i = 0; i <= kSamples; ++i) {
        if (!b::Spend(checks, 4096)) return Return::Err(Limit());
        const auto at = EvaluateCurve(
            *c.geometry,
            std::lerp(c.start, c.end, static_cast<double>(i) / kSamples));
        if (!at.ok()) return Return::Err(at.error());
        if (!locate(original, at.value().position).ok())
          outside.push_back(at.value().position);
      }
    }
  if (outside.empty())
    return Return::Err(Failure("Spline surface edges do not leave it"));
  const std::array<double, 4> domain{
      surface.u.knots.front(), surface.u.knots.back(), surface.v.knots.front(),
      surface.v.knots.back()};
  const double size_u = domain[1] - domain[0], size_v = domain[3] - domain[2];
  const double open_u = ClosedU(surface, tolerance / 1024) ? 0 : 1,
               open_v = ClosedU(Transposed(surface), tolerance / 1024) ? 0 : 1;
  // Short pieces first: long ones can fold back over the surface.
  for (const double part : {1. / 64, 1. / 16, 1. / 4, 1.}) {
    const double u = part * size_u * open_u, v = part * size_v * open_v;
    const auto trial = StraightEnds(surface, {u, u, v, v});
    if (!trial) break;
    const GeometryPayload payload{*trial};
    std::array<double, 4> needed{};
    bool covered = true;
    for (const auto& point : outside) {
      if (!b::Spend(checks, 4096)) return Return::Err(Limit());
      const auto uv = locate(payload, point);
      covered = uv.ok();
      if (!covered) break;
      const std::array<double, 4> beyond{
          domain[0] - uv.value().u, uv.value().u - domain[1],
          domain[2] - uv.value().v, uv.value().v - domain[3]};
      if (std::max(beyond[0], beyond[1]) > 0 &&
          std::max(beyond[2], beyond[3]) > 0)
        return Return::Err(
            Failure("Spline surface edges leave it across a corner"));
      for (unsigned side = 0; side < 4; ++side)
        needed[side] = std::max(needed[side], beyond[side]);
    }
    if (!covered) continue;
    constexpr double kRoom = 1.25;  // for edges that bulge between the samples
    for (double& length : needed) length *= kRoom;
    auto out = StraightEnds(surface, needed);
    if (!out) break;
    return Return::Ok(*std::move(out));
  }
  return Return::Err(
      Failure("Spline surface edges are not on its continuation"));
}
Result<NurbsRegion> ValidateNurbsBand(
    std::span<const std::vector<PlanarCurve>> loops,
    const NurbsSurfaceGeometry& source, bool natural_sense,
    Vector3 volume_origin, double tolerance, uint64_t& checks,
    unsigned refinement, ProvenSurfaces* proven) {
  using Return = Result<NurbsRegion>;
  auto prepared = PrepareNurbsSurface(source, tolerance);
  if (!prepared.ok()) return Return::Err(prepared.error());
  auto surface = std::move(prepared).value();
  surface.u.periodic = surface.v.periodic = false;
  surface.u.closed = surface.v.closed = false;
  if (loops.size() < 2 ||
      std::ranges::any_of(loops, [](const auto& loop) { return loop.empty(); }))
    return Return::Err(Failure("Spline bands need two loops"));
  const bool transposed = !ClosedU(surface, tolerance / 1024);
  const auto closed = transposed ? Transposed(surface) : surface;
  if (transposed && !ClosedU(closed, tolerance / 1024))
    return Return::Err(Failure("Spline bands need a closed surface"));
  const auto turns = ThreeTurns(closed);
  const GeometryPayload payload{turns};
  const double begin = closed.u.knots.front(),
               period = closed.u.knots.back() - begin;
  const TurnsOfSurface turns_of{payload, begin, period, tolerance};
  // The two loops around the surface, and those of windows between them.
  std::vector<std::vector<Track>> tracks, windows;
  double winding = 0;  // of the first loop, then the sum of both
  for (const auto& loop : loops) {
    auto followed = turns_of.Follow(loop, checks);
    if (!followed.ok()) return Return::Err(followed.error());
    auto& track = followed.value();
    const double turn =
        (track.back().samples.back()[1] - track.front().samples.front()[1]) /
        period;
    constexpr double kClose = 1e-3;
    if (std::abs(turn) < kClose) {
      windows.push_back(std::move(track));
      continue;
    }
    winding += turn;
    if (tracks.size() == 2 || !(std::abs(std::abs(turn) - 1) < kClose) ||
        (tracks.size() == 1 && !(std::abs(winding) < kClose)))
      return Return::Err(
          Failure("Spline band loops must wind once in opposite directions"));
    tracks.push_back(std::move(track));
  }
  if (tracks.size() != 2)
    return Return::Err(
        Failure("Spline band loops must wind once in opposite directions"));
  // Cut where both loops cross once, away from the ends of their edges, and
  // beside all windows.
  const auto level = [&](double u, double cut) {
    return std::floor((u - cut) / period);
  };
  constexpr unsigned kPlainCuts = 16, kWindowCuts = 128;
  const unsigned cuts = windows.empty() ? kPlainCuts : kWindowCuts;
  std::optional<double> cut;
  double best = 0;
  for (unsigned i = 0; i < cuts; ++i) {
    double at = begin + period * (i + .5) / cuts;
    // A cut just beside a knot would leave a span of almost no length.
    const auto& knots = closed.u.knots;
    for (std::size_t k = 1; k + 1 < knots.size(); ++k)
      if (std::abs(at - knots[k]) < 1e-6 * period)
        at = std::midpoint(knots[k], knots[k + 1]);
    double clear = period;
    for (const auto& loop : tracks) {
      unsigned crossings = 0;
      for (const auto& track : loop) {
        for (const auto* sample :
             {&track.samples.front(), &track.samples.back()})
          clear = std::min(clear,
                           std::abs(std::remainder((*sample)[1] - at, period)));
        for (std::size_t k = 1; k < track.samples.size(); ++k)
          crossings += level(track.samples[k - 1][1], at) !=
                       level(track.samples[k][1], at);
      }
      if (crossings != 1) clear = 0;
    }
    for (const auto& window : windows)
      for (const auto& track : window)
        for (std::size_t k = 0; k < track.samples.size(); ++k) {
          const double u = track.samples[k][1];
          clear = std::min(clear, std::abs(std::remainder(u - at, period)));
          if (k && level(track.samples[k - 1][1], at) != level(u, at))
            clear = 0;
        }
    if (clear > best) {
      best = clear;
      cut = at;
    }
  }
  if (!cut || best < 1e-3 * period)
    return Return::Err(
        Failure("Spline band has no parameter line that crosses "
                "each loop once and no window"));
  std::vector<std::vector<PlanarCurve>> parts;
  for (const auto& loop : tracks) {
    std::vector<PlanarCurve> before, after;
    bool crossed = false;
    for (const auto& track : loop) {
      std::optional<double> split;
      for (std::size_t k = 1; k < track.samples.size() && !split; ++k) {
        auto [t0, u0] = track.samples[k - 1];
        auto [t1, u1] = track.samples[k];
        if (level(u0, *cut) == level(u1, *cut)) continue;
        SurfaceParameterSeed seed{u0, track.end.v};
        const auto near =
            turns_of.Locate(track.curve, t0, std::nullopt, checks);
        if (!near.ok()) return Return::Err(near.error());
        seed.v = near.value().v;
        const double from = level(u0, *cut);
        for (unsigned step = 0; step < 60; ++step) {
          const double middle = std::midpoint(t0, t1);
          if (middle == t0 || middle == t1) break;
          const auto at = turns_of.Locate(track.curve, middle, seed, checks);
          if (!at.ok()) return Return::Err(at.error());
          (level(turns_of.Beside(at.value().u, u0), *cut) == from ? t0 : t1) =
              middle;
        }
        split = t0;
      }
      if (!split) {
        (crossed ? after : before).push_back(track.curve);
        continue;
      }
      before.push_back({track.curve.geometry, track.curve.start, *split});
      after.push_back({track.curve.geometry, *split, track.curve.end});
      crossed = true;
    }
    after.insert(after.end(), before.begin(), before.end());
    parts.push_back(std::move(after));
  }
  for (const auto& window : windows) {
    auto& part = parts.emplace_back();
    for (const auto& track : window) part.push_back(track.curve);
  }
  const double low = *cut + (*cut + period <= begin + 3 * period ? 0 : -period);
  auto turn = RestrictNurbsSurface(
      turns, {low, low + period, closed.v.knots.front(), closed.v.knots.back()},
      checks);
  if (!turn.ok()) return Return::Err(turn.error());
  // Swapping the parameters turns the natural normal around.
  auto region =
      Validate(parts, std::move(turn).value(), natural_sense != transposed,
               volume_origin, tolerance, true, checks, refinement, proven);
  if (!region.ok()) return region;
  auto patch = std::move(region).value().patch;
  if (transposed) patch.volume6 = b::Mul(patch.volume6, b::Exact(-1));
  patch.surface = std::move(surface);
  return Return::Ok({std::move(patch), std::nullopt});
}
}  // namespace openswstep::internal
