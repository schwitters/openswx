// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/swept_intersection.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

#include "../../libopenparasolid/tests/model_test_helpers.h"
#include "../src/spline_sweep.h"
#include "../src/tolerant_spline.h"
namespace openswstep {
namespace {
using namespace openparasolid;
using namespace openparasolid::test;
ModelFixture SweptPlaneFixture(bool cubic = false, bool rational = false,
                               double scale = 1) {
  ModelFixture f;
  f.Spline();
  for (auto& node : f.report.nodes)
    if (node.index == 3)
      node.fields[0].values = {0., 0., 0., .5, 0., 0., 1., 1., 0.};
  f.Add(67, 20,
        {Pointer("section", 1, 1008), Numbers("scale", {42}),
         Numbers("sweep", {0, 0, 1}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  const double w = std::sqrt(.5);
  f.Add(50, 21,
        {Numbers("origin", {0, 0, 2}, FieldType::kVector),
         Numbers("normal", {-w, 0, w}, FieldType::kVector),
         Numbers("x_axis", {w, 0, w}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(38, 30,
        {{{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{21}, uint64_t{20}}},
         Pointer("chart", 31, 40),
         Pointer("start", 32, 41),
         Pointer("end", 33, 41),
         ByteValue("sense", '-', FieldType::kCharacter)});
  f.Add(40, 31,
        {Numbers("base_parameter", {0}),
         Numbers("base_scale", {1}),
         Integer("chart_count", 3),
         Numbers("chordal_error", {.1}),
         Numbers("angular_error", {1}),
         {{"parameter_error", FieldType::kDouble, 0, 2, true},
          {std::monostate{}, std::monostate{}}},
         Array("positions", FieldType::kIntersectionPoint,
               {0., 0., 2., .5, .25, 2.5, 1., 1., 3.})});
  f.Add(41, 32,
        {ByteValue("type", 'L', FieldType::kCharacter),
         Array("positions", FieldType::kIntersectionPoint, {0., 0., 2.})});
  f.Add(41, 33,
        {ByteValue("type", 'L', FieldType::kCharacter),
         Array("positions", FieldType::kIntersectionPoint, {1., 1., 3.})});
  if (cubic) {
    for (auto& node : f.report.nodes) {
      if (node.index == 2) {
        node.fields[0].values = {int64_t{3}};
        node.fields[1].values = {int64_t{4}};
      }
      if (node.index == 5) node.fields[0].values = {int64_t{4}, int64_t{4}};
      if (node.index == 31)
        node.fields.back().values = {0., 0., 2., .5, .125, 2.5, 1., 1., 3.};
    }
    std::erase_if(f.report.nodes, [](const auto& n) { return n.index == 3; });
    f.Add(45, 3,
          {Array("vertices", FieldType::kDouble,
                 {0., 0., 0., 1. / 3, 0., 0., 2. / 3, 0., 0., 1., 1., 0.})});
  }
  if (rational) {
    std::vector<ScalarValue> controls;
    std::array<double, 4> weights{1, .75, 1.25, 1};
    std::vector<double> points;
    for (auto& node : f.report.nodes) {
      if (node.index == 2) {
        const auto& fields =
            f.report.schemas[node.schema_index].definition.fields;
        for (auto& field : node.fields) {
          if (fields[field.definition_index].name == "rational")
            field.values = {true};
          if (fields[field.definition_index].name == "vertex_dim")
            field.values = {int64_t{4}};
        }
      }
      if (node.index == 3)
        for (const auto& v : node.fields[0].values)
          points.push_back(std::get<double>(v));
    }
    const unsigned degree = cubic ? 3u : 2u;
    double denominator = 0, x = 0, y = 0;
    for (unsigned i = 0; i <= degree; ++i) {
      const auto w = weights[i] * scale;
      for (unsigned k = 0; k < 3; ++k)
        controls.emplace_back(points[3 * i + k] * w);
      controls.emplace_back(w);
      const auto coefficient =
          degree == 2 ? (i == 1 ? 2. : 1.) : (i == 1 || i == 2 ? 3. : 1.);
      denominator += coefficient * weights[i];
      x += coefficient * weights[i] * points[3 * i];
      y += coefficient * weights[i] * points[3 * i + 1];
    }
    std::erase_if(f.report.nodes, [](const auto& n) { return n.index == 3; });
    f.Add(45, 3, {Array("vertices", FieldType::kDouble, std::move(controls))});
    for (auto& n : f.report.nodes)
      if (n.index == 31)
        n.fields.back().values = {
            0., 0., 2., x / denominator, y / denominator, 2 + x / denominator,
            1., 1., 3.};
  }
  return f;
}
Result<internal::IntersectionCurveRecovery> Recover(const ModelFixture& fixture,
                                                    uint64_t& checks,
                                                    unsigned bad = 0,
                                                    bool partial = false) {
  using Return = Result<internal::IntersectionCurveRecovery>;
  const auto model = ModelBuilder::Build(fixture.report);
  if (!model.ok()) return Return::Err(model.error());
  const IntersectionEvaluationOptions options{1e-7, 1e-10};
  const auto chart = EvaluateIntersectionChart(model.value(), NodeId{30},
                                               options.chart_tolerance,
                                               options.solve_tolerance);
  double first = 0, last = 1;
  if (chart.ok()) {
    first = chart.value().parameterization.parameters.front();
    last = chart.value().parameterization.parameters.back();
  }
  if (partial) {
    const auto width = last - first;
    first += .2 * width;
    last -= .1 * width;
  }
  std::array<BoundFinGeometry, 2> fins{
      BoundFinGeometry{{NodeId{50},
                        NodeId{40},
                        NodeId{60},
                        NodeId{61},
                        NodeId{30},
                        {},
                        TopologySense::kForward},
                       NodeId{70},
                       NodeId{20},
                       NodeId{30},
                       first,
                       last,
                       options},
      BoundFinGeometry{{NodeId{51},
                        NodeId{40},
                        NodeId{61},
                        NodeId{60},
                        NodeId{30},
                        {},
                        TopologySense::kReverse},
                       NodeId{71},
                       NodeId{21},
                       NodeId{30},
                       last,
                       first,
                       options}};
  std::array<BoundBodyVertex, 2> vertices{
      {{NodeId{60}, {}, {0, 0, 2}}, {NodeId{61}, {}, {1, 1, 3}}}};
  if (partial) {
    for (unsigned i = 0; i < 2; ++i) {
      const auto point = EvaluateIntersectionCurve(model.value(), NodeId{30},
                                                   i ? last : first, options);
      if (!point.ok()) return Return::Err(point.error());
      vertices[i].position = point.value().position;
    }
  }
  if (bad == 1) fins[1].intersection.reset();
  if (bad == 2) fins[1].use.sense = TopologySense::kForward;
  if (bad == 3) fins[1].use.fin_curve = NodeId{1};
  if (bad == 4) vertices[0].position.y += .001;
  if (bad == 5) fins[0].start -= 1;
  if (bad == 6) fins[1].surface = NodeId{20};
  if (bad == 7) {
    fins[0].intersection->solve_tolerance = 1e-5;
    fins[1].intersection->solve_tolerance = 1e-5;
  }
  if (bad == 8) fins[1].intersection->solve_tolerance *= 2;
  const std::array<const BoundFinGeometry*, 2> uses{&fins[0], &fins[1]};
  const auto& source =
      model.value().geometry()[*model.value().FindNode(NodeId{30})->geometry];
  return internal::RecoverSweptPlaneIntersection(model.value(), source, uses,
                                                 vertices, 1e-8, checks);
}
TEST(OpenSwStepSweptIntersection,
     DerivesExactPolynomialGraphAndPartialIntervals) {
  for (const bool rational : {false, true})
    for (const double scale : {1e-100, 1., 1e100})
      for (const bool cubic : {false, true})
        for (const bool partial : {false, true}) {
          uint64_t checks = 100000;
          const auto result = Recover(SweptPlaneFixture(cubic, rational, scale),
                                      checks, 0, partial);
          ASSERT_TRUE(result.ok()) << result.error().message;
          const auto& curve =
              std::get<NurbsCurveGeometry>(result.value().geometry);
          const std::vector<double> expected =
              cubic ? std::vector<double>{0,          0,      2, 1. / 3,     0,
                                          2 + 1. / 3, 2. / 3, 0, 2 + 2. / 3, 1,
                                          1,          3}
                    : std::vector<double>{0, 0, 2, .5, 0, 2.5, 1, 1, 3};
          const std::array<double, 4> weights{1, .75, 1.25, 1};
          ASSERT_EQ(curve.controls.values.size(),
                    rational ? expected.size() / 3 * 4 : expected.size());
          for (std::size_t i = 0; i < expected.size() / 3; ++i) {
            const long double w =
                rational ? curve.controls.values[4 * i + 3] : 1;
            if (rational)
              EXPECT_DOUBLE_EQ(curve.controls.values[4 * i + 3],
                               weights[i] * scale);
            for (unsigned k = 0; k < 3; ++k)
              EXPECT_NEAR(
                  static_cast<double>(
                      curve.controls.values[(rational ? 4 : 3) * i + k] / w),
                  expected[3 * i + k], 1e-15);
          }
          ASSERT_EQ(result.value().uses.size(), 2u);
          EXPECT_EQ(result.value().uses[0].start, result.value().uses[1].end);
          EXPECT_EQ(result.value().uses[0].end, result.value().uses[1].start);
          EXPECT_GT(result.value().uses[0].end, result.value().uses[0].start);
          if (partial) {
            EXPECT_GT(result.value().uses[0].start, 0);
            EXPECT_LT(result.value().uses[0].end, 1);
          }
          EXPECT_LT(checks, uint64_t{100000});
        }
}
TEST(OpenSwStepSweptIntersection,
     RejectsUnsupportedTopologyAndEndpointChanges) {
  for (unsigned bad = 1; bad <= 8; ++bad) {
    uint64_t checks = 100000;
    EXPECT_FALSE(Recover(SweptPlaneFixture(), checks, bad).ok()) << bad;
  }
  uint64_t checks = 0;
  const auto limit = Recover(SweptPlaneFixture(), checks);
  ASSERT_FALSE(limit.ok());
  EXPECT_EQ(limit.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStepSweptIntersection, RejectsChartsWithoutGlobalChordUniqueness) {
  auto fixture = SweptPlaneFixture();
  for (auto& n : fixture.report.nodes) {
    if (n.index == 3) n.fields[0].values = {0., 0., 0., .5, 2., 0., 1., 0., 0.};
    if (n.index == 31)
      n.fields.back().values = {0., 0., 2., .5, 1., 2.5, 1., 0., 3.};
    if (n.index == 33) n.fields.back().values = {1., 0., 3.};
  }
  uint64_t checks = 100000;
  const auto result = Recover(fixture, checks);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("globally unique"), std::string::npos);
}
TEST(OpenSwStepSweptIntersection, RejectsParallelAndUnrepresentablePlaneCuts) {
  for (const double z : {0., 1e-16}) {
    auto fixture = SweptPlaneFixture();
    for (auto& n : fixture.report.nodes)
      if (n.index == 21) {
        n.fields[1].values = {1., 0., z};
        n.fields[2].values = {-z, 0., 1.};
      }
    uint64_t checks = 100000;
    EXPECT_FALSE(Recover(fixture, checks).ok());
  }
}
// Two faces with the only edge of the fixture, y = x^2 and z = 2 + x. The
// second surface is the plane, or a straight sweep in the same place.
Result<std::vector<internal::IntersectionCurveRecovery>> RecoverInBody(
    bool two_spans, bool straight_sweep, double end = 1) {
  using Return = Result<std::vector<internal::IntersectionCurveRecovery>>;
  auto f = SweptPlaneFixture();
  if (two_spans) {
    for (auto& node : f.report.nodes) {
      if (node.index != 2) continue;
      const auto& fields =
          f.report.schemas[node.schema_index].definition.fields;
      for (auto& field : node.fields) {
        const auto& name = fields[field.definition_index].name;
        if (name == "n_vertices") field.values = {int64_t{4}};
        if (name == "n_knots") field.values = {int64_t{3}};
      }
    }
    std::erase_if(f.report.nodes, [](const auto& node) {
      return node.index >= 3 && node.index <= 5;
    });
    f.Add(45, 3,
          {Array("vertices", FieldType::kDouble,
                 {0., 0., 0., .25, 0., 0., .75, .5, 0., 1., 1., 0.})});
    f.Add(128, 4, {Array("knots", FieldType::kDouble, {0., .5, 1.})});
    f.Add(127, 5,
          {Array("multiplicities", FieldType::kShort,
                 {int64_t{3}, int64_t{1}, int64_t{3}})});
  }
  if (straight_sweep) {
    std::erase_if(f.report.nodes,
                  [](const auto& node) { return node.index == 21; });
    const double w = std::sqrt(.5);
    f.Add(30, 22,
          {Numbers("origin", {0, 0, 2}, FieldType::kVector),
           Numbers("direction", {w, 0, w}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
    f.Add(67, 21,
          {Pointer("section", 22, 1008), Numbers("scale", {1}),
           Numbers("sweep", {0, 1, 0}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
  }
  const auto model = ModelBuilder::Build(f.report);
  if (!model.ok()) return Return::Err(model.error());
  const IntersectionEvaluationOptions options{1e-7, 1e-10};
  const auto chart = EvaluateIntersectionChart(model.value(), NodeId{30},
                                               options.chart_tolerance,
                                               options.solve_tolerance);
  if (!chart.ok()) return Return::Err(chart.error());
  const auto& range = chart.value().parameterization.parameters;
  BodyGeometryBinding body;
  body.vertices = {{NodeId{60}, {}, {0, 0, 2}}, {NodeId{61}, {}, {end, 1, 3}}};
  for (const bool second : {false, true}) {
    BoundFinGeometry fin;
    fin.use = {NodeId{second ? 51u : 50u},
               NodeId{40},
               NodeId{second ? 61u : 60u},
               NodeId{second ? 60u : 61u},
               NodeId{30},
               {},
               second ? TopologySense::kReverse : TopologySense::kForward};
    fin.face = NodeId{second ? 71u : 70u};
    fin.surface = NodeId{second ? 21u : 20u};
    fin.curve = NodeId{30};
    fin.start = second ? range.back() : range.front();
    fin.end = second ? range.front() : range.back();
    fin.intersection = options;
    // Any other edge, so that the loop is no ring.
    BoundFinGeometry other;
    other.use.edge = NodeId{41};
    other.curve = NodeId{1};
    body.faces.push_back(
        {fin.face, fin.surface, '+', {{NodeId{80}, {fin, other}, {}}}});
  }
  uint64_t checks = 1000000;
  return internal::RecoverIntersectionCurves(model.value(), body, 1e-6, checks);
}
TEST(OpenSwStepSweptIntersection, TracesOpenIntersectionsOfOtherSurfaces) {
  for (const auto& [two_spans, straight_sweep] :
       {std::pair{true, false}, std::pair{false, true},
        std::pair{true, true}}) {
    const auto result = RecoverInBody(two_spans, straight_sweep);
    ASSERT_TRUE(result.ok()) << result.error().message;
    ASSERT_EQ(result.value().size(), 1u);
    const auto& edge = result.value().front();
    ASSERT_EQ(edge.uses.size(), 2u);
    EXPECT_EQ(edge.uses[0].start, edge.uses[1].end);
    EXPECT_EQ(edge.uses[0].end, edge.uses[1].start);
    for (unsigned i = 0; i <= 200; ++i) {
      const auto at = EvaluateCurve(
          edge.geometry,
          std::lerp(edge.uses[0].start, edge.uses[0].end, i / 200.));
      ASSERT_TRUE(at.ok());
      const auto& p = at.value().position;
      EXPECT_NEAR(p.y, p.x * p.x, 1e-7);
      EXPECT_NEAR(p.z, 2 + p.x, 1e-7);
    }
    // A vertex is beside the end of the curve.
    EXPECT_FALSE(RecoverInBody(two_spans, straight_sweep, 1.001).ok());
  }
}
TEST(OpenSwStepSweptIntersection, WritesSweepsAsExactBSurfaces) {
  for (const bool ellipse : {false, true}) {
    ModelFixture f;
    f.Spline(true);
    if (ellipse)
      f.Add(32, 10,
            {Numbers("center", {1, 2, 3}, FieldType::kVector),
             Numbers("normal", {0, 0, 1}, FieldType::kVector),
             Numbers("x_axis", {.6, .8, 0}, FieldType::kVector),
             Numbers("major_radius", {5}), Numbers("minor_radius", {2}),
             ByteValue("sense", '+', FieldType::kCharacter)});
    const auto model = ModelBuilder::Build(f.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    const auto* node = model.value().FindNode(NodeId{ellipse ? 10u : 1u});
    ASSERT_TRUE(node && node->geometry);
    const auto& section = model.value().geometry()[*node->geometry].payload;
    const SweptSurfaceGeometry sweep{NodeId{ellipse ? 10u : 1u}, {0, 0, 1}, {}};
    const GeometryPayload edge{LineGeometry{{1, 1, 5}, {0, 0, 1}}};
    const std::vector<std::vector<internal::PlanarCurve>> loops{
        {{&edge, 0, 4}}};
    const auto surface = internal::SweepAsNurbs(sweep, section, loops, 1e-6);
    ASSERT_TRUE(surface.ok()) << surface.error().message;
    const auto& u = surface.value().u.knots;
    const auto& v = surface.value().v.knots;
    for (unsigned i = 0; i <= 40; ++i) {
      const double at = std::lerp(u.front(), u.back(), i / 40.);
      const auto low = EvaluateSurface(GeometryPayload{surface.value()}, at,
                                       v.front()),
                 high = EvaluateSurface(GeometryPayload{surface.value()}, at,
                                        v.back());
      ASSERT_TRUE(low.ok() && high.ok());
      const auto &p = low.value().position, &q = high.value().position;
      EXPECT_NEAR(p.x, q.x, 1e-12);
      EXPECT_NEAR(p.y, q.y, 1e-12);
      EXPECT_NEAR(q.z - p.z, v.back() - v.front(), 1e-12);
      // The surface covers the heights of the edge.
      EXPECT_LT(p.z, 5);
      EXPECT_GT(q.z, 9);
      if (ellipse) {
        const double x = .6 * (p.x - 1) + .8 * (p.y - 2),
                     y = -.8 * (p.x - 1) + .6 * (p.y - 2);
        EXPECT_NEAR(x * x / 25 + y * y / 4, 1, 1e-12);
      } else {
        const auto same = EvaluateCurve(section, at);
        ASSERT_TRUE(same.ok());
        EXPECT_NEAR(p.x, same.value().position.x, 1e-12);
        EXPECT_NEAR(p.y, same.value().position.y, 1e-12);
        EXPECT_NEAR(p.z, same.value().position.z + v.front(), 1e-12);
      }
    }
    EXPECT_FALSE(internal::SweepAsNurbs(sweep, edge, loops, 1e-6).ok());
  }
}
}  // namespace
}  // namespace openswstep
