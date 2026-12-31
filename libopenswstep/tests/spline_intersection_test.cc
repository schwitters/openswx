// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/spline_intersection.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <vector>

#include "../src/tolerant_spline.h"
#include "openparasolid/evaluate.h"
#include "tolerant_cylinder_fixture.h"

namespace openswstep {
namespace {
using namespace openparasolid;
using namespace openparasolid::test;
constexpr double kRadius = .010, kWidth = .0015, kTurn = 1.2, kRise = .003;
constexpr double kTolerance = 1e-6;
constexpr unsigned kSpans = 8;
// The edge runs along a helix of the cylinder, `t` from 0 to 1.
Vector3 Helix(double t, double radius = kRadius) {
  return {radius * std::cos(t * kTurn), radius * std::sin(t * kTurn),
          t * kRise};
}
double Distance(Vector3 a, Vector3 b) {
  return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}
struct Fixture {
  ModelFixture f;
  BodyGeometryBinding body;
};
enum class Kind { kIntersection, kSurfaceCurve, kTolerant };
// A ruled B-surface between two coaxial cylinders that overlaps both by one
// percent of its width. Its knot line U=0 is the edge on the inner cylinder 10,
// whose radius is larger by `gap`.
Fixture Strip(Kind kind, double gap = 0, bool swap = false,
              bool swap_fins = false) {
  Fixture out;
  auto& f = out.f;
  const auto sense = ByteValue("sense", '+', FieldType::kCharacter);
  f.Add(51, 10,
        {Numbers("origin", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         Numbers("radius", {kRadius + gap}), sense});
  f.Add(124, 11, {Pointer("nurbs", 12, 126), sense});
  constexpr unsigned kColumns = 3 * kSpans + 1;
  f.Add(126, 12,
        {Integer("u_degree", 1, FieldType::kShort),
         Integer("v_degree", 3, FieldType::kShort),
         Integer("n_u_vertices", 4),
         Integer("n_v_vertices", kColumns),
         Integer("n_u_knots", 4),
         Integer("n_v_knots", kSpans + 1),
         Logical("u_periodic", false),
         Logical("v_periodic", false),
         Logical("u_closed", false),
         Logical("v_closed", false),
         ByteValue("u_knot_type", 0),
         ByteValue("v_knot_type", 0),
         ByteValue("surface_form", 0),
         Logical("rational", false),
         Integer("vertex_dim", 3, FieldType::kShort),
         Pointer("bspline_vertices", 13, 45),
         Pointer("u_knots", 17, 128),
         Pointer("v_knots", 18, 128),
         Pointer("u_knot_mult", 19, 127),
         Pointer("v_knot_mult", 21, 127)});
  std::vector<ScalarValue> controls;
  for (const double u : {-.01, 0., 1., 1.01})
    for (unsigned i = 0; i < kColumns; ++i) {
      const unsigned knot = (i + 1) / 3;
      const double side = static_cast<double>(i) - 3 * knot,
                   t = static_cast<double>(knot) / kSpans,
                   step = side * kTurn / kSpans / 3;
      const auto p = Helix(t, kRadius + u * kWidth);
      controls.emplace_back(p.x - step * p.y);
      controls.emplace_back(p.y + step * p.x);
      controls.emplace_back(p.z + side * kRise / kSpans / 3);
    }
  f.Add(45, 13, {Array("vertices", FieldType::kDouble, std::move(controls))});
  f.Add(128, 14, {Array("knots", FieldType::kDouble, {0., 1.})});
  f.Add(127, 15,
        {Array("multiplicities", FieldType::kShort, {int64_t{2}, int64_t{2}})});
  f.Add(128, 17, {Array("knots", FieldType::kDouble, {-.01, 0., 1., 1.01})});
  f.Add(127, 19,
        {Array("multiplicities", FieldType::kShort,
               {int64_t{2}, int64_t{1}, int64_t{1}, int64_t{2}})});
  std::vector<ScalarValue> knots, multiplicities;
  for (unsigned i = 0; i <= kSpans; ++i) {
    knots.emplace_back(static_cast<double>(i) / kSpans);
    multiplicities.emplace_back(int64_t{i % kSpans ? 3 : 4});
  }
  f.Add(128, 18, {Array("knots", FieldType::kDouble, std::move(knots))});
  f.Add(
      127, 21,
      {Array("multiplicities", FieldType::kShort, std::move(multiplicities))});
  f.Add(16, 20, {Numbers("tolerance", {1e-6}), Pointer("curve", 0, 1008)});
  std::vector<ScalarValue> points;
  for (unsigned i = 0; i <= kSpans; i += 2) {
    const auto p = Helix(static_cast<double>(i) / kSpans);
    for (const double value : {p.x, p.y, p.z}) points.emplace_back(value);
  }
  f.Add(38, 30,
        {{{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{swap ? 10u : 11u}, uint64_t{swap ? 11u : 10u}}},
         Pointer("chart", 31, 40),
         Pointer("start", 32, 41),
         Pointer("end", 33, 41),
         sense});
  f.Add(40, 31,
        {Numbers("base_parameter", {0}),
         Numbers("base_scale", {1}),
         Integer("chart_count", static_cast<int64_t>(points.size() / 3)),
         Numbers("chordal_error", {1e-3}),
         Numbers("angular_error", {1}),
         {{"parameter_error", FieldType::kDouble, 0, 2, true},
          {std::monostate{}, std::monostate{}}},
         Array("positions", FieldType::kIntersectionPoint, points)});
  for (const uint32_t id : {32u, 33u}) {
    const auto p = Helix(id == 32 ? 0 : 1);
    f.Add(41, id,
          {ByteValue("type", 'L', FieldType::kCharacter),
           Array("positions", FieldType::kIntersectionPoint, {p.x, p.y, p.z})});
  }
  test::AddAffinePcurve(f, 100, 10, {0, 0}, {kTurn, kRise});
  test::AddAffinePcurve(f, 110, 11, {0, 1}, {0, 0});
  const IntersectionEvaluationOptions options{1e-5, 1e-10};
  FaceTrimming cylinder{NodeId{40}, NodeId{10}, {}, {{}}},
      strip{NodeId{41}, NodeId{11}, {}, {{}}};
  const NodeId curve{kind == Kind::kIntersection ? 30u : 100u};
  const bool tolerant = kind == Kind::kTolerant;
  cylinder.loops[0].fins.push_back(
      {{NodeId{50}, NodeId{20}, NodeId{60}, NodeId{61}, curve,
        NodeId{tolerant ? 100u : 0u}, TopologySense::kForward},
       NodeId{40},
       NodeId{10},
       curve,
       0,
       1,
       options});
  strip.loops[0].fins.push_back(
      {{NodeId{51}, NodeId{20}, NodeId{61}, NodeId{60}, curve,
        NodeId{tolerant ? 110u : 0u}, TopologySense::kReverse},
       NodeId{41},
       NodeId{11},
       tolerant ? NodeId{110} : curve,
       tolerant ? 0. : 1.,
       tolerant ? 1. : 0.,
       options});
  if (swap_fins)
    out.body.faces = {strip, cylinder};
  else
    out.body.faces = {cylinder, strip};
  out.body.vertices = {{NodeId{60}, {}, Helix(0)}, {NodeId{61}, {}, Helix(1)}};
  return out;
}
Result<std::vector<internal::IntersectionCurveRecovery>> Recover(
    Kind kind, double gap = 0, bool swap_fins = false,
    double tolerance = kTolerance, uint64_t checks = 100000000,
    bool swap = false) {
  using Return = Result<std::vector<internal::IntersectionCurveRecovery>>;
  auto fixture = Strip(kind, gap, swap, swap_fins);
  const auto model = ModelBuilder::Build(fixture.f.report);
  if (!model.ok()) return Return::Err(model.error());
  if (kind == Kind::kTolerant)
    return internal::RecoverTolerantSplines(model.value(), fixture.body,
                                            tolerance, checks);
  if (kind == Kind::kIntersection) {
    const auto chart =
        EvaluateIntersectionChart(model.value(), NodeId{30}, 1e-5, 1e-10);
    // The order of the surfaces determines the direction of the chart.
    if (!chart.ok() && !swap)
      return Recover(kind, gap, swap_fins, tolerance, checks, true);
    if (!chart.ok()) return Return::Err(chart.error());
    const auto& parameters = chart.value().parameterization.parameters;
    for (auto& face : fixture.body.faces) {
      auto& fin = face.loops[0].fins[0];
      fin.start = fin.start == 0 ? parameters.front() : parameters.back();
      fin.end = fin.end == 0 ? parameters.front() : parameters.back();
    }
  }
  return internal::RecoverSplineIntersections(model.value(), fixture.body,
                                              tolerance, checks);
}
TEST(TolerantSplines, LeaveEdgesWithoutAnExactCurveOut) {
  // Both faces lie on the cylinder, so that both curves are helices.
  auto fixture = Strip(Kind::kTolerant);
  auto& fin = fixture.body.faces[1].loops[0].fins[0];
  fin.surface = NodeId{10};
  fin.curve = fin.use.fin_curve = NodeId{100};
  std::swap(fin.start, fin.end);
  const auto model = ModelBuilder::Build(fixture.f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  uint64_t checks = 100000000;
  const auto result = internal::RecoverTolerantSplines(
      model.value(), fixture.body, kTolerance, checks);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_TRUE(result.value().empty());
}
TEST(TolerantSplines, TraceEdgesWithoutAnExactCurveOnRequest) {
  auto fixture = Strip(Kind::kTolerant);
  auto &fin = fixture.body.faces[1].loops[0].fins[0];
  fin.surface = NodeId{10};
  fin.curve = fin.use.fin_curve = NodeId{100};
  std::swap(fin.start, fin.end);
  const auto model = ModelBuilder::Build(fixture.f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  uint64_t checks = 100000000;
  const std::set<uint32_t> edges{20}, others{21};
  const auto none = internal::RecoverTolerantSplines(
      model.value(), fixture.body, kTolerance, checks, &others);
  ASSERT_TRUE(none.ok()) << none.error().message;
  EXPECT_TRUE(none.value().empty());
  const auto result = internal::RecoverTolerantSplines(
      model.value(), fixture.body, kTolerance, checks, &edges);
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().size(), 1u);
  for (const double t : {0., .13, .5, .77, 1.}) {
    const auto at = EvaluateCurve(result.value()[0].geometry, t);
    ASSERT_TRUE(at.ok()) << at.error().message;
    EXPECT_LT(Distance(at.value().position, Helix(t)), kTolerance / 32);
  }
}
// Traces a line in the parameters of a sphere from its start to a parameter.
// The first half of the parameters covers only a short part of the line.
Result<std::vector<internal::IntersectionCurveRecovery>> TraceUnevenLine(
    double last) {
  using Return = Result<std::vector<internal::IntersectionCurveRecovery>>;
  constexpr double kEnd = .001;
  auto fixture = Strip(Kind::kTolerant);
  auto& f = fixture.f;
  const auto sense = ByteValue("sense", '+', FieldType::kCharacter);
  f.Add(53, 300,
        {Numbers("center", {0, 0, 0}, FieldType::kVector),
         Numbers("radius", {kRadius}),
         Numbers("axis", {0, 0, 1}, FieldType::kVector),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector), sense});
  f.Add(137, 200,
        {Pointer("surface", 300, 1006), Pointer("b_curve", 201, 134), sense});
  f.Add(134, 201, {Pointer("nurbs", 202, 136), sense});
  f.Add(136, 202,
        {Integer("degree", 2, FieldType::kShort), Integer("n_vertices", 5),
         Integer("vertex_dim", 2, FieldType::kShort), Integer("n_knots", 3),
         ByteValue("knot_type", 0), Logical("periodic", false),
         Logical("closed", false), Logical("rational", false),
         ByteValue("curve_form", 0), Pointer("bspline_vertices", 203, 45),
         Pointer("knots", 204, 128), Pointer("knot_mult", 205, 127)});
  std::vector<ScalarValue> uv;
  for (const double t : {0., kEnd / 2, kEnd, (1 + kEnd) / 2, 1.}) {
    uv.emplace_back(t * kTurn);
    uv.emplace_back(t * .3);
  }
  f.Add(45, 203, {Array("vertices", FieldType::kDouble, std::move(uv))});
  f.Add(128, 204, {Array("knots", FieldType::kDouble, {0., .5, 1.})});
  f.Add(127, 205,
        {Array("multiplicities", FieldType::kShort,
               {int64_t{3}, int64_t{2}, int64_t{3}})});
  for (auto& face : fixture.body.faces) {
    auto& fin = face.loops[0].fins[0];
    fin.surface = NodeId{300};
    fin.curve = fin.use.fin_curve = NodeId{200};
  }
  auto& back = fixture.body.faces[1].loops[0].fins[0];
  fixture.body.faces[0].loops[0].fins[0].end = last;
  back.start = last;
  back.end = 0;
  const auto at = [](double t) {
    const double u = t * kTurn, v = t * .3;
    return Vector3{kRadius * std::cos(v) * std::cos(u),
                   kRadius * std::cos(v) * std::sin(u), kRadius * std::sin(v)};
  };
  const double part =
      last <= .5 ? 2 * last * kEnd : std::lerp(kEnd, 1., 2 * last - 1);
  fixture.body.vertices = {{NodeId{60}, {}, at(0)}, {NodeId{61}, {}, at(part)}};
  const auto model = ModelBuilder::Build(f.report);
  if (!model.ok()) return Return::Err(model.error());
  uint64_t checks = 100000000;
  const std::set<uint32_t> edges{20};
  return internal::RecoverTolerantSplines(model.value(), fixture.body,
                                          kTolerance, checks, &edges);
}
TEST(TolerantSplines, ReachVerticesWithinTheTubeOfTheEdge) {
  constexpr double kStored = 1e-5, kMaximum = 5e-5;
  const auto recover = [&](double miss, double stored) {
    auto fixture = Strip(Kind::kTolerant);
    for (auto& node : fixture.f.report.nodes)
      if (node.index == 20) node.fields[0].values = {stored};
    fixture.body.vertices[1].position.z += miss;
    const auto model = ModelBuilder::Build(fixture.f.report);
    EXPECT_TRUE(model.ok());
    uint64_t checks = 100000000;
    const std::set<uint32_t> edges{20};
    return internal::RecoverTolerantSplines(
        model.value(), fixture.body, kTolerance, checks, &edges, kMaximum);
  };
  const auto near = recover(1.5 * kStored, kStored);
  ASSERT_TRUE(near.ok()) << near.error().message;
  ASSERT_EQ(near.value().size(), 1u);
  // The tube of the result contains the vertex.
  EXPECT_GE(near.value()[0].tolerance, 1.5 * kStored);
  EXPECT_FALSE(recover(6 * kStored, kStored).ok());
  EXPECT_FALSE(recover(1.5 * kStored, kTolerance / 2).ok());
}
TEST(TolerantSplines, TraceCurvesWhoseSpeedJumpsAtAKnot) {
  const auto result = TraceUnevenLine(1);
  ASSERT_TRUE(result.ok()) << result.error().message;
  ASSERT_EQ(result.value().size(), 1u);
  // Close to the knot, the tangent of the other side would turn it back.
  for (const double range : {.5, 1e-3, 1e-5}) {
    double before = 0;
    for (unsigned i = 0; i <= 4000; ++i) {
      const auto point = EvaluateCurve(result.value()[0].geometry,
                                       .5 + range * (i / 2000. - 1));
      ASSERT_TRUE(point.ok()) << point.error().message;
      ASSERT_GE(point.value().position.z, before) << range << ' ' << i;
      before = point.value().position.z;
    }
  }
}
TEST(TolerantSplines, LeaveKnotsBesideTheEndsOut) {
  // Such an end is the knot apart from a rounding error.
  for (const double end :
       {std::nextafter(.5, 0.), .5, std::nextafter(.5, 1.)}) {
    SCOPED_TRACE(end - .5);
    const auto result = TraceUnevenLine(end);
    ASSERT_TRUE(result.ok()) << result.error().message;
    ASSERT_EQ(result.value().size(), 1u);
    const auto* curve =
        std::get_if<NurbsCurveGeometry>(&result.value()[0].geometry);
    ASSERT_NE(curve, nullptr);
    const auto& knots = curve->axis.knots;
    for (std::size_t i = 1; i < knots.size(); ++i)
      EXPECT_GT(knots[i] - knots[i - 1], 1e-6);
    // The tangent at the end is that of the short part in front of it.
    const auto last = EvaluateCurve(result.value()[0].geometry, knots.back());
    ASSERT_TRUE(last.ok()) << last.error().message;
    EXPECT_LT(Distance(last.value().first_derivative, {}), .01);
  }
}
TEST(TolerantSplines, FollowACurvedLineOnTheCylinder) {
  // The same helix with a parabola as its parameter, and one that leaves it.
  for (const double aside : {0., .002}) {
    auto fixture = Strip(Kind::kTolerant);
    auto &f = fixture.f;
    const auto sense = ByteValue("sense", '+', FieldType::kCharacter);
    f.Add(137, 200,
          {Pointer("surface", 10, 1006), Pointer("b_curve", 201, 134), sense});
    f.Add(134, 201, {Pointer("nurbs", 202, 136), sense});
    f.Add(136, 202,
          {Integer("degree", 2, FieldType::kShort), Integer("n_vertices", 3),
           Integer("vertex_dim", 2, FieldType::kShort), Integer("n_knots", 2),
           ByteValue("knot_type", 0), Logical("periodic", false),
           Logical("closed", false), Logical("rational", false),
           ByteValue("curve_form", 0), Pointer("bspline_vertices", 203, 45),
           Pointer("knots", 14, 128), Pointer("knot_mult", 205, 127)});
    f.Add(45, 203,
          {Array("vertices", FieldType::kDouble,
                 {0., 0., .2 * kTurn + aside, .2 * kRise, kTurn, kRise})});
    f.Add(
        127, 205,
        {Array("multiplicities", FieldType::kShort, {int64_t{3}, int64_t{3}})});
    auto &fin = fixture.body.faces[0].loops[0].fins[0];
    fin.curve = fin.use.fin_curve = NodeId{200};
    const auto model = ModelBuilder::Build(f.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    uint64_t checks = 100000000;
    const auto result = internal::RecoverTolerantSplines(
        model.value(), fixture.body, kTolerance, checks);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().size(), aside == 0 ? 1u : 0u);
  }
}
class KnotLineEdges : public ::testing::TestWithParam<Kind> {};
TEST_P(KnotLineEdges, FollowTheHelixInBothDirections) {
  for (const bool swap_fins : {false, true})
    for (const double gap : {0., 5e-7, -5e-7}) {
      const auto result = Recover(GetParam(), gap, swap_fins);
      ASSERT_TRUE(result.ok()) << result.error().message;
      ASSERT_EQ(result.value().size(), 1u) << gap;
      const auto& edge = result.value().front();
      EXPECT_EQ(edge.edge.value, 20u);
      EXPECT_TRUE(std::holds_alternative<NurbsCurveGeometry>(edge.geometry));
      ASSERT_EQ(edge.uses.size(), 2u);
      for (const auto& use : edge.uses)
        for (const double t : {0., .1, .37, .5, .81, 1.}) {
          const auto point =
              EvaluateCurve(edge.geometry, std::lerp(use.start, use.end, t));
          ASSERT_TRUE(point.ok()) << point.error().message;
          // The B-surface approximates the helix to about 13 nm.
          EXPECT_LT(Distance(point.value().position,
                             Helix(use.fin.value == 50 ? t : 1 - t)),
                    3e-8);
        }
    }
}
TEST_P(KnotLineEdges, AreNotUsedBesideTheTolerance) {
  for (const double gap : {1.5e-6, -1.5e-6}) {
    const auto result = Recover(GetParam(), gap);
    EXPECT_TRUE(!result.ok() || result.value().empty()) << gap;
  }
  const auto fine = Recover(GetParam(), 0, false, 5e-9);
  EXPECT_TRUE(!fine.ok() || fine.value().empty());
}
TEST_P(KnotLineEdges, ReportExhaustedBudgets) {
  const auto result = Recover(GetParam(), 0, false, kTolerance, 500);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
}
INSTANTIATE_TEST_SUITE_P(Kinds, KnotLineEdges,
                         ::testing::Values(Kind::kIntersection,
                                           Kind::kSurfaceCurve,
                                           Kind::kTolerant));
TEST(LiftParameterCurve, KeepsHelicesWithinTheAllowance) {
  const auto fixture = Strip(Kind::kTolerant);
  const auto model = ModelBuilder::Build(fixture.f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  const auto& fin = fixture.body.faces[0].loops[0].fins[0];
  for (const double allowance : {1e-6, 1e-9, 1e-12}) {
    uint64_t checks = 100000000;
    const auto lifted =
        internal::LiftParameterCurve(model.value(), fin, allowance, checks);
    ASSERT_TRUE(lifted.ok()) << lifted.error().message;
    ASSERT_TRUE(lifted.value());
    EXPECT_FALSE(lifted.value()->backward);
    double worst = 0;
    for (unsigned i = 0; i <= 200; ++i) {
      const auto p =
          EvaluateCurve(GeometryPayload{lifted.value()->curve}, i / 200.);
      ASSERT_TRUE(p.ok());
      worst = std::max(worst, Distance(p.value().position, Helix(i / 200.)));
    }
    EXPECT_LE(worst, allowance + 1e-16);
    // The number of pieces fits the allowance.
    EXPECT_GT(worst, allowance / 300);
  }
}
}  // namespace
}  // namespace openswstep
