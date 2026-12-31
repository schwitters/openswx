// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/blend_edge.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../../libopenparasolid/tests/model_test_helpers.h"
#include "openparasolid/evaluate.h"

namespace openswstep {
namespace {
using namespace openparasolid;
using namespace openparasolid::test;
constexpr double kRadius = 2, kTolerance = 1e-4;

ModelField Triple(const char* name, Vector3 v) {
  return Numbers(name, {v.x, v.y, v.z}, FieldType::kVector);
}
ModelField Sense() { return ByteValue("sense", '+', FieldType::kCharacter); }
void Plane(ModelFixture& f, uint32_t id, Vector3 origin, Vector3 normal,
           Vector3 x) {
  f.Add(50, id,
        {Triple("origin", origin), Triple("normal", normal),
         Triple("x_axis", x), Sense()});
}
// The square -10..10 of the plane z = `height`, with U = x and V = y.
void Patch(ModelFixture& f, uint32_t id, double height) {
  const uint32_t n = id * 100;
  f.Add(124, id, {Pointer("nurbs", n, 126), Sense()});
  f.Add(126, n,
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
         Pointer("bspline_vertices", n + 1, 45),
         Pointer("u_knots", n + 2, 128),
         Pointer("v_knots", n + 2, 128),
         Pointer("u_knot_mult", n + 3, 127),
         Pointer("v_knot_mult", n + 3, 127)});
  f.Add(45, n + 1,
        {Array("vertices", FieldType::kDouble,
               {-10., -10., height, -10., 10., height, 10., -10., height, 10.,
                10., height})});
  f.Add(128, n + 2, {Array("knots", FieldType::kDouble, {-10., 10.})});
  f.Add(127, n + 3,
        {Array("multiplicities", FieldType::kShort, {int64_t{2}, int64_t{2}})});
}
enum class Kind { kContact, kOblique, kSpun };
// A blend between the B-surface z = 0 and the plane x = 0. Its edge is either
// the contact line on the B-surface or an ellipse on an oblique plane. The
// contact face lies on the B-surface z = `gap`, a copy of the support. The last
// kind is a section of a cylinder that is spun from a B-curve.
Vector3 PointAt(Kind kind, double t) {
  if (kind == Kind::kContact) return {kRadius, 7 * t - 3, 0};
  if (kind == Kind::kSpun) {
    const double y = kRadius * std::sin(t);
    return {kRadius * std::cos(t), y, .8 * (3 - y) / .6};
  }
  const double angle = std::numbers::pi / 2 * t,
               z = kRadius * (1 - std::cos(angle));
  return {kRadius * (1 - std::sin(angle)), 3 - .75 * z, z};
}
Result<std::vector<internal::IntersectionCurveRecovery>> Recover(
    Kind kind, double gap = 0, bool swap = false, bool skip = false,
    bool trimmed = false, bool flat = false) {
  using Return = Result<std::vector<internal::IntersectionCurveRecovery>>;
  ModelFixture f;
  if (flat)
    Plane(f, 10, {}, {0, 0, 1}, {1, 0, 0});
  else
    Patch(f, 10, 0);
  Plane(f, 11, {}, {1, 0, 0}, {0, 1, 0});
  Plane(f, 12, {0, 3, 0}, {0, .8, .6}, {1, 0, 0});
  Patch(f, 13, gap);
  f.Add(68, 14,
        {Pointer("profile", 1400, 1008),
         Triple("base", {}),
         Triple("axis", {0, 0, 1}),
         Triple("start", {}),
         Triple("end", {}),
         {{"start_param", FieldType::kDouble}, {std::monostate{}}},
         {{"end_param", FieldType::kDouble}, {std::monostate{}}},
         Triple("x_axis", {1, 0, 0}),
         {{"scale", FieldType::kDouble}, {std::monostate{}}},
         Sense()});
  f.Add(134, 1400, {Pointer("nurbs", 1401, 136), Sense()});
  f.Add(136, 1401,
        {Integer("degree", 1, FieldType::kShort), Integer("n_vertices", 2),
         Integer("vertex_dim", 3, FieldType::kShort), Integer("n_knots", 2),
         ByteValue("knot_type", 2), Logical("periodic", false),
         Logical("closed", false), Logical("rational", false),
         ByteValue("curve_form", 1), Pointer("bspline_vertices", 1402, 45),
         Pointer("knots", 1302, 128), Pointer("knot_mult", 1303, 127)});
  f.Add(45, 1402,
        {Array("vertices", FieldType::kDouble,
               {kRadius, 0., -10., kRadius, 0., 10.})});
  f.Add(30, 20,
        {Triple("origin", {kRadius, 0, kRadius}),
         Triple("direction", {0, 1, 0}), Sense()});
  f.Add(56, 30,
        {ByteValue("blend_type", 'R', FieldType::kCharacter),
         {{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{10}, uint64_t{11}}},
         Pointer("spine", 20, 1008),
         {{"range", FieldType::kDouble, 0, 2, true}, {kRadius, kRadius}},
         Pointer("start", 0, 1008),
         Pointer("end", 0, 1008),
         Sense()});
  // The boundary with index 1 runs along the first support.
  f.Add(59, 31,
        {Integer("boundary", 1, FieldType::kShort), Pointer("blend", 30, 56),
         Sense()});
  const uint32_t support = kind == Kind::kSpun ? 14 : 30;
  const uint64_t first = kind == Kind::kContact ? 10 : support,
                 second = kind == Kind::kContact ? 31 : 12;
  f.Add(38, 40,
        {{{"surface", FieldType::kPointer, 1006, 2, true},
          {swap ? second : first, swap ? first : second}},
         Pointer("chart", 41, 40),
         Pointer("start", 42, 41),
         Pointer("end", 43, 41),
         Sense()});
  std::vector<ScalarValue> positions;
  constexpr unsigned kPoints = 9;
  for (unsigned i = 0; i < kPoints; ++i) {
    const auto p = PointAt(kind, static_cast<double>(i) / (kPoints - 1));
    for (const double value : {p.x, p.y, p.z}) positions.emplace_back(value);
  }
  f.Add(40, 41,
        {Numbers("base_parameter", {0.}),
         Numbers("base_scale", {1.}),
         Integer("chart_count", kPoints),
         Numbers("chordal_error", {.1}),
         Numbers("angular_error", {1.}),
         {{"parameter_error", FieldType::kDouble, 0, 2, true},
          {std::monostate{}, std::monostate{}}},
         Array("positions", FieldType::kIntersectionPoint,
               std::move(positions))});
  for (const uint32_t id : {42u, 43u}) {
    const auto p = PointAt(kind, id == 42 ? 0 : 1);
    f.Add(41, id,
          {ByteValue("type", 'L', FieldType::kCharacter),
           Array("positions", FieldType::kIntersectionPoint, {p.x, p.y, p.z})});
  }
  auto model = ModelBuilder::Build(f.report);
  if (!model.ok()) return Return::Err(model.error());
  const IntersectionEvaluationOptions options{1e-6, 1e-9};
  const auto chart = EvaluateIntersectionChart(model.value(), NodeId{40},
                                               options.chart_tolerance,
                                               options.solve_tolerance);
  // The order of the surfaces determines the direction of the chart.
  if (!chart.ok() && !swap)
    return Recover(kind, gap, true, skip, trimmed, flat);
  if (!chart.ok()) return Return::Err(chart.error());
  auto t = chart.value().parameterization.parameters;
  if (trimmed) {
    // The trim ends a rounding error behind a point of the chart.
    if (t.size() < 3) return Recover(kind, gap, swap, skip, false, flat);
    t.pop_back();
    t.back() = std::nextafter(t.back(), 1e9);
    std::array<Vector3, 2> ends;
    for (const bool last : {false, true}) {
      const auto at = EvaluateIntersectionCurve(
          model.value(), NodeId{40}, last ? t.back() : t.front(), options);
      if (!at.ok()) return Return::Err(at.error());
      ends[last] = at.value().position;
    }
    const auto a = ends[0], c = ends[1];
    f.Add(133, 44,
          {Pointer("basis_curve", 40, 1008), Triple("point_1", a),
           Triple("point_2", c), Numbers("parm_1", {t.front()}),
           Numbers("parm_2", {t.back()}), Sense()});
    model = ModelBuilder::Build(f.report);
    if (!model.ok()) return Return::Err(model.error());
  }
  const NodeId curve{trimmed ? 44u : 40u};
  BodyGeometryBinding body;
  const NodeId other{kind == Kind::kContact ? 13u : 12u};
  FaceTrimming blend{NodeId{50}, NodeId{support}, {}, {{}}},
      face{NodeId{51}, other, {}, {{}}};
  blend.loops[0].fins.push_back(
      {{NodeId{60}, NodeId{70}, NodeId{80}, NodeId{81}, curve, NodeId{0},
        TopologySense::kForward},
       NodeId{50},
       NodeId{support},
       curve,
       t.front(),
       t.back(),
       options});
  face.loops[0].fins.push_back({{NodeId{61}, NodeId{70}, NodeId{81}, NodeId{80},
                                 curve, NodeId{0}, TopologySense::kReverse},
                                NodeId{51},
                                other,
                                curve,
                                t.back(),
                                t.front(),
                                options});
  body.faces = {blend, face};
  uint64_t checks = 100000000;
  return internal::RecoverBlendEdges(
      model.value(), body, kTolerance, checks,
      skip ? std::set<uint32_t>{70} : std::set<uint32_t>{});
}
TEST(BlendEdge, AcceptsAFlatBSurfaceForAPlane) {
  const auto result = Recover(Kind::kContact, 0, false, false, false, true);
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().size(), 1u);
  const auto& edge = result.value().front();
  for (const double t : {0., .3, 1.}) {
    const auto at = EvaluateCurve(
        edge.geometry, std::lerp(edge.uses[0].start, edge.uses[0].end, t));
    ASSERT_TRUE(at.ok()) << at.error().message;
    EXPECT_NEAR(at.value().position.x, kRadius, kTolerance);
    EXPECT_NEAR(at.value().position.z, 0, kTolerance);
  }
}
TEST(BlendEdge, FollowsContactLinesAndSections) {
  for (const Kind kind : {Kind::kContact, Kind::kOblique, Kind::kSpun}) {
    const auto result = Recover(kind);
    ASSERT_TRUE(result.ok()) << result.error().message;
    ASSERT_EQ(result.value().size(), 1u);
    const auto& edge = result.value().front();
    EXPECT_EQ(edge.edge.value, 70u);
    ASSERT_EQ(edge.uses.size(), 2u);
    EXPECT_EQ(edge.uses[0].start, edge.uses[1].end);
    EXPECT_EQ(edge.uses[0].end, edge.uses[1].start);
    double worst = 0, low = 1e9, high = -1e9;
    for (unsigned i = 0; i <= 1000; ++i) {
      const auto at = EvaluateCurve(
          edge.geometry,
          std::lerp(edge.uses[0].start, edge.uses[0].end, i / 1000.));
      ASSERT_TRUE(at.ok()) << at.error().message;
      const auto p = at.value().position;
      if (kind == Kind::kContact) {
        worst = std::max({worst, std::abs(p.x - kRadius), std::abs(p.z)});
      } else {
        const double radius = kind == Kind::kSpun
                                  ? std::hypot(p.x, p.y)
                                  : std::hypot(p.x - kRadius, p.z - kRadius);
        worst = std::max({worst, std::abs(.8 * (p.y - 3) + .6 * p.z),
                          std::abs(radius - kRadius)});
      }
      low = std::min(low, p.y);
      high = std::max(high, p.y);
    }
    EXPECT_LE(worst, kTolerance / 4);
    const auto from = PointAt(kind, 0).y, to = PointAt(kind, 1).y;
    EXPECT_NEAR(low, std::min(from, to), kTolerance);
    EXPECT_NEAR(high, std::max(from, to), kTolerance);
  }
}
TEST(BlendEdge, FollowsTrimmedCurves) {
  const auto result = Recover(Kind::kOblique, 0, false, false, true);
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().size(), 1u);
  // No piece has a length of the size of rounding errors.
  const auto& knots =
      std::get<NurbsCurveGeometry>(result.value().front().geometry).axis.knots;
  for (std::size_t i = 1; i < knots.size(); ++i)
    EXPECT_GT(knots[i] - knots[i - 1], 1e-6);
}
TEST(BlendEdge, LeavesSkippedEdgesOut) {
  const auto result = Recover(Kind::kContact, 0, false, true);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().empty());
}
}  // namespace
}  // namespace openswstep
