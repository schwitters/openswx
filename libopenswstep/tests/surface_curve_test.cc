// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/surface_curve.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <utility>
#include <vector>

#include "openparasolid/evaluate.h"

namespace openswstep {
namespace {
using namespace openparasolid;
constexpr double kRadius = .017, kHeight = .03, kAllowance = 2.5e-7;

// A half cylinder around Z as two rational quarters; U around, V upwards.

NurbsSurfaceGeometry HalfCylinder() {
  NurbsSurfaceGeometry s;
  s.u.degree = 2;
  s.u.control_count = 5;
  s.u.knots = {0, .5, 1};
  s.u.multiplicities = {3, 2, 3};
  s.v.degree = 1;
  s.v.control_count = 2;
  s.v.knots = {0, 1};
  s.v.multiplicities = {2, 2};
  s.controls.dimension = 4;
  s.controls.rational = true;
  const double corners[5][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}};
  for (unsigned i = 0; i < 5; ++i)
    for (unsigned j = 0; j < 2; ++j) {
      const double w = i % 2 ? std::sqrt(.5) : 1, r = kRadius;
      s.controls.values.insert(
          s.controls.values.end(),
          {w * r * corners[i][0], w * r * corners[i][1], w * j * kHeight, w});
    }
  return s;
}
// A cubic Hermite spline through a curve with period free parameter 0..1.
NurbsCurveGeometry Spline(const std::function<Vector3(double)>& f,
                          unsigned spans) {
  NurbsCurveGeometry c;
  c.axis.degree = 3;
  c.controls.dimension = 3;
  constexpr double e = 1e-5;
  const auto slope = [&](double t) {
    const auto a = f(t - e), d = f(t + e);
    return Vector3{(d.x - a.x) / (2 * e), (d.y - a.y) / (2 * e),
                   (d.z - a.z) / (2 * e)};
  };
  auto& v = c.controls.values;
  const auto start = f(0);
  v = {start.x, start.y, start.z};
  c.axis.knots = {0};
  c.axis.multiplicities = {4};
  for (unsigned i = 0; i < spans; ++i) {
    const double a = double(i) / spans, d = double(i + 1) / spans,
                 h = (d - a) / 3;
    const auto p = f(a), q = f(d), s = slope(a), t = slope(d);
    v.insert(v.end(),
             {p.x + h * s.x, p.y + h * s.y, p.z + h * s.z, q.x - h * t.x,
              q.y - h * t.y, q.z - h * t.z, q.x, q.y, q.z});
    c.axis.knots.push_back(d);
    c.axis.multiplicities.push_back(3);
  }
  c.axis.multiplicities.back() = 4;
  c.axis.control_count = static_cast<uint32_t>(v.size() / 3);
  return c;
}
// Climbs around the cylinder, `outside` times off its surface.
std::function<Vector3(double)> Wave(double outside = 0) {
  return [=](double t) {
    const double a = .3 + 2.4 * t, r = kRadius + outside;
    return Vector3{r * std::cos(a), r * std::sin(a),
                   .012 + .006 * std::sin(3 * t)};
  };
}
double LargestDistance(const NurbsSurfaceGeometry& s,
                       const NurbsCurveGeometry& c,
                       const NurbsCurveGeometry& q) {
  double out = 0;
  std::size_t span = 0;
  for (unsigned i = 0; i <= 5000; ++i) {
    const double t = i / 5000.;
    while (span + 2 < q.axis.knots.size() && t > q.axis.knots[span + 1]) ++span;
    const double low = q.axis.knots[span], high = q.axis.knots[span + 1],
                 x = (t - low) / (high - low), y = 1 - x;
    const double w[4] = {y * y * y, 3 * x * y * y, 3 * x * x * y, x * x * x};
    double u = 0, v = 0;
    for (unsigned k = 0; k < 4; ++k) {
      u += w[k] * q.controls.values[2 * (3 * span + k)];
      v += w[k] * q.controls.values[2 * (3 * span + k) + 1];
    }
    const auto p = EvaluateSurface(GeometryPayload{s}, u, v);
    const auto on = EvaluateCurve(GeometryPayload{c}, t);
    EXPECT_TRUE(p.ok() && on.ok());
    if (!p.ok() || !on.ok()) return 1;
    const auto a = p.value().position, d = on.value().position;
    out = std::max(out, std::hypot(a.x - d.x, a.y - d.y, a.z - d.z));
  }
  return out;
}
TEST(SurfaceCurve, FollowsACurveAcrossKnots) {
  const auto surface = HalfCylinder();
  const auto curve = Spline(Wave(), 40);
  uint64_t checks = 100000000;
  const auto q = internal::FitSurfaceCurve(surface, curve, kAllowance, checks);
  ASSERT_TRUE(q.ok()) << q.error().message;
  EXPECT_LE(LargestDistance(surface, curve, q.value()), kAllowance);
  EXPECT_EQ(q.value().axis.knots.front(), 0);
  EXPECT_EQ(q.value().axis.knots.back(), 1);
}
TEST(SurfaceCurve, MeasuresTheDistanceFromTheSurface) {
  const auto surface = HalfCylinder();
  for (const double outside : {.5 * kAllowance, 2 * kAllowance}) {
    uint64_t checks = 100000000;
    const auto q = internal::FitSurfaceCurve(surface, Spline(Wave(outside), 40),
                                             kAllowance, checks);
    EXPECT_EQ(q.ok(), outside < kAllowance) << outside;
  }
}
TEST(SurfaceCurve, FindsTheFootPointsOfACurveBesideASide) {
  // Along the side U = 0, but outside of the domain.
  const auto surface = HalfCylinder();
  constexpr double kBeside = .6 * kAllowance;
  const auto beside = [](double t) {
    return Vector3{kRadius, -kBeside, kHeight * (.1 + .8 * t * t)};
  };
  uint64_t checks = 100000000;
  const auto q =
      internal::FitSurfaceCurve(surface, Spline(beside, 3), kAllowance, checks);
  ASSERT_TRUE(q.ok()) << q.error().message;
  // Without exact foot points, the curve jumps and needs many more pieces.
  EXPECT_EQ(q.value().axis.knots.size(), 4u);
  const auto &values = q.value().controls.values;
  for (std::size_t i = 0; i < values.size(); i += 2) {
    EXPECT_NEAR(values[i], 0, 1e-9);
    if (i)
      EXPECT_GT(values[i + 1], values[i - 1] - 1e-9);
  }
}
TEST(SurfaceCurve, RejectsADeviationBetweenSamples) {
  // A bump that is much shorter than one span of the curve.
  const auto surface = HalfCylinder();
  const auto bump = [](double t) {
    const double d = (t - .5) / .002;
    return Wave(4 * kAllowance * std::exp(-d * d))(t);
  };
  uint64_t checks = 100000000;
  EXPECT_FALSE(
      internal::FitSurfaceCurve(surface, Spline(bump, 2000), kAllowance, checks)
          .ok());
}
TEST(SurfaceCurve, RejectsCurvesBeyondTheDomain) {
  const auto surface = HalfCylinder();
  const auto above = [](double t) {
    const double a = .5 + t;
    return Vector3{kRadius * std::cos(a), kRadius * std::sin(a),
                   kHeight - .002 + .004 * t};
  };
  uint64_t checks = 100000000;
  EXPECT_FALSE(
      internal::FitSurfaceCurve(surface, Spline(above, 40), kAllowance, checks)
          .ok());
}
TEST(SurfaceCurve, FollowsAnExactRationalArc) {
  const auto surface = HalfCylinder();
  // An arc around the axis, moved out by `outside`.
  for (const double outside : {0., 2 * kAllowance}) {
    const double from = .3, to = 1.4, half = (to - from) / 2,
                 r = kRadius + outside, w = std::cos(half);
    NurbsCurveGeometry arc;
    arc.axis.degree = 2;
    arc.axis.control_count = 3;
    arc.axis.knots = {0, 1};
    arc.axis.multiplicities = {3, 3};
    arc.controls.dimension = 4;
    arc.controls.rational = true;
    arc.controls.values = {
        r * std::cos(from),        r * std::sin(from),        .01,     1,
        r * std::cos(from + half), r * std::sin(from + half), w * .01, w,
        r * std::cos(to),          r * std::sin(to),          .01,     1};
    uint64_t checks = 100000000;
    const auto q = internal::FitSurfaceCurve(surface, arc, kAllowance, checks);
    EXPECT_EQ(q.ok(), outside == 0);
    if (q.ok()) EXPECT_LE(LargestDistance(surface, arc, q.value()), kAllowance);
  }
}
TEST(SurfaceCurve, StopsAtTheWorkLimit) {
  uint64_t checks = 1000;
  const auto q = internal::FitSurfaceCurve(HalfCylinder(), Spline(Wave(), 40),
                                           kAllowance, checks);
  ASSERT_FALSE(q.ok());
  EXPECT_EQ(q.error().code, ErrorCode::kResourceLimit);
}
}  // namespace
}  // namespace openswstep
