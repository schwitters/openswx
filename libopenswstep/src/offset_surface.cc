// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "offset_surface.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include "openparasolid/evaluate.h"
#include "sweep_bounds.h"

namespace openswstep::internal {
namespace {
using namespace openparasolid;
namespace b = sweep_bounds;
constexpr uint64_t kEvaluationWork = 256, kInversionWork = 1024;
ParseError Failure(const char* message) {
  return {ErrorCode::kUnsupportedFormat, 0, message};
}
ParseError Limit() {
  return {ErrorCode::kResourceLimit, 0, "Offset surface work budget exhausted"};
}
Vector3 Sum(Vector3 a, double q, Vector3 c) {
  return {a.x + q * c.x, a.y + q * c.y, a.z + q * c.z};
}
double Distance(Vector3 a, Vector3 c) {
  return std::hypot(a.x - c.x, a.y - c.y, a.z - c.z);
}
// The B-surface behind one or more offsets.
const NurbsSurfaceGeometry* SplineBasis(const Model& model, NodeId surface) {
  constexpr unsigned kMaxLayers = 64;
  for (unsigned layer = 0; layer <= kMaxLayers; ++layer) {
    const auto* node = model.FindNode(surface);
    if (!node || !node->geometry) return nullptr;
    const auto& payload = model.geometry()[*node->geometry].payload;
    const auto* offset = std::get_if<OffsetSurfaceGeometry>(&payload);
    if (!offset)
      return layer ? std::get_if<NurbsSurfaceGeometry>(&payload) : nullptr;
    surface = offset->surface;
  }
  return nullptr;
}
struct Range {
  double low = std::numeric_limits<double>::infinity(),
         high = -std::numeric_limits<double>::infinity();
  void Include(double x) {
    low = std::min(low, x);
    high = std::max(high, x);
  }
};
// The curve parameters where the course of an edge is sampled.
std::vector<double> SamplesOf(const PlanarCurve& c) {
  const double low = std::min(c.start, c.end), high = std::max(c.start, c.end);
  std::vector<double> ends{low};
  if (const auto* spline = std::get_if<NurbsCurveGeometry>(c.geometry))
    for (const double knot : spline->axis.knots)
      if (knot > low && knot < high) ends.push_back(knot);
  ends.push_back(high);
  const unsigned parts = ends.size() > 2 ? 4 : 32;
  std::vector<double> out{low};
  for (std::size_t i = 1; i < ends.size(); ++i)
    for (unsigned k = 1; k <= parts; ++k)
      out.push_back(
          std::lerp(ends[i - 1], ends[i], static_cast<double>(k) / parts));
  return out;
}
// The parameters of the surface along the boundary.
Result<std::array<Range, 2>> RangesOf(const Model& model, NodeId surface,
                                      std::span<const PlanarCurve> boundary,
                                      double tolerance, uint64_t& checks) {
  using Return = Result<std::array<Range, 2>>;
  std::array<Range, 2> out;
  for (const auto& c : boundary) {
    if (!c.geometry || !std::isfinite(c.start) || !std::isfinite(c.end) ||
        c.start == c.end)
      return Return::Err(Failure("Offset face edge interval is invalid"));
    std::optional<SurfaceParameterSeed> seed;
    for (const double t : SamplesOf(c)) {
      if (!b::Spend(checks, kInversionWork)) return Return::Err(Limit());
      const auto p = EvaluateCurve(*c.geometry, t);
      if (!p.ok()) return Return::Err(p.error());
      const auto uv =
          seed ? InvertSurface(model, surface, p.value().position, tolerance,
                               *seed)
               : InvertSurface(model, surface, p.value().position, tolerance);
      if (!uv.ok()) return Return::Err(uv.error());
      out[0].Include(uv.value().u);
      out[1].Include(uv.value().v);
      seed = SurfaceParameterSeed{uv.value().u, uv.value().v};
    }
  }
  return Return::Ok(out);
}
// The knots of the basis around the range, and its ends.
std::vector<double> KnotsAround(const SplineAxis& axis, Range range) {
  constexpr double kMargin = 1. / 64;  // for curves that bulge between samples
  constexpr double kJoin = 1e-3;       // leaves no narrow cells at the ends
  const double first = axis.knots.front(), last = axis.knots.back();
  if (axis.closed || axis.periodic) {
    range = {first, last};
  } else {
    const double margin = kMargin * (range.high - range.low);
    if (range.low >= first) range.low = std::max(first, range.low - margin);
    if (range.high <= last) range.high = std::min(last, range.high + margin);
    const double near = kJoin * (range.high - range.low);
    for (const double knot : axis.knots) {
      if (std::abs(knot - range.low) < near)
        range.low = std::min(range.low, knot);
      if (std::abs(knot - range.high) < near)
        range.high = std::max(range.high, knot);
    }
  }
  std::vector<double> out{range.low};
  for (const double knot : axis.knots)
    if (knot > out.back() && knot < range.high) out.push_back(knot);
  out.push_back(range.high);
  return out;
}
// Bezier controls of one cell, U first.
using Patch = std::array<std::array<Vector3, 4>, 4>;
Vector3 PointOf(const Patch& patch, double s, double t) {
  const auto weights = [](double x) {
    const double y = 1 - x;
    return std::array{y * y * y, 3 * y * y * x, 3 * y * x * x, x * x * x};
  };
  const auto bu = weights(s), bv = weights(t);
  Vector3 out{};
  for (unsigned i = 0; i < 4; ++i)
    for (unsigned j = 0; j < 4; ++j) out = Sum(out, bu[i] * bv[j], patch[i][j]);
  return out;
}
class OffsetFitter {
 public:
  OffsetFitter(const Model& model, NodeId surface, double limit,
               uint64_t& checks)
      : model_(model), surface_(surface), limit_(limit), checks_(checks) {}
  // The surface through the knots, or where they have to be denser.
  Result<NurbsSurfaceGeometry> Fit(std::array<std::vector<double>, 2> knots);

