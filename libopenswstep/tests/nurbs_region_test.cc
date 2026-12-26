// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/nurbs_region.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

namespace openswstep {
namespace {
using namespace openparasolid;
constexpr double kPi = std::numbers::pi;
constexpr double kRadius = .02, kHeight = .03, kTolerance = 1e-6;

// A half cylinder around Z as two rational quarters; U around, V upwards. Its
// natural normal points outwards.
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
      const double w = i % 2 ? std::sqrt(.5) : 1;
      s.controls.values.insert(
          s.controls.values.end(),
          {w * kRadius * corners[i][0], w * kRadius * corners[i][1],
           w * j * kHeight, w});
    }
  return s;
}
Vector3 At(double angle, double z) {
  return {kRadius * std::cos(angle), kRadius * std::sin(angle), z};
}
// The oblique section z = middle + slope * y of the cylinder.
EllipseGeometry Section(double middle, double slope) {
  const double length = std::hypot(1, slope);
  return {{0, 0, middle},
          {0, -slope / length, 1 / length},
          {0, 1 / length, slope / length},
          kRadius * length,
          kRadius};
}
// The parameter of an ellipse from Section() at an angle around Z. Its major
// axis is above Y, so that it runs a quarter turn behind the angle.
double Behind(double angle) { return angle - kPi / 2; }
struct Loop {
  std::vector<GeometryPayload> geometry;
  std::vector<std::array<double, 2>> range;
  std::vector<internal::PlanarCurve> Curves(bool reversed = false) const {
    std::vector<internal::PlanarCurve> out;
    for (std::size_t i = 0; i < geometry.size(); ++i) {
      const auto k = reversed ? geometry.size() - 1 - i : i;
      out.push_back({&geometry[k], range[k][reversed ? 1 : 0],
                     range[k][reversed ? 0 : 1]});
    }
    return out;
  }
};
constexpr double kFrom = .4, kTo = 2.6, kSlope = .3;
// Counterclockwise as seen from outside: a circle, a line, an oblique ellipse
// and a line.
Loop Outer(double off = 0) {
  Loop out;
  const auto z = [](double angle) {
    return .02 + kSlope * kRadius * std::sin(angle);
  };
  out.geometry = {
      CircleGeometry{{0, 0, .005}, {0, 0, 1}, {1, 0, 0}, kRadius + off},
      LineGeometry{At(kTo, .005), {0, 0, 1}}, Section(.02, kSlope),
      LineGeometry{At(kFrom, .005), {0, 0, 1}}};
  out.range = {{kFrom, kTo},
               {0, z(kTo) - .005},
               {Behind(kTo), Behind(kFrom)},
               {z(kFrom) - .005, 0}};
  return out;
}
// A rhombus of four helices, clockwise from outside.
Loop Hole(double center, double width = .2) {
  Loop out;
  const double z = .013, rise = .003;
  const std::vector<std::array<double, 2>> corners{{center - width, z},
                                                   {center, z + rise},
                                                   {center + width, z},
                                                   {center, z - rise}};
  for (unsigned i = 0; i < 4; ++i) {
    const auto a = corners[i], c = corners[(i + 1) % 4];
    NurbsCurveGeometry s;
    s.axis.degree = 3;
    s.controls.dimension = 3;
    constexpr unsigned kSpans = 16;
    for (unsigned k = 0; k <= kSpans; ++k) {
      const double t = static_cast<double>(k) / kSpans,
                   u = std::lerp(a[0], c[0], t),
                   turn = (c[0] - a[0]) / kSpans / 3,
                   up = (c[1] - a[1]) / kSpans / 3;
      const auto p = At(u, std::lerp(a[1], c[1], t));
      const auto add = [&](double h) {
        s.controls.values.insert(
            s.controls.values.end(),
            {p.x - h * turn * p.y, p.y + h * turn * p.x, p.z + h * up});
      };
      if (k) add(-1);
      add(0);
      if (k < kSpans) add(1);
      s.axis.knots.push_back(t);
      s.axis.multiplicities.push_back(k % kSpans ? 3 : 4);
    }
    s.axis.control_count = static_cast<uint32_t>(s.controls.values.size() / 3);
    out.geometry.emplace_back(std::move(s));
    out.range.push_back({0, 1});
  }
  return out;
}
Result<internal::NurbsRegion> Validate(
    const std::vector<std::vector<internal::PlanarCurve>>& loops,
    bool natural = true, uint64_t checks = 1000000000) {
  return internal::ValidateNurbsRegion(loops, HalfCylinder(), natural, {},
                                       kTolerance, checks);
}
// (p - origin) . n is the radius everywhere, so that the integral is the
// radius times the area.
double OuterArea() {
  return kRadius * ((.02 - .005) * (kTo - kFrom) +
                    kSlope * kRadius * (std::cos(kFrom) - std::cos(kTo)));
}
constexpr double kHoleArea = kRadius * 2 * .2 * .003;

