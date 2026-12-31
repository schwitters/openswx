// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <thread>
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
              std::numbers::pi / 2 * (reversed_spine ? v : 1 - v);
          const auto at = EvaluateSurface(model.value(), kBlend, u, v);
          ASSERT_TRUE(at.ok()) << at.error().message;
          const Vector3 radial{-std::sin(angle), 0, -std::cos(angle)};
          Near(at.value().position,
               {kRadius * (1 + radial.x), u, kRadius * (1 + radial.z)});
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
      const double angle = std::numbers::pi / 2 * (1 - v),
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
    const auto at = EvaluateSurface(model.value(), kBlend, u, 1);
    ASSERT_TRUE(at.ok()) << at.error().message;
    Near(at.value().position, {kRadius, u, 0});
    CheckAt(model.value(), kBlend, u, .4);
  }
}
void Offset(ModelFixture& f, uint32_t id, uint32_t basis, double distance) {
  f.Add(60, id,
        {Pointer("surface", basis, 1006), Numbers("offset", {distance}),
         Sense('+')});
}
// The spine 1 from y = -3 to 4, the intersection of the surfaces 50 and 51.
void SpineIntersection(ModelFixture& f) {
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
}
// The straight B-curve 110 between two points, with parameters -10 to 10.
void StraightSpline(ModelFixture& f, Vector3 first, Vector3 last) {
  f.Add(134, 110, {Pointer("nurbs", 111, 136), Sense('+')});
  f.Add(136, 111,
        {Integer("degree", 1, FieldType::kShort), Integer("n_vertices", 2),
         Integer("vertex_dim", 3, FieldType::kShort), Integer("n_knots", 2),
         ByteValue("knot_type", 2), Logical("periodic", false),
         Logical("closed", false), Logical("rational", false),
         ByteValue("curve_form", 1), Pointer("bspline_vertices", 112, 45),
         Pointer("knots", 113, 128), Pointer("knot_mult", 114, 127)});
  f.Add(45, 112,
        {Array("vertices", FieldType::kDouble,
               {first.x, first.y, first.z, last.x, last.y, last.z})});
  f.Add(128, 113, {Array("knots", FieldType::kDouble, {-10., 10.})});
  f.Add(127, 114,
        {Array("multiplicities", FieldType::kShort, {int64_t{2}, int64_t{2}})});
}
// The plane z = 0 swept along y from a straight B-curve, x = -10 to 10.
void SweptPatch(ModelFixture& f, uint32_t id) {
  f.Add(67, id,
        {Pointer("section", 110, 1008),
         Triple("sweep", {0, 1, 0}),
         {{"scale", FieldType::kDouble}, {std::monostate{}}},
         Sense('+')});
  StraightSpline(f, {-10, 0, 0}, {10, 0, 0});
}
// Any point of the cylinder must be found again.
void ExpectOnBlend(const Model& model, double y) {
  SCOPED_TRACE(y);
  const double c = std::sqrt(.5);
  const Vector3 point{kRadius * (1 - c), y, kRadius * (1 - c)};
  const auto uv = InvertSurface(model, kBlend, point, 1e-8);
  ASSERT_TRUE(uv.ok()) << uv.error().message;
  EXPECT_NEAR(uv.value().v, .5, 1e-9);
  const auto at = EvaluateSurface(model, kBlend, uv.value().u, uv.value().v);
  ASSERT_TRUE(at.ok()) << at.error().message;
  Near(at.value().position, point, 1e-8);
}
TEST(ParasolidBlendSurface, FollowsAnIntersectionSpine) {
  // The spine is the intersection of both parallel surfaces.
  ModelFixture f;
  Patch(f, 10);
  Plane(f, 11, {1, 0, 0}, {0, 1, 0});
  for (const uint32_t i : {0u, 1u}) Offset(f, 50 + i, 10 + i, kRadius);
  SpineIntersection(f);
  BlendFields b;
  b.spine = 1;
  Blend(f, b);
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  // The spine continues behind its ends, even where the B-surface has ended,
  // but not arbitrarily far.
  for (const double y : {-15., -5., -2.5, 0., 3.5, 4.5, 9., 20.})
    ExpectOnBlend(model.value(), y);
  const double c = kRadius * (1 - std::sqrt(.5));
  for (const double y : {-60., 60.})
    EXPECT_FALSE(InvertSurface(model.value(), kBlend, {c, y, c}, 1e-8).ok());
  // A point beside the continued blend is not on it.
  EXPECT_FALSE(
      InvertSurface(model.value(), kBlend, {c, 9, c + 1e-3}, 1e-6).ok());
}
TEST(ParasolidBlendSurface, FollowsASpineOnOffsetsOfTheSameSurface) {
  // The support is itself parallel to the B-surface of the spine.
  ModelFixture f;
  Patch(f, 9);
  Offset(f, 10, 9, 0);
  Plane(f, 11, {1, 0, 0}, {0, 1, 0});
  Offset(f, 50, 9, kRadius);
  Offset(f, 51, 11, kRadius);
  SpineIntersection(f);
  BlendFields b;
  b.spine = 1;
  Blend(f, b);
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  for (const double y : {-2.5, 0., 3.5, 6.}) ExpectOnBlend(model.value(), y);
}
TEST(ParasolidBlendSurface, RollsOnASweptSpline) {
  for (const bool offset : {false, true}) {
    SCOPED_TRACE(offset);
    ModelFixture f;
    SweptPatch(f, offset ? 9 : 10);
    if (offset) Offset(f, 10, 9, 0);
    Plane(f, 11, {1, 0, 0}, {0, 1, 0});
    SpineLine(f);
    Blend(f);
    const auto model = ModelBuilder::Build(f.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    // The sweep has no ends.
    for (const double y : {-500., 0., 1., 70.}) {
      ExpectOnBlend(model.value(), y);
      CheckAt(model.value(), kBlend, y, .4);
    }
  }
}
TEST(ParasolidBlendSurface, RollsOnASpunSpline) {
  constexpr double kCylinder = 5;
  // The second profile ends above the contact and continues straight.
  for (const double low : {-10., 2 * kRadius})
    for (const bool offset : {false, true}) {
      SCOPED_TRACE(::testing::Message() << low << ' ' << offset);
      ModelFixture f;
      Plane(f, 10, {0, 0, 1}, {1, 0, 0});
      const auto null = [](const char* name, bool vector) {
        return vector
                   ? ModelField{{name, FieldType::kVector},
                                {std::monostate{}, std::monostate{},
                                 std::monostate{}}}
                   : ModelField{{name, FieldType::kDouble}, {std::monostate{}}};
      };
      const double r = offset ? kCylinder - 1 : kCylinder;
      f.Add(68, offset ? 9 : 11,
            {Pointer("profile", 110, 1008), Triple("base", {}),
             Triple("axis", {0, 0, 1}), null("start", true), null("end", true),
             null("x_axis", true), null("start_param", false),
             null("end_param", false), null("scale", false), Sense('-')});
      StraightSpline(f, {r, 0, low}, {r, 0, low + 20});
      if (offset)
        f.Add(
            60, 11,
            {Pointer("surface", 9, 1006), Numbers("offset", {1}), Sense('-')});
      f.Add(31, 20,
            {Triple("center", {0, 0, kRadius}), Triple("normal", {0, 0, 1}),
             Triple("x_axis", {1, 0, 0}),
             Numbers("radius", {kCylinder + kRadius}), Sense('+')});
      Blend(f);
      const auto model = ModelBuilder::Build(f.report);
      ASSERT_TRUE(model.ok()) << model.error().message;
      for (const double u : {-2., .1, 2.5})
        for (const double v : {0., .5, 1.}) {
          const double angle = std::numbers::pi / 2 * (1 - v),
                       out = kCylinder + kRadius - kRadius * std::sin(angle);
          const auto at = EvaluateSurface(model.value(), kBlend, u, v);
          ASSERT_TRUE(at.ok()) << at.error().message;
          Near(at.value().position, {out * std::cos(u), out * std::sin(u),
                                     kRadius * (1 - std::cos(angle))});
          CheckAt(model.value(), kBlend, u, v);
        }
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
// The blend 30 between two planes is a part of the cylinder 12. A second blend
// 40 lies between it and the plane y = 0.
constexpr double kSmall = .5;
struct Nested {
  bool on_blend = true, reversed_spine = false, reversed_support = false;
  double range = kSmall;
  bool intersection = false;
};
Result<Model> NestedBlend(const Nested& n) {
  ModelFixture f;
  Plane(f, 10, {0, 0, 1}, {1, 0, 0});
  Plane(f, 11, {1, 0, 0}, {0, 1, 0});
  Plane(f, 13, {0, 1, 0}, {0, 0, 1});
  SpineLine(f, n.reversed_spine ? '-' : '+');
  const uint8_t sense = n.reversed_support ? '-' : '+';
  f.Add(56, 30,
        {ByteValue("blend_type", 'R', FieldType::kCharacter),
         {{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{10}, uint64_t{11}}},
         Pointer("spine", 20, 1008),
         {{"range", FieldType::kDouble, 0, 2, true}, {kRadius, kRadius}},
         Pointer("start", 0, 1008),
         Pointer("end", 0, 1008),
         Sense(sense)});
  // The natural normal of the blend changes with the sense of its spine.
  const bool outward = n.reversed_spine == n.reversed_support;
  f.Add(51, 12,
        {Triple("origin", {kRadius, 0, kRadius}), Triple("axis", {0, 1, 0}),
         Triple("x_axis", {1, 0, 0}), Numbers("radius", {kRadius}),
         Sense(outward ? '+' : '-')});
  const uint32_t support = n.on_blend ? 30 : 12;
  const double radius = kRadius + (outward ? n.range : -n.range);
  f.Add(31, 21,
        {Triple("center", {kRadius, kSmall, kRadius}),
         Triple("normal", {0, 1, 0}), Triple("x_axis", {0, 0, -1}),
         Numbers("radius", {radius}), Sense('+')});
  f.Add(60, 50,
        {Pointer("surface", support, 1006), Numbers("offset", {n.range}),
         Sense(sense)});
  f.Add(
      60, 51,
      {Pointer("surface", 13, 1006), Numbers("offset", {kSmall}), Sense('+')});
  if (n.intersection) {
    // Its direction follows from both normals.
    const bool forward = !n.reversed_spine;
    std::vector<ScalarValue> positions;
    std::vector<Vector3> ends;
    constexpr unsigned kPoints = 9;
    for (unsigned i = 0; i < kPoints; ++i) {
      const double a = std::numbers::pi / 2 * (forward ? kPoints - 1 - i : i) /
                       (kPoints - 1);
      const Vector3 p{kRadius - radius * std::sin(a), kSmall,
                      kRadius - radius * std::cos(a)};
      ends.push_back(p);
      for (const double value : {p.x, p.y, p.z}) positions.emplace_back(value);
    }
    f.Add(38, 1,
          {{{"surface", FieldType::kPointer, 1006, 2, true},
            {uint64_t{50}, uint64_t{51}}},
           Pointer("chart", 2, 40),
           Pointer("start", 3, 41),
           Pointer("end", 4, 41),
           Sense('+')});
    f.Add(40, 2,
          {Numbers("base_parameter", {0.}),
           Numbers("base_scale", {1.}),
           Integer("chart_count", kPoints),
           Numbers("chordal_error", {.1}),
           Numbers("angular_error", {1.}),
           {{"parameter_error", FieldType::kDouble, 0, 2, true},
            {std::monostate{}, std::monostate{}}},
           Array("positions", FieldType::kIntersectionPoint,
                 std::move(positions))});
    for (const uint32_t id : {3u, 4u}) {
      const auto p = id == 3 ? ends.front() : ends.back();
      f.Add(
          41, id,
          {ByteValue("type", 'L', FieldType::kCharacter),
           Array("positions", FieldType::kIntersectionPoint, {p.x, p.y, p.z})});
    }
  }
  BlendFields b;
  b.surfaces[0] = support;
  b.surfaces[1] = 13;
  b.ranges[0] = n.range;
  b.ranges[1] = kSmall;
  b.spine = n.intersection ? 1 : 21;
  Blend(f, b, 40);
  return ModelBuilder::Build(f.report);
}
TEST(ParasolidBlendSurface, LiesOnAnotherBlend) {
  constexpr NodeId kOuter{40};
  for (const bool spine : {false, true})
    for (const bool support : {false, true})
      for (const double range : {kSmall, -kSmall}) {
        SCOPED_TRACE(::testing::Message()
                     << spine << ", " << support << ", " << range);
        const auto on_blend = NestedBlend({true, spine, support, range}),
                   on_cylinder = NestedBlend({false, spine, support, range});
        ASSERT_TRUE(on_blend.ok()) << on_blend.error().message;
        ASSERT_TRUE(on_cylinder.ok()) << on_cylinder.error().message;
        for (const double u : {.2, .8, 1.4})
          for (const double v : {0., .4, 1.}) {
            const auto a = EvaluateSurface(on_blend.value(), kOuter, u, v),
                       b = EvaluateSurface(on_cylinder.value(), kOuter, u, v);
            ASSERT_TRUE(a.ok()) << a.error().message;
            ASSERT_TRUE(b.ok()) << b.error().message;
            Near(a.value().position, b.value().position);
            Near(a.value().u_derivative, b.value().u_derivative);
            Near(a.value().v_derivative, b.value().v_derivative);
            CheckAt(on_blend.value(), kOuter, u, v);
          }
      }
}
TEST(ParasolidBlendSurface, FollowsASpineOnTheOffsetOfABlend) {
  constexpr NodeId kOffset{50}, kOuter{40};
  for (const bool reversed : {false, true})
    for (const double range : {kSmall, -kSmall}) {
      SCOPED_TRACE(::testing::Message() << reversed << ", " << range);
      const auto model = NestedBlend({true, reversed, false, range, true});
      ASSERT_TRUE(model.ok()) << model.error().message;
      const double outward = reversed ? -1 : 1,
                   radius = kRadius + outward * range;
      for (const double v : {0., .3, 1.}) {
        const double a = std::numbers::pi / 2 * (reversed ? v : 1 - v);
        const Vector3 radial{-std::sin(a), 0, -std::cos(a)};
        const auto at = EvaluateSurface(model.value(), kOffset, 3, v);
        ASSERT_TRUE(at.ok()) << at.error().message;
        Near(at.value().position,
             {kRadius + radius * radial.x, 3, kRadius + radius * radial.z});
        const auto normal = EvaluateSurfaceNormal(model.value(), kOffset, 3, v);
        ASSERT_TRUE(normal.ok()) << normal.error().message;
        Near(normal.value(), {outward * radial.x, 0, outward * radial.z});
        CheckAt(model.value(), kOffset, 3, v);
      }
      // Its points have the distance kSmall from the spine circle.
      const auto chart =
          EvaluateIntersectionChart(model.value(), NodeId{1}, 1e-6, 1e-9);
      ASSERT_TRUE(chart.ok()) << chart.error().message;
      const auto& t = chart.value().parameterization.parameters;
      for (const double s : {.1, .47, .9})
        for (const double v : {0., .6, 1.}) {
          const double u = std::lerp(t.front(), t.back(), s);
          const auto at = EvaluateSurface(model.value(), kOuter, u, v);
          ASSERT_TRUE(at.ok()) << at.error().message;
          const auto p = at.value().position;
          EXPECT_NEAR(
              std::hypot(std::hypot(p.x - kRadius, p.z - kRadius) - radius,
                         p.y - kSmall),
              kSmall, 1e-9);
          CheckAt(model.value(), kOuter, u, v);
        }
    }
}
TEST(ParasolidBlendSurface, RejectsOffsetsBeyondTheSpine) {
  const auto model = NestedBlend({true, false, false, -kRadius});
  ASSERT_TRUE(model.ok()) << model.error().message;
  EXPECT_FALSE(EvaluateSurface(model.value(), NodeId{50}, 0, .5).ok());
  EXPECT_FALSE(InvertSurface(model.value(), NodeId{50}, {}, 1e-6).ok());
}
TEST(ParasolidBlendSurface, RejectsCycles) {
  ModelFixture f;
  Plane(f, 10, {0, 0, 1}, {1, 0, 0});
  SpineLine(f);
  BlendFields b;
  b.surfaces[1] = 32;
  Blend(f, b);
  b.surfaces[1] = 30;
  Blend(f, b, 32);
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  for (unsigned i = 0; i < 2; ++i) {
    const auto at = EvaluateSurface(model.value(), kBlend, 0, .5);
    ASSERT_FALSE(at.ok());
    EXPECT_EQ(at.error().message, "Blend depends on itself");
  }
}
TEST(ParasolidBlendSurface, CanBeEvaluatedConcurrently) {
  const auto model = NestedBlend({true, false, false, kSmall, true});
  ASSERT_TRUE(model.ok()) << model.error().message;
  const auto copy = model.value();
  std::array<Vector3, 8> points{};
  std::vector<std::thread> threads;
  for (std::size_t i = 0; i < points.size(); ++i)
    threads.emplace_back([&, i] {
      const auto at =
          EvaluateSurface(i % 2 ? copy : model.value(), NodeId{40}, 1, .5);
      if (at.ok()) points[i] = at.value().position;
    });
  for (auto& thread : threads) thread.join();
  EXPECT_GT(std::hypot(points[0].x, points[0].y, points[0].z), 0);
  for (const auto& p : points) Near(p, points[0], 0);
}
TEST(ParasolidBlendSurface, EndsInAPointWhereItsSupportsTouch) {
  // Cylinders around X and Y. The spine is (c, c, s) * 7 at the angle u, and
  // both contacts meet in (0, 0, 5) at its top.
  constexpr double kCylinder = 5, kSpine = kCylinder + kRadius;
  const double r = std::sqrt(.5), top = std::numbers::pi / 2;
  ModelFixture f;
  for (const uint32_t id : {10u, 11u})
    f.Add(51, id,
          {Triple("origin", {}),
           Triple("axis", id == 10 ? Vector3{1, 0, 0} : Vector3{0, 1, 0}),
           Triple("x_axis", {0, 0, 1}), Numbers("radius", {kCylinder}),
           Sense('+')});
  f.Add(32, 20,
        {Triple("center", {}), Triple("normal", {r, -r, 0}),
         Triple("x_axis", {r, r, 0}), Numbers("major_radius", {kSpine / r}),
         Numbers("minor_radius", {kSpine}), Sense('+')});
  Blend(f);
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  for (const double u : {.9, 1.4}) {
    const double c = std::cos(u), s = std::sin(u);
    for (const double v : {0., 1.}) {
      const auto at = EvaluateSurface(model.value(), kBlend, u, v);
      ASSERT_TRUE(at.ok()) << at.error().message;
      Near(at.value().position,
           {(v == 1 ? kSpine : kCylinder) * c,
            (v == 1 ? kCylinder : kSpine) * c, kCylinder * s});
    }
    CheckAt(model.value(), kBlend, u, .4);
  }
  for (const double v : {0., .4, 1.}) {
    const auto at = EvaluateSurface(model.value(), kBlend, top, v);
    ASSERT_TRUE(at.ok()) << at.error().message;
    Near(at.value().position, {0, 0, kCylinder});
    Near(at.value().v_derivative, {});
    if (v == .4) continue;
    Near(at.value().u_derivative,
         {v == 1 ? -kSpine : -kCylinder, v == 1 ? -kCylinder : -kSpine, 0});
  }
}
// A cliff edge is a blend with the radius zero around the edge curve 21.
void CliffEdge(ModelFixture& f, uint32_t id) {
  BlendFields edge;
  edge.ranges[0] = edge.ranges[1] = 0;
  edge.spine = 21;
  Blend(f, edge, id);
}
TEST(ParasolidBlendSurface, RollsAlongACliffEdge) {
  // The edge is above the plane z = 0, straight or around Z.
  constexpr double kEdge = 5, kHeight = 1.5;
  const double across =
      std::sqrt(kRadius * kRadius - (kRadius - kHeight) * (kRadius - kHeight));
  for (const bool circular : {false, true})
    for (const bool first : {false, true}) {
      SCOPED_TRACE(::testing::Message() << circular << ", " << first);
      ModelFixture f;
      Plane(f, 10, {0, 0, 1}, {1, 0, 0});
      Plane(f, 11, {1, 0, 0}, {0, 1, 0});
      const auto circle = [&](uint32_t id, double radius, double z) {
        f.Add(31, id,
              {Triple("center", {0, 0, z}), Triple("normal", {0, 0, 1}),
               Triple("x_axis", {1, 0, 0}), Numbers("radius", {radius}),
               Sense('+')});
      };
      const auto line = [&](uint32_t id, double x, double z) {
        f.Add(30, id,
              {Triple("origin", {x, 0, z}), Triple("direction", {0, 1, 0}),
               Sense('+')});
      };
      if (circular) {
        circle(20, kEdge + across, kRadius);
        circle(21, kEdge, kHeight);
      } else {
        line(20, kEdge + across, kRadius);
        line(21, kEdge, kHeight);
      }
      CliffEdge(f, 40);
      BlendFields b;
      b.type = 'E';
      b.surfaces[0] = first ? 40 : 10;
      b.surfaces[1] = first ? 10 : 40;
      Blend(f, b);
      const auto model = ModelBuilder::Build(f.report);
      ASSERT_TRUE(model.ok()) << model.error().message;
      for (const double u : {-1.2, .3, 2.})
        for (const double v : {0., .4, 1.}) {
          CheckAt(model.value(), kBlend, u, v);
          if (v == .4) continue;
          const bool on_edge = first == (v == 1);
          const double r = on_edge ? kEdge : kEdge + across,
                       z = on_edge ? kHeight : 0;
          const auto at = EvaluateSurface(model.value(), kBlend, u, v);
          ASSERT_TRUE(at.ok()) << at.error().message;
          Near(at.value().position,
               circular ? Vector3{r * std::cos(u), r * std::sin(u), z}
                        : Vector3{r, u, z});
        }
    }
}
TEST(ParasolidBlendSurface, RollsAlongAnEllipticCliffEdge) {
  // The curve of the ball's center beside an ellipse is no ellipse. Next to one
  // point, a circle around the center of curvature replaces it.
  constexpr double kMajor = 5, kMinor = 3, kHeight = 1.5;
  const double across =
      std::sqrt(kRadius * kRadius - (kRadius - kHeight) * (kRadius - kHeight));
  for (const double angle :
       {0., .7, std::numbers::pi / 2, 2.5, std::numbers::pi, 4., 5.5}) {
    SCOPED_TRACE(angle);
    const double c = std::cos(angle), s = std::sin(angle),
                 speed = std::hypot(kMajor * s, kMinor * c),
                 curvature = speed * speed * speed / (kMajor * kMinor);
    const Vector3 foot{kMajor * c, kMinor * s, kHeight},
        outward{kMinor * c / speed, kMajor * s / speed, 0};
    ModelFixture f;
    Plane(f, 10, {0, 0, 1}, {1, 0, 0});
    f.Add(31, 20,
          {Triple("center", {foot.x - curvature * outward.x,
                             foot.y - curvature * outward.y, kRadius}),
           Triple("normal", {0, 0, 1}), Triple("x_axis", outward),
           Numbers("radius", {curvature + across}), Sense('+')});
    f.Add(32, 21,
          {Triple("center", {0, 0, kHeight}), Triple("normal", {0, 0, 1}),
           Triple("x_axis", {1, 0, 0}), Numbers("major_radius", {kMajor}),
           Numbers("minor_radius", {kMinor}), Sense('+')});
    CliffEdge(f, 40);
    BlendFields b;
    b.type = 'E';
    b.surfaces[0] = 40;
    b.surfaces[1] = 10;
    Blend(f, b);
    const auto model = ModelBuilder::Build(f.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    for (const double v : {0., .4, 1.}) CheckAt(model.value(), kBlend, 0, v);
    const auto on_edge = EvaluateSurface(model.value(), kBlend, 0, 1),
               on_plane = EvaluateSurface(model.value(), kBlend, 0, 0);
    ASSERT_TRUE(on_edge.ok()) << on_edge.error().message;
    ASSERT_TRUE(on_plane.ok()) << on_plane.error().message;
    Near(on_edge.value().position, foot);
    // The foot follows the edge around the center of curvature.
    Near(on_edge.value().u_derivative,
         {-curvature * outward.y, curvature * outward.x, 0});
    Near(on_plane.value().position,
         {foot.x + across * outward.x, foot.y + across * outward.y, 0});
  }
}
TEST(ParasolidBlendSurface, TouchesATubeInsideTheBallOnItsFarSide) {
  // A ball that is larger than the tube. Its center is 1.5 = 2 - .5 away from
  // the center line of the tube, and the contact is on the other side of it.
  constexpr double kTube = .5, kHeight = 1.1, kMajor = 10;
  for (const bool ring : {false, true}) {
    SCOPED_TRACE(ring);
    ModelFixture f;
    Plane(f, 10, {0, 0, 1}, {1, 0, 0});
    if (ring) {
      f.Add(
          54, 11,
          {Triple("center", {0, 0, kHeight}), Triple("axis", {0, 0, 1}),
           Numbers("major_radius", {kMajor}), Numbers("minor_radius", {kTube}),
           Triple("x_axis", {1, 0, 0}), Sense('-')});
      f.Add(31, 20,
            {Triple("center", {0, 0, kRadius}), Triple("normal", {0, 0, 1}),
             Triple("x_axis", {1, 0, 0}), Numbers("radius", {kMajor + 1.2}),
             Sense('+')});
    } else {
      f.Add(51, 11,
            {Triple("origin", {kMajor, 0, kHeight}), Triple("axis", {0, 1, 0}),
             Triple("x_axis", {1, 0, 0}), Numbers("radius", {kTube}),
             Sense('-')});
      f.Add(30, 20,
            {Triple("origin", {kMajor + 1.2, 0, kRadius}),
             Triple("direction", {0, 1, 0}), Sense('+')});
    }
    Blend(f);
    const auto model = ModelBuilder::Build(f.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    for (const double u : {-1., .7}) {
      for (const double v : {0., .4, 1.}) CheckAt(model.value(), kBlend, u, v);
      const auto at = EvaluateSurface(model.value(), kBlend, u, 0);
      ASSERT_TRUE(at.ok()) << at.error().message;
      const double r = kMajor - .4;
      Near(at.value().position,
           ring ? Vector3{r * std::cos(u), r * std::sin(u), kHeight - .3}
                : Vector3{r, u, kHeight - .3});
    }
  }
}
TEST(ParasolidBlendSurface, RejectsOtherCliffEdges) {
  for (const unsigned kind : {0u, 1u, 2u}) {
    SCOPED_TRACE(kind);
    ModelFixture f;
    Plane(f, 10, {0, 0, 1}, {1, 0, 0});
    Plane(f, 11, {1, 0, 0}, {0, 1, 0});
    SpineLine(f);
    if (kind == 1)
      f.Add(133, 21,
            {Pointer("basis_curve", 20, 1008), Triple("point_1", {}),
             Triple("point_2", {0, 1, 0}), Numbers("parm_1", {0}),
             Numbers("parm_2", {1}), Sense('+')});
    else
      f.Add(30, 21,
            {Triple("origin", {0, 0, kind == 2 ? 1. : 2.}),
             Triple("direction", {0, 1, 0}), Sense('+')});
    CliffEdge(f, 40);
    BlendFields b;
    b.type = kind == 0 ? 'R' : 'E';
    b.surfaces[1] = 40;
    Blend(f, b);
    const auto model = ModelBuilder::Build(f.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    const auto at = EvaluateSurface(model.value(), kBlend, 0, .5);
    ASSERT_FALSE(at.ok());
    EXPECT_EQ(at.error().message,
              kind == 0 ? "Blend type does not match its number of cliff edges"
              : kind == 1 ? "Cliff edges must be straight, circular or elliptic"
                          : "Blend center is not at its radius");
  }
}
TEST(ParasolidBlendSurface, LimitsOfTheSpineDoNotChangeTheSurface) {
  std::array<Vector3, 2> points;
  for (const bool limited : {false, true}) {
    ModelFixture f;
    Plane(f, 10, {0, 0, 1}, {1, 0, 0});
    Plane(f, 11, {1, 0, 0}, {0, 1, 0});
    SpineLine(f);
    BlendFields fields;
    fields.limit = limited ? 21 : 0;
    f.Add(41, 21,
          {ByteValue("type", 'L', FieldType::kCharacter),
           Array("positions", FieldType::kIntersectionPoint,
                 {kRadius, 0., kRadius})});
    Blend(f, fields);
    const auto model = ModelBuilder::Build(f.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    const auto at = EvaluateSurface(model.value(), kBlend, 1, .3);
    ASSERT_TRUE(at.ok()) << at.error().message;
    points[limited] = at.value().position;
    CheckAt(model.value(), kBlend, 1, .3);
  }
  Near(points[1], points[0], 0);
}
TEST(ParasolidBlendSurface, RejectsUnsupportedBlends) {
  struct Case {
    BlendFields fields;
    std::string message;
  };
  std::vector<Case> cases(5);
  cases[0].fields.type = 'E';
  cases[0].message = "Blend type does not match its number of cliff edges";
  cases[1].fields.type = 'X';
  cases[1].message = "Only rolling ball and cliff edge blends are supported";
  cases[2].fields.ranges[1] = 3;
  cases[2].message = "Blends require one nonzero constant radius";
  cases[3].fields.ranges[0] = cases[3].fields.ranges[1] = 0;
  cases[3].message = cases[2].message;
  cases[4].fields.surfaces[1] = 31;
  cases[4].message = "Blend support is not supported";
  for (const auto& c : cases) {
    SCOPED_TRACE(c.message);
    ModelFixture f;
    Plane(f, 10, {0, 0, 1}, {1, 0, 0});
    Plane(f, 11, {1, 0, 0}, {0, 1, 0});
    SpineLine(f);
    Bound(f, 0);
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
