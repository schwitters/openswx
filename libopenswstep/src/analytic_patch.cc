// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "analytic_patch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

#include "nurbs_wire.h"
#include "openparasolid/evaluate.h"

namespace openswstep::internal {
namespace {
using namespace openparasolid;
namespace b = sweep_bounds;
using I = b::Interval;
using V = b::Vector;
using Polynomial = std::vector<I>;
constexpr long double kPi = std::numbers::pi_v<long double>;
ParseError Failure(const char* message) {
  return {ErrorCode::kUnsupportedFormat, 0, message};
}
ParseError Limit() {
  return {ErrorCode::kResourceLimit, 0,
          "Analytic trim certificate work budget exhausted"};
}
Vector3 Cross(Vector3 a, Vector3 c) {
  return {a.y * c.z - a.z * c.y, a.z * c.x - a.x * c.z, a.x * c.y - a.y * c.x};
}
double Dot(Vector3 a, Vector3 c) { return a.x * c.x + a.y * c.y + a.z * c.z; }
I Hull(I a, I c) { return {std::min(a.low, c.low), std::max(a.high, c.high)}; }
I Square(I a) {
  if (!b::Valid(a)) return b::Unbounded();
  if (a.low <= 0 && a.high >= 0)
    return b::Enclose(0, std::max(a.low * a.low, a.high * a.high));
  return b::Enclose(std::min(a.low * a.low, a.high * a.high),
                    std::max(a.low * a.low, a.high * a.high));
}
I Sqrt(I a) {
  return !b::Valid(a) || a.high < 0
             ? b::Unbounded()
             : b::Enclose(std::sqrt(std::max(0.L, a.low)), std::sqrt(a.high));
}
I Sin(I a) {
  if (!b::Valid(a)) return b::Unbounded();
  if (a.high - a.low >= 2 * kPi) return {-1, 1};
  I out = b::Enclose(std::min(std::sin(a.low), std::sin(a.high)),
                     std::max(std::sin(a.low), std::sin(a.high)));
  if (std::ceil((a.low - kPi / 2) / (2 * kPi)) <=
      std::floor((a.high - kPi / 2) / (2 * kPi)))
    out.high = 1;
  if (std::ceil((a.low + kPi / 2) / (2 * kPi)) <=
      std::floor((a.high + kPi / 2) / (2 * kPi)))
    out.low = -1;
  return out;
}
I Cos(I a) { return Sin(b::Add(a, b::Exact(kPi / 2))); }
long double Middle(I x) { return std::midpoint(x.low, x.high); }
I Angle(I y, I x, long double anchor) {
  if (!b::Valid(x) || !b::Valid(y) ||
      (x.low <= 0 && x.high >= 0 && y.low <= 0 && y.high >= 0))
    return b::Unbounded();
  I out{b::kInfinity, -b::kInfinity};
  for (auto a : {x.low, x.high})
    for (auto c : {y.low, y.high}) {
      const auto angle =
          anchor + std::remainder(std::atan2(c, a) - anchor, 2 * kPi);
      out = Hull(out, b::Enclose(angle, angle));
    }
  return out.high - out.low >= kPi ? b::Unbounded() : out;
}
unsigned Choose(unsigned n, unsigned k) {
  unsigned v = 1;
  for (unsigned i = 1; i <= k; ++i) v = v * (n + 1 - i) / i;
  return v;
}
Polynomial Product(const Polynomial& a, const Polynomial& c) {
  const auto p = static_cast<unsigned>(a.size() - 1),
             q = static_cast<unsigned>(c.size() - 1);
  Polynomial out(p + q + 1);
  for (unsigned i = 0; i <= p; ++i)
    for (unsigned j = 0; j <= q; ++j)
      out[i + j] = b::Add(out[i + j],
                          b::Mul(b::Div(b::Exact(Choose(p, i) * Choose(q, j)),
                                        b::Exact(Choose(p + q, i + j))),
                                 b::Mul(a[i], c[j])));
  return out;
}
Polynomial Add(Polynomial a, const Polynomial& c, long double factor = 1) {
  for (std::size_t i = 0; i < a.size(); ++i)
    a[i] = b::Add(a[i], b::Mul(b::Exact(factor), c[i]));
  return a;
}
Polynomial Scale(Polynomial a, I factor) {
  for (auto& v : a) v = b::Mul(v, factor);
  return a;
}
struct Piece {
  // Homogeneous source coordinates relative to the analytic surface origin.
  std::array<V, 4> h{};
  std::array<I, 4> w{};
  unsigned degree = 1, depth = 0;
  std::optional<I> fixed_v;
};
std::pair<Piece, Piece> Split(const Piece& p) {
  auto h = p.h;
  auto w = p.w;
  Piece left, right;
  left.fixed_v = right.fixed_v = p.fixed_v;
  left.degree = right.degree = p.degree;
  left.depth = right.depth = p.depth + 1;
  for (unsigned level = 0; level <= p.degree; ++level) {
    left.h[level] = h[0];
    left.w[level] = w[0];
    right.h[p.degree - level] = h[p.degree - level];
    right.w[p.degree - level] = w[p.degree - level];
    for (unsigned j = 0; j + level < p.degree; ++j) {
      w[j] = b::Mul(b::Add(w[j], w[j + 1]), b::Exact(.5));
      for (unsigned k = 0; k < 3; ++k)
        h[j][k] = b::Mul(b::Add(h[j][k], h[j + 1][k]), b::Exact(.5));
    }
  }
  return {left, right};
}
struct Sample {
  V p, d;
};
Sample Enclose(const Piece& p) {
  I w = p.w[0], dw{b::kInfinity, -b::kInfinity};
  V h = p.h[0], dh{};
  for (auto& v : dh) v = {b::kInfinity, -b::kInfinity};
  for (unsigned i = 1; i <= p.degree; ++i) {
    w = Hull(w, p.w[i]);
    dw = Hull(dw, b::Mul(b::Sub(p.w[i], p.w[i - 1]), b::Exact(p.degree)));
    for (unsigned k = 0; k < 3; ++k) {
      h[k] = Hull(h[k], p.h[i][k]);
      dh[k] = Hull(
          dh[k], b::Mul(b::Sub(p.h[i][k], p.h[i - 1][k]), b::Exact(p.degree)));
    }
  }
  Sample out;
  for (unsigned k = 0; k < 3; ++k) {
    out.p[k] = b::Div(h[k], w);
    out.d[k] = b::Div(b::Sub(b::Mul(dh[k], w), b::Mul(h[k], dw)), Square(w));
  }
  return out;
}
struct Surface {
  enum class Kind { kCylinder, kCone, kTorus };
  Kind kind;
  Vector3 origin, x, y, z;
  double radius = 0, major = 0, slope = 0;
  double u_scale = 1, v_scale = 1;
  V displacement{};
  V Local(Vector3 p) const {
    const auto delta = b::Diff(p, origin);
    return {b::Dot(delta, b::Vec(x)), b::Dot(delta, b::Vec(y)),
            b::Dot(delta, b::Vec(z))};
  }
};
Result<Surface> ReadSurface(const GeometryPayload& payload, Vector3 origin,
                            double tolerance) {
  Surface out;
  if (const auto* c = std::get_if<CylinderGeometry>(&payload)) {
    out.kind = Surface::Kind::kCylinder;
    out.origin = c->origin;
    out.x = c->x_axis;
    out.z = c->axis;
    out.radius = c->radius;
    out.u_scale = c->radius;
  } else if (const auto* cone = std::get_if<ConeGeometry>(&payload)) {
    out.kind = Surface::Kind::kCone;
    out.origin = cone->origin;
    out.x = cone->x_axis;
    out.z = cone->axis;
    out.radius = cone->radius;
    out.slope = cone->sin_half_angle / cone->cos_half_angle;
    out.u_scale = std::max(cone->radius, tolerance);
  } else if (const auto* torus = std::get_if<TorusGeometry>(&payload)) {
    out.kind = Surface::Kind::kTorus;
    out.origin = torus->center;
    out.x = torus->x_axis;
    out.z = torus->axis;
    out.radius = torus->minor_radius;
    out.major = torus->major_radius;
    out.u_scale = torus->major_radius;
    out.v_scale = torus->minor_radius;
    if (out.major <= out.radius + tolerance)
      return Result<Surface>::Err(
          Failure("General torus trims require a regular ring support"));
  } else
    return Result<Surface>::Err(
        Failure("General analytic trims require cylinder/cone/torus supports"));
  if (!std::isfinite(out.slope) || !std::isfinite(out.radius) ||
      !std::isfinite(out.major) ||
      !std::isfinite(std::hypot(out.x.x, out.x.y, out.x.z)) ||
      !std::isfinite(std::hypot(out.z.x, out.z.y, out.z.z)) ||
      !std::isfinite(std::hypot(out.origin.x, out.origin.y, out.origin.z)) ||
      out.radius <= tolerance ||
      std::abs(std::hypot(out.x.x, out.x.y, out.x.z) - 1) > 1e-13 ||
      std::abs(std::hypot(out.z.x, out.z.y, out.z.z) - 1) > 1e-13 ||
      std::abs(Dot(out.x, out.z)) > 1e-13)
    return Result<Surface>::Err(
        Failure("Analytic trim support frame is unresolved"));
  out.y = Cross(out.z, out.x);
  const auto d = b::Diff(out.origin, origin);
  out.displacement = {b::Dot(d, b::Vec(out.x)), b::Dot(d, b::Vec(out.y)),
                      b::Dot(d, b::Vec(out.z))};
  return Result<Surface>::Ok(out);
}
struct UV {
  std::array<I, 2> box, derivative;
};
UV ParameterBounds(const Surface& s, const Sample& sample,
                   std::array<long double, 2> anchor) {
  UV out;
  const auto& p = sample.p;
  const auto& d = sample.d;
  const auto rho2 = b::Add(Square(p[0]), Square(p[1]));
  const auto rho = Sqrt(rho2);
  out.box[0] = Angle(p[1], p[0], anchor[0]);
  out.derivative[0] =
      b::Div(b::Sub(b::Mul(p[0], d[1]), b::Mul(p[1], d[0])), rho2);
  if (s.kind == Surface::Kind::kTorus) {
    const auto radial = b::Sub(rho, b::Exact(s.major));
    out.box[1] = Angle(p[2], radial, anchor[1]);
    const auto dr = b::Div(b::Add(b::Mul(p[0], d[0]), b::Mul(p[1], d[1])), rho);
    out.derivative[1] = b::Div(b::Sub(b::Mul(radial, d[2]), b::Mul(p[2], dr)),
                               b::Add(Square(radial), Square(p[2])));
  } else {
    out.box[1] = p[2];
    out.derivative[1] = d[2];
  }
  return out;
}
UV PieceBounds(const Surface& s, const Piece& p,
               std::array<long double, 2> anchor) {
  auto uv = ParameterBounds(s, Enclose(p), anchor);
  if (p.fixed_v) {
    auto v = *p.fixed_v;
    if (s.kind == Surface::Kind::kTorus) {
      const auto shift = anchor[1] +
                         std::remainder(Middle(v) - anchor[1], 2 * kPi) -
                         Middle(v);
      v = b::Add(v, b::Exact(shift));
    }
    uv.box[1] = v;
    const auto error = 8 * (v.high - v.low);
    uv.derivative[1] = b::Enclose(-error, error);
  }
  return uv;
}
std::array<long double, 2> EndUV(const Surface& s, const Piece& p, unsigned end,
                                 std::array<long double, 2> anchor) {
  Sample value{};
  for (unsigned k = 0; k < 3; ++k) value.p[k] = b::Div(p.h[end][k], p.w[end]);
  const auto uv = ParameterBounds(s, value, anchor);
  return {Middle(uv.box[0]), Middle(uv.box[1])};
}
Result<std::vector<Piece>> Pieces(std::span<const PlanarCurve> curves,
                                  const Surface& s, uint64_t& checks) {
  std::vector<Piece> out;
  const auto set = [&](Piece& p, unsigned i, Vector3 point, double weight) {
    p.w[i] = b::Exact(weight);
    const auto local = s.Local(point);
    for (unsigned k = 0; k < 3; ++k) p.h[i][k] = b::Mul(local[k], p.w[i]);
  };
  for (const auto& c : curves) {
    if (!c.geometry || !std::isfinite(c.start) || !std::isfinite(c.end) ||
        c.start == c.end)
      return Result<std::vector<Piece>>::Err(
          Failure("Analytic trim interval is invalid"));
    if (const auto* n = std::get_if<NurbsCurveGeometry>(c.geometry)) {
      if (n->axis.degree > 3 || n->axis.degree < 1)
        return Result<std::vector<Piece>>::Err(
            Failure("Analytic trim spline degree exceeds three"));
      const auto restricted = RestrictNurbsWire(*n, c.start, c.end, checks);
      if (!restricted.ok())
        return Result<std::vector<Piece>>::Err(restricted.error());
      const auto& r = restricted.value();
      for (std::size_t j = 0; j + 1 < r.axis.knots.size(); ++j) {
        const auto index = c.end > c.start ? j : r.axis.knots.size() - 2 - j;
        const auto span = RestrictNurbsWire(r, r.axis.knots[index],
                                            r.axis.knots[index + 1], checks);
        if (!span.ok()) return Result<std::vector<Piece>>::Err(span.error());
        const auto& net = span.value().controls;
        Piece p;
        p.degree = n->axis.degree;
        for (unsigned k = 0; k <= p.degree; ++k) {
          const auto at = net.dimension * (c.end > c.start ? k : p.degree - k);
          const double w = net.rational ? net.values[at + 3] : 1;
          if (w <= 0)
            return Result<std::vector<Piece>>::Err(
                Failure("Analytic trim spline weights must be positive"));
          set(p, k,
              {net.values[at] / w, net.values[at + 1] / w,
               net.values[at + 2] / w},
              w);
        }
        out.push_back(p);
      }
      continue;
    }
    const auto* circle = std::get_if<CircleGeometry>(c.geometry);
    const auto* ellipse = std::get_if<EllipseGeometry>(c.geometry);
    if (!circle && !ellipse &&
        !std::holds_alternative<LineGeometry>(*c.geometry))
      return Result<std::vector<Piece>>::Err(
          Failure("Analytic trim curve basis is unsupported"));
    const double span = c.end - c.start;
    if (!b::Spend(checks, 16)) return Result<std::vector<Piece>>::Err(Limit());
    unsigned count = 1;
    if (circle || ellipse) {
      if (std::abs(span) > 2 * std::numbers::pi + 1e-12)
        return Result<std::vector<Piece>>::Err(
            Failure("Analytic trim conic exceeds one turn"));
      count = static_cast<unsigned>(
          std::max(1., std::ceil(std::abs(span) / (std::numbers::pi / 4))));
    }
    for (unsigned j = 0; j < count; ++j) {
      const double a = std::lerp(c.start, c.end,
                                 static_cast<double>(j) / count),
                   d = std::lerp(c.start, c.end,
                                 static_cast<double>(j + 1) / count);
      Piece p;
      p.degree = circle || ellipse ? 2u : 1u;
      for (unsigned k = 0; k <= p.degree; ++k) {
        const double t = k == 0 ? a : k == p.degree ? d : std::midpoint(a, d);
        const auto evaluated = EvaluateCurve(*c.geometry, t);
        if (!evaluated.ok())
          return Result<std::vector<Piece>>::Err(evaluated.error());
        auto point = evaluated.value().position;
        const double w = k == 1 && p.degree == 2 ? std::cos((d - a) / 2) : 1;
        if (w != 1) {
          const auto center = circle ? circle->center : ellipse->center;
          point = {center.x + (point.x - center.x) / w,
                   center.y + (point.y - center.y) / w,
                   center.z + (point.z - center.z) / w};
        }
        set(p, k, point, w);
      }
      if (circle) {
        const auto center = s.Local(circle->center);
        const auto alignment = Cross(circle->normal, s.z);
        const auto error =
            64 * std::numeric_limits<double>::epsilon() *
            std::max({std::abs(circle->center.x), std::abs(circle->center.y),
                      std::abs(circle->center.z), circle->radius});
        if (std::abs(std::hypot(circle->normal.x, circle->normal.y,
                                circle->normal.z) -
                     1) < 1e-14 &&
            std::abs(std::hypot(circle->x_axis.x, circle->x_axis.y,
                                circle->x_axis.z) -
                     1) < 1e-14 &&
            std::abs(Dot(circle->x_axis, s.z)) * circle->radius < error &&
            std::hypot(alignment.x, alignment.y, alignment.z) * circle->radius <
                error &&
            std::hypot(Middle(center[0]), Middle(center[1])) < error) {
          const auto z =
              b::Enclose(Middle(center[2]) - error, Middle(center[2]) + error);
          p.fixed_v =
              s.kind == Surface::Kind::kTorus
                  ? Angle(z,
                          b::Enclose(circle->radius - s.major - error,
                                     circle->radius - s.major + error),
                          std::atan2(Middle(z), circle->radius - s.major))
                  : z;
        }
      }
      out.push_back(p);
    }
  }
  return Result<std::vector<Piece>>::Ok(std::move(out));
}
bool Membership(const Surface& s, const Piece& p, double tolerance) {
  Polynomial x, y, z, w;
  long double minw = b::kInfinity;
  for (unsigned i = 0; i <= p.degree; ++i) {
    x.push_back(p.h[i][0]);
    y.push_back(p.h[i][1]);
    z.push_back(p.h[i][2]);
    w.push_back(p.w[i]);
    minw = std::min(minw, p.w[i].low);
  }
  const auto radial = Add(Product(x, x), Product(y, y));
  const auto ww = Product(w, w);
  Polynomial residual;
  long double denominator = 0;
  unsigned degree = 2;
  if (s.kind == Surface::Kind::kTorus) {
    const auto a =
        Add(Add(radial, Product(z, z)),
            Scale(ww, b::Sub(b::Mul(b::Exact(s.major), b::Exact(s.major)),
                             b::Mul(b::Exact(s.radius), b::Exact(s.radius)))));
    residual = Add(Product(a, a),
                   Scale(Product(radial, ww),
                         b::Mul(b::Exact(-4),
                                b::Mul(b::Exact(s.major), b::Exact(s.major)))));
    denominator = 4.L * s.major * (s.major - s.radius) * s.radius;
    degree = 4;
  } else if (s.kind == Surface::Kind::kCone) {
    const auto radius =
        Add(Scale(w, b::Exact(s.radius)), Scale(z, b::Exact(s.slope)));
    residual = Add(radial, Product(radius, radius), -1);
    I range{b::kInfinity, -b::kInfinity};
    for (unsigned i = 0; i <= p.degree; ++i)
      range = Hull(range, b::Div(radius[i], w[i]));
    denominator =
        range.low * std::hypot(1.L, static_cast<long double>(s.slope));
  } else {
    residual =
        Add(radial, Scale(ww, b::Mul(b::Exact(-s.radius), b::Exact(s.radius))));
    denominator = s.radius;
  }
  if (denominator <= 0 || minw <= 0) return false;
  long double maximum = 0;
  for (auto coefficient : residual) {
    if (!b::Valid(coefficient)) return false;
    maximum = std::max(maximum, std::max(std::abs(coefficient.low),
                                         std::abs(coefficient.high)));
  }
  return maximum / (std::pow(minw, degree) * denominator) <= tolerance;
}
struct Segment {
  Piece p;
  UV uv;
  std::array<long double, 2> a, c;
};
std::array<long double, 2> Scaled(const Surface& s,
                                  std::array<long double, 2> p) {
  return {p[0] * s.u_scale, p[1] * s.v_scale};
}
std::array<I, 2> Scaled(const Surface& s, std::array<I, 2> p) {
  return {b::Mul(p[0], b::Exact(s.u_scale)), b::Mul(p[1], b::Exact(s.v_scale))};
}
I Projection(const std::array<I, 2>& d, std::array<long double, 2> axis) {
  return b::Add(b::Mul(d[0], b::Exact(axis[0])),
                b::Mul(d[1], b::Exact(axis[1])));
}
bool Regular(const Surface& s, const Segment& p) {
  for (unsigned k = 0; k < 2; ++k)
    if (!b::Valid(p.uv.box[k]) || !b::Valid(p.uv.derivative[k])) return false;
  const auto a = Scaled(s, p.a), c = Scaled(s, p.c);
  const auto d = Scaled(s, p.uv.derivative);
  return Projection(d, {c[0] - a[0], c[1] - a[1]}).low > 0;
}
bool Join(const Surface& s, const Segment& a, const Segment& c,
          double tolerance) {
  const auto a0 = Scaled(s, a.a), a1 = Scaled(s, a.c), c0 = Scaled(s, c.a),
             c1 = Scaled(s, c.c);
  const auto la = std::hypot(a1[0] - a0[0], a1[1] - a0[1]),
             lc = std::hypot(c1[0] - c0[0], c1[1] - c0[1]);
  if (la == 0 || lc == 0 ||
      std::hypot(a1[0] - c0[0], a1[1] - c0[1]) > tolerance)
    return false;
  std::array<long double, 2> axis{(a1[0] - a0[0]) / la + (c1[0] - c0[0]) / lc,
                                  (a1[1] - a0[1]) / la + (c1[1] - c0[1]) / lc};
  const auto norm = std::hypot(axis[0], axis[1]);
  if (norm == 0) return false;
  for (auto& x : axis) x /= norm;
  const auto da = Scaled(s, a.uv.derivative), dc = Scaled(s, c.uv.derivative);
  const auto pa = Projection(da, axis), pc = Projection(dc, axis);
  if (pa.low <= 0 || pc.low <= 0) return false;
  const auto overlap =
      std::max(0.L, -((c0[0] - a1[0]) * axis[0] + (c0[1] - a1[1]) * axis[1]));
  const auto speed = [](std::array<I, 2> d) {
    return std::hypot(std::max(std::abs(d[0].low), std::abs(d[0].high)),
                      std::max(std::abs(d[1].low), std::abs(d[1].high)));
  };
  return overlap * speed(da) / pa.low <= tolerance &&
         overlap * speed(dc) / pc.low <= tolerance;
}
bool Separate(const Surface& s, const Segment& a, const Segment& c,
              double tolerance) {
  const auto x = Scaled(s, a.uv.box), y = Scaled(s, c.uv.box);
  return x[0].low - y[0].high > tolerance || y[0].low - x[0].high > tolerance ||
         x[1].low - y[1].high > tolerance || y[1].low - x[1].high > tolerance;
}
std::pair<Segment, Segment> SplitSegment(const Surface& s, const Segment& old) {
  const auto [left, right] = Split(old.p);
  const auto mid = EndUV(s, left, left.degree, old.a);
  return {{left, PieceBounds(s, left, old.a), old.a, mid},
          {right, PieceBounds(s, right, mid), mid, old.c}};
}
bool CertifySeparate(
    const Surface& s, const Segment& a, const Segment& c, double tolerance,
    uint64_t& checks,
    std::optional<std::array<long double, 2>> joint = std::nullopt) {
  std::vector<std::pair<Segment, Segment>> pending{{a, c}};
  while (!pending.empty()) {
    if (!b::Spend(checks, 1)) return false;
    auto [x, y] = pending.back();
    pending.pop_back();
    if (Separate(s, x, y, joint ? 0 : tolerance)) continue;
    if (joint) {
      const auto within = [&](const Segment& z) {
        const auto box = Scaled(s, z.uv.box);
        const auto dx = std::max(std::abs(box[0].low - (*joint)[0]),
                                 std::abs(box[0].high - (*joint)[0])),
                   dy = std::max(std::abs(box[1].low - (*joint)[1]),
                                 std::abs(box[1].high - (*joint)[1]));
        return std::hypot(dx, dy) <= tolerance;
      };
      if (within(x) || within(y)) continue;
    }
    const auto width = [&](const Segment& v) {
      const auto box = Scaled(s, v.uv.box);
      return std::hypot(box[0].high - box[0].low, box[1].high - box[1].low);
    };
    if (width(x) > width(y)) {
      if (x.p.depth >= 20) return false;
      const auto [left, right] = SplitSegment(s, x);
      pending.push_back({left, y});
      pending.push_back({right, y});
    } else {
      if (y.p.depth >= 20) return false;
      const auto [left, right] = SplitSegment(s, y);
      pending.push_back({x, left});
      pending.push_back({x, right});
    }
  }
  return true;
}
// V-antiderivative of (S - volume_origin) dot (S_u cross S_v).
// Stokes gives the oriented flux as -integral(Potential du) around the loop.
I Potential(const Surface& s, const UV& uv) {
  const auto u = uv.box[0], v = uv.box[1];
  const auto radial = b::Add(b::Mul(s.displacement[0], Cos(u)),
                             b::Mul(s.displacement[1], Sin(u)));
  if (s.kind == Surface::Kind::kCylinder)
    return b::Mul(v, b::Add(b::Mul(b::Exact(s.radius), b::Exact(s.radius)),
                            b::Mul(b::Exact(s.radius), radial)));
  if (s.kind == Surface::Kind::kCone) {
    const auto first = b::Add(b::Mul(b::Exact(s.radius), v),
                              b::Mul(b::Exact(s.slope / 2), Square(v)));
    return b::Mul(first,
                  b::Add(b::Sub(b::Exact(s.radius),
                                b::Mul(b::Exact(s.slope), s.displacement[2])),
                         radial));
  }
  const auto r = b::Exact(s.radius), R = b::Exact(s.major), sinv = Sin(v),
             cosv = Cos(v);
  const auto cos2integral =
      b::Add(b::Mul(v, b::Exact(.5)),
             b::Mul(Sin(b::Mul(v, b::Exact(2))), b::Exact(.25)));
  auto result =
      b::Add(b::Mul(b::Mul(R, R), sinv), b::Mul(b::Mul(R, r), cos2integral));
  result = b::Add(result,
                  b::Add(b::Mul(b::Mul(r, R), v), b::Mul(b::Mul(r, r), sinv)));
  result = b::Add(
      result, b::Mul(radial, b::Add(b::Mul(R, sinv), b::Mul(r, cos2integral))));
  result = b::Add(
      result, b::Mul(s.displacement[2],
                     b::Add(b::Mul(b::Mul(R, cosv), b::Exact(-1)),
                            b::Mul(b::Mul(r, Square(sinv)), b::Exact(.5)))));
  return b::Mul(r, result);
}
I Density(const Surface& s, const UV& uv) {
  const auto u = uv.box[0], v = uv.box[1];
  const auto radial = b::Add(b::Mul(s.displacement[0], Cos(u)),
                             b::Mul(s.displacement[1], Sin(u)));
  if (s.kind == Surface::Kind::kCylinder)
    return b::Add(b::Mul(b::Exact(s.radius), b::Exact(s.radius)),
                  b::Mul(b::Exact(s.radius), radial));
  if (s.kind == Surface::Kind::kCone)
    return b::Mul(
        b::Add(b::Exact(s.radius), b::Mul(b::Exact(s.slope), v)),
        b::Add(radial, b::Sub(b::Exact(s.radius),
                              b::Mul(b::Exact(s.slope), s.displacement[2]))));
  return b::Mul(
      b::Mul(b::Exact(s.radius),
             b::Add(b::Exact(s.major), b::Mul(b::Exact(s.radius), Cos(v)))),
      b::Add(
          b::Add(b::Mul(b::Exact(s.major), Cos(v)), b::Exact(s.radius)),
          b::Add(b::Mul(radial, Cos(v)), b::Mul(s.displacement[2], Sin(v)))));
}
Result<I> Integrate(const Surface& s, const std::vector<Segment>& segments,
                    long double goal, uint64_t& checks) {
  I sum{};
  struct Task {
    Piece p;
    std::array<long double, 2> anchor;
    long double goal;
  };
  for (const auto& segment : segments) {
    if (segment.p.fixed_v) {
      const auto v = *segment.p.fixed_v;
      UV uv = segment.uv;
      uv.box[1] = b::Exact(Middle(v));
      uv.box[0] = b::Exact(0);
      const auto g0 = Potential(s, uv);
      uv.box[0] = b::Exact(kPi);
      const auto gp = Potential(s, uv);
      uv.box[0] = b::Exact(kPi / 2);
      const auto g1 = Potential(s, uv);
      uv.box[0] = b::Exact(-kPi / 2);
      const auto gm = Potential(s, uv);
      const auto base = b::Mul(b::Add(g0, gp), b::Exact(.5)),
                 cosine = b::Mul(b::Sub(g0, gp), b::Exact(.5)),
                 sine = b::Mul(b::Sub(g1, gm), b::Exact(.5));
      const auto a = b::Exact(segment.a[0]), c = b::Exact(segment.c[0]);
      auto integral = b::Add(b::Mul(base, b::Sub(c, a)),
                             b::Sub(b::Mul(cosine, b::Sub(Sin(c), Sin(a))),
                                    b::Mul(sine, b::Sub(Cos(c), Cos(a)))));
      uv = segment.uv;
      uv.box[1] = v;
      const auto density = Density(s, uv);
      const auto error =
          std::max(std::abs(density.low), std::abs(density.high)) *
          (v.high - v.low) / 2 * std::abs(segment.c[0] - segment.a[0]);
      integral = b::Add(integral, b::Enclose(-error, error));
      if (!b::Valid(integral))
        return Result<I>::Err(
            Failure("Analytic circular trim integral is unrepresentable"));
      sum = b::Add(sum, integral);
      continue;
    }
    std::vector<Task> pending{{segment.p, segment.a, goal / segments.size()}};
    while (!pending.empty()) {
      if (!b::Spend(checks, 64))
        return Result<I>::Err(
            {ErrorCode::kResourceLimit, 0,
             "Analytic trim volume integration budget exhausted"});
      auto task = pending.back();
      pending.pop_back();
      const auto uv = ParameterBounds(s, Enclose(task.p), task.anchor);
      const auto integral = b::Mul(Potential(s, uv), uv.derivative[0]);
      if (b::Valid(integral) && integral.high - integral.low <= task.goal) {
        sum = b::Add(sum, integral);
        continue;
      }
      if (task.p.depth >= 24)
        return Result<I>::Err(
            Failure("Analytic trim volume integral is unresolved"));
      const auto [left, right] = Split(task.p);
      pending.push_back({right, task.anchor, task.goal / 2});
      pending.push_back({left, task.anchor, task.goal / 2});
    }
  }
  return Result<I>::Ok(sum);
}
// A simple contractible chart boundary must also be disjoint from its
// periodic translates. Nested translated interiors are impossible because
// translation preserves area; disjoint boundaries therefore exclude overlap.
Result<bool> ValidateLoop(const Surface& s,
                          const std::vector<Segment>& segments,
                          double uv_tolerance, uint64_t& checks) {
  using Return = Result<bool>;
  for (std::size_t i = 0; i < segments.size(); ++i) {
    if (!b::Spend(checks, 1)) return Return::Err(Limit());
    const auto next = (i + 1) % segments.size();
    if (!Join(s, segments[i], segments[next], uv_tolerance)) {
      const auto a = Scaled(s, segments[i].c), c = Scaled(s, segments[next].a);
      if (std::hypot(a[0] - c[0], a[1] - c[1]) > uv_tolerance ||
          !CertifySeparate(
              s, segments[i], segments[next], uv_tolerance, checks,
              std::array<long double, 2>{std::midpoint(a[0], c[0]),
                                         std::midpoint(a[1], c[1])}))
        return Return::Err(
            checks < 8 ? Limit()
                       : Failure("Analytic trim endpoint join is unresolved"));
    }
  }
  {
    for (std::size_t i = 0; i < segments.size(); ++i)
      for (std::size_t j = i + 2; j < segments.size(); ++j) {
        if (i == 0 && j + 1 == segments.size()) continue;
        if (!CertifySeparate(s, segments[i], segments[j], uv_tolerance, checks))
          return Return::Err(
              checks < 8
                  ? Limit()
                  : Failure(
                        "Analytic trim bounds intersect in parameter space"));
      }
    for (int shift_u = -1; shift_u <= 1; ++shift_u)
      for (int shift_v = (s.kind == Surface::Kind::kTorus ? -1 : 0);
           shift_v <= (s.kind == Surface::Kind::kTorus ? 1 : 0); ++shift_v) {
        if (shift_u == 0 && shift_v == 0) continue;
        I global_u = segments.front().uv.box[0],
          global_v = segments.front().uv.box[1];
        for (const auto& p : segments) {
          global_u = Hull(global_u, p.uv.box[0]);
          global_v = Hull(global_v, p.uv.box[1]);
        }
        if ((shift_u &&
             global_u.high - global_u.low + uv_tolerance / s.u_scale <
                 2 * kPi) ||
            (shift_v &&
             global_v.high - global_v.low + uv_tolerance / s.v_scale < 2 * kPi))
          continue;
        for (const auto& a : segments)
          for (auto c : segments) {
            const auto du = shift_u * 2 * kPi, dv = shift_v * 2 * kPi;
            c.uv.box[0] = b::Add(c.uv.box[0], b::Exact(du));
            c.uv.box[1] = b::Add(c.uv.box[1], b::Exact(dv));
            c.a[0] += du;
            c.c[0] += du;
            c.a[1] += dv;
            c.c[1] += dv;
            if (!CertifySeparate(s, a, c, uv_tolerance, checks))
              return Return::Err(
                  checks < 8
                      ? Limit()
                      : Failure("Analytic trim intersects a periodic copy"));
          }
      }
  }
  return Return::Ok(true);
}
}  // namespace
Result<AnalyticPatch> ValidateAnalyticPatch(std::span<const PlanarCurve> curves,
                                            const GeometryPayload& payload,
                                            bool natural_sense,
                                            Vector3 volume_origin,
                                            double tolerance,
                                            uint64_t& checks) {
  using Return = Result<AnalyticPatch>;
  if (!std::isfinite(tolerance) || tolerance <= 0 || curves.empty())
    return Return::Err(
        Failure("Analytic trim needs finite positive tolerance and bounds"));
  const auto prepared = ReadSurface(payload, volume_origin, tolerance);
  if (!prepared.ok()) return Return::Err(prepared.error());
  const auto& s = prepared.value();
  const auto source = Pieces(curves, s, checks);
  if (!source.ok()) return Return::Err(source.error());
  std::vector<Segment> segments;
  std::array<long double, 2> anchor{};
  for (const auto& initial : source.value()) {
    std::vector<Piece> pending{initial};
    while (!pending.empty()) {
      if (!b::Spend(checks, 32)) return Return::Err(Limit());
      const auto p = pending.back();
      pending.pop_back();
      const auto a = EndUV(s, p, 0, anchor), c = EndUV(s, p, p.degree, a);
      Segment segment{p, PieceBounds(s, p, a), a, c};
      const bool small =
          b::Valid(segment.uv.box[0]) &&
          segment.uv.box[0].high - segment.uv.box[0].low < .15L &&
          (s.kind != Surface::Kind::kTorus ||
           (b::Valid(segment.uv.box[1]) &&
            segment.uv.box[1].high - segment.uv.box[1].low < .15L));
      if (small && Regular(s, segment) && Membership(s, p, tolerance)) {
        if (segments.size() >= 100000) return Return::Err(Limit());
        segments.push_back(segment);
        anchor = c;
        continue;
      }
      if (p.depth >= 20)
        return Return::Err(Failure(
            "Analytic trim has no regular surface parameter enclosure"));
      const auto [left, right] = Split(p);
      pending.push_back(right);
      pending.push_back(left);
    }
  }
  if (segments.size() < 3)
    return Return::Err(Failure("Analytic trim needs a closed regular loop"));
  // Continuation chooses each angular lift once. A contractible patch must
  // close in this same chart; translated copies are checked separately.
  const auto first = segments.front().a, last = segments.back().c;
  const auto begin = Scaled(s, first), end = Scaled(s, last);
  const double uv_tolerance = 4 * tolerance;
  if (std::hypot(begin[0] - end[0], begin[1] - end[1]) > uv_tolerance)
    return Return::Err(Failure("Analytic trim winds around a periodic chart"));
  const auto simple = ValidateLoop(s, segments, uv_tolerance, checks);
  if (!simple.ok()) return Return::Err(simple.error());
  I urange = segments.front().uv.box[0], vrange = segments.front().uv.box[1];
  long double area2 = 0, error = 0;
  for (const auto& p : segments) {
    urange = Hull(urange, p.uv.box[0]);
    vrange = Hull(vrange, p.uv.box[1]);
    area2 += (p.a[0] - first[0]) * (p.c[1] - first[1]) -
             (p.a[1] - first[1]) * (p.c[0] - first[0]);
    error += 2 * (p.uv.box[0].high - p.uv.box[0].low) *
             (p.uv.box[1].high - p.uv.box[1].low);
  }
  if (urange.high - urange.low >= 4 * kPi ||
      (s.kind == Surface::Kind::kTorus && vrange.high - vrange.low >= 4 * kPi))
    return Return::Err(
        Failure("Analytic trim exceeds the periodic comparison domain"));
  if (s.kind == Surface::Kind::kCone &&
      b::Add(b::Exact(s.radius), b::Mul(b::Exact(s.slope), vrange)).low <=
          tolerance)
    return Return::Err(Failure("Analytic trim reaches the cone apex"));
  if ((natural_sense ? area2 : -area2) <= error)
    return Return::Err(
        Failure("Analytic trim winding is unresolved or reversed"));
  // Integration is used only to bound signed volume; STEP keeps the analytic
  // surface and the original (or separately certified recovered) edge curves.
  const long double scale =
      s.kind == Surface::Kind::kTorus
          ? s.major + s.radius
          : std::max({s.radius, s.major,
                      std::abs(static_cast<double>(vrange.low)),
                      std::abs(static_cast<double>(vrange.high)), tolerance});
  const auto flux =
      Integrate(s, segments, scale * scale * scale * 1e-3L, checks);
  if (!flux.ok()) return Return::Err(flux.error());
  const auto volume = b::Mul(flux.value(), b::Exact(natural_sense ? -2 : 2));
  return Return::Ok({volume, volume_origin});
}
}  // namespace openswstep::internal
