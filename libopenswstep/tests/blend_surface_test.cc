// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/blend_surface.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "../src/nurbs_region.h"
#include "fixtures.h"
#include "openparasolid/evaluate.h"
#include "openswstep/export.h"

namespace openswstep {
namespace {
using namespace openparasolid;
using namespace openparasolid::test;
constexpr double kPi = std::numbers::pi;
constexpr double kRadius = 2, kCylinder = 5, kTolerance = 1e-4;
constexpr NodeId kBlend{30};

ModelField Triple(const char* name, Vector3 v) {
  return Numbers(name, {v.x, v.y, v.z}, FieldType::kVector);
}
// The fillet between the plane z = 0 and a cylinder around Z is a part of a
// torus. U is the angle around Z.
Result<Model> Fillet() {
  ModelFixture f;
  const auto sense = ByteValue("sense", '+', FieldType::kCharacter);
  f.Add(50, 10,
        {Triple("origin", {}), Triple("normal", {0, 0, 1}),
         Triple("x_axis", {1, 0, 0}), sense});
  f.Add(51, 11,
        {Triple("origin", {}), Triple("axis", {0, 0, 1}),
         Triple("x_axis", {1, 0, 0}), Numbers("radius", {kCylinder}), sense});
  f.Add(31, 20,
        {Triple("center", {0, 0, kRadius}), Triple("normal", {0, 0, 1}),
         Triple("x_axis", {1, 0, 0}), Numbers("radius", {kCylinder + kRadius}),
         sense});
  f.Add(56, 30,
        {ByteValue("blend_type", 'R', FieldType::kCharacter),
         {{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{10}, uint64_t{11}}},
         Pointer("spine", 20, 1008),
         {{"range", FieldType::kDouble, 0, 2, true}, {kRadius, kRadius}},
         Pointer("start", 0, 1008),
         Pointer("end", 0, 1008),
         sense});
  return ModelBuilder::Build(f.report);
}
Vector3 OnTorus(double u, double v) {
  const double a = kPi / 2 * (1 - v),
               r = kCylinder + kRadius * (1 - std::sin(a));
  return {r * std::cos(u), r * std::sin(u), kRadius * (1 - std::cos(a))};
}
double FromTorus(Vector3 p) {
  return std::abs(
      std::hypot(std::hypot(p.x, p.y) - kCylinder - kRadius, p.z - kRadius) -
      kRadius);
}
// A cubic Hermite spline through 0..1.
NurbsCurveGeometry Spline(const std::function<Vector3(double)>& f) {
  constexpr unsigned kSpans = 40;
  constexpr double e = 1e-5;
  NurbsCurveGeometry c;
  c.axis.degree = 3;
  c.controls.dimension = 3;
  auto& v = c.controls.values;
  const auto start = f(0);
  v = {start.x, start.y, start.z};
  c.axis.knots = {0};
  c.axis.multiplicities = {4};
  for (unsigned i = 0; i < kSpans; ++i) {
    const double a = double(i) / kSpans, d = double(i + 1) / kSpans,
                 h = (d - a) / 3 / (2 * e);
    const auto p = f(a), q = f(d), p0 = f(a - e), p1 = f(a + e), q0 = f(d - e),
               q1 = f(d + e);
    v.insert(v.end(),
             {p.x + h * (p1.x - p0.x), p.y + h * (p1.y - p0.y),
              p.z + h * (p1.z - p0.z), q.x - h * (q1.x - q0.x),
              q.y - h * (q1.y - q0.y), q.z - h * (q1.z - q0.z), q.x, q.y, q.z});
    c.axis.knots.push_back(d);
    c.axis.multiplicities.push_back(3);
  }
  c.axis.multiplicities.back() = 4;
  c.axis.control_count = static_cast<uint32_t>(v.size() / 3);
  return c;
}
TEST(BlendSurface, FitsAFilletWithinTheAllowance) {
  const auto model = Fillet();
  ASSERT_TRUE(model.ok()) << model.error().message;
  uint64_t checks = 100000000;
  const auto s = internal::FitBlendSurface(model.value(), kBlend, {.2, 1.9},
                                           kTolerance, checks);
  ASSERT_TRUE(s.ok()) << s.error().message;
  double worst = 0;
  for (unsigned i = 0; i <= 300; ++i)
    for (unsigned j = 0; j <= 20; ++j) {
      const double u = std::lerp(.2, 1.9, i / 300.);
      const auto p = EvaluateSurface(GeometryPayload{s.value()}, u, j / 20.);
      ASSERT_TRUE(p.ok()) << p.error().message;
      worst = std::max(worst, FromTorus(p.value().position));
      if (j % 20) continue;
      // The sides are the contact curves.
      const auto q = OnTorus(u, j / 20.), r = p.value().position;
      worst = std::max(worst, std::hypot(q.x - r.x, q.y - r.y, q.z - r.z));
    }
  EXPECT_LE(worst, kTolerance / 8);
  // Both sides have the same orientation as the source.
  const auto a = EvaluateSurface(GeometryPayload{s.value()}, 1, .5),
             c = EvaluateSurface(model.value(), kBlend, 1, .5);
  ASSERT_TRUE(a.ok() && c.ok());
  const auto dot = [](Vector3 x, Vector3 y) {
    return x.x * y.x + x.y * y.y + x.z * y.z;
  };
  EXPECT_GT(dot(a.value().u_derivative, c.value().u_derivative), 0);
  EXPECT_GT(dot(a.value().v_derivative, c.value().v_derivative), 0);
}
// Two contact curves and two oblique sections. `bulge` moves the last one off
// the blend.
std::vector<GeometryPayload> Boundary(double bulge = 0, double turn = 0) {
  const auto oblique = [=](double t) {
    auto p = OnTorus(turn + 1.5 + .1 * std::sin(3 * t), 1 - t);
    p.z -= bulge * std::sin(kPi * t);
    return p;
  };
  return {Spline([=](double t) {
            return OnTorus(turn + .4 + (1.5 + .1 * std::sin(3.) - .4) * t, 0);
          }),
          Spline([=](double t) { return OnTorus(turn + .3 + 1.2 * t, 1); }),
          Spline([=](double t) { return OnTorus(turn + .4 - .1 * t * t, t); }),
          Spline(oblique)};
}
std::vector<internal::PlanarCurve> Curves(
    const std::vector<GeometryPayload>& geometry) {
  std::vector<internal::PlanarCurve> out;
  for (const auto& g : geometry) out.push_back({&g, 0, 1});
  return out;
}
TEST(BlendSurface, CoversAndProvesATrimmedFace) {
  const auto model = Fillet();
  ASSERT_TRUE(model.ok()) << model.error().message;
  // The second position crosses the seam of the spine circle.
  for (const auto& [bulge, turn] :
       {std::pair{0., 0.}, std::pair{2 * kTolerance, 0.}, std::pair{0., 2.2}}) {
    uint64_t checks = 1000000000;
    const auto boundary = Boundary(0, turn);
    const auto surface = internal::FitBlendFace(
        model.value(), kBlend, Curves(boundary), kTolerance, checks);
    ASSERT_TRUE(surface.ok()) << surface.error().message;
    EXPECT_LE(surface.value().u.knots.front(), turn + .3);
    EXPECT_GE(surface.value().u.knots.back(), turn + 1.5);
    // Contact curve 0, section 3 upwards, contact curve 1 back, section 2 down.
    const auto edges = Boundary(bulge, turn);
    const std::vector<std::vector<internal::PlanarCurve>> loop{
        {{&edges[0], 0, 1},
         {&edges[3], 1, 0},
         {&edges[1], 1, 0},
         {&edges[2], 1, 0}}};
    const auto region = internal::ValidateNurbsRegion(
        loop, surface.value(), true, {}, kTolerance, checks);
    EXPECT_EQ(region.ok(), bulge == 0)
        << (region.ok() ? "" : region.error().message);
  }
}
// A ball on two crossed cylinders along X and Y with the same radius. Its
// center moves in the plane x = y. On top, where the cylinders touch, both
// contacts are the same point.
Result<Model> CrossedCylinders() {
  ModelFixture f;
  const auto sense = ByteValue("sense", '+', FieldType::kCharacter);
  for (const uint32_t id : {10u, 11u})
    f.Add(51, id,
          {Triple("origin", {}),
           Triple("axis", id == 10 ? Vector3{1, 0, 0} : Vector3{0, 1, 0}),
           Triple("x_axis", {0, 0, 1}), Numbers("radius", {kCylinder}), sense});
  constexpr double kHalf = std::numbers::sqrt2 / 2;
  f.Add(32, 20,
        {Triple("center", {}), Triple("normal", {kHalf, -kHalf, 0}),
         Triple("x_axis", {kHalf, kHalf, 0}),
         Numbers("major_radius", {std::numbers::sqrt2 * (kCylinder + kRadius)}),
         Numbers("minor_radius", {kCylinder + kRadius}), sense});
  f.Add(56, 30,
        {ByteValue("blend_type", 'R', FieldType::kCharacter),
         {{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{10}, uint64_t{11}}},
         Pointer("spine", 20, 1008),
         {{"range", FieldType::kDouble, 0, 2, true}, {kRadius, kRadius}},
         Pointer("start", 0, 1008),
         Pointer("end", 0, 1008),
         sense});
  return ModelBuilder::Build(f.report);
}
TEST(BlendSurface, EndsInThePointWhereTheSupportsTouch) {
  const auto model = CrossedCylinders();
  ASSERT_TRUE(model.ok()) << model.error().message;
  // The spine parameters of the face, whose tip is at a quarter turn.
  constexpr double kTip = kPi / 2, kOther = .9;
  const auto on = [&](double u, double v) {
    const auto at = EvaluateSurface(model.value(), kBlend, u, v);
    EXPECT_TRUE(at.ok());
    return at.ok() ? at.value().position : Vector3{};
  };
  const std::vector<GeometryPayload> edges{
      Spline([&](double t) { return on(std::lerp(kTip, kOther, t), 0); }),
      Spline([&](double t) { return on(kOther, t); }),
      Spline([&](double t) { return on(std::lerp(kOther, kTip, t), 1); })};
  uint64_t checks = 1000000000;
  const auto surface = internal::FitBlendFace(
      model.value(), kBlend, Curves(edges), kTolerance, checks);
  ASSERT_TRUE(surface.ok()) << surface.error().message;
  const auto& knots = surface.value().u.knots;
  EXPECT_NEAR(knots.back(), kTip, 1e-8);
  // The other end has some room.
  EXPECT_LT(knots.front(), kOther - 1e-3);
  for (const double v : {0., .5, 1.}) {
    const auto tip =
        EvaluateSurface(GeometryPayload{surface.value()}, knots.back(), v);
    ASSERT_TRUE(tip.ok()) << tip.error().message;
    const auto p = tip.value().position;
    EXPECT_LT(std::hypot(p.x, p.y, p.z - kCylinder), 1e-6);
  }
}
TEST(BlendSurface, RejectsOtherSurfacesAndRanges) {
  const auto model = Fillet();
  ASSERT_TRUE(model.ok()) << model.error().message;
  uint64_t checks = 1000000;
  EXPECT_FALSE(internal::FitBlendSurface(model.value(), NodeId{10}, {0, 1},
                                         kTolerance, checks)
                   .ok());
  EXPECT_FALSE(internal::FitBlendSurface(model.value(), kBlend, {1, 1},
                                         kTolerance, checks)
                   .ok());
  checks = 100;
  const auto limited = internal::FitBlendSurface(model.value(), kBlend, {0, 1},
                                                 kTolerance, checks);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
// A block 6 x 4 x 6 with one edge along Y rounded with the radius 2. Its ends
// cut the blend along circles.
ModelFixture RoundedBlock(uint8_t sense = '+') {
  std::vector<Vector3> points;
  for (const double y : {0., 4.})
    for (const auto& [x, z] : std::vector<std::pair<double, double>>{
             {2, 0}, {6, 0}, {6, 6}, {0, 6}, {0, 2}})
      points.push_back({x, y, z});
  auto f = test::Polyhedron(points,
                            {{0, 1, 2, 3, 4},
                             {9, 8, 7, 6, 5},
                             {1, 0, 5, 6},
                             {2, 1, 6, 7},
                             {3, 2, 7, 8},
                             {4, 3, 8, 9},
                             {0, 4, 9, 5}},
                            true);
  const auto plus = ByteValue("sense", '+', FieldType::kCharacter);
  // The edges 0-4 and 5-9 of the ends.
  for (const uint32_t id : {4004u, 4009u}) {
    test::RemoveNode(f, id);
    f.Add(31, id,
          {Triple("center", {2, id == 4004 ? 0. : 4., 2}),
           Triple("normal", {0, 1, 0}), Triple("x_axis", {0, 0, -1}),
           Numbers("radius", {2}), plus});
  }
  test::RemoveNode(f, 706);
  f.Add(56, 706,
        {ByteValue("blend_type", 'R', FieldType::kCharacter),
         {{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{702}, uint64_t{705}}},
         Pointer("spine", 800, 1008),
         {{"range", FieldType::kDouble, 0, 2, true}, {-2., -2.}},
         Pointer("start", 0, 1008),
         Pointer("end", 0, 1008),
         ByteValue("sense", sense, FieldType::kCharacter)});
  f.Add(30, 800,
        {Triple("origin", {2, 0, 2}), Triple("direction", {0, 1, 0}), plus});
  return f;
}
TEST(BlendSurface, ExportsARoundedBlock) {
  ExportOptions options;
  options.length_unit = LengthUnit::kMetre;
  const auto model = ModelBuilder::Build(RoundedBlock().report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  const auto step = ExportBody(model.value(), NodeId{1}, options);
  ASSERT_TRUE(step.ok()) << step.error().message;
  EXPECT_EQ(step.value().statistics.solids, 1u);
  EXPECT_EQ(step.value().statistics.faces, 7u);
  EXPECT_NE(step.value().text.find("B_SPLINE_SURFACE"), std::string::npos);
  // The other side of the blend does not close the block.
  const auto turned = ModelBuilder::Build(RoundedBlock('-').report);
  ASSERT_TRUE(turned.ok()) << turned.error().message;
  EXPECT_FALSE(ExportBody(turned.value(), NodeId{1}, options).ok());
}
}  // namespace
}  // namespace openswstep
