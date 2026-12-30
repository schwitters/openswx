// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/nurbs_patch.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

#include "../src/nurbs_wire.h"
#include "openparasolid/evaluate.h"

namespace openswstep {
namespace {
using namespace openparasolid;
constexpr double kPi = std::numbers::pi;
// Metres, as in Parasolid.
constexpr double kBase = .02, kHeight = .03, kTop = .005;

SplineAxis Axis(uint32_t degree, uint32_t count, std::vector<double> knots,
                std::vector<uint16_t> multiplicities) {
  SplineAxis out;
  out.degree = degree;
  out.control_count = count;
  out.knots = std::move(knots);
  out.multiplicities = std::move(multiplicities);
  return out;
}
// The complete side of a cone frustum around Z as four rational quarters. U
// runs around the axis and V upwards.
NurbsSurfaceGeometry Frustum(double top, Vector3 at = {}) {
  NurbsSurfaceGeometry s;
  s.u = Axis(2, 9, {0, .25, .5, .75, 1}, {3, 2, 2, 2, 3});
  s.v = Axis(1, 2, {0, 1}, {2, 2});
  s.u.closed = s.u.periodic = true;
  s.controls.dimension = 4;
  s.controls.rational = true;
  constexpr std::array<std::array<double, 2>, 9> kCorners{{{1, 0},
                                                           {1, 1},
                                                           {0, 1},
                                                           {-1, 1},
                                                           {-1, 0},
                                                           {-1, -1},
                                                           {0, -1},
                                                           {1, -1},
                                                           {1, 0}}};
  for (unsigned i = 0; i < 9; ++i)
    for (unsigned j = 0; j < 2; ++j) {
      const double w = i % 2 ? std::sqrt(.5) : 1, r = j ? top : kBase;
      s.controls.values.insert(
          s.controls.values.end(),
          {w * (at.x + r * kCorners[i][0]), w * (at.y + r * kCorners[i][1]),
           w * (at.z + j * kHeight), w});
    }
  return s;
}
NurbsSurfaceGeometry Transposed(const NurbsSurfaceGeometry& s) {
  auto out = s;
  std::swap(out.u, out.v);
  const auto d = s.controls.dimension;
  for (std::size_t i = 0; i < s.u.control_count; ++i)
    for (std::size_t j = 0; j < s.v.control_count; ++j)
      std::copy_n(
          s.controls.values.begin() + (i * s.v.control_count + j) * d, d,
          out.controls.values.begin() + (j * s.u.control_count + i) * d);
  return out;
}
struct Loop {
  std::vector<GeometryPayload> geometry;
  std::vector<std::array<double, 2>> range;
  // Reversed: the same edges as seen from the other side of the face.
  std::vector<internal::PlanarCurve> Curves(bool reversed = false,
                                            std::size_t first = 0) const {
    std::vector<internal::PlanarCurve> out;
    for (std::size_t i = 0; i < geometry.size(); ++i)
      out.push_back({&geometry[i], range[i][reversed], range[i][!reversed]});
    if (reversed) std::reverse(out.begin(), out.end());
    std::rotate(out.begin(), out.begin() + first, out.end());
    return out;
  }
};
// Counterclockwise around the part of the frustum between two angles.
Loop Sector(double top, double a, double b, Vector3 at = {}) {
  Loop out;
  const auto line = [&](double angle) {
    const Vector3 d{(top - kBase) * std::cos(angle),
                    (top - kBase) * std::sin(angle), kHeight};
    const double length = std::hypot(d.x, d.y, d.z);
    out.geometry.push_back(LineGeometry{
        {at.x + kBase * std::cos(angle), at.y + kBase * std::sin(angle), at.z},
        {d.x / length, d.y / length, d.z / length}});
    return length;
  };
  out.geometry.push_back(CircleGeometry{at, {0, 0, 1}, {1, 0, 0}, kBase});
  out.range.push_back({a, b});
  const double length = line(b);
  out.range.push_back({0, length});
  if (top > 0) {
    out.geometry.push_back(CircleGeometry{
        {at.x, at.y, at.z + kHeight}, {0, 0, 1}, {1, 0, 0}, top});
    out.range.push_back({b, a});
  }
  line(a);
  out.range.push_back({length, 0});
  return out;
}
// Twice the flux of (p - origin) through the sector.
double Flux(double top, double a, double b, Vector3 o) {
  const double area = kHeight * (kBase + top) / 2,
               slope = (top - kBase) / kHeight;
  return 2 * area *
         (kBase * (b - a) - o.x * (std::sin(b) - std::sin(a)) -
          o.y * (std::cos(a) - std::cos(b)) + o.z * slope * (b - a));
}
Result<internal::NurbsPatch> Validate(
    const std::vector<internal::PlanarCurve>& curves,
    const NurbsSurfaceGeometry& surface, bool natural = true,
    Vector3 origin = {}, uint64_t checks = 100000000) {
  return internal::ValidateNurbsPatch(curves, surface, natural, origin, 1e-7,
                                      checks);
}
void ExpectFlux(const internal::NurbsPatch& patch, double expected) {
  EXPECT_LE(patch.volume6.low, expected);
  EXPECT_GE(patch.volume6.high, expected);
  EXPECT_LT(patch.volume6.high - patch.volume6.low,
            .05 * std::abs(expected) + .5 * kBase * kBase * kBase);
}
class ConeSectors : public ::testing::TestWithParam<double> {};
TEST_P(ConeSectors, AreCertifiedInAllOrientations) {
  // Quarters and halves next to the seam, and a sector between the knots.
  const double top = GetParam();
  const Vector3 origin{.04, -.03, .01};
  std::size_t first = 0;
  for (const auto& [a, b] : {std::pair{0., kPi / 2}, std::pair{0., kPi},
                             std::pair{kPi, 2 * kPi}, std::pair{.4, 2.9}})
    for (const bool transposed : {false, true})
      for (const bool reversed : {false, true}) {
        SCOPED_TRACE(::testing::Message()
                     << a << ' ' << b << ' ' << transposed << reversed);
        const auto surface =
            transposed ? Transposed(Frustum(top)) : Frustum(top);
        const auto loop = Sector(top, a, b);
        // Every start edge occurs with every sector.
        const auto patch = Validate(loop.Curves(reversed, first++ % 4), surface,
                                    reversed == transposed, origin);
        ASSERT_TRUE(patch.ok()) << patch.error().message;
        ExpectFlux(patch.value(),
                   (transposed ? -1 : 1) * Flux(top, a, b, origin));
        EXPECT_FALSE(Validate(loop.Curves(reversed), surface,
                              reversed != transposed, origin)
                         .ok());
      }
}
INSTANTIATE_TEST_SUITE_P(NurbsPatch, ConeSectors,
                         ::testing::Values(kTop, kBase, .03));
TEST(NurbsPatch, KeepsItsPrecisionFarFromTheOrigin) {
  const Vector3 at{3, -5, .8};
  const auto loop = Sector(kTop, 0, kPi, at);
  const auto patch = Validate(loop.Curves(), Frustum(kTop, at), true, at);
  ASSERT_TRUE(patch.ok()) << patch.error().message;
  ExpectFlux(patch.value(), Flux(kTop, 0, kPi, {}));
  const auto& s = patch.value().surface;
  EXPECT_DOUBLE_EQ(s.u.knots.front(), 0);
  EXPECT_DOUBLE_EQ(s.u.knots.back(), .5);
}
TEST(NurbsPatch, AcceptsAnApex) {
  for (const bool transposed : {false, true})
    for (std::size_t first = 0; first < 3; ++first)
      for (const auto& [a, b] : {std::pair{0., kPi / 2}, std::pair{0., kPi}}) {
        const auto loop = Sector(0, a, b);
        const auto patch =
            Validate(loop.Curves(transposed, first),
                     transposed ? Transposed(Frustum(0)) : Frustum(0), true,
                     {.01, .01, .01});
        ASSERT_TRUE(patch.ok()) << patch.error().message;
        ExpectFlux(patch.value(),
                   (transposed ? -1 : 1) * Flux(0, a, b, {.01, .01, .01}));
      }
  // Three edges without a collapsed side.
  auto open = Sector(kTop, 0, kPi / 2);
  open.geometry.pop_back();
  open.range.pop_back();
  EXPECT_FALSE(Validate(open.Curves(), Frustum(kTop)).ok());
}
// A quarter around Z whose generator has these (r, z) controls, the last one on
// the axis.
struct Dome {
  NurbsSurfaceGeometry surface = Frustum(0);
  Loop loop = Sector(0, 0, kPi / 2);
};
Dome Bent(const std::vector<std::array<double, 2>>& generator) {
  Dome out;
  const auto count = static_cast<uint32_t>(generator.size());
  const auto round = Frustum(1).controls.values;
  out.surface.v = Axis(count - 1, count, {0, 1},
                       {static_cast<uint16_t>(count),
                        static_cast<uint16_t>(count)});
  out.surface.controls.values.clear();
  // The upper circle of this frustum has the radius 1.
  for (std::size_t i = 0; i < 9; ++i)
    for (const auto& [r, z] : generator) {
      const auto* p = &round[8 * i + 4];
      out.surface.controls.values.insert(out.surface.controls.values.end(),
                                         {r * p[0], r * p[1], z * p[3], p[3]});
    }
  auto& arc = std::get<CircleGeometry>(out.loop.geometry[0]);
  arc.radius = generator.front()[0];
  arc.center.z = generator.front()[1];
  for (const unsigned i : {1u, 2u}) {
    NurbsCurveGeometry side;
    side.axis = out.surface.v;
    side.controls.dimension = 3;
    for (const auto& [r, z] : generator)
      side.controls.values.insert(side.controls.values.end(),
                                  {i == 1 ? 0 : r, i == 1 ? r : 0, z});
    out.loop.geometry[i] = side;
    out.loop.range[i] = i == 1 ? std::array{0., 1.} : std::array{1., 0.};
  }
  return out;
}
TEST(NurbsPatch, AcceptsAnApexWithCurvedGenerators) {
  const auto dome = Bent({{kBase, 0}, {kBase, kHeight}, {0, kHeight}});
  for (const bool transposed : {false, true}) {
    const auto patch = Validate(
        dome.loop.Curves(transposed, transposed ? 1 : 0),
        transposed ? Transposed(dome.surface) : dome.surface, true);
    ASSERT_TRUE(patch.ok()) << patch.error().message;
    // r = B (1 - v^2) and z = H (2 v - v^2).
    ExpectFlux(patch.value(), (transposed ? -1 : 1) * 2.2 * (kPi / 2) * kBase *
                                  kBase * kHeight);
  }
}
// Three generators from an apex, `angle` apart. The one in the middle is longer
// by a factor, and all of them are bent.
TEST(NurbsPatch, AcceptsNarrowFansWithGeneratorsOfDifferentLengths) {
  const auto certify = [](double angle, double factor) {
    constexpr double kLength = .01, kLift = .005;
    NurbsSurfaceGeometry fan;
    fan.u = fan.v = Axis(2, 3, {0, 1}, {3, 3});
    fan.controls.dimension = 3;
    for (int i = -1; i <= 1; ++i)
      for (int j = 0; j < 3; ++j) {
        const double length = kLength * (1 - j / 2.) * (i ? 1 : factor);
        for (const double v :
             {length * std::cos(i * angle), length * std::sin(i * angle),
              j == 1 ? kLift : 0})
          fan.controls.values.push_back(v);
      }
    uint64_t checks = 20000000;
    return internal::CertifyRegularNurbsSurface(fan, {0, 1, 0, 1}, 1e-6,
                                                checks);
  };
  for (const double angle : {.02, .1, .4})
    for (const double factor : {1., 2., 3.}) {
      const auto result = certify(angle, factor);
      EXPECT_TRUE(result.ok()) << angle << ' ' << factor << ' '
                               << (result.ok() ? "" : result.error().message);
    }
  // Without any width, it is no surface.
  EXPECT_FALSE(certify(0, 2).ok());
}
TEST(NurbsPatch, RejectsAnApexBehindASelfIntersection) {
  // The generator crosses itself on the way to the axis.
  const auto loop = Bent({{.002, -.002}, {.03, .03}, {.03, -.03}, {0, .01}});
  const auto patch = Validate(loop.loop.Curves(), loop.surface);
  ASSERT_FALSE(patch.ok());
  EXPECT_EQ(patch.error().message,
            "Spline patch returns to the point of its apex");
}
TEST(NurbsPatch, RejectsEdgesBesideTheParameterLines) {
  const auto surface = Frustum(kTop);
  for (unsigned kind = 0; kind < 6; ++kind) {
    auto loop = Sector(kTop, 0, kPi / 2);
    auto& arc = std::get<CircleGeometry>(loop.geometry[0]);
    auto& side = std::get<LineGeometry>(loop.geometry[1]);
    if (kind == 0) arc.radius += 2e-7;
    if (kind == 1) arc.center.z += 2e-7;
    if (kind == 2) side.origin.x += 2e-7;
    // The same end points, but the other way around.
    if (kind == 3) loop.range[0] = {2 * kPi, kPi / 2};
    if (kind == 4) loop.range[1] = {0, .025};
    // A shallow arc with the right end points.
    if (kind == 5)
      loop.geometry[0] = CircleGeometry{{1e-4, 1e-4, 0},
                                        {0, 0, 1},
                                        {1, 0, 0},
                                        std::hypot(kBase - 1e-4, 1e-4)};
    if (kind == 5) {
      const double shift = std::atan2(-1e-4, kBase - 1e-4);
      loop.range[0] = {shift, kPi / 2 - shift};
    }
    EXPECT_FALSE(Validate(loop.Curves(), surface).ok()) << kind;
  }
  // Within the tolerance.
  auto loop = Sector(kTop, 0, kPi / 2);
  std::get<CircleGeometry>(loop.geometry[0]).radius += 1e-8;
  EXPECT_TRUE(Validate(loop.Curves(), surface).ok());
}
// A bilinear or folded sheet between four straight edges.
struct Sheet {
  NurbsSurfaceGeometry surface;
  Loop loop;
};
Sheet BicubicSheet(double inner) {
  Sheet out;
  auto& s = out.surface;
  s.u = s.v = Axis(3, 4, {0, 1}, {4, 4});
  s.controls.dimension = 3;
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) {
      const bool inside = i > 0 && i < 3 && j > 0 && j < 3;
      const double x = inside ? (i == 1 ? 1 - inner : 2 + inner) : i;
      s.controls.values.insert(s.controls.values.end(),
                               {x, double(j), inside ? 1. : 0.});
    }
  const std::array<Vector3, 4> corner{
      {{0, 0, 0}, {3, 0, 0}, {3, 3, 0}, {0, 3, 0}}};
  const std::array<Vector3, 4> direction{
      {{1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}}};
  for (unsigned i = 0; i < 4; ++i) {
    out.loop.geometry.push_back(LineGeometry{corner[i], direction[i]});
    out.loop.range.push_back({0, 3});
  }
  return out;
}
TEST(NurbsPatch, IntegratesPolynomialSheetsAndRejectsFolds) {
  const auto sheet = BicubicSheet(0);
  const auto patch = Validate(sheet.loop.Curves(), sheet.surface);
  ASSERT_TRUE(patch.ok()) << patch.error().message;
  // Height 9 u(1-u)... v(1-v)... above the square: the volume below the graph
  // is the mean control height times the area. The flux from the origin is
  // twice three times this volume, because the square itself contributes none.
  ExpectFlux(patch.value(), 6 * 9 * 4 / 16.);
  EXPECT_LT(patch.value().volume6.high - patch.value().volume6.low, 1e-9);
  // Inner control points far beyond each other fold the sheet over itself.
  const auto folded = BicubicSheet(-6);
  const auto rejected = Validate(folded.loop.Curves(), folded.surface);
  ASSERT_FALSE(rejected.ok());
  EXPECT_NE(rejected.error().message.find("regular and simple"),
            std::string::npos)
      << rejected.error().message;
}
TEST(NurbsPatch, RejectsEdgesThatOnlyMeetTheLineAtSomePoints) {
  // Cubic edges through both ends and the middle of a generator.
  const auto sheet = BicubicSheet(0);
  const auto validate = [&](std::array<double, 4> along, double aside,
                            double shift = 0) {
    auto loop = sheet.loop;
    NurbsCurveGeometry edge;
    edge.axis = Axis(3, 4, {0, 1}, {4, 4});
    edge.controls.dimension = 3;
    const std::array<double, 4> offset{shift, shift + aside, shift - aside,
                                       shift};
    for (unsigned i = 0; i < 4; ++i)
      edge.controls.values.insert(edge.controls.values.end(),
                                  {along[i], offset[i], 0});
    loop.geometry[0] = edge;
    loop.range[0] = {0, 1};
    return Validate(loop.Curves(), sheet.surface).ok();
  };
  EXPECT_TRUE(validate({0, 1, 2, 3}, 0));
  EXPECT_TRUE(validate({0, 1, 2, 3}, 5e-8));
  EXPECT_FALSE(validate({0, 1, 2, 3}, 1e-6));
  // A shift and a wave that only exceed the tolerance together.
  EXPECT_TRUE(validate({0, 1, 2, 3}, 0, 9e-8));
  EXPECT_FALSE(validate({0, 1, 2, 3}, 9.5e-8, 9e-8));
  // Runs beyond the middle, back and forth again.
  EXPECT_FALSE(validate({0, 9, -6, 3}, 0));
}
TEST(NurbsPatch, RejectsFoldsByShear) {
  // Both parameters advance along their own axes everywhere, but the shear in
  // the middle turns the flat sheet over.
  const auto sheared = [](double shear) {
    auto sheet = BicubicSheet(0);
    for (int i = 1; i < 3; ++i)
      for (int j = 1; j < 3; ++j) {
        auto* p = &sheet.surface.controls.values[(i * 4 + j) * 3];
        p[0] = i + shear * (j - 1.5);
        p[1] = j + shear * (i - 1.5);
        p[2] = 0;
      }
    return sheet;
  };
  const auto regular = sheared(1);
  EXPECT_TRUE(Validate(regular.loop.Curves(), regular.surface).ok());
  const auto folded = sheared(5.6);
  EXPECT_FALSE(Validate(folded.loop.Curves(), folded.surface).ok());
}
TEST(NurbsPatch, ToleratesKnotsBesideTheirExactValue) {
  // Files contain knots with a rounding error in the last digit.
  auto surface = Frustum(kTop);
  surface.u.knots[1] = std::nextafter(.25, 0);

  const auto loop = Sector(kTop, 0, kPi);
  const auto patch = Validate(loop.Curves(), surface);
  ASSERT_TRUE(patch.ok()) << patch.error().message;
  ExpectFlux(patch.value(), Flux(kTop, 0, kPi, {}));
}
// A plane rectangle of 20 x 10 mm. Its U axis is written in different ways.
TEST(NurbsPatch, AcceptsAxesThatRestOrStop) {
  constexpr double kLength = .02, kWidth = .01;
  Loop loop;
  const std::array<Vector3, 4> corner{
      {{0, 0, 0}, {kLength, 0, 0}, {kLength, kWidth, 0}, {0, kWidth, 0}}};
  for (unsigned i = 0; i < 4; ++i) {
    const auto a = corner[i], b = corner[(i + 1) % 4];
    const double length = i % 2 ? kWidth : kLength;
    loop.geometry.push_back(
        LineGeometry{a, {(b.x - a.x) / length, (b.y - a.y) / length, 0}});
    loop.range.push_back({0, length});
  }
  const auto sheet = [](SplineAxis u, const std::vector<double>& x) {
    NurbsSurfaceGeometry s;
    s.u = std::move(u);
    s.v = Axis(1, 2, {0, 1}, {2, 2});
    s.controls.dimension = 3;
    for (const double at : x)
      for (const double y : {0., kWidth})
        s.controls.values.insert(s.controls.values.end(), {at, y, 0});
    return s;
  };
  const Vector3 origin{0, 0, -.01};
  const double expected = 2 * kLength * kWidth * .01;
  const auto accepts = [&](const NurbsSurfaceGeometry& surface) {
    for (const auto& s : {surface, Transposed(surface)}) {
      const bool natural = s.u.degree == surface.u.degree &&
                           s.u.control_count == surface.u.control_count &&
                           s.u.knots == surface.u.knots;
      const auto patch = Validate(loop.Curves(), s, natural, origin);
      if (!patch.ok()) return false;
      const double sign = natural ? 1 : -1;
      EXPECT_NEAR(static_cast<double>(patch.value().volume6.low),
                  sign * expected, 1e-12);
      EXPECT_NEAR(static_cast<double>(patch.value().volume6.high),
                  sign * expected, 1e-12);
    }
    return true;
  };
  EXPECT_TRUE(accepts(sheet(Axis(1, 3, {0, .5, 1}, {2, 1, 2}),
                            {0, kLength / 2, kLength})));
  // Double control points at both ends.
  EXPECT_TRUE(accepts(
      sheet(Axis(3, 4, {0, 1}, {4, 4}), {0, 0, kLength, kLength})));
  EXPECT_TRUE(accepts(
      sheet(Axis(3, 4, {0, 1}, {4, 4}), {0, 2e-11, kLength, kLength})));
  // Knot spans that are rounding errors.
  EXPECT_TRUE(accepts(sheet(
      Axis(1, 4, {-2.5e-26, 0, 1, std::nextafter(1., 2.)}, {2, 1, 1, 2}),
      {0, 0, kLength, kLength})));
  // Here the surface really stops; its points must not move.
  uint64_t checks = 1000000;
  const auto stopped = sheet(Axis(1, 3, {0, .5, 1}, {2, 1, 2}),
                             {0, 0, kLength});
  const auto line = internal::ParameterLine(stopped, true, 0, checks);
  ASSERT_TRUE(line.ok()) << line.error().message;
  EXPECT_EQ(internal::WithoutStops(line.value(), 1e-10).axis.control_count, 3u);
}
TEST(NurbsPatch, FollowsCurvesUpToTheTolerance) {
  // Two concentric half circles.
  uint64_t checks = 100000000;
  const auto line = internal::ParameterLine(Frustum(kTop), true, 0, checks);
  ASSERT_TRUE(line.ok()) << line.error().message;
  const auto half = internal::RestrictNurbsWire(line.value(), 0, .5, checks);
  ASSERT_TRUE(half.ok()) << half.error().message;
  const auto follows = [&](double radius, double low, double high,
                           bool reverse) {
    const GeometryPayload arc =
        CircleGeometry{{}, {0, 0, 1}, {1, 0, 0}, radius};
    return internal::FollowsCurve({&arc, low, high}, half.value(), reverse,
                                  1e-6, checks)
        .ok();
  };
  EXPECT_TRUE(follows(kBase, 0, kPi, false));
  EXPECT_TRUE(follows(kBase + 9e-7, 0, kPi, false));
  EXPECT_TRUE(follows(kBase - 9e-7, kPi, 0, true));
  EXPECT_FALSE(follows(kBase + 1.1e-6, 0, kPi, false));
  EXPECT_FALSE(follows(kBase, 0, kPi, true));
  EXPECT_FALSE(internal::ParameterLine(Frustum(kTop), true, 1.5, checks).ok());
}
TEST(NurbsPatch, FollowsCurvesThatTurnBackWithinTheTolerance) {
  // A straight edge that runs back a little at one place. Halving the edge
  // leaves this place in the interior of one piece below the tolerance.
  constexpr double kTolerance = 1e-7, kEnd = .01, kPiece = 1. / 131072,
                   kFrom = (39321 + .3) * kPiece, kTo = kFrom + .4 * kPiece;
  for (const double back : {.4 * kTolerance, 3 * kTolerance})
    for (const bool reverse : {false, true}) {
      NurbsCurveGeometry line;
      line.axis = Axis(1, 2, {0, 1}, {2, 2});
      line.controls.dimension = 3;
      line.controls.values = {0, 0, 0, kEnd, 0, 0};
      NurbsCurveGeometry fold;
      fold.axis = Axis(1, 4, {0, kFrom, kTo, 1}, {2, 1, 1, 2});
      fold.controls.dimension = 3;
      fold.controls.values = {
          0, 0, 0, kFrom * kEnd, 0, 0, kFrom * kEnd - back, 0, 0, kEnd, 0, 0};
      const GeometryPayload edge = fold;
      uint64_t checks = 10000000;
      const auto follows =
          internal::FollowsCurve({&edge, reverse ? 1. : 0., reverse ? 0. : 1.},
                                 line, reverse, kTolerance, checks);
      EXPECT_EQ(follows.ok() && follows.value(), back < kTolerance)
          << (follows.ok() ? "" : follows.error().message);
    }
}
TEST(NurbsPatch, RejectsACoilThatCrossesItself) {
  // A flat strip whose centre line crosses itself is regular everywhere.
  NurbsSurfaceGeometry s;
  s.u = Axis(3, 4, {0, 1}, {4, 4});
  s.v = Axis(1, 2, {0, 1}, {2, 2});
  s.controls.dimension = 3;
  const std::array<std::array<double, 2>, 4> line{
      {{0, 0}, {6, 4}, {-3, 4}, {3, 0}}};
  Loop loop;
  std::array<NurbsCurveGeometry, 2> sides;
  for (unsigned i = 0; i < 4; ++i)
    for (unsigned j = 0; j < 2; ++j) {
      const std::array<double, 3> p{line[i][0], line[i][1], double(j)};
      s.controls.values.insert(s.controls.values.end(), p.begin(), p.end());
      auto& side = sides[j].controls;
      side.dimension = 3;
      side.values.insert(side.values.end(), p.begin(), p.end());
      sides[j].axis = s.u;
    }
  loop.geometry = {sides[0], LineGeometry{{3, 0, 0}, {0, 0, 1}}, sides[1],
                   LineGeometry{{0, 0, 0}, {0, 0, 1}}};
  loop.range = {{0, 1}, {0, 1}, {1, 0}, {1, 0}};
  const auto rejected = Validate(loop.Curves(), s);
  ASSERT_FALSE(rejected.ok());
  EXPECT_NE(rejected.error().message.find("regular and simple"),
            std::string::npos)
      << rejected.error().message;
}
TEST(NurbsPatch, ClampsSurfacesOnTheirNaturalDomain) {
  // Uneven knots beyond the domain along U, and a clamped axis along V.
  NurbsSurfaceGeometry s;
  s.u.degree = 3;
  s.u.control_count = 7;
  s.u.knots = {0, 1, 1.5, 3, 4, 6, 6.5, 7, 8, 9.5, 10};
  s.u.multiplicities.assign(11, 1);
  s.v.degree = 1;
  s.v.control_count = 2;
  s.v.knots = {0, 1};
  s.v.multiplicities = {2, 2};
  for (const bool rational : {false, true}) {
    s.controls.rational = rational;
    s.controls.dimension = rational ? 4 : 3;
    s.controls.values.clear();
    for (unsigned i = 0; i < 7; ++i)
      for (unsigned j = 0; j < 2; ++j) {
        const double w = rational ? 1 + .1 * (i % 3) : 1;
        for (const double x : {i * 1., std::sin(i), j + .1 * i})
          s.controls.values.push_back(w * x);
        if (rational) s.controls.values.push_back(w);
      }
    const auto clamped = internal::ClampNurbsSurface(s);
    ASSERT_TRUE(clamped.ok()) << clamped.error().message;
    const auto& u = clamped.value().u;
    EXPECT_EQ(u.knots.front(), 3);
    EXPECT_EQ(u.knots.back(), 7);
    EXPECT_EQ(u.multiplicities.front(), 4);
    EXPECT_EQ(u.multiplicities.back(), 4);
    for (unsigned i = 0; i <= 40; ++i) {
      const double at = 3 + i * .1;
      const auto a = EvaluateSurface(GeometryPayload{s}, at, .3),
                 b = EvaluateSurface(GeometryPayload{clamped.value()}, at, .3);
      ASSERT_TRUE(a.ok() && b.ok());
      EXPECT_NEAR(a.value().position.x, b.value().position.x, 1e-13);
      EXPECT_NEAR(a.value().position.y, b.value().position.y, 1e-13);
      EXPECT_NEAR(a.value().position.z, b.value().position.z, 1e-13);
    }
  }
}
TEST(NurbsPatch, RejectsInvalidInputAndSmallBudgets) {
  const auto surface = Frustum(kTop);
  const auto loop = Sector(kTop, 0, kPi / 2);
  auto curves = loop.Curves();
  for (const uint64_t budget : {uint64_t{0}, uint64_t{100}, uint64_t{5000}}) {
    const auto limited = Validate(curves, surface, true, {}, budget);
    ASSERT_FALSE(limited.ok());
    EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit)
        << budget << ' ' << limited.error().message;
  }
  auto two = curves;
  two.resize(2);
  EXPECT_FALSE(Validate(two, surface).ok());
  auto empty = curves;
  empty[1].geometry = nullptr;
  EXPECT_FALSE(Validate(empty, surface).ok());
  auto unclamped = surface;
  unclamped.u.multiplicities = {2, 2, 2, 2, 2};
  EXPECT_FALSE(Validate(curves, unclamped).ok());
  auto negative = surface;
  negative.controls.values[7] = -1;
  EXPECT_FALSE(Validate(curves, negative).ok());
  uint64_t checks = 100000000;
  EXPECT_FALSE(
      internal::ValidateNurbsPatch(curves, surface, true, {}, 0, checks).ok());
}
TEST(NurbsPatch, EnclosesTheVolumeDensityCloserThanItsFactors) {
  auto surface = BicubicSheet(.2).surface;
  // The same control points with different weights.
  auto rational = surface;
  rational.controls.dimension = 4;
  rational.controls.rational = true;
  rational.controls.values.clear();
  for (std::size_t i = 0; i < 16; ++i) {
    const double w = 1 + .1 * static_cast<double>(i % 5);
    for (std::size_t k = 0; k < 3; ++k)
      rational.controls.values.push_back(w *
                                         surface.controls.values[3 * i + k]);
    rational.controls.values.push_back(w);
  }
  const Vector3 origin{20, -10, 5};
  const std::array<double, 4> part{.25, .375, .5, .625};
  for (const auto& s : {surface, rational}) {
    uint64_t checks = 1000000;
    const auto density =
        internal::EncloseVolumeDensity(s, part, origin, checks);
    ASSERT_TRUE(density.ok()) << density.error().message;
    const auto bounds = internal::EncloseNurbsSurface(s, part, origin, checks);
    ASSERT_TRUE(bounds.ok()) << bounds.error().message;
    namespace b = internal::sweep_bounds;
    const auto product = b::Dot(bounds.value().position,
                                b::Cross(bounds.value().u, bounds.value().v));
    constexpr unsigned kSteps = 8;
    double low = std::numeric_limits<double>::infinity(), high = -low;
    for (unsigned i = 0; i <= kSteps; ++i)
      for (unsigned j = 0; j <= kSteps; ++j) {
        const auto at = EvaluateSurface(
            GeometryPayload{s}, std::lerp(part[0], part[1], i / double{kSteps}),
            std::lerp(part[2], part[3], j / double{kSteps}));
        ASSERT_TRUE(at.ok()) << at.error().message;
        const auto &p = at.value().position, &u = at.value().u_derivative,
                   &v = at.value().v_derivative;
        const double value = (p.x - origin.x) * (u.y * v.z - u.z * v.y) +
                             (p.y - origin.y) * (u.z * v.x - u.x * v.z) +
                             (p.z - origin.z) * (u.x * v.y - u.y * v.x);
        low = std::min(low, value);
        high = std::max(high, value);
      }
    const auto [lower, upper] = density.value();
    EXPECT_LE(lower, low + 1e-9);
    EXPECT_GE(upper, high - 1e-9);
    // Close to the real range, unlike the product of the bounds.
    EXPECT_LT(upper - lower, 1.5 * (high - low));
    EXPECT_GT(product.high - product.low, 1.2 * (upper - lower));
    checks = 1;
    EXPECT_FALSE(internal::EncloseVolumeDensity(s, part, origin, checks).ok());
  }
}
TEST(NurbsPatch, IntegratesTheVolumeDensityOfRationalSurfaces) {
  // A quarter of a cylinder as one rational arc, whose weights differ a lot.
  constexpr double kRadius = 2, kHeight = 3;
  NurbsSurfaceGeometry s;
  s.u.degree = 2;
  s.u.control_count = 3;
  s.u.knots = {0, 1};
  s.u.multiplicities = {3, 3};
  s.v.degree = 1;
  s.v.control_count = 2;
  s.v.knots = {0, 1};
  s.v.multiplicities = {2, 2};
  s.controls.dimension = 4;
  s.controls.rational = true;
  const double corners[3][2] = {{1, 0}, {1, 1}, {0, 1}};
  for (unsigned i = 0; i < 3; ++i)
    for (unsigned j = 0; j < 2; ++j) {
      const double w = i == 1 ? std::sqrt(.5) : 1;
      s.controls.values.insert(
          s.controls.values.end(),
          {w * kRadius * corners[i][0], w * kRadius * corners[i][1],
           w * j * kHeight, w});
    }
  // The density is the radius times the area.
  const double complete = kRadius * kRadius * std::numbers::pi / 2 * kHeight;
  for (const auto& [part, share] :
       {std::pair{std::array{0., 1., 0., 1.}, 1.},
        std::pair{std::array{0., .5, .25, .75}, .25}}) {
    uint64_t checks = 100000;
    const auto sum = internal::IntegrateVolumeDensity(s, part, {}, checks);
    ASSERT_TRUE(sum.ok()) << sum.error().message;
    EXPECT_LE(sum.value().low, share * complete);
    EXPECT_GE(sum.value().high, share * complete);
    EXPECT_LT(sum.value().high - sum.value().low, .03 * share * complete);
    checks = 100;
    const auto stopped = internal::IntegrateVolumeDensity(s, part, {}, checks);
    ASSERT_FALSE(stopped.ok());
    EXPECT_EQ(stopped.error().code, ErrorCode::kResourceLimit);
  }
}
}  // namespace
}  // namespace openswstep