 private:
  Result<SurfaceEvaluation> At(double u, double v) {
    if (!b::Spend(checks_, kEvaluationWork))
      return Result<SurfaceEvaluation>::Err(Limit());
    return EvaluateSurface(model_, surface_, u, v);
  }
  Result<Patch> PatchOf(Range u, Range v);
  // Whether the patch needs a division along U and V.
  Result<std::array<bool, 2>> Divides(const Patch& patch, Range u, Range v);

  const Model& model_;
  NodeId surface_;
  double limit_;
  uint64_t& checks_;
};
Result<Patch> OffsetFitter::PatchOf(Range u, Range v) {
  using Return = Result<Patch>;
  // The normal of the basis can have a kink at its knots, so that derivatives
  // are taken just inside the cell. Their differences give the mixed one.
  constexpr double kInside = 1e-6, kStep = 1e-2;
  const double hu = u.high - u.low, hv = v.high - v.low;
  Patch out{};
  for (const unsigned i : {0u, 1u})
    for (const unsigned j : {0u, 1u}) {
      const double su = i ? -1 : 1, sv = j ? -1 : 1, pu = i ? u.high : u.low,
                   pv = j ? v.high : v.low, qv = pv + sv * kInside * hv;
      const auto corner = At(pu, pv), beside = At(pu + su * kInside * hu, qv),
                 next = At(pu + su * (kInside + kStep) * hu, qv);
      for (const auto* sample : {&corner, &beside, &next})
        if (!sample->ok()) return Return::Err(sample->error());
      const auto p = corner.value().position, du = beside.value().u_derivative,
                 dv = beside.value().v_derivative;
      const auto along_u = Sum(p, su * hu / 3, du),
                 along_v = Sum(p, sv * hv / 3, dv);
      // hu hv / 9 times the mixed derivative; the signs of the step and of the
      // direction cancel out.
      const auto change = Sum(next.value().v_derivative, -1, dv);
      const auto twist = Sum(Vector3{}, sv * hv / (9 * kStep), change);
      const unsigned a = i * 3, c = j * 3, a1 = 1 + i, c1 = 1 + j;
      out[a][c] = p;
      out[a1][c] = along_u;
      out[a][c1] = along_v;
      out[a1][c1] = Sum(Sum(Sum(along_u, 1, along_v), -1, p), 1, twist);
    }
  for (const auto& row : out)
    for (const auto& q : row)
      if (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z))
        return Return::Err(Failure("Offset surface is not finite"));
  return Return::Ok(out);
}
Result<std::array<bool, 2>> OffsetFitter::Divides(const Patch& patch, Range u,
                                                  Range v) {
  using Return = Result<std::array<bool, 2>>;
  const auto far = [&](double s, double t) -> Result<bool> {
    const auto at =
        At(std::lerp(u.low, u.high, s), std::lerp(v.low, v.high, t));
    if (!at.ok()) return Result<bool>::Err(at.error());
    return Result<bool>::Ok(
        !(Distance(PointOf(patch, s, t), at.value().position) <= limit_));
  };
  std::array<bool, 2> out{};
  // The sides show in which direction the patch is too long.
  for (const double side : {0., 1.})
    for (const double middle : {.25, .5, .75}) {
      const auto along_u = far(middle, side), along_v = far(side, middle);
      if (!along_u.ok()) return Return::Err(along_u.error());
      if (!along_v.ok()) return Return::Err(along_v.error());
      out[0] = out[0] || along_u.value();
      out[1] = out[1] || along_v.value();
    }
  if (out[0] || out[1]) return Return::Ok(out);
  for (const double s : {.2, .5, .8})
    for (const double t : {.2, .5, .8}) {
      const auto inside = far(s, t);
      if (!inside.ok()) return Return::Err(inside.error());
      if (inside.value()) return Return::Ok({true, true});
    }
  return Return::Ok(out);
}
Result<NurbsSurfaceGeometry> OffsetFitter::Fit(
    std::array<std::vector<double>, 2> knots) {
  using Return = Result<NurbsSurfaceGeometry>;
  constexpr unsigned kMaxRounds = 12;
  constexpr std::size_t kMaxCells = 1 << 14;
  for (unsigned round = 0; round < kMaxRounds; ++round) {
    const std::size_t nu = knots[0].size() - 1, nv = knots[1].size() - 1;
    if (nu * nv > kMaxCells) break;
    const std::size_t columns = 3 * nv + 1;
    std::vector<Vector3> net((3 * nu + 1) * columns);
    std::array<std::vector<bool>, 2> divide{std::vector<bool>(nu),
                                            std::vector<bool>(nv)};
    bool close = true;
    for (std::size_t i = 0; i < nu; ++i)
      for (std::size_t j = 0; j < nv; ++j) {
        const Range u{knots[0][i], knots[0][i + 1]},
            v{knots[1][j], knots[1][j + 1]};
        const auto patch = PatchOf(u, v);
        if (!patch.ok()) return Return::Err(patch.error());
        const auto divides = Divides(patch.value(), u, v);
        if (!divides.ok()) return Return::Err(divides.error());
        if (divides.value()[0]) divide[0][i] = true;
        if (divides.value()[1]) divide[1][j] = true;
        close = close && !divides.value()[0] && !divides.value()[1];
        for (unsigned a = 0; a < 4; ++a)
          for (unsigned c = 0; c < 4; ++c)
            net[(3 * i + a) * columns + 3 * j + c] = patch.value()[a][c];
      }
    if (close) {
      NurbsSurfaceGeometry out;
      for (const unsigned k : {0u, 1u}) {
        auto& axis = k ? out.v : out.u;
        axis.degree = 3;
        axis.control_count = static_cast<uint32_t>(3 * (k ? nv : nu) + 1);
        axis.multiplicities.assign(knots[k].size(), 3);
        axis.multiplicities.front() = axis.multiplicities.back() = 4;
        axis.knots = std::move(knots[k]);
      }
      out.controls.dimension = 3;
      out.controls.values.reserve(3 * net.size());
      for (const auto& p : net)
        out.controls.values.insert(out.controls.values.end(), {p.x, p.y, p.z});
      return Return::Ok(std::move(out));
    }
    for (const unsigned k : {0u, 1u}) {
      std::vector<double> denser{knots[k].front()};
      for (std::size_t i = 1; i < knots[k].size(); ++i) {
        if (divide[k][i - 1])
          denser.push_back(std::midpoint(knots[k][i - 1], knots[k][i]));
        denser.push_back(knots[k][i]);
      }
      knots[k] = std::move(denser);
    }
  }
  return Return::Err(Failure("Offset surface is not smooth"));
}
}  // namespace
bool IsSplineOffset(const Model& model, NodeId surface) {
  return SplineBasis(model, surface) != nullptr;
}
Result<NurbsSurfaceGeometry> FitOffsetFace(
    const Model& model, NodeId surface, std::span<const PlanarCurve> boundary,
    double tolerance, uint64_t& checks) {
  using Return = Result<NurbsSurfaceGeometry>;
  const auto* basis = SplineBasis(model, surface);
  if (!basis || boundary.empty() || !std::isfinite(tolerance) || tolerance <= 0)
    return Return::Err(
        Failure("Offset faces require a B-surface and a boundary"));
  const auto ranges = RangesOf(model, surface, boundary, tolerance, checks);
  if (!ranges.ok()) return Return::Err(ranges.error());
  std::array knots{KnotsAround(basis->u, ranges.value()[0]),
                   KnotsAround(basis->v, ranges.value()[1])};
  for (const auto& axis : knots)
    if (!(axis.front() < axis.back()))
      return Return::Err(Failure("Offset face has no extent"));
  constexpr double kShare = 1. / 32;
  return OffsetFitter(model, surface, kShare * tolerance, checks)
      .Fit(std::move(knots));
}
}  // namespace openswstep::internal
