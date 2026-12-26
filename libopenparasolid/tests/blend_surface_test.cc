// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "model_test_helpers.h"
#include "openparasolid/evaluate.h"

namespace openparasolid {
namespace {
using namespace test;
constexpr double kRadius = 2;
constexpr NodeId kBlend{30}, kBound{31};

ModelField Triple(const char* name, Vector3 v) {
  return Numbers(name, {v.x, v.y, v.z}, FieldType::kVector);
}
ModelField Sense(uint8_t sense) {
  return ByteValue("sense", sense, FieldType::kCharacter);
}
void Plane(ModelFixture& f, uint32_t id, Vector3 normal, Vector3 x,
           uint8_t sense = '+') {
  f.Add(50, id,
        {Triple("origin", {}), Triple("normal", normal), Triple("x_axis", x),
         Sense(sense)});
}
// The square -10..10 of the plane z = 0, with U = x and V = y.
void Patch(ModelFixture& f, uint32_t id) {
  f.Add(124, id, {Pointer("nurbs", 102, 126), Sense('+')});
  f.Add(126, 102,
        {Integer("u_degree", 1, FieldType::kShort),
         Integer("v_degree", 1, FieldType::kShort),
         Integer("n_u_vertices", 2),
         Integer("n_v_vertices", 2),
         Integer("n_u_knots", 2),
         Integer("n_v_knots", 2),
         Logical("u_periodic", false),
         Logical("v_periodic", false),
         Logical("u_closed", false),
         Logical("v_closed", false),
         ByteValue("u_knot_type", 2),
         ByteValue("v_knot_type", 2),
         ByteValue("surface_form", 1),
         Logical("rational", false),
         Integer("vertex_dim", 3, FieldType::kShort),
         Pointer("bspline_vertices", 103, 45),
         Pointer("u_knots", 104, 128),
         Pointer("v_knots", 104, 128),
         Pointer("u_knot_mult", 105, 127),
         Pointer("v_knot_mult", 105, 127)});
  f.Add(45, 103,
        {Array("vertices", FieldType::kDouble,
               {-10., -10., 0., -10., 10., 0., 10., -10., 0., 10., 10., 0.})});
  f.Add(128, 104, {Array("knots", FieldType::kDouble, {-10., 10.})});
  f.Add(127, 105,
        {Array("multiplicities", FieldType::kShort, {int64_t{2}, int64_t{2}})});
}
void SpineLine(ModelFixture& f, uint8_t sense = '+') {
  f.Add(30, 20,
        {Triple("origin", {kRadius, 0, kRadius}),
         Triple("direction", {0, 1, 0}), Sense(sense)});
}
struct BlendFields {
  double ranges[2] = {kRadius, kRadius};
  uint8_t type = 'R';
  uint32_t surfaces[2] = {10, 11};
  uint32_t spine = 20, limit = 0;
};
void Blend(ModelFixture& f, const BlendFields& b = {}, uint32_t id = 30) {
  f.Add(
      56, id,
      {ByteValue("blend_type", b.type, FieldType::kCharacter),
       {{"surface", FieldType::kPointer, 1006, 2, true},
        {uint64_t{b.surfaces[0]}, uint64_t{b.surfaces[1]}}},
       Pointer("spine", b.spine, 1008),
       {{"range", FieldType::kDouble, 0, 2, true}, {b.ranges[0], b.ranges[1]}},
       Pointer("start", b.limit, 1008),
       Pointer("end", 0, 1008),
       Sense('+')});
}
void Bound(ModelFixture& f, int64_t boundary) {
  f.Add(59, 31,
        {Integer("boundary", boundary, FieldType::kShort),
         Pointer("blend", 30, 56), Sense('+')});
}
void Near(Vector3 actual, Vector3 expected, double tolerance = 1e-9) {
  EXPECT_NEAR(actual.x, expected.x, tolerance);
  EXPECT_NEAR(actual.y, expected.y, tolerance);
  EXPECT_NEAR(actual.z, expected.z, tolerance);
}
// Compares both derivatives with differences and inverts the point.
void CheckAt(const Model& model, NodeId surface, double u, double v) {
  SCOPED_TRACE(::testing::Message() << u << ", " << v);
  const auto at = EvaluateSurface(model, surface, u, v);
  ASSERT_TRUE(at.ok()) << at.error().message;
  constexpr double h = 1e-4;
  const auto difference = [&](double du, double dv) {
    const auto a = EvaluateSurface(model, surface, u - du, v - dv),
               b = EvaluateSurface(model, surface, u + du, v + dv);
    EXPECT_TRUE(a.ok() && b.ok());
    if (!a.ok() || !b.ok()) return Vector3{};
    const auto p = a.value().position, q = b.value().position;
    return Vector3{(q.x - p.x) / (2 * h), (q.y - p.y) / (2 * h),
                   (q.z - p.z) / (2 * h)};
  };
  Near(at.value().u_derivative, difference(h, 0), 1e-6);
  Near(at.value().v_derivative, difference(0, h), 1e-6);
  const auto uv = InvertSurface(model, surface, at.value().position, 1e-8);
  ASSERT_TRUE(uv.ok()) << uv.error().message;
  EXPECT_NEAR(uv.value().u, u, 1e-7);
  EXPECT_NEAR(uv.value().v, v, 1e-7);
}

TEST(ParasolidBlendSurface, BetweenPlanesIsACylinder) {
  // Sense and range sign compensate each other; a reversed spine swaps V.
  for (const bool reversed_support : {false, true})
    for (const bool reversed_spine : {false, true}) {
      SCOPED_TRACE(::testing::Message()
                   << reversed_support << ", " << reversed_spine);
      ModelFixture f;
      Plane(f, 10, {0, 0, 1}, {1, 0, 0}, reversed_support ? '-' : '+');
      Plane(f, 11, {1, 0, 0}, {0, 1, 0});
      SpineLine(f, reversed_spine ? '-' : '+');
      BlendFields b;
      if (reversed_support) b.ranges[0] = -kRadius;
      Blend(f, b);
      const auto model = ModelBuilder::Build(f.report);
      ASSERT_TRUE(model.ok()) << model.error().message;
      for (const double u : {-3., 0., 7.5})
        for (const double v : {0., .3, 1.}) {
          const double angle =
              std::numbers::pi / 2 * (reversed_spine ? 1 - v : v);
          const auto at = EvaluateSurface(model.value(), kBlend, u, v);
          ASSERT_TRUE(at.ok()) << at.error().message;
          const Vector3 radial{-std::sin(angle), 0, -std::cos(angle)};
          Near(at.value().position,
               {kRadius * (1 + radial.x), u, kRadius * (1 + radial.z)});
          // The natural normal is opposite to dP/du x dP/dv.
          const auto normal =
              EvaluateSurfaceNormal(model.value(), kBlend, u, v);
          ASSERT_TRUE(normal.ok()) << normal.error().message;
          const double s = reversed_spine ? -1 : 1;
          Near(normal.value(), {s * radial.x, 0, s * radial.z});
          CheckAt(model.value(), kBlend, u, v);
        }
      const auto off =
          InvertSurface(model.value(), kBlend, {kRadius, 0, kRadius / 2}, 1e-6);
      EXPECT_FALSE(off.ok());
    }
}
TEST(ParasolidBlendSurface, BetweenCylinderAndPlaneIsATorus) {
  constexpr double kCylinder = 5;
  ModelFixture f;
  Plane(f, 10, {0, 0, 1}, {1, 0, 0});
  f.Add(51, 11,
        {Triple("origin", {}), Triple("axis", {0, 0, 1}),
         Triple("x_axis", {1, 0, 0}), Numbers("radius", {kCylinder}),
         Sense('+')});
  f.Add(31, 20,
        {Triple("center", {0, 0, kRadius}), Triple("normal", {0, 0, 1}),
         Triple("x_axis", {1, 0, 0}), Numbers("radius", {kCylinder + kRadius}),
         Sense('+')});
  Blend(f);
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  for (const double u : {-2., .1, 2.5})
    for (const double v : {0., .5, 1.}) {
      const double angle = std::numbers::pi / 2 * v,
                   r = kCylinder + kRadius - kRadius * std::sin(angle);
      const auto at = EvaluateSurface(model.value(), kBlend, u, v);
      ASSERT_TRUE(at.ok()) << at.error().message;
      Near(at.value().position,
           {r * std::cos(u), r * std::sin(u), kRadius * (1 - std::cos(angle))});
      CheckAt(model.value(), kBlend, u, v);
    }
}
TEST(ParasolidBlendSurface, ContinuesABSurfaceSupportBeyondItsDomain) {
  ModelFixture f;
  Patch(f, 10);
  Plane(f, 11, {1, 0, 0}, {0, 1, 0});
  SpineLine(f);
  Blend(f);
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  for (const double u : {-12., 1., 12.}) {
    const auto at = EvaluateSurface(model.value(), kBlend, u, 0);
    ASSERT_TRUE(at.ok()) << at.error().message;
    Near(at.value().position, {kRadius, u, 0});
    CheckAt(model.value(), kBlend, u, .4);
  }
}
TEST(ParasolidBlendSurface, FollowsAnIntersectionSpine) {
  // The spine is the intersection of both parallel surfaces.
  ModelFixture f;
  Patch(f, 10);
  Plane(f, 11, {1, 0, 0}, {0, 1, 0});
  for (const uint32_t i : {0u, 1u})
    f.Add(60, 50 + i,
          {Pointer("surface", 10 + i, 1006), Numbers("offset", {kRadius}),
           Sense('+')});
  f.Add(38, 1,
        {{{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{50}, uint64_t{51}}},
         Pointer("chart", 2, 40),
         Pointer("start", 3, 41),
         Pointer("end", 4, 41),
         Sense('+')});
  std::vector<ScalarValue> positions;
  for (const double y : {-3., -1., 2., 4.})
    for (const double value : {kRadius, y, kRadius})
      positions.emplace_back(value);
  f.Add(40, 2,
        {Numbers("base_parameter", {0.}),
         Numbers("base_scale", {1.}),
         Integer("chart_count", 4),
         Numbers("chordal_error", {.1}),
         Numbers("angular_error", {1.}),
         {{"parameter_error", FieldType::kDouble, 0, 2, true},
          {std::monostate{}, std::monostate{}}},
         Array("positions", FieldType::kIntersectionPoint,
               std::move(positions))});
  for (const uint32_t id : {3u, 4u})
    f.Add(41, id,
          {ByteValue("type", 'L', FieldType::kCharacter),
           Array("positions", FieldType::kIntersectionPoint,
                 {kRadius, id == 3 ? -3. : 4., kRadius})});
  BlendFields b;
  b.spine = 1;
  Blend(f, b);
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  for (const double y : {-2.5, 0., 3.5}) {
    // Any point of the cylinder must be found again.
    const double c = std::sqrt(.5);
    const Vector3 point{kRadius * (1 - c), y, kRadius * (1 - c)};
    const auto uv = InvertSurface(model.value(), kBlend, point, 1e-8);
    ASSERT_TRUE(uv.ok()) << uv.error().message;
    EXPECT_NEAR(uv.value().v, .5, 1e-9);
    const auto at =
        EvaluateSurface(model.value(), kBlend, uv.value().u, uv.value().v);
    ASSERT_TRUE(at.ok()) << at.error().message;
    Near(at.value().position, point, 1e-8);
  }
}
TEST(ParasolidBlendSurface, BoundIsOrthogonalToTheOtherSupport) {
  for (const int64_t boundary : {0, 1}) {
    ModelFixture f;
    Plane(f, 10, {0, 0, 1}, {1, 0, 0});
    Plane(f, 11, {1, 0, 0}, {0, 1, 0});
    SpineLine(f);
    Blend(f);
    Bound(f, boundary);
    const auto model = ModelBuilder::Build(f.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    const auto on = EvaluateSurface(model.value(), kBound, 3, 0);
    ASSERT_TRUE(on.ok()) << on.error().message;
    Near(on.value().position,
         boundary == 0 ? Vector3{0, 3, kRadius} : Vector3{kRadius, 3, 0});
    const auto away = on.value().v_derivative;
    EXPECT_NEAR(std::abs(boundary == 0 ? away.x : away.z), 1, 1e-12);
    for (const double v : {-1., 0., .5}) CheckAt(model.value(), kBound, 3, v);
  }
}
TEST(ParasolidBlendSurface, RejectsUnsupportedBlends) {
  struct Case {
    BlendFields fields;
    std::string message;
  };
  std::vector<Case> cases(5);
  cases[0].fields.type = 'E';
  cases[0].message = "Only rolling ball blends are supported";
  cases[1].fields.limit = 20;
  cases[1].message = "Blends with limits are not supported";
  cases[2].fields.ranges[1] = 3;
  cases[2].message = "Blends require one nonzero constant radius";
  cases[3].fields.ranges[0] = cases[3].fields.ranges[1] = 0;
  cases[3].message = cases[2].message;
  cases[4].fields.surfaces[1] = 32;
  cases[4].message = "Blend support is not supported";
  for (const auto& c : cases) {
    SCOPED_TRACE(c.message);
    ModelFixture f;
    Plane(f, 10, {0, 0, 1}, {1, 0, 0});
    Plane(f, 11, {1, 0, 0}, {0, 1, 0});
    SpineLine(f);
    Blend(f, {}, 32);
    Blend(f, c.fields);
    const auto model = ModelBuilder::Build(f.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    const auto at = EvaluateSurface(model.value(), kBlend, 0, .5);
    ASSERT_FALSE(at.ok());
    EXPECT_EQ(at.error().message, c.message);
    EXPECT_FALSE(InvertSurface(model.value(), kBlend, {}, 1e-6).ok());
  }
}
}  // namespace
}  // namespace openparasolid