TEST(NurbsRegion, EnclosesTheVolumeOfATrimmedFace) {
  const auto outer = Outer();
  for (const bool natural : {true, false}) {
    const auto region = Validate({outer.Curves(!natural)}, natural);
    ASSERT_TRUE(region.ok()) << region.error().message;
    const auto volume6 = region.value().patch.volume6;
    const double exact = 2 * kRadius * OuterArea();
    EXPECT_LE(volume6.low, exact);
    EXPECT_GE(volume6.high, exact);
    EXPECT_LE(volume6.high - volume6.low, .25 * exact);
  }
}
TEST(NurbsRegion, SubtractsHolesInAnyOrder) {
  const auto outer = Outer(), first = Hole(1), second = Hole(1.9);
  for (const bool outer_first : {true, false}) {
    std::vector<std::vector<internal::PlanarCurve>> loops{
        outer.Curves(), first.Curves(), second.Curves()};
    if (!outer_first) std::swap(loops[0], loops[2]);
    const auto region = Validate(loops);
    ASSERT_TRUE(region.ok()) << region.error().message;
    EXPECT_EQ(region.value().outer_loop, outer_first ? 0u : 2u);
    const auto volume6 = region.value().patch.volume6;
    const double exact = 2 * kRadius * (OuterArea() - 2 * kHoleArea);
    EXPECT_LE(volume6.low, exact);
    EXPECT_GE(volume6.high, exact);
  }
}
TEST(NurbsRegion, ReachesASideThatIsAPoint) {
  // A half cone around Z between its apex and the plane z = kLow + kSlope * y.
  constexpr double kLow = .01;
  auto cone = HalfCylinder();
  for (unsigned i = 0; i < 5; ++i)
    cone.controls.values[8 * i + 4] = cone.controls.values[8 * i + 5] = 0;
  const auto cut = [](double angle) {
    const double r = kRadius * (1 - kLow / kHeight) /
                     (1 + kRadius * kSlope * std::sin(angle) / kHeight);
    return Vector3{r * std::cos(angle), r * std::sin(angle),
                   kHeight * (1 - r / kRadius)};
  };
  NurbsCurveGeometry section;
  section.axis.degree = 3;
  section.controls.dimension = 3;
  constexpr unsigned kSpans = 32;
  constexpr double kStep = 1e-5;
  for (unsigned k = 0; k <= kSpans; ++k) {
    const double angle = std::lerp(kFrom, kTo, double(k) / kSpans),
                 third = (kTo - kFrom) / kSpans / 3;
    const auto p = cut(angle), a = cut(angle - kStep), c = cut(angle + kStep);
    for (const double h : {-third, 0., third}) {
      if ((k == 0 && h < 0) || (k == kSpans && h > 0)) continue;
      const double f = h / (2 * kStep);
      section.controls.values.insert(
          section.controls.values.end(),
          {p.x + f * (c.x - a.x), p.y + f * (c.y - a.y),
           p.z + f * (c.z - a.z)});
    }
    section.axis.knots.push_back(angle);
    section.axis.multiplicities.push_back(k % kSpans ? 3 : 4);
  }
  section.axis.control_count =
      static_cast<uint32_t>(section.controls.values.size() / 3);
  Loop loop;
  const auto side = [](Vector3 p) {
    const Vector3 d{-p.x, -p.y, kHeight - p.z};
    const double length = std::hypot(d.x, d.y, d.z);
    return std::pair{
        LineGeometry{p, {d.x / length, d.y / length, d.z / length}}, length};
  };
  const auto last = side(cut(kTo)), first = side(cut(kFrom));
  loop.geometry = {section, last.first, first.first};
  loop.range = {{kFrom, kTo}, {0, last.second}, {first.second, 0}};
  // The distance of the tangent planes from the origin times the area.
  const double slant = std::hypot(kRadius, kHeight);
  double area = 0;
  constexpr unsigned kSteps = 20000;
  for (unsigned i = 0; i < kSteps; ++i) {
    const auto p = cut(std::lerp(kFrom, kTo, (i + .5) / kSteps));
    area +=
        (p.x * p.x + p.y * p.y) / 2 * slant / kRadius * (kTo - kFrom) / kSteps;
  }
  const double exact = 2 * kRadius * kHeight / slant * area;
  for (const bool natural : {true, false}) {
    uint64_t checks = 1000000000;
    const std::vector<std::vector<internal::PlanarCurve>> loops{
        loop.Curves(!natural)};
    const auto region = internal::ValidateNurbsRegion(loops, cone, natural, {},
                                                      kTolerance, checks);
    ASSERT_TRUE(region.ok()) << region.error().message;
    const auto volume6 = region.value().patch.volume6;
    EXPECT_LE(volume6.low, exact);
    EXPECT_GE(volume6.high, exact);
    EXPECT_LE(volume6.high - volume6.low, .5 * exact);
  }
}
TEST(NurbsRegion, RejectsInvalidLoops) {
  const auto outer = Outer(), hole = Hole(1), near = Hole(1.3),
             outside = Hole(.45);
  EXPECT_FALSE(Validate({}).ok());
  // Against the direction of the face.
  EXPECT_FALSE(Validate({outer.Curves(true)}).ok());
  EXPECT_FALSE(Validate({outer.Curves()}, false).ok());
  EXPECT_FALSE(Validate({outer.Curves(), hole.Curves(true)}).ok());
  // Holes that cross each other or the outer loop.
  EXPECT_FALSE(Validate({outer.Curves(), hole.Curves(), near.Curves()}).ok());
  EXPECT_FALSE(Validate({outer.Curves(), outside.Curves()}).ok());
  // An open loop.
  auto open = outer.Curves();
  open.pop_back();
  EXPECT_FALSE(Validate({open}).ok());
}
TEST(NurbsRegion, RejectsEdgesBesideTheSurface) {
  const auto near = Outer(kTolerance / 8), far = Outer(kTolerance);
  EXPECT_TRUE(Validate({near.Curves()}).ok());
  EXPECT_FALSE(Validate({far.Curves()}).ok());
}
TEST(NurbsRegion, StopsAtTheWorkLimit) {
  const auto outer = Outer();
  const auto region = Validate({outer.Curves()}, true, 100000);
  ASSERT_FALSE(region.ok());
  EXPECT_EQ(region.error().code, ErrorCode::kResourceLimit);
}
}  // namespace
}  // namespace openswstep
