// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/nurbs_region.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "../src/nurbs_patch.h"

namespace openswstep {
namespace {
using namespace openparasolid;
constexpr double kPi = std::numbers::pi;
constexpr double kRadius = .02, kHeight = .03, kTolerance = 1e-6;

// A half cylinder around Z as two rational quarters; U around, V upwards. Its
// natural normal points outwards.
NurbsSurfaceGeometry HalfCylinder(double bottom = 0, double top = kHeight) {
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
           w * (j ? top : bottom), w});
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
TEST(NurbsRegion, AcceptsTolerantEdgesBesideTheSurface) {
  // The lower circle has another radius than the cylinder.
  for (const double off : {.2, .6, .9, -.9})
    EXPECT_TRUE(Validate({Outer(off * kTolerance).Curves()}).ok()) << off;
  for (const double off : {1.1, -1.1, 5.})
    EXPECT_FALSE(Validate({Outer(off * kTolerance).Curves()}).ok()) << off;
}
TEST(NurbsRegion, AcceptsAccurateEdgesCloseToEachOther) {
  // A strip between two circles, as wide as `width`.
  const auto validate = [](double width, double off) {
    auto strip = Outer(off);
    strip.geometry[2] =
        CircleGeometry{{0, 0, .005 + width}, {0, 0, 1}, {1, 0, 0}, kRadius};
    strip.range[1] = {0, width};
    strip.range[2] = {kTo, kFrom};
    strip.range[3] = {width, 0};
    return Validate({strip.Curves()}).ok();
  };
  for (const double width : {2., 3., 10.})
    EXPECT_TRUE(validate(width * kTolerance, 0)) << width;
  EXPECT_FALSE(validate(.5 * kTolerance, 0));
  // An edge beside the surface needs more room.
  EXPECT_FALSE(validate(2 * kTolerance, .9 * kTolerance));
  EXPECT_TRUE(validate(10 * kTolerance, .9 * kTolerance));
}
// The groove of a thread: a half circle that moves along a helix.
NurbsSurfaceGeometry Thread(double pitch, unsigned turns) {
  constexpr unsigned kAround = 8, kArc = 4;  // spans of a turn and the profile
  constexpr double kTube = .35e-3, kCenter = 4.65e-3;
  NurbsSurfaceGeometry s;
  s.u.degree = s.v.degree = 3;
  s.controls.dimension = 3;
  // Bezier controls of the arc, relative to the center: outwards and upwards.
  std::vector<std::array<double, 2>> arc;
  const double h = kPi / kArc, leg = 4. / 3 * std::tan(h / 4);
  for (unsigned i = 0; i <= kArc; ++i) {
    const double a = i * h, x = kTube * std::cos(a), z = -kTube * std::sin(a);
    if (i) arc.push_back({x - leg * z, z + leg * x});
    arc.push_back({x, z});
    if (i < kArc) arc.push_back({x + leg * z, z - leg * x});
    s.u.knots.push_back(a);
    s.u.multiplicities.push_back(i % kArc ? 3 : 4);
  }
  const unsigned spans = kAround * turns;
  const double g = 2 * kPi / kAround, turn = 4. / 3 * std::tan(g / 4);
  for (const auto& [x, z] : arc)
    for (unsigned j = 0; j <= spans; ++j) {
      const double c = std::cos(j * g), d = std::sin(j * g), r = kCenter + x,
                   up = z + pitch * j / kAround;
      for (const int side : {-1, 0, 1}) {
        if ((!j && side < 0) || (j == spans && side > 0)) continue;
        s.controls.values.insert(
            s.controls.values.end(),
            {r * (c - side * turn * d), r * (d + side * turn * c),
             up + side * pitch / kAround / 3});
      }
    }
  for (unsigned j = 0; j <= spans; ++j) {
    s.v.knots.push_back(j * g);
    s.v.multiplicities.push_back(j % spans ? 3 : 4);
  }
  s.u.control_count = static_cast<uint32_t>(arc.size());
  s.v.control_count = 3 * spans + 1;
  return s;
}
TEST(NurbsRegion, SeparatesTheTurnsOfThreads) {
  const auto certify = [](double pitch, bool coils) {
    const auto thread = Thread(pitch, 3);
    uint64_t checks = 1000000000;
    return internal::CertifyRegularNurbsSurface(
               thread,
               {thread.u.knots.front(), thread.u.knots.back(),
                thread.v.knots.front(), thread.v.knots.back()},
               kTolerance, checks, false, coils)
        .ok();
  };
  EXPECT_FALSE(certify(.2e-3, false));
  EXPECT_TRUE(certify(.2e-3, true));
  // All turns lie on each other.
  EXPECT_FALSE(certify(0, true));
}
TEST(NurbsRegion, AcceptsSpringsAsPatches) {
  const auto spring = Thread(.8e-3, 3);
  const std::size_t nu = spring.u.control_count, nv = spring.v.control_count;
  // The sides in the order of the loop: along U, V, and back.
  std::vector<GeometryPayload> sides;
  std::vector<internal::PlanarCurve> loop;
  for (const auto& [along_u, at] :
       {std::pair{true, std::size_t{0}}, std::pair{false, nu - 1},
        std::pair{true, nv - 1}, std::pair{false, std::size_t{0}}}) {
    NurbsCurveGeometry side;
    side.axis = along_u ? spring.u : spring.v;
    side.controls.dimension = 3;
    for (std::size_t i = 0; i < (along_u ? nu : nv); ++i) {
      const auto from = spring.controls.values.begin() +
                        static_cast<std::ptrdiff_t>(
                            3 * (along_u ? i * nv + at : at * nv + i));
      side.controls.values.insert(side.controls.values.end(), from, from + 3);
    }
    sides.push_back(side);
  }
  for (std::size_t i = 0; i < 4; ++i) {
    const auto& knots = std::get<NurbsCurveGeometry>(sides[i]).axis.knots;
    loop.push_back({&sides[i], i < 2 ? knots.front() : knots.back(),
                    i < 2 ? knots.back() : knots.front()});
  }
  uint64_t checks = 200000000;
  const auto patch =
      internal::ValidateNurbsPatch(loop, spring, true, {}, kTolerance, checks);
  EXPECT_TRUE(patch.ok()) << patch.error().message;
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
// Extrudes a closed section of rational quadratic arcs along Z. U runs around
// it, V upwards.
NurbsSurfaceGeometry Tube(const std::vector<std::array<double, 2>>& corners) {
  NurbsSurfaceGeometry s;
  const auto arcs = static_cast<unsigned>(corners.size() / 2);
  s.u.degree = 2;
  s.u.control_count = 2 * arcs + 1;
  for (unsigned i = 0; i <= arcs; ++i) {
    s.u.knots.push_back(static_cast<double>(i) / arcs);
    s.u.multiplicities.push_back(i % arcs ? 2 : 3);
  }
  s.u.closed = s.u.periodic = true;
  s.v.degree = 1;
  s.v.control_count = 2;
  s.v.knots = {0, 1};
  s.v.multiplicities = {2, 2};
  s.controls.dimension = 4;
  s.controls.rational = true;
  for (unsigned i = 0; i <= 2 * arcs; ++i)
    for (unsigned j = 0; j < 2; ++j) {
      const double w = i % 2 ? std::sqrt(.5) : 1;
      const auto& at = corners[i % corners.size()];
      s.controls.values.insert(
          s.controls.values.end(),
          {w * kRadius * at[0], w * kRadius * at[1], w * j * kHeight, w});
    }
  return s;
}
NurbsSurfaceGeometry Cylinder() {
  return Tube(
      {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}});
}
NurbsSurfaceGeometry SwapParameters(const NurbsSurfaceGeometry& s) {
  auto out = s;
  std::swap(out.u, out.v);
  for (std::size_t i = 0; i < s.u.control_count; ++i)
    for (std::size_t j = 0; j < s.v.control_count; ++j)
      for (std::size_t k = 0; k < 4; ++k)
        out.controls.values[(j * s.u.control_count + i) * 4 + k] =
            s.controls.values[(i * s.v.control_count + j) * 4 + k];
  return out;
}
// A circle below and an oblique ellipse above, which consists of two edges.
// Counterclockwise below and clockwise above, as seen from outside.
std::array<Loop, 2> Rings(double phase = 0) {
  std::array<Loop, 2> out;
  out[0].geometry = {
      CircleGeometry{{0, 0, .005}, {0, 0, 1}, {1, 0, 0}, kRadius}};
  out[0].range = {{phase, phase + 2 * kPi}};
  out[1].geometry = {Section(.02, kSlope), Section(.02, kSlope)};
  out[1].range = {{phase + 2 * kPi, phase + 2.5}, {phase + 2.5, phase}};
  return out;
}
TEST(NurbsBand, EnclosesTheVolumeBetweenTwoRings) {
  // The slope of the upper ring cancels out.
  const double expected = 2 * kRadius * kRadius * 2 * kPi * .015;
  for (const double phase : {0., .7, -2.})
    for (const bool swapped : {false, true})
      for (const bool natural : {true, false}) {
        const auto rings = Rings(phase);
        // Swapping the parameters turns the natural normal inwards.
        const bool reversed = natural == swapped;
        const std::vector loops{rings[0].Curves(reversed),
                                rings[1].Curves(reversed)};
        const auto surface = swapped ? SwapParameters(Cylinder()) : Cylinder();
        uint64_t checks = 1000000000;
        const auto band = internal::ValidateNurbsBand(loops, surface, natural,
                                                      {}, kTolerance, checks);
        ASSERT_TRUE(band.ok())
            << phase << swapped << natural << ": " << band.error().message;
        EXPECT_FALSE(band.value().outer_loop);
        // The complete surface is kept.
        EXPECT_EQ(band.value().patch.surface.controls.values,
                  surface.controls.values);
        const auto& volume = band.value().patch.volume6;
        const double sign = swapped ? -1 : 1;
        EXPECT_LE(volume.low, sign * expected);
        EXPECT_GE(volume.high, sign * expected);
        // The bounds must decide the orientation of a closed shell.
        EXPECT_LT(volume.high - volume.low, expected);
      }
}
Result<NurbsSurfaceGeometry> Extend(const Loop& loop,
                                    const NurbsSurfaceGeometry& surface,
                                    uint64_t checks = 1000000000) {
  const std::vector<std::vector<internal::PlanarCurve>> loops{loop.Curves()};
  return internal::ExtendNurbsSurface(loops, surface, kTolerance, checks);
}
TEST(NurbsExtension, ContinuesSidesUpToTheLoops) {
  // The loop reaches from .005 to .026.
  const auto outer = Outer();
  for (const auto& [bottom, top] :
       {std::array{0., .022}, std::array{.007, .03}, std::array{.007, .022}})
    for (const bool swapped : {false, true}) {
      SCOPED_TRACE(::testing::Message() << bottom << ' ' << top << swapped);
      const auto natural = HalfCylinder(bottom, top),
                 surface = swapped ? SwapParameters(natural) : natural;
      const std::vector<std::vector<internal::PlanarCurve>> loops{
          outer.Curves(swapped)};
      uint64_t checks = 1000000000;
      EXPECT_FALSE(internal::ValidateNurbsRegion(loops, surface, true, {},
                                                 kTolerance, checks)
                       .ok());
      const auto extended = Extend(outer, surface);
      ASSERT_TRUE(extended.ok()) << extended.error().message;
      const auto& s = extended.value();
      const auto &along = swapped ? s.u : s.v, &around = swapped ? s.v : s.u;
      EXPECT_EQ(along.knots.front() < 0, bottom > .005);
      EXPECT_EQ(along.knots.back() > 1, top < .026);
      EXPECT_EQ(around.knots, natural.u.knots);
      // The given part keeps its parameters.
      for (const double u : {0., .3, 1.})
        for (const double v : {0., .6, 1.}) {
          const auto before = EvaluateSurface(surface, u, v),
                     after = EvaluateSurface(s, u, v);
          ASSERT_TRUE(before.ok() && after.ok());
          const auto &p = before.value().position, &q = after.value().position;
          EXPECT_NEAR(std::hypot(p.x - q.x, p.y - q.y, p.z - q.z), 0, 1e-15);
        }
      const auto region =
          internal::ValidateNurbsRegion(loops, s, true, {}, kTolerance, checks);
      ASSERT_TRUE(region.ok()) << region.error().message;
      const double exact = (swapped ? -2 : 2) * kRadius * OuterArea();
      EXPECT_LE(region.value().patch.volume6.low, exact);
      EXPECT_GE(region.value().patch.volume6.high, exact);
    }
}
TEST(NurbsExtension, ContinuesCurvedSidesInStraightLines) {
  constexpr double kLow = .005, kHigh = .02, kBeyond = .002;
  // From a tangent plane at angle zero to the angle one on the cylinder.
  const auto loop = [](double off) {
    const auto circle = [](double z) {
      return CircleGeometry{{0, 0, z}, {0, 0, 1}, {1, 0, 0}, kRadius};
    };
    const auto line = [off](double z) {
      const double length = std::hypot(off, kBeyond);
      return LineGeometry{{kRadius, 0, z},
                          {off / length, -kBeyond / length, 0}};
    };
    const double length = std::hypot(off, kBeyond);
    Loop out;
    out.geometry = {line(kLow),
                    circle(kLow),
                    LineGeometry{At(1, 0), {0, 0, 1}},
                    circle(kHigh),
                    line(kHigh),
                    LineGeometry{{kRadius + off, -kBeyond, 0}, {0, 0, 1}}};
    out.range = {{length, 0}, {0, 1},      {kLow, kHigh},
                 {1, 0},      {0, length}, {kHigh, kLow}};
    return out;
  };
  const auto flat = loop(0);
  const auto extended = Extend(flat, HalfCylinder());
  ASSERT_TRUE(extended.ok()) << extended.error().message;
  EXPECT_LT(extended.value().u.knots.front(), 0);
  EXPECT_EQ(extended.value().u.knots.back(), 1);
  const std::vector<std::vector<internal::PlanarCurve>> loops{flat.Curves()};
  uint64_t checks = 1000000000;
  const auto region = internal::ValidateNurbsRegion(
      loops, extended.value(), true, {}, kTolerance, checks);
  ASSERT_TRUE(region.ok()) << region.error().message;
  // The tangent plane has the same distance from the axis.
  const double exact = 2 * kRadius * (kHigh - kLow) * (kRadius * 1 + kBeyond);
  EXPECT_LE(region.value().patch.volume6.low, exact);
  EXPECT_GE(region.value().patch.volume6.high, exact);
  // Beside the tangent plane.
  EXPECT_FALSE(Extend(loop(5 * kTolerance), HalfCylinder()).ok());
}
TEST(NurbsExtension, RejectsOtherLoopsAndSurfaces) {
  EXPECT_FALSE(Extend(Outer(), HalfCylinder()).ok());
  EXPECT_FALSE(Extend(Outer(5 * kTolerance), HalfCylinder(0, .022)).ok());
  Loop empty;
  empty.geometry = {LineGeometry{{0, 0, 0}, {0, 0, 1}}};
  empty.range = {{0, .01}};
  EXPECT_FALSE(Extend(empty, HalfCylinder()).ok());
  const std::vector<std::vector<internal::PlanarCurve>> missing{
      {{nullptr, 0, 1}}};
  uint64_t checks = 1000000000;
  EXPECT_FALSE(
      internal::ExtendNurbsSurface(missing, HalfCylinder(), kTolerance, checks)
          .ok());
  const auto limited = Extend(Outer(), HalfCylinder(0, .022), 10000);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
// A window on the tube around an angle, in the direction of `Outer`.
Loop Window(double at, double half, double low, double high) {
  const auto circle = [](double z) {
    return CircleGeometry{{0, 0, z}, {0, 0, 1}, {1, 0, 0}, kRadius};
  };
  const auto line = [](double u) {
    return LineGeometry{{kRadius * std::cos(u), kRadius * std::sin(u), 0},
                        {0, 0, 1}};
  };
  Loop loop;
  loop.geometry = {circle(low), line(at + half), circle(high), line(at - half)};
  loop.range = {
      {at - half, at + half}, {low, high}, {at + half, at - half}, {high, low}};
  return loop;
}
TEST(NurbsSeam, MovesAwayFromTheFace) {
  constexpr double kLow = .005, kHigh = .02, kHoleHalf = .2;
  const double around = .8;
  for (const double at : {0., .6, 3., 6.})
    for (const bool swapped : {false, true}) {
      const bool hole = swapped == (at < 1);
      SCOPED_TRACE(::testing::Message() << at << swapped << hole);
      const auto outer = Window(at, around, kLow, kHigh),
                 inner = Window(at + .3, kHoleHalf, .01, .015);
      std::vector<std::vector<internal::PlanarCurve>> loops{outer.Curves()};
      if (hole) loops.push_back(inner.Curves(true));
      const auto surface = swapped ? SwapParameters(Cylinder()) : Cylinder();
      uint64_t checks = 1000000000;
      const auto moved =
          internal::MoveNurbsSeam(loops, surface, kTolerance, checks);
      ASSERT_TRUE(moved.ok()) << moved.error().message;
      const auto region = internal::ValidateNurbsRegion(
          loops, moved.value(), !swapped, {}, kTolerance, checks);
      ASSERT_TRUE(region.ok()) << region.error().message;
      if (!hole) {
        EXPECT_TRUE(internal::ValidateNurbsPatch(loops[0], moved.value(),
                                                 !swapped, {}, kTolerance,
                                                 checks)
                        .ok());
      }
      // Swapping the parameters turns the natural normal inwards.
      const double expected =
          (swapped ? -2 : 2) * kRadius * kRadius *
          (2 * around * (kHigh - kLow) - (hole ? 2 * kHoleHalf * .005 : 0));
      const auto& volume = region.value().patch.volume6;
      EXPECT_LE(volume.low, expected);
      EXPECT_GE(volume.high, expected);
      // Without the move, the seam is in the way.
      EXPECT_EQ(internal::ValidateNurbsRegion(loops, surface, !swapped, {},
                                              kTolerance, checks)
                    .ok(),
                at == 3);
    }
  const auto window = Window(0, around, kLow, kHigh);
  const auto rings = Rings();
  uint64_t checks = 1000000000;
  const auto move = [&](const Loop& loop, const NurbsSurfaceGeometry& surface) {
    const std::vector<std::vector<internal::PlanarCurve>> loops{loop.Curves()};
    return internal::MoveNurbsSeam(loops, surface, kTolerance, checks).ok();
  };
  EXPECT_TRUE(move(window, Cylinder()));
  EXPECT_FALSE(move(window, HalfCylinder()));
  EXPECT_FALSE(move(rings[0], Cylinder()));
  // No room for a seam.
  EXPECT_FALSE(move(Window(0, 3.13, kLow, kHigh), Cylinder()));
}
TEST(NurbsBand, SubtractsWindows) {
  // The rings leave .005 to .014 free all around.
  constexpr double kHalf = .3, kLow = .008, kHigh = .012;
  const auto rings = Rings(.7);
  const auto first = Window(0, kHalf, kLow, kHigh),
             second = Window(2.5, kHalf, kLow, kHigh);
  const double expected =
      2 * kRadius * kRadius * (2 * kPi * .015 - 2 * 2 * kHalf * (kHigh - kLow));
  for (const bool swapped : {false, true})
    for (const bool ahead : {false, true}) {
      SCOPED_TRACE(::testing::Message() << swapped << ahead);
      // Windows run against the direction of an outer loop.
      std::vector loops{rings[0].Curves(swapped), rings[1].Curves(swapped),
                        first.Curves(!swapped), second.Curves(!swapped)};
      if (ahead) std::rotate(loops.begin(), loops.begin() + 2, loops.end());
      uint64_t checks = 1000000000;
      const auto band = internal::ValidateNurbsBand(
          loops, swapped ? SwapParameters(Cylinder()) : Cylinder(), true, {},
          kTolerance, checks);
      ASSERT_TRUE(band.ok()) << band.error().message;
      EXPECT_FALSE(band.value().outer_loop);
      const double sign = swapped ? -1 : 1;
      const auto& volume = band.value().patch.volume6;
      EXPECT_LE(volume.low, sign * expected);
      EXPECT_GE(volume.high, sign * expected);
      EXPECT_LT(volume.high - volume.low, expected);
    }
}
TEST(NurbsBand, RejectsWindowsInOtherPlaces) {
  const auto rings = Rings(.7);
  const auto validate = [&](const std::vector<Loop>& windows,
                            bool reversed = true) {
    std::vector loops{rings[0].Curves(), rings[1].Curves()};
    for (const auto& window : windows) loops.push_back(window.Curves(reversed));
    uint64_t checks = 1000000000;
    return internal::ValidateNurbsBand(loops, Cylinder(), true, {}, kTolerance,
                                       checks);
  };
  const auto window = Window(1, .3, .008, .012);
  ASSERT_TRUE(validate({window}).ok());
  // Against its direction, twice, across a ring and beyond both.
  EXPECT_FALSE(validate({window}, false).ok());
  EXPECT_FALSE(validate({window, window}).ok());
  EXPECT_FALSE(validate({Window(1, .3, .003, .012)}).ok());
  EXPECT_FALSE(validate({Window(1, .3, .001, .003)}).ok());
  // No straight cut passes windows that overlap all around.
  const auto around =
      validate({Window(0, 1.7, .006, .009), Window(kPi, 1.7, .010, .013)});
  ASSERT_FALSE(around.ok());
  EXPECT_NE(around.error().message.find("no window"), std::string::npos);
}
TEST(NurbsBand, RejectsOtherLoopsAndSurfaces) {
  const auto rings = Rings();
  const auto validate = [&](const std::vector<internal::PlanarCurve>& a,
                            const std::vector<internal::PlanarCurve>& c,
                            const NurbsSurfaceGeometry& surface, bool natural) {
    uint64_t checks = 1000000000;
    return internal::ValidateNurbsBand(std::vector{a, c}, surface, natural, {},
                                       kTolerance, checks);
  };
  const auto lower = rings[0].Curves(), upper = rings[1].Curves();
  ASSERT_TRUE(validate(lower, upper, Cylinder(), true).ok());
  ASSERT_TRUE(validate(upper, lower, Cylinder(), true).ok());
  // Both loops in the same direction, or against the normal of the face.
  EXPECT_FALSE(validate(lower, rings[1].Curves(true), Cylinder(), true).ok());
  EXPECT_FALSE(validate(lower, upper, Cylinder(), false).ok());
  // A loop that does not wind around the surface.
  EXPECT_FALSE(validate(lower, Hole(1).Curves(), Cylinder(), true).ok());
  // Rings that cross each other.
  auto crossing = rings[1];
  for (auto& geometry : crossing.geometry) geometry = Section(.005, kSlope);
  EXPECT_FALSE(validate(lower, crossing.Curves(), Cylinder(), true).ok());
  // A surface that is not closed.
  EXPECT_FALSE(validate(lower, upper, HalfCylinder(), true).ok());
  uint64_t checks = 100000;
  const auto limited = internal::ValidateNurbsBand(
      std::vector{lower, upper}, Cylinder(), true, {}, kTolerance, checks);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(NurbsBand, ReusesProofsOfTheSameSurface) {
  const auto rings = Rings();
  const std::vector loops{rings[0].Curves(), rings[1].Curves()};
  internal::ProvenSurfaces proven;
  const auto spent = [&](double tolerance, internal::ProvenSurfaces* known) {
    constexpr uint64_t kChecks = 1000000000;
    uint64_t checks = kChecks;
    EXPECT_TRUE(internal::ValidateNurbsBand(loops, Cylinder(), true, {},
                                            tolerance, checks, 1, known)
                    .ok());
    return kChecks - checks;
  };
  const auto first = spent(kTolerance, nullptr);
  EXPECT_EQ(spent(kTolerance, &proven), first);
  EXPECT_LT(spent(kTolerance, &proven), first);
}
TEST(ProvenSurfaces, OnlyContainsExactlyTheSameProof) {
  const std::array<double, 4> r{0, 1, 0, 1};
  const auto surface = HalfCylinder();
  internal::ProvenSurfaces proven;
  EXPECT_FALSE(proven.Contains(surface, r, kTolerance, false));
  proven.Add(surface, r, kTolerance, false);
  EXPECT_TRUE(proven.Contains(surface, r, kTolerance, false));
  EXPECT_FALSE(proven.Contains(surface, r, kTolerance, true));
  EXPECT_FALSE(proven.Contains(surface, r, 2 * kTolerance, false));
  EXPECT_FALSE(proven.Contains(surface, {0, 1, 0, .5}, kTolerance, false));
  auto other = surface;
  other.controls.values.back() += 1e-12;
  EXPECT_FALSE(proven.Contains(other, r, kTolerance, false));
  other = surface;
  other.v.knots.back() *= 2;
  EXPECT_FALSE(proven.Contains(other, r, kTolerance, false));
}
TEST(NurbsBand, RejectsSectionsThatCrossThemselves) {
  // Closed sections with their own bottom and top as rings.
  const std::vector<std::vector<std::array<double, 2>>> sections{
      {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}},
      {{1, 0},
       {1, 1},
       {0, .5},
       {-1, -1},
       {-1.5, 0},
       {-1, 1},
       {0, -.5},
       {1, -1}}};
  for (const auto& section : sections) {
    const auto surface = Tube(section);
    std::array<GeometryPayload, 2> rings;
    for (unsigned end = 0; end < 2; ++end) {
      NurbsCurveGeometry ring;
      ring.axis = surface.u;
      ring.axis.closed = ring.axis.periodic = false;
      ring.controls.dimension = 4;
      ring.controls.rational = true;
      for (std::size_t i = 0; i < surface.u.control_count; ++i)
        for (std::size_t k = 0; k < 4; ++k)
          ring.controls.values.push_back(
              surface.controls.values[(2 * i + end) * 4 + k]);
      rings[end] = ring;
    }
    const std::vector<std::vector<internal::PlanarCurve>> loops{
        {{&rings[0], 0, 1}}, {{&rings[1], 1, 0}}};
    uint64_t checks = 1000000000;
    const auto band = internal::ValidateNurbsBand(loops, surface, true, {},
                                                  kTolerance, checks);
    EXPECT_EQ(band.ok(), &section == &sections.front())
        << (band.ok() ? "" : band.error().message);
    if (!band.ok()) {
      EXPECT_NE(band.error().message.find("certified"), std::string::npos)
          << band.error().message;
    }
  }
}
// A spring of round wire: a rational circle in a plane through Z that moves
// along a helix. U runs around the wire.
constexpr double kWire = .75e-3, kCoil = 6e-3;
NurbsSurfaceGeometry Spring(double pitch, unsigned turns) {
  constexpr unsigned kAround = 8;  // spans of a turn
  const double corners[8][2] = {{1, 0},  {1, 1},   {0, 1},  {-1, 1},
                                {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
  NurbsSurfaceGeometry s;
  s.u.degree = 2;
  s.u.control_count = 9;
  s.u.knots = {0, .25, .5, .75, 1};
  s.u.multiplicities = {3, 2, 2, 2, 3};
  s.u.closed = s.u.periodic = true;
  s.v.degree = 3;
  s.controls.dimension = 4;
  s.controls.rational = true;
  const unsigned spans = kAround * turns;
  const double g = 2 * kPi / kAround, turn = 4. / 3 * std::tan(g / 4);
  for (unsigned i = 0; i < s.u.control_count; ++i)
    for (unsigned j = 0; j <= spans; ++j) {
      const double w = i % 2 ? std::sqrt(.5) : 1, c = std::cos(j * g),
                   d = std::sin(j * g), r = kCoil + kWire * corners[i % 8][0],
                   up = kWire * corners[i % 8][1] + pitch * j / kAround;
      for (const int side : {-1, 0, 1}) {
        if ((!j && side < 0) || (j == spans && side > 0)) continue;
        s.controls.values.insert(
            s.controls.values.end(),
            {w * r * (c - side * turn * d), w * r * (d + side * turn * c),
             w * (up + side * pitch / kAround / 3), w});
      }
    }
  for (unsigned j = 0; j <= spans; ++j) {
    s.v.knots.push_back(j);
    s.v.multiplicities.push_back(j % spans ? 3 : 4);
  }
  s.v.control_count = 3 * spans + 1;
  return s;
}
// The complete spring between the circles at its ends.
Result<internal::NurbsRegion> ValidateSpring(double pitch, unsigned turns,
                                             uint64_t checks) {
  const auto spring = Spring(pitch, turns);
  std::array<GeometryPayload, 2> rings;
  for (unsigned end = 0; end < 2; ++end) {
    NurbsCurveGeometry ring;
    ring.axis = spring.u;
    ring.axis.closed = ring.axis.periodic = false;
    ring.controls.dimension = 4;
    ring.controls.rational = true;
    for (std::size_t i = 0; i < spring.u.control_count; ++i) {
      const auto at = spring.controls.values.begin() +
                      static_cast<std::ptrdiff_t>(
                          4 * (i * spring.v.control_count +
                               (end ? spring.v.control_count - 1 : 0)));
      ring.controls.values.insert(ring.controls.values.end(), at, at + 4);
    }
    rings[end] = ring;
  }
  const std::vector<std::vector<internal::PlanarCurve>> loops{
      {{&rings[0], 0, 1}}, {{&rings[1], 1, 0}}};
  return internal::ValidateNurbsBand(loops, spring, true, {}, kTolerance,
                                     checks);
}
TEST(NurbsBand, AcceptsSpringsWithManyTurnsOrLittleSpace) {
  constexpr uint64_t kBudget = 200000000;  // the default of an export
  for (const auto& [pitch, turns] :
       {std::pair{3.5e-3, 18u}, std::pair{2.1 * kWire, 3u}}) {
    SCOPED_TRACE(turns);
    const auto spring = ValidateSpring(pitch, turns, kBudget);
    ASSERT_TRUE(spring.ok()) << spring.error().message;
    // The planes of both ends contain the origin, so that the wire alone gives
    // six times the volume.
    const double expected = 6 * kPi * kWire * kWire * 2 * kPi * kCoil * turns;
    const auto& volume = spring.value().patch.volume6;
    const auto middle = std::abs(std::midpoint(volume.low, volume.high)),
               error = (volume.high - volume.low) / 2;
    EXPECT_NEAR(static_cast<double>(middle), expected,
                static_cast<double>(error) + 1e-4 * expected);
    // The bounds must decide the orientation of a closed shell.
    EXPECT_LT(error, expected / 2);
  }
}
TEST(NurbsBand, RejectsSpringsWhoseTurnsOverlap) {
  const auto spring = ValidateSpring(1.9 * kWire, 2, 1000000000);
  ASSERT_FALSE(spring.ok());
  EXPECT_NE(spring.error().message.find("certified"), std::string::npos)
      << spring.error().message;
}
// A strip in an oblique plane, 5 mm wide and 20 mm long. The spans along V get
// short around one place, where two of them meet with the derivative of a
// control leg of the length `joint`.
constexpr Vector3 kAcross{.6, 0, -.8}, kAlong{.64, .6, .48};
Vector3 OnStrip(double across, double along) {
  return {across * kAcross.x + along * kAlong.x,
          across * kAcross.y + along * kAlong.y,
          .01 + across * kAcross.z + along * kAlong.z};
}
NurbsSurfaceGeometry Strip(double joint) {
  NurbsSurfaceGeometry s;
  s.u.degree = 1;
  s.u.control_count = 2;
  s.u.knots = {0, 1};
  s.u.multiplicities = {2, 2};
  s.v.degree = 3;
  s.v.control_count = 10;
  s.v.knots = {0, .2, .3, .4, 1};
  s.v.multiplicities = {4, 2, 2, 2, 4};
  s.controls.dimension = 3;
  for (const double across : {0., .005})
    for (const double along : {0., .005, .00997, .00998, .01 - joint / 2,
                               .01 + joint / 2, .01002, .01003, .015, .02}) {
      const auto at = OnStrip(across, along);
      s.controls.values.insert(s.controls.values.end(), {at.x, at.y, at.z});
    }
  return s;
}
// The complete strip. Its long edges are the sides of the surface, but always
// run forward.
openparasolid::Result<internal::NurbsRegion> ValidateStrip(double joint) {
  const auto surface = Strip(std::abs(joint));
  const auto& values = surface.controls.values;
  const auto row = static_cast<std::ptrdiff_t>(values.size() / 2);
  NurbsCurveGeometry left, right, start, end;
  left.controls.dimension = right.controls.dimension = 3;
  left.axis = right.axis = surface.v;
  left.controls.values.assign(values.begin(), values.begin() + row);
  right.controls.values.assign(values.begin() + row, values.end());
  start.controls.dimension = end.controls.dimension = 3;
  start.axis = end.axis = surface.u;
  start.controls.values.assign(values.begin(), values.begin() + 3);
  start.controls.values.insert(start.controls.values.end(),
                               values.begin() + row, values.begin() + row + 3);
  end.controls.values.assign(values.begin() + row - 3, values.begin() + row);
  end.controls.values.insert(end.controls.values.end(), values.end() - 3,
                             values.end());
  const std::array<GeometryPayload, 4> edges{start, right, end, left};
  const std::vector<internal::PlanarCurve> loop{{&edges[0], 0, 1},
                                                {&edges[1], 0, 1},
                                                {&edges[2], 1, 0},
                                                {&edges[3], 1, 0}};
  uint64_t checks = 1000000000;
  return internal::ValidateNurbsRegion({&loop, 1}, Strip(joint), true, {},
                                       kTolerance, checks);
}
TEST(NurbsRegion, AcceptsParametersThatAlmostRest) {
  // The derivative keeps its direction, but gets very short.
  for (const double joint : {1e-5, 1e-6, 1e-7}) {
    uint64_t checks = 1000000000;
    const auto regular = internal::CertifyRegularNurbsSurface(
        Strip(joint), {0, 1, 0, 1}, kTolerance, checks);
    EXPECT_TRUE(regular.ok()) << joint << ": " << regular.error().message;
  }
  // It turns around.
  uint64_t checks = 1000000000;
  EXPECT_FALSE(internal::CertifyRegularNurbsSurface(Strip(-1e-6), {0, 1, 0, 1},
                                                    kTolerance, checks)
                   .ok());
}
TEST(NurbsRegion, UnfoldsSurfacesOnlyBelowTheTolerance) {
  // Six times the volume of the pyramid from the origin to the strip.
  const double height = .01 * (kAcross.x * kAlong.y - kAcross.y * kAlong.x),
               expected = 2 * .005 * .02 * height;
  const double fold = .2 * kTolerance;
  const auto region = ValidateStrip(-fold);
  ASSERT_TRUE(region.ok()) << region.error().message;
  const auto& volume = region.value().patch.volume6;
  EXPECT_LE(volume.low, expected);
  EXPECT_GE(volume.high, expected);
  // The written surface runs forward and stays beside the source.
  const auto& written = region.value().patch.surface.controls.values;
  const auto source = Strip(-fold).controls.values,
             forward = Strip(fold).controls.values;
  ASSERT_EQ(written.size(), source.size());
  for (std::size_t i = 0; i < written.size(); ++i) {
    EXPECT_NEAR(written[i], source[i], 1.001 * fold);
    EXPECT_NEAR(written[i], forward[i], 1e-15);
  }
  // Regular surfaces stay as they are.
  const auto regular = ValidateStrip(fold);
  ASSERT_TRUE(regular.ok()) << regular.error().message;
  EXPECT_EQ(regular.value().patch.surface.controls.values, forward);
  EXPECT_FALSE(ValidateStrip(-.5 * kTolerance).ok());
  EXPECT_FALSE(ValidateStrip(-100 * kTolerance).ok());
}
}  // namespace
}  // namespace openswstep
