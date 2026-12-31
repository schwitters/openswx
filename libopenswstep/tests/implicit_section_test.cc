// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/implicit_section.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <utility>

#include "../../libopenparasolid/tests/model_test_helpers.h"
#include "../src/analytic_patch.h"
#include "../src/intersection_circle.h"
#include "openparasolid/evaluate.h"

namespace openswstep {
namespace {
using namespace openparasolid;
using namespace openparasolid::test;
// A negative major radius selects the inner sheet of a spindle torus.
ModelFixture SectionFixture(bool torus, double major = 3, double minor = 1) {
  ModelFixture f;
  std::vector<ScalarValue> points;
  if (torus) {
    f.Add(54, 20,
          {Numbers("center", {0, 0, 0}, FieldType::kVector),
           Numbers("axis", {0, 0, 1}, FieldType::kVector),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           Numbers("major_radius", {major}), Numbers("minor_radius", {minor}),
           ByteValue("sense", '+', FieldType::kCharacter)});
    const double length = std::hypot(.3, 1.);
    f.Add(50, 21,
          {Numbers("origin", {0, 0, 0}, FieldType::kVector),
           Numbers("normal", {.3 / length, 0, 1 / length}, FieldType::kVector),
           Numbers("x_axis", {0, 1, 0}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
    for (unsigned i = 0; i < 5; ++i) {
      const double v = (-.5 + .25 * i) / (minor * minor),
                   r = major + minor * std::cos(v), z = minor * std::sin(v),
                   x = -z / .3;
      for (double value : {x, std::sqrt(r * r - x * x), z})
        points.emplace_back(value);
    }
  } else {
    const double scale = std::sqrt(2.);
    f.Add(52, 20,
          {Numbers("origin", {0, 0, 0}, FieldType::kVector),
           Numbers("axis", {0, 0, 1}, FieldType::kVector),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           Numbers("radius", {1}), Numbers("sin_half_angle", {1 / scale}),
           Numbers("cos_half_angle", {1 / scale}),
           ByteValue("sense", '+', FieldType::kCharacter)});
    f.Add(50, 21,
          {Numbers("origin", {.5, 0, 0}, FieldType::kVector),
           Numbers("normal", {1, 0, 0}, FieldType::kVector),
           Numbers("x_axis", {0, 1, 0}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
    // Two source help points deliberately do not resolve the intervening
    // hyperbola. Its support equations, not chart interpolation, determine it.
    for (double y : {-.8, .8})
      for (double value : {.5, y, std::hypot(.5, y) - 1})
        points.emplace_back(value);
  }
  f.Add(38, 30,
        {{{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{21}, uint64_t{20}}},
         Pointer("chart", 31, 40),
         Pointer("start", 32, 41),
         Pointer("end", 33, 41),
         ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(40, 31,
        {Numbers("base_parameter", {0}),
         Numbers("base_scale", {1}),
         Integer("chart_count", static_cast<int64_t>(points.size() / 3)),
         Numbers("chordal_error", {.2}),
         Numbers("angular_error", {1}),
         {{"parameter_error", FieldType::kDouble, 0, 2, true},
          {std::monostate{}, std::monostate{}}},
         Array("positions", FieldType::kIntersectionPoint, points)});
  f.Add(41, 32,
        {ByteValue("type", 'L', FieldType::kCharacter),
         Array("positions", FieldType::kIntersectionPoint,
               {points[0], points[1], points[2]})});
  f.Add(41, 33,
        {ByteValue("type", 'L', FieldType::kCharacter),
         Array("positions", FieldType::kIntersectionPoint,
               {points[points.size() - 3], points[points.size() - 2],
                points.back()})});
  return f;
}
Result<internal::IntersectionCurveRecovery> Recover(
    bool torus, uint64_t& checks, unsigned invalid = 0, bool partial = false,
    double major = 3, double minor = 1, double beside = 0) {
  using Return = Result<internal::IntersectionCurveRecovery>;
  auto fixture = SectionFixture(torus, major, minor);
  if (invalid >= 12 && invalid < 20) {
    // The rounded values of a copy, or a cone with a slightly larger radius or
    // angle.
    const double scale = std::sqrt(2.), radius = invalid == 13 ? 1 + 1e-6 : 1,
                 angle = invalid == 14   ? 1e-6
                         : invalid == 15 ? 1e-11
                                         : 1e-15;
    fixture.Add(52, 22,
                {Numbers("origin", {0, 0, 1e-17}, FieldType::kVector),
                 Numbers("axis", {1e-16, 0, 1}, FieldType::kVector),
                 Numbers("x_axis", {0, 1, 0}, FieldType::kVector),
                 Numbers("radius", {radius}),
                 Numbers("sin_half_angle", {1 / scale + angle}),
                 Numbers("cos_half_angle", {1 / scale - angle}),
                 ByteValue("sense", '+', FieldType::kCharacter)});
  } else if (invalid >= 10)
    fixture.Add(50, 22,
                {Numbers("origin", {invalid % 10 == 0 ? .5 : .5 + 1e-6, 3, -2},
                         FieldType::kVector),
                 Numbers("normal", {invalid >= 20 ? -1. : 1., 0, 0},
                         FieldType::kVector),
                 Numbers("x_axis", {0, 1, 0}, FieldType::kVector),
                 ByteValue("sense", '+', FieldType::kCharacter)});
  const auto model = ModelBuilder::Build(fixture.report);
  if (!model.ok()) return Return::Err(model.error());
  const IntersectionEvaluationOptions options{1e-8, 1e-10};
  const auto chart = EvaluateIntersectionChart(model.value(), NodeId{30},
                                               options.chart_tolerance,
                                               options.solve_tolerance);
  if (!chart.ok()) return Return::Err(chart.error());
  double first = chart.value().parameterization.parameters.front(),
         last = chart.value().parameterization.parameters.back();
  if (partial) {
    first = std::lerp(first, last, .1);
    last = std::lerp(first, last, .9);
  }
  if (beside > 0) {
    // The edge starts and ends just beside inner points of the chart.
    const auto& parameters = chart.value().parameterization.parameters;
    first = parameters[1] - beside;
    last = parameters[parameters.size() - 2] + beside;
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
  if (invalid == 1) fins[1].use.sense = TopologySense::kForward;
  if (invalid == 2) fins[1].intersection.reset();
  if (invalid == 3) fins[1].surface = NodeId{20};
  if (invalid == 4) fins[0].start -= 1;
  if (invalid == 5) fins[0].intersection->solve_tolerance = 1e-4;
  if (invalid == 6) fins[1].intersection->chart_tolerance *= 2;
  if (invalid == 7) fins[1].intersection->solve_tolerance *= 2;
  if (invalid == 8)
    fins[0].intersection->solve_tolerance =
        std::numeric_limits<double>::quiet_NaN();
  if (invalid == 9) fins[1].use.fin = fins[0].use.fin;
  // The face uses a copy of the plane or of the cone.
  if (invalid >= 10)
    fins[invalid >= 12 && invalid < 20 ? 0 : 1].surface = NodeId{22};
  const std::array<const BoundFinGeometry*, 2> uses{&fins[0], &fins[1]};
  const auto& source =
      model.value().geometry()[*model.value().FindNode(NodeId{30})->geometry];
  return internal::RecoverImplicitPlaneSection(model.value(), source, uses,
                                               1e-7, checks);
}
TEST(ImplicitSection, AcceptsACopyOfThePlaneOnlyIfItCoincides) {
  // The last two have the opposite normal.
  for (const unsigned copy : {10u, 11u, 20u, 21u}) {
    uint64_t checks = 10000000;
    const auto result = Recover(false, checks, copy);
    EXPECT_EQ(result.ok(), copy % 10 == 0)
        << (result.ok() ? "" : result.error().message);
  }
}
TEST(ImplicitSection, AcceptsACopyOfTheConeOnlyIfItCoincides) {
  // An angle that differs less than the tolerance within reach of the curve.
  for (const unsigned copy : {12u, 13u, 14u, 15u}) {
    uint64_t checks = 10000000;
    const auto result = Recover(false, checks, copy);
    EXPECT_EQ(result.ok(), copy == 12 || copy == 15)
        << (result.ok() ? "" : result.error().message);
  }
}
TEST(ImplicitSection, ReconstructsTorusAndConeSectionsFromSupports) {
  for (bool torus : {false, true})
    for (bool partial : {false, true}) {
      uint64_t checks = 10000000;
      const auto result = Recover(torus, checks, 0, partial);
      ASSERT_TRUE(result.ok()) << result.error().message;
      const auto& spline =
          std::get<NurbsCurveGeometry>(result.value().geometry);
      EXPECT_GT(spline.axis.control_count, 4u);
      EXPECT_EQ(spline.axis.degree, 3);
      ASSERT_EQ(result.value().uses.size(), 2u);
      EXPECT_EQ(result.value().uses[0].start, result.value().uses[1].end);
      EXPECT_GT(checks, 0u);
      EXPECT_LT(checks, 10000000u);
      for (unsigned i = 0; i <= 300; ++i) {
        const auto value = EvaluateCurve(
            spline, std::lerp(spline.axis.knots.front(),
                              spline.axis.knots.back(), i / 300.));
        ASSERT_TRUE(value.ok());
        const auto p = value.value().position;
        if (torus) {
          EXPECT_NEAR(.3 * p.x + p.z, 0, 1e-10);
          EXPECT_NEAR(std::hypot(std::hypot(p.x, p.y) - 3, p.z), 1, 1e-7);
        } else {
          EXPECT_NEAR(p.x, .5, 1e-10);
          EXPECT_NEAR(std::hypot(p.x, p.y), 1 + p.z, 1e-7);
        }
      }
    }
}
TEST(ImplicitSection, AcceptsEndsJustBesideChartPoints) {
  // The tolerance is 1e-7. Pieces up to a half of it are too short to certify.
  for (const double beside : {1e-9, 1e-8, 4e-8, 6e-8, 1e-6}) {
    uint64_t checks = 10000000;
    const auto result = Recover(true, checks, 0, false, 3, 1, beside);
    ASSERT_TRUE(result.ok()) << beside << ": " << result.error().message;
    const auto& spline = std::get<NurbsCurveGeometry>(result.value().geometry);
    for (unsigned i = 0; i <= 300; ++i) {
      const auto value =
          EvaluateCurve(spline, std::lerp(spline.axis.knots.front(),
                                          spline.axis.knots.back(), i / 300.));
      ASSERT_TRUE(value.ok());
      const auto p = value.value().position;
      EXPECT_NEAR(.3 * p.x + p.z, 0, 1e-10);
      EXPECT_NEAR(std::hypot(std::hypot(p.x, p.y) - 3, p.z), 1, 1e-7);
    }
  }
}
TEST(ImplicitSection, ReconstructsSectionsOfBarrels) {
  constexpr double kMajor = -1, kMinor = 3;
  uint64_t checks = 10000000;
  const auto result = Recover(true, checks, 0, false, kMajor, kMinor);
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& spline = std::get<NurbsCurveGeometry>(result.value().geometry);
  for (unsigned i = 0; i <= 300; ++i) {
    const auto value =
        EvaluateCurve(spline, std::lerp(spline.axis.knots.front(),
                                        spline.axis.knots.back(), i / 300.));
    ASSERT_TRUE(value.ok());
    const auto p = value.value().position;
    EXPECT_NEAR(.3 * p.x + p.z, 0, 1e-10);
    // The outer sheet has the radius - kMajor here.
    EXPECT_NEAR(std::hypot(std::hypot(p.x, p.y) - kMajor, p.z), kMinor, 1e-7);
  }
  // The sheets of a horn torus meet in a point, which this section contains.
  // The curve stays away from it.
  checks = 10000000;
  const auto horn = Recover(true, checks, 0, false, 1, 1);
  ASSERT_TRUE(horn.ok()) << horn.error().message;
  const auto& around = std::get<NurbsCurveGeometry>(horn.value().geometry);
  for (unsigned i = 0; i <= 300; ++i) {
    const auto value =
        EvaluateCurve(around, std::lerp(around.axis.knots.front(),
                                        around.axis.knots.back(), i / 300.));
    ASSERT_TRUE(value.ok());
    const auto p = value.value().position;
    EXPECT_NEAR(.3 * p.x + p.z, 0, 1e-10);
    EXPECT_GT(std::hypot(p.x, p.y), 1.5);
    EXPECT_NEAR(std::hypot(std::hypot(p.x, p.y) - 1, p.z), 1, 1e-7);
  }
}
TEST(ImplicitSection, RejectsUnpairedAndUnboundedRequests) {
  for (unsigned bad = 1; bad <= 9; ++bad) {
    uint64_t checks = 10000000;
    EXPECT_FALSE(Recover(true, checks, bad).ok()) << bad;
  }
  uint64_t checks = 1;
  const auto result = Recover(true, checks);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
}
// The unit sphere at x = .5, also as a circle about Z whose center is beside
// the axis by `offset`. `outside` widens the trim.
Result<std::vector<internal::IntersectionCurveRecovery>> SphereSection(
    std::optional<double> offset, bool copy, bool trimmed, double outside,
    double radius = 1) {
  using Return = Result<std::vector<internal::IntersectionCurveRecovery>>;
  ModelFixture f;
  const auto vector = [](const char* name, Vector3 v) {
    return Numbers(name, {v.x, v.y, v.z}, FieldType::kVector);
  };
  const auto sense = ByteValue("sense", '+', FieldType::kCharacter);
  const auto sphere = [&](uint32_t id, double r) {
    if (!offset) {
      f.Add(53, id,
            {vector("center", {}), Numbers("radius", {r}),
             vector("axis", {0, 0, 1}), vector("x_axis", {1, 0, 0}), sense});
      return;
    }
    f.Add(31, id + 10,
          {vector("center", {*offset, 0, 0}), vector("normal", {0, 1, 0}),
           vector("x_axis", {0, 0, 1}), Numbers("radius", {r}), sense});
    const auto null_vector = [](const char* name) -> ModelField {
      return {{name, FieldType::kVector},
              {std::monostate{}, std::monostate{}, std::monostate{}}};
    };
    const double pole = -std::asin(*offset / r);
    f.Add(68, id,
          {Pointer("profile", id + 10, 1008),
           vector("base", {}),
           vector("axis", {0, 0, 1}),
           null_vector("start"),
           null_vector("end"),
           null_vector("x_axis"),
           Numbers("start_param", {pole}),
           Numbers("end_param", {std::numbers::pi - pole}),
           {{"scale", FieldType::kDouble}, {std::monostate{}}},
           sense});
  };
  sphere(20, 1);
  if (copy) sphere(22, radius);
  f.Add(50, 21,
        {vector("origin", {.5, 0, 0}), vector("normal", {1, 0, 0}),
         vector("x_axis", {0, 1, 0}), sense});
  std::vector<ScalarValue> points;
  for (const double y : {.6, 0., -.6})
    for (const double v : {.5, y, std::sqrt(.75 - y * y)})
      points.emplace_back(v);
  f.Add(38, 40,
        {{{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{21}, uint64_t{20}}},
         Pointer("chart", 41, 40),
         Pointer("start", 42, 41),
         Pointer("end", 43, 41),
         sense});
  f.Add(40, 41,
        {Numbers("base_parameter", {0}),
         Numbers("base_scale", {1}),
         Integer("chart_count", 3),
         Numbers("chordal_error", {.2}),
         Numbers("angular_error", {1}),
         {{"parameter_error", FieldType::kDouble, 0, 2, true},
          {std::monostate{}, std::monostate{}}},
         Array("positions", FieldType::kIntersectionPoint, points)});
  const Vector3 a{.5, .6, std::sqrt(.39)}, c{.5, -.6, std::sqrt(.39)};
  for (const uint32_t id : {42u, 43u}) {
    const auto p = id == 42 ? a : c;
    f.Add(41, id,
          {ByteValue("type", 'L', FieldType::kCharacter),
           Array("positions", FieldType::kIntersectionPoint, {p.x, p.y, p.z})});
  }
  const IntersectionEvaluationOptions options{1e-8, 1e-10};
  auto model = ModelBuilder::Build(f.report);
  if (!model.ok()) return Return::Err(model.error());
  const auto chart = EvaluateIntersectionChart(model.value(), NodeId{40},
                                               options.chart_tolerance,
                                               options.solve_tolerance);
  if (!chart.ok()) return Return::Err(chart.error());
  const double first =
                   chart.value().parameterization.parameters.front() - outside,
               last =
                   chart.value().parameterization.parameters.back() + outside;
  if (trimmed) {
    f.Add(133, 44,
          {Pointer("basis_curve", 40, 1008), vector("point_1", a),
           vector("point_2", c), Numbers("parm_1", {first}),
           Numbers("parm_2", {last}), sense});
    model = ModelBuilder::Build(f.report);
    if (!model.ok()) return Return::Err(model.error());
  }
  const NodeId curve{trimmed ? 44u : 40u}, round{copy ? 22u : 20u};
  BodyGeometryBinding body;
  FaceTrimming x{NodeId{70}, round, {}, {{}}},
      y{NodeId{71}, NodeId{21}, {}, {{}}};
  x.loops[0].fins.push_back({{NodeId{50},
                              NodeId{45},
                              NodeId{60},
                              NodeId{61},
                              curve,
                              {},
                              TopologySense::kForward},
                             NodeId{70},
                             round,
                             curve,
                             first,
                             last,
                             options});
  y.loops[0].fins.push_back({{NodeId{51},
                              NodeId{45},
                              NodeId{61},
                              NodeId{60},
                              curve,
                              {},
                              TopologySense::kReverse},
                             NodeId{71},
                             NodeId{21},
                             curve,
                             last,
                             first,
                             options});
  // The loops have a second edge, which already has its curve.
  for (auto* face : {&x, &y}) {
    auto other = face->loops[0].fins[0];
    other.use.edge = NodeId{46};
    face->loops[0].fins.push_back(other);
  }
  body.faces = {x, y};
  uint64_t checks = 10000000;
  return internal::RecoverIntersectionCurves(model.value(), body, 1e-7, checks,
                                             {46});
}
TEST(ImplicitSection, LeavesSpunProfilesThatBecomeBSurfacesOut) {
  enum class Profile { kEllipse, kHalfEllipse, kSpline };
  for (const auto kind :
       {Profile::kEllipse, Profile::kHalfEllipse, Profile::kSpline}) {
    ModelFixture f;
    const auto sense = ByteValue("sense", '+', FieldType::kCharacter);
    const auto null_vector = [](const char* name) -> ModelField {
      return {{name, FieldType::kVector},
              {std::monostate{}, std::monostate{}, std::monostate{}}};
    };
    const auto bound = [&](const char* name, double value) -> ModelField {
      if (kind == Profile::kHalfEllipse) return Numbers(name, {value});
      return {{name, FieldType::kDouble}, {std::monostate{}}};
    };
    f.Spline();
    f.Add(32, 10,
          {Numbers("center", {5, 0, 0}, FieldType::kVector),
           Numbers("normal", {0, 1, 0}, FieldType::kVector),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           Numbers("major_radius", {2}), Numbers("minor_radius", {1}), sense});
    f.Add(68, 20,
          {Pointer("profile", kind == Profile::kSpline ? 1 : 10, 1008),
           Numbers("base", {0, 0, 0}, FieldType::kVector),
           Numbers("axis", {0, 0, 1}, FieldType::kVector),
           null_vector("start"),
           null_vector("end"),
           null_vector("x_axis"),
           bound("start_param", 0),
           bound("end_param", 1),
           {{"scale", FieldType::kDouble}, {std::monostate{}}},
           sense});
    f.Add(
        51, 21,
        {Numbers("origin", {5, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), Numbers("radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector), sense});
    const auto model = ModelBuilder::Build(f.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    IntersectionCurveGeometry curve;
    curve.surfaces = {NodeId{20}, NodeId{21}};
    curve.start.type = curve.end.type = 'H';
    GeometryObject object;
    object.payload = curve;
    EXPECT_EQ(internal::IsImplicitIntersection(model.value(), object),
              kind == Profile::kEllipse);
  }
}
TEST(ImplicitSection, FollowsSpheresAndCirclesJustBesideTheirAxis) {
  for (const auto offset :
       {std::optional<double>{}, std::optional{0.}, std::optional{1e-9}})
    for (const bool copy : {false, true})
      for (const bool trimmed : {false, true})
        for (const double outside : {0., 1e-13}) {
          SCOPED_TRACE(::testing::Message()
                       << offset.value_or(-1) << copy << trimmed << outside);
          const auto result = SphereSection(offset, copy, trimmed, outside);
          ASSERT_TRUE(result.ok()) << result.error().message;
          ASSERT_EQ(result.value().size(), 1u);
          const auto& curve =
              std::get<NurbsCurveGeometry>(result.value()[0].geometry);
          for (unsigned i = 0; i <= 100; ++i) {
            const auto at = EvaluateCurve(
                curve, std::lerp(curve.axis.knots.front(),
                                 curve.axis.knots.back(), i / 100.));
            ASSERT_TRUE(at.ok());
            const auto p = at.value().position;
            EXPECT_NEAR(p.x, .5, 1e-10);
            EXPECT_NEAR(std::hypot(p.x, p.y, p.z), 1, 1e-7);
          }
        }
  EXPECT_FALSE(SphereSection(std::nullopt, false, false, 1e-6).ok());
  // A copy with another radius.
  EXPECT_FALSE(SphereSection(1e-9, true, false, 0, 1 + 1e-6).ok());
}
struct Loop {
  std::vector<GeometryPayload> geometry;
  std::vector<std::pair<double, double>> intervals;
  std::vector<internal::PlanarCurve> Curves() const {
    std::vector<internal::PlanarCurve> out;
    for (std::size_t i = 0; i < geometry.size(); ++i)
      out.push_back({&geometry[i], intervals[i].first, intervals[i].second});
    return out;
  }
};
Loop CylinderLoop(double turn = 1.2) {
  const auto x = 2 * std::cos(turn), y = 2 * std::sin(turn);
  return {{CircleGeometry{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 2},
           LineGeometry{{x, y, 0}, {0, 0, 1}},
           CircleGeometry{{0, 0, 1}, {0, 0, 1}, {1, 0, 0}, 2},
           LineGeometry{{2, 0, 0}, {0, 0, 1}}},
          {{0, turn}, {0, 1}, {turn, 0}, {1, 0}}};
}
TEST(AnalyticPatch, BoundsCylinderFluxAndPreservesWinding) {
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 2, {1, 0, 0}};
  for (double angle : {.4, 1.2, 5.8}) {
    auto loop = CylinderLoop(angle);
    uint64_t checks = 10000000;
    const auto patch = internal::ValidateAnalyticPatch(
        loop.Curves(), cylinder, true, {1, -2, 3}, 1e-7, checks);
    ASSERT_TRUE(patch.ok()) << patch.error().message;
    const double expected =
        2 * (4 * angle - 2 * std::sin(angle) - 4 * (std::cos(angle) - 1));
    EXPECT_LE(patch.value().volume6.low, expected);
    EXPECT_GE(patch.value().volume6.high, expected);
    checks = 10000000;
    EXPECT_FALSE(internal::ValidateAnalyticPatch(loop.Curves(), cylinder, false,
                                                 {}, 1e-7, checks)
                     .ok());
  }
}
TEST(AnalyticPatch, AcceptsShortEdgesBetweenLongOnes) {
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 2, {1, 0, 0}};
  const auto circle = [](double z) {
    return CircleGeometry{{0, 0, z}, {0, 0, 1}, {1, 0, 0}, 2};
  };
  const auto line = [](double u) {
    return LineGeometry{{2 * std::cos(u), 2 * std::sin(u), 0}, {0, 0, 1}};
  };
  // The long parts of the lower edge are only 3e-7 apart.
  const double a = .6, step = 7.5e-8, b = 1.2;
  const Loop straight{
      {circle(0), circle(0), circle(0), circle(0), line(b), circle(1), line(0)},
      {{0, a},
       {a, a + step},
       {a + step, a + 2 * step},
       {a + 2 * step, b},
       {0, 1},
       {b, 0},
       {1, 0}}};
  // Here the edge turns back and crosses the first part.
  const Loop crossing{{circle(0), line(a + step), circle(1e-7), line(a),
                       circle(-1), line(b), circle(1), line(0)},
                      {{0, a + step},
                       {0, 1e-7},
                       {a + step, a},
                       {1e-7, -1},
                       {a, b},
                       {-1, 1},
                       {b, 0},
                       {1, 0}}};
  for (const auto* loop : {&straight, &crossing}) {
    uint64_t checks = 10000000;
    const auto patch = internal::ValidateAnalyticPatch(loop->Curves(), cylinder,
                                                       true, {}, 1e-7, checks);
    EXPECT_EQ(patch.ok(), loop == &straight)
        << (patch.ok() ? "" : patch.error().message);
    if (!patch.ok()) {
      EXPECT_NE(patch.error().message.find("intersect"), std::string::npos)
          << patch.error().message;
      continue;
    }
    EXPECT_LE(patch.value().volume6.low, 8 * b);
    EXPECT_GE(patch.value().volume6.high, 8 * b);
  }
}
TEST(AnalyticPatch, AcceptsTwoEdges) {
  // An arc and a flat ellipse over it, which meet at both of its ends.
  constexpr double kSlope = .5;
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 2, {1, 0, 0}};
  for (const double turn : {.3, 1.2, 2.8}) {
    SCOPED_TRACE(turn);
    const double m = turn / 2, c = std::cos(m), s = std::sin(m),
                 scale = std::hypot(1, kSlope);
    const Loop loop{
        {CircleGeometry{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 2},
         EllipseGeometry{{0, 0, -2 * kSlope * c},
                         {-kSlope * c / scale, -kSlope * s / scale, 1 / scale},
                         {c / scale, s / scale, kSlope / scale},
                         2 * scale,
                         2}},
        {{0, turn}, {m, -m}}};
    const double expected = 2 * 2 * 4 * kSlope * (2 * s - 2 * m * c);
    uint64_t checks = 10000000;
    const auto patch = internal::ValidateAnalyticPatch(loop.Curves(), cylinder,
                                                       true, {}, 1e-7, checks);
    ASSERT_TRUE(patch.ok()) << patch.error().message;
    EXPECT_LE(patch.value().volume6.low, expected);
    EXPECT_GE(patch.value().volume6.high, expected);
    checks = 10000000;
    EXPECT_FALSE(internal::ValidateAnalyticPatch(loop.Curves(), cylinder, false,
                                                 {}, 1e-7, checks)
                     .ok());
  }
  // The same edge twice encloses nothing.
  const Loop flat{{CircleGeometry{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 2},
                   CircleGeometry{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 2}},
                  {{0, 1}, {1, 0}}};
  uint64_t checks = 10000000;
  EXPECT_FALSE(internal::ValidateAnalyticPatch(flat.Curves(), cylinder, true,
                                               {}, 1e-7, checks)
                   .ok());
}
TEST(AnalyticPatch, RejectsOffSurfaceAndResourceExhaustion) {
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 2, {1, 0, 0}};
  auto loop = CylinderLoop();
  std::get<CircleGeometry>(loop.geometry[0]).radius += .01;
  uint64_t checks = 10000000;
  EXPECT_FALSE(internal::ValidateAnalyticPatch(loop.Curves(), cylinder, true,
                                               {}, 1e-7, checks)
                   .ok());
  loop = CylinderLoop();
  checks = 1;
  const auto result = internal::ValidateAnalyticPatch(loop.Curves(), cylinder,
                                                      true, {}, 1e-7, checks);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
}
TEST(AnalyticPatch, RejectsCrossingEllipticCutsAndPeriodicOverlap) {
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 2, {1, 0, 0}};
  auto loop = CylinderLoop(2.2);
  const double scale = std::hypot(1., .2);
  loop.geometry[2] = EllipseGeometry{{0, 0, 0},
                                     {-.2 / scale, 0, 1 / scale},
                                     {1 / scale, 0, .2 / scale},
                                     2 * scale,
                                     2};
  loop.intervals[1].second = .4 * std::cos(2.2);
  loop.intervals[3].first = .4;
  uint64_t checks = 10000000;
  EXPECT_FALSE(internal::ValidateAnalyticPatch(loop.Curves(), cylinder, true,
                                               {}, 1e-7, checks)
                   .ok());
  loop = CylinderLoop();
  const auto repeated = loop;
  loop.geometry.insert(loop.geometry.end(), repeated.geometry.begin(),
                       repeated.geometry.end());
  loop.intervals.insert(loop.intervals.end(), repeated.intervals.begin(),
                        repeated.intervals.end());
  checks = 10000000;
  EXPECT_FALSE(internal::ValidateAnalyticPatch(loop.Curves(), cylinder, true,
                                               {}, 1e-7, checks)
                   .ok());
}
TEST(AnalyticPatch, BoundsRegularTorusFlux) {
  constexpr double a = -.4, b = .6, u = 1.2;
  const auto ring = [](double v) {
    return GeometryPayload{CircleGeometry{
        {0, 0, std::sin(v)}, {0, 0, 1}, {1, 0, 0}, 3 + std::cos(v)}};
  };
  const auto meridian = [](double v) {
    return GeometryPayload{CircleGeometry{{3 * std::cos(v), 3 * std::sin(v), 0},
                                          {std::sin(v), -std::cos(v), 0},
                                          {std::cos(v), std::sin(v), 0},
                                          1}};
  };
  Loop loop{{ring(a), meridian(u), ring(b), meridian(0)},
            {{0, u}, {a, b}, {u, 0}, {b, a}}};
  const TorusGeometry torus{{0, 0, 0}, {0, 0, 1}, 3, 1, {1, 0, 0}};
  uint64_t checks = 10000000;
  const auto patch = internal::ValidateAnalyticPatch(loop.Curves(), torus, true,
                                                     {}, 1e-7, checks);
  ASSERT_TRUE(patch.ok()) << patch.error().message;
  const double expected = 2 * u *
                          (10 * (std::sin(b) - std::sin(a)) + 4.5 * (b - a) +
                           .75 * (std::sin(2 * b) - std::sin(2 * a)));
  EXPECT_LE(patch.value().volume6.low, expected);
  EXPECT_GE(patch.value().volume6.high, expected);
}
TEST(AnalyticPatch, BoundsTorusFluxAtTheInsideOfTheTube) {
  // The angle around the tube jumps between the two circles.
  constexpr double kPi = std::numbers::pi, a = kPi - .5, b = kPi + .4, u = 1.2;
  const auto ring = [](double v) {
    return GeometryPayload{CircleGeometry{
        {0, 0, std::sin(v)}, {0, 0, 1}, {1, 0, 0}, 3 + std::cos(v)}};
  };
  const auto meridian = [](double v) {
    return GeometryPayload{CircleGeometry{{3 * std::cos(v), 3 * std::sin(v), 0},
                                          {std::sin(v), -std::cos(v), 0},
                                          {std::cos(v), std::sin(v), 0},
                                          1}};
  };
  const Loop loop{{ring(a), meridian(u), ring(b), meridian(0)},
                  {{0, u}, {a, b}, {u, 0}, {b, a}}};
  const TorusGeometry torus{{0, 0, 0}, {0, 0, 1}, 3, 1, {1, 0, 0}};
  uint64_t checks = 10000000;
  const auto patch = internal::ValidateAnalyticPatch(loop.Curves(), torus, true,
                                                     {}, 1e-7, checks);
  ASSERT_TRUE(patch.ok()) << patch.error().message;
  const double expected = 2 * u *
                          (10 * (std::sin(b) - std::sin(a)) + 4.5 * (b - a) +
                           .75 * (std::sin(2 * b) - std::sin(2 * a)));
  EXPECT_LE(patch.value().volume6.low, expected);
  EXPECT_GE(patch.value().volume6.high, expected);
  EXPECT_LT(patch.value().volume6.high - patch.value().volume6.low, 1);
}
TEST(AnalyticPatch, IntegratesAcrossGapsBetweenItsEdges) {
  // One meridian is beside the ends of the circles, within the tolerance.
  constexpr double a = -.4, b = .6, u = 1.2, kTolerance = 1e-6;
  const TorusGeometry torus{{0, 0, 0}, {0, 0, 1}, 3, 1, {1, 0, 0}};
  const auto ring = [](double v) {
    return GeometryPayload{CircleGeometry{
        {0, 0, std::sin(v)}, {0, 0, 1}, {1, 0, 0}, 3 + std::cos(v)}};
  };
  const auto meridian = [](double v) {
    return GeometryPayload{CircleGeometry{{3 * std::cos(v), 3 * std::sin(v), 0},
                                          {std::sin(v), -std::cos(v), 0},
                                          {std::cos(v), std::sin(v), 0},
                                          1}};
  };
  for (const double gap : {-5e-7, 0., 5e-7}) {
    const Loop loop{{ring(a), meridian(u + gap), ring(b), meridian(0)},
                    {{0, u}, {a, b}, {u, 0}, {b, a}}};
    uint64_t checks = 100000000;
    const auto coarse = internal::ValidateAnalyticPatch(
        loop.Curves(), torus, true, {}, kTolerance, checks);
    const auto patch = internal::ValidateAnalyticPatch(
        loop.Curves(), torus, true, {}, kTolerance, checks, 16);
    ASSERT_TRUE(coarse.ok()) << coarse.error().message;
    ASSERT_TRUE(patch.ok()) << patch.error().message;
    const auto &wide = coarse.value().volume6, &fine = patch.value().volume6;
    const double expected = 2 * (u + gap) *
                            (10 * (std::sin(b) - std::sin(a)) + 4.5 * (b - a) +
                             .75 * (std::sin(2 * b) - std::sin(2 * a)));
    EXPECT_LE(fine.low, expected);
    EXPECT_GE(fine.high, expected);
    EXPECT_LE(wide.low, expected);
    EXPECT_GE(wide.high, expected);
    EXPECT_LT(fine.high - fine.low, 5e-6);
    EXPECT_LT(fine.high - fine.low, (wide.high - wide.low) / 1000);
  }
}
TEST(AnalyticRegion, BoundsRingBandsAroundTheAxis) {
  constexpr double a = -.4, b = .6;
  const TorusGeometry torus{{0, 0, 0}, {0, 0, 1}, 3, 1, {1, 0, 0}};
  const Vector3 origin{1, -2, .5};
  const auto ring = [](double v, bool forward) {
    return Loop{{CircleGeometry{
                    {0, 0, std::sin(v)}, {0, 0, 1}, {1, 0, 0}, 3 + std::cos(v)}},
                {forward ? std::pair{0., 2 * std::numbers::pi}
                         : std::pair{2 * std::numbers::pi, 0.}}};
  };
  // Twice the flux of (p - origin) below V, up to a constant.
  const auto flux = [&](double v) {
    const double c = std::cos(v);
    return 4 * std::numbers::pi *
           (10 * std::sin(v) + 4.5 * v + .75 * std::sin(2 * v) +
            origin.z * (3 * c + c * c / 2));
  };
  // The same circles bound the outer and the inner part of the ring.
  for (const bool outer : {false, true})
    for (const bool natural : {false, true})
      for (const bool swapped : {false, true}) {
        SCOPED_TRACE(::testing::Message() << outer << natural << swapped);
        const auto x = ring(a, outer == natural), y = ring(b, outer != natural);
        std::vector loops{x.Curves(), y.Curves()};
        if (swapped) std::swap(loops[0], loops[1]);
        uint64_t checks = 10000000;
        const auto region = internal::ValidateAnalyticRegion(
            loops, torus, natural, origin, 1e-7, checks);
        ASSERT_TRUE(region.ok()) << region.error().message;
        EXPECT_FALSE(region.value().outer_loop);
        const double expected = outer
                                    ? flux(b) - flux(a)
                                    : flux(a + 2 * std::numbers::pi) - flux(b);
        const auto& volume = region.value().patch.volume6;
        EXPECT_LE(volume.low, expected);
        EXPECT_GE(volume.high, expected);
        EXPECT_LT(volume.high - volume.low, 1);
      }
  // Both loops in the same direction.
  const auto x = ring(a, true), y = ring(b, true);
  const std::vector loops{x.Curves(), y.Curves()};
  uint64_t checks = 10000000;
  EXPECT_FALSE(internal::ValidateAnalyticRegion(loops, torus, true, origin,
                                                1e-7, checks)
                   .ok());
}
// A ring around Z, its circles around the axis and around the tube.
constexpr TorusGeometry kRing{{0, 0, 0}, {0, 0, 1}, 3, 1, {1, 0, 0}};
CircleGeometry Parallel(double v) {
  return {{0, 0, std::sin(v)}, {0, 0, 1}, {1, 0, 0}, 3 + std::cos(v)};
}
CircleGeometry Meridian(double u) {
  return {{3 * std::cos(u), 3 * std::sin(u), 0},
          {std::sin(u), -std::cos(u), 0},
          {std::cos(u), std::sin(u), 0},
          1};
}
// The border of a part of the ring, .5 wide around the axis.
Loop Window(double u, double v, double height, bool clockwise) {
  const double w = u + .5, top = v + height;
  return clockwise
             ? Loop{{Meridian(u), Parallel(top), Meridian(w), Parallel(v)},
                    {{v, top}, {u, w}, {top, v}, {w, u}}}
             : Loop{{Parallel(v), Meridian(w), Parallel(top), Meridian(u)},
                    {{u, w}, {v, top}, {w, u}, {top, v}}};
}
// Twice the flux of (p - origin) below V over a whole turn, for origins on Z.
double RingFlux(Vector3 origin, double v) {
  const double c = std::cos(v);
  return 4 * std::numbers::pi *
         (10 * std::sin(v) + 4.5 * v + .75 * std::sin(2 * v) +
          origin.z * (3 * c + c * c / 2));
}
TEST(AnalyticRegion, BoundsRingBandsWithWindows) {
  constexpr double kPi = std::numbers::pi, a = -.4, b = .6;
  const Vector3 origin{0, 0, .5};
  const auto ring = [&](double v, bool forward) {
    return Loop{{Parallel(v)},
                {forward ? std::pair{0., 2 * kPi} : std::pair{2 * kPi, 0.}}};
  };
  const auto validate = [&](bool outer, bool natural,
                            const std::vector<Loop>& windows) {
    const auto x = ring(a, outer == natural), y = ring(b, outer != natural);
    std::vector<std::vector<internal::PlanarCurve>> loops{x.Curves()};
    for (const auto& w : windows) loops.push_back(w.Curves());
    loops.push_back(y.Curves());
    uint64_t checks = 100000000;
    return internal::ValidateAnalyticRegion(loops, kRing, natural, origin, 1e-7,
                                            checks);
  };
  for (const bool outer : {false, true})
    for (const bool natural : {false, true})
      for (const double turn : {-2 * kPi, 0., 2 * kPi}) {
        SCOPED_TRACE(::testing::Message() << outer << natural << turn);
        const double v = outer ? -.1 : 2.5, height = outer ? .3 : 1;
        const std::vector windows{Window(.2, v + turn, height, natural),
                                  Window(2, v + turn, height, natural)};
        const auto region = validate(outer, natural, windows);
        ASSERT_TRUE(region.ok()) << region.error().message;
        const double band = outer ? RingFlux(origin, b) - RingFlux(origin, a)
                                  : RingFlux(origin, a + 2 * kPi) -
                                        RingFlux(origin, b),
                     expected = band - (RingFlux(origin, v + height) -
                                        RingFlux(origin, v)) /
                                           (2 * kPi);
        const auto& volume = region.value().patch.volume6;
        EXPECT_LE(volume.low, expected);
        EXPECT_GE(volume.high, expected);
        EXPECT_LT(volume.high - volume.low, 1);
        // The windows of the other part, one within another and one across the
        // border.
        const double other = outer ? 2.5 : -.1;
        EXPECT_FALSE(
            validate(outer, natural, {Window(.2, other, .3, natural)}).ok());
        EXPECT_FALSE(validate(outer, natural,
                              {Window(.2, v, height, natural),
                               Window(.3, v + .1, height / 2, natural)})
                         .ok());
        EXPECT_FALSE(
            validate(outer, natural, {Window(.2, .5, .3, natural)}).ok());
      }
}
TEST(AnalyticRegion, BoundsWholeRingsWithWindows) {
  constexpr double kPi = std::numbers::pi;
  const Vector3 origin{0, 0, .5};
  const auto validate = [&](bool natural, const std::vector<Loop>& windows) {
    std::vector<std::vector<internal::PlanarCurve>> loops;
    for (const auto& w : windows) loops.push_back(w.Curves());
    uint64_t checks = 100000000;
    return internal::ValidateAnalyticRegion(loops, kRing, natural, origin, 1e-7,
                                            checks);
  };
  const auto part = [&](double v, double height) {
    return (RingFlux(origin, v + height) - RingFlux(origin, v)) / (4 * kPi);
  };
  const double whole = RingFlux(origin, 2 * kPi) - RingFlux(origin, 0);
  for (const bool natural : {false, true})
    // The second window is inside the tube or across its seam.
    for (const double v : {2.5, -.5, 2 * kPi - .5, kPi - .5}) {
      SCOPED_TRACE(::testing::Message() << natural << ' ' << v);
      const auto one = validate(natural, {Window(.2, v, 1, natural)}),
                 two = validate(natural, {Window(.2, v, 1, natural),
                                          Window(-.4, .3, .7, natural)});
      ASSERT_TRUE(one.ok()) << one.error().message;
      ASSERT_TRUE(two.ok()) << two.error().message;
      // `part` belongs to half a unit around the axis.
      const double expected = whole - part(v, 1);
      const auto &first = one.value().patch.volume6,
                 &second = two.value().patch.volume6;
      EXPECT_FALSE(one.value().outer_loop.has_value());
      EXPECT_LE(first.low, expected);
      EXPECT_GE(first.high, expected);
      EXPECT_LT(first.high - first.low, 1);
      EXPECT_LE(second.low, expected - part(.3, .7));
      EXPECT_GE(second.high, expected - part(.3, .7));
      // One window within another, also a turn further, and one across it.
      EXPECT_FALSE(validate(natural, {Window(.2, v, 1, natural),
                                      Window(.2, v + 2 * kPi, 1, natural)})
                       .ok());
      EXPECT_FALSE(validate(natural, {Window(.2, v, 1, natural),
                                      Window(.4, v + .3, .3, natural)})
                       .ok());
      // The other direction encloses the window itself.
      const auto patch = validate(natural, {Window(.2, v, 1, !natural)});
      ASSERT_TRUE(patch.ok()) << patch.error().message;
      EXPECT_TRUE(patch.value().outer_loop.has_value());
    }
}
TEST(AnalyticRegion, BoundsWindowsInBarrels) {
  // A negative major radius selects the inner sheet of a spindle torus.
  constexpr double kMajor = -1, kMinor = 2, kTop = .6, kPi = std::numbers::pi;
  const auto ring = [](double v) {
    return CircleGeometry{{0, 0, kMinor * std::sin(v)},
                          {0, 0, 1},
                          {1, 0, 0},
                          kMajor + kMinor * std::cos(v)};
  };
  const auto meridian = [](double u) {
    return CircleGeometry{{kMajor * std::cos(u), kMajor * std::sin(u), 0},
                          {std::sin(u), -std::cos(u), 0},
                          {std::cos(u), std::sin(u), 0},
                          kMinor};
  };
  // Clockwise, as a hole of a face with the natural normal.
  const auto window = [&](double u, double v) {
    constexpr double kHalf = .1;
    return Loop{{meridian(u - kHalf), ring(v + kHalf), meridian(u + kHalf),
                 ring(v - kHalf)},
                {{v - kHalf, v + kHalf},
                 {u - kHalf, u + kHalf},
                 {v + kHalf, v - kHalf},
                 {u + kHalf, u - kHalf}}};
  };
  // Twice the flux of the position through a sector.
  const auto flux = [](double turn, double low, double high) {
    constexpr unsigned kSteps = 10000;
    double sum = 0;
    for (unsigned i = 0; i < kSteps; ++i) {
      const double v = std::lerp(low, high, (i + .5) / kSteps);
      sum += (kMajor + kMinor * std::cos(v)) * (kMajor * std::cos(v) + kMinor) *
             kMinor;
    }
    return 2 * turn * sum * (high - low) / kSteps;
  };
  const Loop bottom{{ring(-kTop)}, {{0, 2 * kPi}}},
      top{{ring(kTop)}, {{2 * kPi, 0}}};
  const auto validate = [&](const std::vector<Loop>& holes, double major) {
    std::vector loops{bottom.Curves(), top.Curves()};
    for (const auto& hole : holes) loops.push_back(hole.Curves());
    const TorusGeometry torus{{0, 0, 0}, {0, 0, 1}, major, kMinor, {1, 0, 0}};
    uint64_t checks = 100000000;
    return internal::ValidateAnalyticRegion(loops, torus, true, {}, 1e-7,
                                            checks);
  };
  // One window crosses the start of the angle.
  const std::vector<Loop> windows{window(0, .1), window(2, -.3)};
  for (std::size_t count = 0; count <= windows.size(); ++count) {
    const std::vector<Loop> holes(
        windows.begin(), windows.begin() + static_cast<std::ptrdiff_t>(count));
    const auto region = validate(holes, kMajor);
    ASSERT_TRUE(region.ok()) << count << ": " << region.error().message;
    EXPECT_FALSE(region.value().outer_loop);
    const double expected = flux(2 * kPi, -kTop, kTop) -
                            (count > 0 ? flux(.2, 0, .2) : 0) -
                            (count > 1 ? flux(.2, -.4, -.2) : 0);
    const auto& volume = region.value().patch.volume6;
    EXPECT_LE(volume.low, expected + 1e-6);
    EXPECT_GE(volume.high, expected - 1e-6);
    EXPECT_LT(volume.high - volume.low, .1 * expected);
  }
  // Outside of the band, in the other direction, and on another surface.
  EXPECT_FALSE(validate({window(0, .8)}, kMajor).ok());
  auto reversed = window(0, .1);
  std::reverse(reversed.geometry.begin(), reversed.geometry.end());
  std::reverse(reversed.intervals.begin(), reversed.intervals.end());
  for (auto& [from, to] : reversed.intervals) std::swap(from, to);
  EXPECT_FALSE(validate({reversed}, kMajor).ok());
  EXPECT_FALSE(validate(windows, -kMajor).ok());
  EXPECT_FALSE(validate(windows, -kMinor).ok());
}
// Two analytic supports with nodes 20 and 21 and a chart through the points.
TEST(AnalyticRegion, AcceptsShortStepsAcrossTheStartOfARing) {
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 2, {1, 0, 0}};
  constexpr double kPi = std::numbers::pi, kHalf = 8e-8, kStep = 2.5e-7;
  const auto circle = [](double z) {
    return CircleGeometry{{0, 0, z}, {0, 0, 1}, {1, 0, 0}, 2};
  };
  const auto line = [](double u) {
    return LineGeometry{{2 * std::cos(u), 2 * std::sin(u), 0}, {0, 0, 1}};
  };
  const Loop bottom{{circle(0)}, {{0, 2 * kPi}}};
  // The upper edge starts within a step that is lower than the clearance.
  const Loop notch{{circle(1 + kStep), line(-kHalf), circle(1), line(kHalf),
                    circle(1 + kStep)},
                   {{2 * kPi, 2 * kPi - kHalf},
                    {1 + kStep, 1},
                    {2 * kPi - kHalf, kHalf},
                    {1, 1 + kStep},
                    {kHalf, 0}}};
  // Here its end crosses its start.
  const Loop crossing{
      {circle(1 + kStep), line(-kHalf), circle(1 - kStep), line(kPi), circle(1),
       line(-1.5 * kHalf), circle(1 + 2 * kStep), line(0)},
      {{2 * kPi, 2 * kPi - kHalf},
       {1 + kStep, 1 - kStep},
       {2 * kPi - kHalf, kPi},
       {1 - kStep, 1},
       {kPi, -1.5 * kHalf},
       {1, 1 + 2 * kStep},
       {-1.5 * kHalf, 0},
       {1 + 2 * kStep, 1 + kStep}}};
  for (const auto* top : {&notch, &crossing}) {
    const std::vector loops{bottom.Curves(), top->Curves()};
    uint64_t checks = 10000000;
    const auto region = internal::ValidateAnalyticRegion(loops, cylinder, true,
                                                         {}, 1e-7, checks);
    EXPECT_EQ(region.ok(), top == &notch)
        << (region.ok() ? "" : region.error().message);
    if (!region.ok()) {
      EXPECT_NE(region.error().message.find("intersect"), std::string::npos)
          << region.error().message;
      continue;
    }
    EXPECT_NEAR(static_cast<double>(region.value().patch.volume6.low), 16 * kPi,
                1e-3);
    EXPECT_NEAR(static_cast<double>(region.value().patch.volume6.high),
                16 * kPi, 1e-3);
  }
}
TEST(AnalyticRegion, AcceptsClosedEdgesThatTouchTheirCircle) {
  constexpr double kPi = std::numbers::pi;
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 2, {1, 0, 0}};
  const auto circle = [](double z) {
    return CircleGeometry{{0, 0, z}, {0, 0, 1}, {1, 0, 0}, 2};
  };
  // A closed curve on the cylinder, given by its angle and height.
  const auto hole = [](const auto& at) {
    constexpr unsigned kSpans = 400;
    constexpr double kStep = 2 * std::numbers::pi / kSpans, kDelta = 1e-5;
    const auto point = [&](double t) {
      const auto [u, z] = at(t);
      return std::array<double, 3>{2 * std::cos(u), 2 * std::sin(u), z};
    };
    NurbsCurveGeometry curve;
    curve.axis.degree = 3;
    curve.controls.dimension = 3;
    auto& values = curve.controls.values;
    for (unsigned i = 0; i <= kSpans; ++i) {
      const double t = (i % kSpans) * kStep;
      const auto p = point(t), a = point(t - kDelta), c = point(t + kDelta);
      for (const int side : {-1, 0, 1}) {
        if ((i == 0 && side < 0) || (i == kSpans && side > 0)) continue;
        for (unsigned k = 0; k < 3; ++k)
          values.push_back(p[k] +
                           side * kStep / 3 * (c[k] - a[k]) / (2 * kDelta));
      }
      curve.axis.knots.push_back(i);
      curve.axis.multiplicities.push_back(i % kSpans ? 3 : 4);
    }
    curve.axis.control_count = 3 * kSpans + 1;
    return std::pair{curve, std::pair{0., double{kSpans}}};
  };
  // An oval below the circle, one that crosses it by a little, one above it,
  // and a curve that touches the circle at another point, too.
  for (const unsigned kind : {0u, 1u, 2u, 3u})
    for (const bool arcs : {false, true}) {
      SCOPED_TRACE(::testing::Message() << kind << arcs);
      const double from = kind == 3 ? .8 : 0;
      const auto [curve, range] = hole([&](double t) {
        const double c = std::cos(t), s = std::sin(t);
        if (kind == 3)
          return std::pair{.8 * c + .2 * s * c, 1 - (.3 + .2 * s) * s * s};
        if (kind == 2) return std::pair{-.5 * s, 1.5 - .5 * c};
        return std::pair{.5 * s, .6 + (kind == 1 ? 1e-5 : 0) + .4 * c};
      });
      Loop top{{circle(1)}, {{2 * kPi + from, from}}};
      if (arcs)
        top = {{circle(1), circle(1)},
               {{2 * kPi + from, kPi + from}, {kPi + from, from}}};
      top.geometry.push_back(curve);
      top.intervals.push_back(range);
      const Loop bottom{{circle(0)}, {{0, 2 * kPi}}};
      const std::vector loops{bottom.Curves(), top.Curves()};
      uint64_t checks = 100000000;
      const auto region = internal::ValidateAnalyticRegion(
          loops, cylinder, true, {}, 1e-7, checks);
      EXPECT_EQ(region.ok(), kind == 0)
          << (region.ok() ? "" : region.error().message);
      if (!region.ok()) {
        constexpr std::array kReasons{"", "crosses the circle", "holes",
                                      "more than once"};
        EXPECT_NE(region.error().message.find(kReasons[kind]),
                  std::string::npos)
            << region.error().message;
        continue;
      }
      const auto& volume = region.value().patch.volume6;
      EXPECT_NEAR(static_cast<double>(volume.low), 14.4 * kPi, .05);
      EXPECT_NEAR(static_cast<double>(volume.high), 14.4 * kPi, .05);
    }
}
TEST(AnalyticRegion, AcceptsLoopsThatComeCloseInPlaces) {
  constexpr double kPi = std::numbers::pi, kTolerance = 1e-7, kSlope = .1,
                   kRadius = 2;
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, kRadius, {1, 0, 0}};
  // Between a circle and an oblique section that are `gap` apart on one side.
  const auto validate = [&](double slope, double gap) {
    const double length = std::hypot(1, slope);
    const Loop bottom{
        {CircleGeometry{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, kRadius}},
        {{0, 2 * kPi}}};
    const Loop top{{EllipseGeometry{{0, 0, kRadius * slope + gap},
                                    {-slope / length, 0, 1 / length},
                                    {1 / length, 0, slope / length},
                                    kRadius * length,
                                    kRadius}},
                   {{2 * kPi, 0}}};
    const std::vector loops{bottom.Curves(), top.Curves()};
    uint64_t checks = 100000000;
    return internal::ValidateAnalyticRegion(loops, cylinder, true, {},
                                            kTolerance, checks);
  };
  for (const double gap : {8., 2., .5}) {
    const auto region = validate(kSlope, gap * kTolerance);
    ASSERT_TRUE(region.ok()) << gap << ": " << region.error().message;
    const double exact = 2 * kRadius * 2 * kPi * kRadius * kRadius * kSlope;
    EXPECT_NEAR(static_cast<double>(region.value().patch.volume6.low), exact,
                1e-2);
  }
  for (const double gap : {0., -1., -1e4})
    EXPECT_FALSE(validate(kSlope, gap * kTolerance).ok()) << gap;
  // A band that is this low all around is no face.
  EXPECT_FALSE(validate(1e-9, 2 * kTolerance).ok());
}
TEST(AnalyticRegion, AcceptsEdgesThatCrossWithinTheToleranceOfACorner) {
  constexpr double kRadius = 2, kTolerance = 1e-5;
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, kRadius, {1, 0, 0}};
  // The lower circle runs beyond the line at angle one, which starts below it.
  // A short edge continues the circle, so that not the edges that meet cross.
  const auto validate = [&](double beyond) {
    const double turn = beyond * kTolerance / kRadius,
                 below = beyond * kTolerance;
    const auto circle = [&](double z) {
      return CircleGeometry{{0, 0, z}, {0, 0, 1}, {1, 0, 0}, kRadius};
    };
    const auto line = [&](double u) {
      return LineGeometry{{kRadius * std::cos(u), kRadius * std::sin(u), 0},
                          {0, 0, 1}};
    };
    const Loop loop{{circle(0), circle(0), line(1), circle(1), line(0)},
                    {{0, 1 + turn / 2},
                     {1 + turn / 2, 1 + turn},
                     {-below, 1},
                     {1, 0},
                     {1, 0}}};
    const std::vector<std::vector<internal::PlanarCurve>> loops{loop.Curves()};
    uint64_t checks = 100000000;
    return internal::ValidateAnalyticRegion(loops, cylinder, true, {},
                                            kTolerance, checks);
  };
  for (const double beyond : {.01, .2, .5}) {
    const auto region = validate(beyond);
    ASSERT_TRUE(region.ok()) << beyond << ": " << region.error().message;
    EXPECT_NEAR(static_cast<double>(region.value().patch.volume6.low),
                2 * kRadius * kRadius, 1e-3);
  }
  // Corners in the parameter plane allow four times the tolerance.
  for (const double beyond : {4., 10.})
    EXPECT_FALSE(validate(beyond).ok()) << beyond;
}
TEST(AnalyticRegion, AcceptsLoopsWithACommonVertex) {
  constexpr double kRadius = 2, kTolerance = 1e-5;
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, kRadius, {1, 0, 0}};
  // The window has its upper right corner in the inner one of an L.
  const auto validate = [&](double gap, bool common, double inner = .6) {
    const auto circle = [](double z) {
      return CircleGeometry{{0, 0, z}, {0, 0, 1}, {1, 0, 0}, kRadius};
    };
    const auto line = [](double u) {
      return LineGeometry{{kRadius * std::cos(u), kRadius * std::sin(u), 0},
                          {0, 0, 1}};
    };
    const Loop outer{
        {circle(0), line(1.2), circle(1), line(inner), circle(2), line(0)},
        {{0, 1.2}, {0, 1}, {1.2, inner}, {1, 2}, {inner, 0}, {2, 0}}};
    const double top = 1 - gap;
    const Loop window{{line(.6), circle(.3), line(.2), circle(top)},
                      {{top, .3}, {.6, .2}, {.3, top}, {.2, .6}}};
    const std::vector loops{outer.Curves(), window.Curves()};
    uint64_t checks = 100000000;
    std::vector<std::pair<std::size_t, std::size_t>> touching;
    if (common) touching.emplace_back(0, 1);
    return internal::ValidateAnalyticRegion(loops, cylinder, true, {},
                                            kTolerance, checks, nullptr, false,
                                            1, touching);
  };
  const auto region = validate(0, true);
  ASSERT_TRUE(region.ok()) << region.error().message;
  EXPECT_EQ(region.value().outer_loop, 0u);
  const double area = kRadius * (1.2 + .6 - .4 * .7);
  EXPECT_NEAR(static_cast<double>(region.value().patch.volume6.low),
              2 * kRadius * area, 1e-6);
  EXPECT_FALSE(validate(0, false).ok());
  // Apart from each other, and beyond the edge.
  EXPECT_FALSE(validate(1e-3, true).ok());
  EXPECT_TRUE(validate(1e-3, false).ok());
  EXPECT_FALSE(validate(-1e-3, true).ok());
  // They also run along each other.
  EXPECT_FALSE(validate(0, true, .5).ok());
}
TEST(AnalyticRegion, BoundsSectorsWithACornerAtATorusPole) {
  // Between the equator, a pole and two meridians, on both sheets.
  constexpr double kPi = std::numbers::pi, kMinor = 2, kTolerance = 1e-4;
  for (const double major : {-1., 1., 2e-4})
    for (const int side : {1, -1})
      for (const double turn : {.7, 4.5}) {
        SCOPED_TRACE(::testing::Message()
                     << major << ' ' << side << ' ' << turn);
        const TorusGeometry torus{
            {0, 0, 0}, {0, 0, 1}, major, kMinor, {1, 0, 0}};
        const double end = std::acos(-major / kMinor);
        const auto meridian = [&](double angle) -> GeometryPayload {
          const Vector3 out{std::cos(angle), std::sin(angle), 0};
          // The parameter is the angle around the tube.
          return CircleGeometry{{major * out.x, major * out.y, 0},
                                {side * out.y, -side * out.x, 0},
                                out,
                                kMinor};
        };
        const auto first = meridian(.3), last = meridian(.3 + turn);
        const GeometryPayload equator =
            CircleGeometry{{}, {0, 0, 1}, {1, 0, 0}, major + kMinor};
        // Counterclockwise around the outward normal on the upper side.
        std::vector<internal::PlanarCurve> loop{
            {&equator, .3, .3 + turn}, {&last, 0, end}, {&first, end, 0}};
        if (side < 0)
          loop = {{&equator, .3 + turn, .3}, {&first, 0, end}, {&last, end, 0}};
        const auto validate = [&](bool natural) {
          uint64_t checks = 100000000;
          const std::vector<std::vector<internal::PlanarCurve>> loops{loop};
          return internal::ValidateAnalyticRegion(loops, torus, natural, {},
                                                  kTolerance, checks);
        };
        const auto region = validate(true);
        if (major == 2e-4) {
          // The surface is almost flat at this pole.
          EXPECT_FALSE(region.ok());
          continue;
        }
        ASSERT_TRUE(region.ok()) << region.error().message;
        EXPECT_EQ(region.value().outer_loop, 0u);
        // The other faces of this sector contain the origin.
        const double height = kMinor * std::sin(end),
                     area = major * major * height +
                            major * kMinor * kMinor *
                                (end + std::sin(end) * std::cos(end)) +
                            kMinor * kMinor * height -
                            height * height * height / 3;
        const auto& volume = region.value().patch.volume6;
        EXPECT_LE(volume.low, 3 * turn * area);
        EXPECT_GE(volume.high, 3 * turn * area);
        EXPECT_LT(volume.high - volume.low, .1);
        // Everything else, with the other pole, is not supported.
        EXPECT_FALSE(validate(false).ok());
        // The corner misses the pole.
        for (auto& curve : loop) {
          if (curve.start == end) curve.start = end - .01;
          if (curve.end == end) curve.end = end - .01;
        }
        EXPECT_FALSE(validate(true).ok());
        // Another corner at the other pole.
        loop = {{&first, -end, end}, {&last, end, -end}};
        EXPECT_FALSE(validate(true).ok());
        EXPECT_FALSE(validate(false).ok());
      }
}
TEST(AnalyticRegion, AcceptsCurvesThatStopInACusp) {
  // The upper edge of a cylinder is a helix up and down again. At the ends of
  // its spans, the curve rests: the control points there coincide.
  constexpr double kPi = std::numbers::pi, kRadius = 2, kRise = .5;
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, kRadius, {1, 0, 0}};
  const Loop bottom{{CircleGeometry{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, kRadius}},
                    {{0, 2 * kPi}}};
  // z = 1 + rise * s^2 with the angle s^3 on each side of the cusp at s = 0.
  NurbsCurveGeometry cusp;
  cusp.axis.degree = 3;
  cusp.controls.dimension = 3;
  constexpr unsigned kSpans = 128;
  const double end = std::cbrt(kPi);
  const auto add = [&](double s, double h) {
    const double u = s * s * s, turn = 3 * s * s * h / 3, z = 1 + kRise * s * s,
                 up = 2 * kRise * s * h / 3;
    cusp.controls.values.insert(
        cusp.controls.values.end(),
        {kRadius * (std::cos(u) - turn * std::sin(u)),
         kRadius * (std::sin(u) + turn * std::cos(u)), z + up});
  };
  const double step = 2 * end / kSpans;
  for (unsigned i = 0; i <= kSpans; ++i) {
    const double s = 2 * i == kSpans ? 0 : -end + step * i;
    if (i) add(s, -step);
    add(s, 0);
    if (i < kSpans) add(s, step);
    cusp.axis.knots.push_back(s);
    cusp.axis.multiplicities.push_back(i % kSpans ? 3 : 4);
  }
  cusp.axis.control_count =
      static_cast<uint32_t>(cusp.controls.values.size() / 3);
  const Loop top{{cusp}, {{cusp.axis.knots.back(), cusp.axis.knots.front()}}};
  const std::vector loops{bottom.Curves(), top.Curves()};
  uint64_t checks = 100000000;
  const auto region =
      internal::ValidateAnalyticRegion(loops, cylinder, true, {}, 1e-4, checks);
  ASSERT_TRUE(region.ok()) << region.error().message;
}
struct RingFixture {
  ModelFixture f;
  std::vector<Vector3> points;
};
enum class Pair {
  kCylinders,
  kSphere,
  kCone,
  kTorus,
  kPlane,
  kEllipticRing,
  kSingular,
  kTip
};
// Generator x = 3 + cos(t), z = .6 * sin(t) in the plane y = kPlaneOffset.
constexpr double kPlaneOffset = .4;
// Radii of the torus and the cylinder that meet in its tip: the first one, with
// a negative sign, and twice this value.
constexpr double kTipRadius = .01;
double Residual(Pair pair, Vector3 p) {
  const double rho = std::hypot(p.x, p.y);
  switch (pair) {
    case Pair::kCylinders:
      return std::hypot(rho - 2, std::hypot(p.y, p.z) - 1);
    case Pair::kSphere:
      return std::hypot(std::hypot(rho, p.z) - 2, std::hypot(p.y, p.z) - 1);
    case Pair::kCone:
      return std::hypot(rho - 2 - .2 * p.z, std::hypot(p.y, p.z) - 1);
    case Pair::kTorus:
      return std::hypot(std::hypot(rho - 3, p.z) - 1,
                        std::hypot(p.y, p.z) - .5);
    case Pair::kEllipticRing: {
      const double inside =
          std::sqrt(rho * rho - kPlaneOffset * kPlaneOffset) - 3;
      // First-order distance: the implicit value over its gradient.
      const double value =
          inside * inside + p.z * p.z / (.6 * .6) - 1;
      return std::hypot(value / std::hypot(2 * inside, 2 * p.z / (.6 * .6)),
                        std::hypot(p.y, p.z) - .5);
    }
    case Pair::kPlane:
      return std::hypot(rho - 2, (2 * p.x + p.z) / std::sqrt(5.));
    case Pair::kTip:
      return std::hypot(std::hypot(rho + kTipRadius, p.z) - 2 * kTipRadius,
                        std::hypot(p.x - 2 * kTipRadius, p.y) - 2 * kTipRadius);
    case Pair::kSingular:
      break;
  }
  return std::hypot(rho - 1, std::hypot(p.y, p.z) - 1);
}
// With `singular`, the two cylinders cross at the start of the open curve, or
// it starts at the tip of the inner sheet of a spindle torus. The chart begins
// just behind this point.
RingFixture Intersection(Pair pair, bool ring, bool swap, bool singular = false,
                         double base = 0, double gap = 1e-6) {
  RingFixture out;
  auto& f = out.f;
  const auto vector = [](const char* name, Vector3 v) {
    return Numbers(name, {v.x, v.y, v.z}, FieldType::kVector);
  };
  const auto sense = ByteValue("sense", '+', FieldType::kCharacter);
  const auto cylinder = [&](uint32_t id, Vector3 axis, Vector3 x, double r) {
    f.Add(51, id,
          {vector("origin", {}), vector("axis", axis), Numbers("radius", {r}),
           vector("x_axis", x), sense});
  };
  const Vector3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
  if (pair == Pair::kSphere)
    f.Add(53, 20,
          {vector("center", {}), Numbers("radius", {2}), vector("axis", z),
           vector("x_axis", x), sense});
  else if (pair == Pair::kCone)
    f.Add(52, 20,
          {vector("origin", {}), vector("axis", z), vector("x_axis", x),
           Numbers("radius", {2}),
           Numbers("sin_half_angle", {.2 / std::hypot(1., .2)}),
           Numbers("cos_half_angle", {1 / std::hypot(1., .2)}), sense});
  else if (pair == Pair::kTorus)
    f.Add(54, 20,
          {vector("center", {}), vector("axis", z), vector("x_axis", x),
           Numbers("major_radius", {3}), Numbers("minor_radius", {1}), sense});
  else if (pair == Pair::kTip)
    f.Add(54, 20,
          {vector("center", {}), vector("axis", z), vector("x_axis", x),
           Numbers("major_radius", {-kTipRadius}),
           Numbers("minor_radius", {2 * kTipRadius}), sense});
  else if (pair == Pair::kEllipticRing) {
    f.Add(32, 22,
          {vector("center", {3, kPlaneOffset, 0}), vector("normal", y),
           vector("x_axis", x), Numbers("major_radius", {1}),
           Numbers("minor_radius", {.6}), sense});
    const auto null_vector = [](const char* name) -> ModelField {
      return {{name, FieldType::kVector},
              {std::monostate{}, std::monostate{}, std::monostate{}}};
    };
    const auto null_number = [](const char* name) -> ModelField {
      return {{name, FieldType::kDouble}, {std::monostate{}}};
    };
    f.Add(68, 20,
          {Pointer("profile", 22, 1008), vector("base", {}), vector("axis", z),
           null_vector("start"), null_vector("end"), null_vector("x_axis"),
           null_number("start_param"), null_number("end_param"),
           null_number("scale"), sense});
  } else
    cylinder(20, z, x, pair == Pair::kSingular ? 1 : 2);
  const double root = std::sqrt(5.);
  if (pair == Pair::kPlane)
    f.Add(50, 21,
          {vector("origin", {}), vector("normal", {2 / root, 0, 1 / root}),
           vector("x_axis", y), sense});
  else if (pair == Pair::kTip)
    // The axis of the torus lies on this cylinder.
    f.Add(51, 21,
          {vector("origin", {2 * kTipRadius, 0, 0}), vector("axis", z),
           Numbers("radius", {2 * kTipRadius}), vector("x_axis", x), sense});
  else
    cylinder(21, x, y,
             pair == Pair::kTorus || pair == Pair::kEllipticRing ? .5 : 1);
  constexpr unsigned kCount = 24;
  std::vector<ScalarValue> values;
  for (unsigned i = 0; i <= (ring ? kCount : kCount / 3); ++i) {
    const double t = singular && i == 0
                         ? .002
                         : 2 * std::numbers::pi * (i % kCount) / kCount;
    const double r =
        pair == Pair::kTorus || pair == Pair::kEllipticRing ? .5 : 1;
    Vector3 p{0, r * std::cos(t), r * std::sin(t)};
    if (pair == Pair::kPlane)
      p = {2 * std::cos(t), 2 * std::sin(t), -4 * std::cos(t)};
    else if (pair == Pair::kCylinders)
      p.x = std::sqrt(4 - p.y * p.y);
    else if (pair == Pair::kSphere)
      p.x = std::sqrt(4 - p.y * p.y - p.z * p.z);
    else if (pair == Pair::kCone)
      p.x = std::sqrt((2 + .2 * p.z) * (2 + .2 * p.z) - p.y * p.y);
    else if (pair == Pair::kEllipticRing)
      p.x = std::sqrt(std::pow(3 + std::sqrt(1 - p.z * p.z / (.6 * .6)), 2) +
                      kPlaneOffset * kPlaneOffset - p.y * p.y);
    else if (pair == Pair::kTorus)
      p.x = std::sqrt(std::pow(3 + std::sqrt(1 - p.z * p.z), 2) - p.y * p.y);
    else if (pair == Pair::kTip) {
      const double part = i == 0 ? gap : 3. * i / kCount,
                   angle = std::numbers::pi / 3 * (1 - part),
                   distance = 2 * std::cos(angle) - 1, side = distance / 4;
      p = {kTipRadius * distance * side,
           kTipRadius * distance * std::sqrt(1 - side * side),
           kTipRadius * 2 * std::sin(angle)};
    } else
      p.x = std::abs(p.z);
    out.points.push_back(p);
    for (double value : {p.x, p.y, p.z}) values.emplace_back(value);
  }
  f.Add(38, 30,
        {{{"surface", FieldType::kPointer, 1006, 2, true},
          {uint64_t{swap ? 20u : 21u}, uint64_t{swap ? 21u : 20u}}},
         Pointer("chart", 31, 40),
         Pointer("start", 32, 41),
         Pointer("end", ring ? 32 : 33, 41),
         sense});
  f.Add(40, 31,
        {Numbers("base_parameter", {base}),
         Numbers("base_scale", {1}),
         Integer("chart_count", static_cast<int64_t>(out.points.size())),
         Numbers("chordal_error", {.2}),
         Numbers("angular_error", {1}),
         {{"parameter_error", FieldType::kDouble, 0, 2, true},
          {std::monostate{}, std::monostate{}}},
         Array("positions", FieldType::kIntersectionPoint, values)});
  for (const uint32_t id : {32u, 33u}) {
    const auto p = id == 32 ? out.points.front() : out.points.back();
    if (singular && id == 32) {
      f.Add(41, id,
            {ByteValue("type", 'T', FieldType::kCharacter),
             Array("positions", FieldType::kIntersectionPoint,
                   {0., pair == Pair::kTip ? 0. : 1.,
                    pair == Pair::kTip ? kTipRadius * std::sqrt(3.) : 0., p.x,
                    p.y, p.z})});
      continue;
    }
    f.Add(41, id,
          {ByteValue("type", ring ? 'H' : 'L', FieldType::kCharacter),
           Array("positions", FieldType::kIntersectionPoint,
                 {p.x, p.y, p.z})});
    if (ring) break;
  }
  return out;
}
Result<internal::IntersectionCurveRecovery> RecoverPair(
    Pair pair, bool ring, uint64_t& checks, bool swap = false, double turn = 0,
    bool singular = false, double beyond = 0, double base = 0,
    double gap = 1e-6) {
  using Return = Result<internal::IntersectionCurveRecovery>;
  const auto fixture = Intersection(pair, ring, swap, singular, base, gap);
  const auto model = ModelBuilder::Build(fixture.f.report);
  if (!model.ok()) return Return::Err(model.error());
  const IntersectionEvaluationOptions options{1e-8, 1e-10};
  const auto chart = EvaluateIntersectionChart(model.value(), NodeId{30},
                                               options.chart_tolerance,
                                               options.solve_tolerance);
  // The order of the supports determines the direction of the chart.
  if (!chart.ok() && !swap)
    return RecoverPair(pair, ring, checks, true, turn, singular, beyond, base,
                       gap);
  if (!chart.ok()) return Return::Err(chart.error());
  double first = chart.value().parameterization.parameters.front(),
         last = chart.value().parameterization.parameters.back();
  if (singular) {
    const auto& end = chart.value().terminators[0];
    if (!end) return Return::Err({ErrorCode::kInvalidRecord, 0, "No end"});
    first = end->parameter - beyond;
  }
  const bool complete = ring && turn == 0;
  if (turn != 0) {
    // A part of the ring from its last quarter on, `turn` periods long.
    const double period = last - first;
    first += .75 * period;
    last = first + turn * period;
  }
  // One whole turn returns to the vertex.
  const NodeId a{complete ? 0u : 60u}, b{complete ? 0u : turn == 1 ? 60u : 61u};
  std::array<BoundFinGeometry, 2> fins{
      BoundFinGeometry{{NodeId{50}, NodeId{40}, a, b, NodeId{30}, {},
                        TopologySense::kForward},
                       NodeId{70}, NodeId{20}, NodeId{30}, first, last, options},
      BoundFinGeometry{{NodeId{51}, NodeId{40}, b, a, NodeId{30}, {},
                        TopologySense::kReverse},
                       NodeId{71}, NodeId{21}, NodeId{30}, last, first,
                       options}};
  const std::array<const BoundFinGeometry*, 2> uses{&fins[0], &fins[1]};
  const auto& source =
      model.value().geometry()[*model.value().FindNode(NodeId{30})->geometry];
  return internal::RecoverImplicitIntersection(model.value(), source, uses,
                                               1e-7, checks);
}
TEST(ImplicitIntersection, StaysWithinTheToleranceOfBothSupports) {
  for (const auto pair : {Pair::kCylinders, Pair::kSphere, Pair::kCone,
                          Pair::kTorus, Pair::kPlane, Pair::kEllipticRing})
    for (const bool ring : {false, true}) {
      SCOPED_TRACE(::testing::Message()
                   << static_cast<int>(pair) << " ring " << ring);
      uint64_t checks = 10000000;
      const auto result = RecoverPair(pair, ring, checks);
      ASSERT_TRUE(result.ok()) << result.error().message;
      const auto& curve =
          std::get<NurbsCurveGeometry>(result.value().geometry);
      for (unsigned i = 0; i <= 1000; ++i) {
        const auto value = EvaluateCurve(
            curve, std::lerp(curve.axis.knots.front(), curve.axis.knots.back(),
                             i / 1000.));
        ASSERT_TRUE(value.ok());
        EXPECT_LT(Residual(pair, value.value().position), .5e-7);
      }
      const auto& c = curve.controls.values;
      const bool closed =
          std::equal(c.begin(), c.begin() + 3, c.end() - 3, c.end());
      EXPECT_EQ(closed, ring);
    }
}
TEST(ImplicitIntersection, ContinuesRingsAcrossTheirHelpPoint) {
  for (const auto pair : {Pair::kCylinders, Pair::kSphere, Pair::kTorus}) {
    uint64_t checks = 100000000;
    const auto result = RecoverPair(pair, true, checks, false, .5);
    ASSERT_TRUE(result.ok()) << result.error().message;
    const auto& curve =
        std::get<NurbsCurveGeometry>(result.value().geometry);
    const double low = curve.axis.knots.front(), high = curve.axis.knots.back();
    EXPECT_TRUE(
        std::is_sorted(curve.axis.knots.begin(), curve.axis.knots.end()));
    double length = 0;
    std::optional<Vector3> before;
    for (unsigned i = 0; i <= 1000; ++i) {
      const auto p = EvaluateCurve(result.value().geometry,
                                   std::lerp(low, high, i / 1000.));
      ASSERT_TRUE(p.ok()) << p.error().message;
      const auto at = p.value().position;
      EXPECT_LT(Residual(pair, at), 1e-7);
      if (before)
        length += std::hypot(at.x - before->x, at.y - before->y,
                             at.z - before->z);
      before = at;
    }
    // Half of the ring, neither its other half nor the complete ring.
    EXPECT_NEAR(length, (high - low), .05 * length);
    EXPECT_FALSE(RecoverPair(pair, true, checks, false, 1.2).ok());
    EXPECT_FALSE(RecoverPair(pair, false, checks, false, .5).ok());
  }
}
TEST(ImplicitIntersection, ClosesRingsAtAnyVertex) {
  for (const auto pair : {Pair::kCylinders, Pair::kSphere, Pair::kTorus}) {
    uint64_t checks = 100000000;
    const auto whole = RecoverPair(pair, true, checks),
               result = RecoverPair(pair, true, checks, false, 1);
    ASSERT_TRUE(whole.ok()) << whole.error().message;
    ASSERT_TRUE(result.ok()) << result.error().message;
    const auto& curve = std::get<NurbsCurveGeometry>(result.value().geometry);
    const auto& other = std::get<NurbsCurveGeometry>(whole.value().geometry);
    const auto& c = curve.controls.values;
    EXPECT_TRUE(std::equal(c.begin(), c.begin() + 3, c.end() - 3, c.end()));
    EXPECT_GT(curve.axis.knots.front(), other.axis.knots.front());
    EXPECT_NEAR(curve.axis.knots.back() - curve.axis.knots.front(),
                other.axis.knots.back() - other.axis.knots.front(), 1e-12);
    for (unsigned i = 0; i <= 1000; ++i) {
      const auto at =
          EvaluateCurve(curve, std::lerp(curve.axis.knots.front(),
                                         curve.axis.knots.back(), i / 1000.));
      ASSERT_TRUE(at.ok());
      EXPECT_LT(Residual(pair, at.value().position), .5e-7);
    }
  }
}
TEST(ImplicitIntersection, ClosesRingsWithRoundedParameters) {
  bool rounded = false;
  for (unsigned i = 0; i < 20; ++i) {
    uint64_t checks = 100000000;
    const auto result = RecoverPair(Pair::kSphere, true, checks, false, 0,
                                    false, 0, .1 - .37 * i);
    ASSERT_TRUE(result.ok()) << result.error().message;
    const auto& use = result.value().uses.front();
    const auto [low, high] = std::minmax(use.start, use.end);
    rounded = rounded || low + (high - low) != high;
  }
  EXPECT_TRUE(rounded);
}
TEST(ImplicitIntersection, ReachesTheTipOfASpindleTorus) {
  uint64_t checks = 100000000;
  const auto result = RecoverPair(Pair::kTip, false, checks, false, 0, true);
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& curve = std::get<NurbsCurveGeometry>(result.value().geometry);
  const double low = curve.axis.knots.front(), high = curve.axis.knots.back();
  for (unsigned i = 0; i <= 1000; ++i) {
    // Most points at the tip.
    const double s = i / 1000.;
    const auto at = EvaluateCurve(curve, std::lerp(low, high, s * s * s));
    ASSERT_TRUE(at.ok());
    EXPECT_LT(Residual(Pair::kTip, at.value().position), 1e-7);
  }
  const auto start = EvaluateCurve(curve, low);
  ASSERT_TRUE(start.ok());
  const auto& p = start.value().position;
  EXPECT_LT(std::hypot(p.x, p.y, p.z - kTipRadius * std::sqrt(3.)), 1e-7);
  // The curve ends at the tip.
  EXPECT_FALSE(
      RecoverPair(Pair::kTip, false, checks, false, 0, true, 1e-3).ok());
  // The first point of the chart is too far away from the tip.
  EXPECT_FALSE(
      RecoverPair(Pair::kTip, false, checks, false, 0, true, 0, 0, 1e-5).ok());
}
TEST(ImplicitIntersection, ReachesTheSingularPointBehindTheChart) {
  uint64_t checks = 10000000;
  const auto result =
      RecoverPair(Pair::kSingular, false, checks, false, 0, true);
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& curve = std::get<NurbsCurveGeometry>(result.value().geometry);
  const double low = curve.axis.knots.front(), high = curve.axis.knots.back();
  for (unsigned i = 0; i <= 1000; ++i) {
    // Most points in the short piece at the singular point.
    const double s = i / 1000.;
    const auto at = EvaluateCurve(curve, std::lerp(low, high, s * s * s));
    ASSERT_TRUE(at.ok());
    const auto p = at.value().position;
    EXPECT_LT(Residual(Pair::kSingular, p), .5e-7);
    // The other branch is x = -z.
    EXPECT_NEAR(p.x, p.z, 1e-7);
    if (i == 0) {
      EXPECT_NEAR(p.y, 1, 1e-12);
    }
  }
  // Nothing is known behind this point.
  EXPECT_FALSE(
      RecoverPair(Pair::kSingular, false, checks, false, 0, true, 1e-3).ok());
}
TEST(ImplicitIntersection, RejectsSingularCurvesAndSmallBudgets) {
  uint64_t checks = 10000000;
  EXPECT_FALSE(RecoverPair(Pair::kSingular, true, checks).ok());
  checks = 5000;
  const auto limited = RecoverPair(Pair::kCylinders, true, checks);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
struct Tube {
  // A cylinder of radius 2 around Z, cut by a bore of radius 1 along X.
  std::vector<GeometryPayload> geometry;
  std::vector<std::vector<internal::PlanarCurve>> loops;
};
Tube BoredTube(const NurbsCurveGeometry& bore, double low, double high,
               bool reverse_bore, double seam) {
  Tube out;
  const Vector3 start{std::cos(seam), std::sin(seam), 0};
  auto opposite = bore;
  for (std::size_t i = 0; i < opposite.controls.values.size(); ++i)
    if (i % 3 != 2) opposite.controls.values[i] *= -1;
  out.geometry = {CircleGeometry{{0, 0, low}, {0, 0, 1}, start, 2},
                  CircleGeometry{{0, 0, high}, {0, 0, 1}, start, 2}, bore,
                  opposite};
  const double turn = 2 * std::numbers::pi, a = bore.axis.knots.front(),
               b = bore.axis.knots.back();
  out.loops = {{{&out.geometry[0], 0, turn}}, {{&out.geometry[1], turn, 0}}};
  for (std::size_t i : {2u, 3u})
    out.loops.push_back({{&out.geometry[i], reverse_bore ? b : a,
                          reverse_bore ? a : b}});
  return out;
}
TEST(AnalyticRegion, IntegratesATubeWithACrossBore) {
  uint64_t checks = 10000000;
  const auto recovered = RecoverPair(Pair::kCylinders, true, checks);
  ASSERT_TRUE(recovered.ok()) << recovered.error().message;
  const auto& bore = std::get<NurbsCurveGeometry>(recovered.value().geometry);
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 2, {1, 0, 0}};
  double hole = 0;  // area of one opening
  constexpr unsigned kSteps = 20000;
  for (unsigned i = 0; i < kSteps; ++i) {
    const double t =
        std::numbers::pi * ((i + .5) / kSteps - .5);
    hole += std::numbers::pi / kSteps * 4 * std::cos(t) * std::cos(t) /
            std::sqrt(4 - std::sin(t) * std::sin(t));
  }
  const double expected = 4 * (4 * std::numbers::pi * 6 - 2 * hole);
  unsigned accepted = 0;
  for (const bool reverse : {false, true}) {
    // At this seam, all loops start at the same angle.
    for (const double seam : {0., std::atan2(1., std::sqrt(3.))}) {
      const auto tube = BoredTube(bore, -3, 3, reverse, seam);
      checks = 10000000;
      const auto region = internal::ValidateAnalyticRegion(
          tube.loops, cylinder, true, {}, 1e-7, checks);
      if (!region.ok()) {
        EXPECT_NE(region.error().message.find("enclosing"), std::string::npos)
            << region.error().message;
        continue;
      }
      ++accepted;
      EXPECT_FALSE(region.value().outer_loop);
      const auto volume = region.value().patch.volume6;
      EXPECT_LE(volume.low, expected);
      EXPECT_GE(volume.high, expected);
      EXPECT_LT(volume.high - volume.low, .05 * expected);
      // One opening and a distant origin: the normals of the band no longer
      // cancel, they add up to the projected area pi of the opening.
      auto single = tube.loops;
      single.pop_back();
      const Vector3 origin{50, -40, 30};
      checks = 10000000;
      const auto moved = internal::ValidateAnalyticRegion(
          single, cylinder, true, origin, 1e-7, checks);
      ASSERT_TRUE(moved.ok()) << moved.error().message;
      const double exact = 4 * (4 * std::numbers::pi * 6 - hole) +
                           2 * std::numbers::pi * origin.x;
      EXPECT_LE(moved.value().patch.volume6.low, exact);
      EXPECT_GE(moved.value().patch.volume6.high, exact);
      // The openings cross the edge, or lie outside of the band.
      for (const double low : {.5, 1.5}) {
        const auto wrong = BoredTube(bore, low, 3, reverse, seam);
        checks = 10000000;
        EXPECT_FALSE(internal::ValidateAnalyticRegion(
                         wrong.loops, cylinder, true, {}, 1e-7, checks)
                         .ok());
      }
      auto twice = tube.loops;
      twice.push_back(twice.back());
      checks = 10000000;
      EXPECT_FALSE(internal::ValidateAnalyticRegion(twice, cylinder, true, {},
                                                    1e-7, checks)
                       .ok());
      auto open = tube.loops;
      open.erase(open.begin());
      checks = 10000000;
      EXPECT_FALSE(internal::ValidateAnalyticRegion(open, cylinder, true, {},
                                                    1e-7, checks)
                       .ok());
      checks = 1000;
      const auto limited = internal::ValidateAnalyticRegion(
          tube.loops, cylinder, true, {}, 1e-7, checks);
      ASSERT_FALSE(limited.ok());
      EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
    }
  }
  EXPECT_EQ(accepted, 2u);  // one orientation of the bore, both seams
}
TEST(AnalyticRegion, IntegratesRingBandsAroundTheTube) {
  constexpr double kPi = std::numbers::pi;
  for (const double axial : {1., .5, 2.})
    for (const double offset : {0., .3})
      for (const auto& [from, sweep] :
           {std::pair{0., .3}, std::pair{2., 5.5}, std::pair{-3., 2.5}}) {
          SCOPED_TRACE(::testing::Message() << axial << ' ' << offset << ' '
                                            << from << ' ' << sweep);
          internal::EllipticRing ring;
          ring.torus = {{1, 2, 3}, {0, 0, 1}, 3, 1, {1, 0, 0}};
          ring.axial_radius = axial;
          ring.plane_offset = offset;
          // The generator turned about the axis bounds both ends.
          const auto cut = [&](double angle) {
            const Vector3 radial{std::cos(angle), std::sin(angle), 0},
                normal{std::sin(angle), -std::cos(angle), 0};
            const Vector3 center{1 + 3 * radial.x + offset * normal.x,
                                 2 + 3 * radial.y + offset * normal.y, 3};
            return axial > 1 ? EllipseGeometry{center, normal, {0, 0, 1}, axial,
                                               1}
                             : EllipseGeometry{center, normal, radial, 1,
                                               axial};
          };
          const std::array<GeometryPayload, 2> ends{cut(from),
                                                    cut(from + sweep)};
          // The parameters run around the tube from the radial to the axial
          // direction. The region is left of its loops.
          const Vector3 origin{2, -1, 5};
          const double wedge = kPi * axial * 3 * sweep;
          double expected = 6 * wedge;
          for (unsigned i = 0; i < 2; ++i) {
            const auto& e = std::get<EllipseGeometry>(ends[i]);
            const double height = (e.center.x - origin.x) * e.normal.x +
                                  (e.center.y - origin.y) * e.normal.y;
            expected -= 2 * kPi * axial * height * (i ? -1 : 1);
          }
          std::vector<std::vector<internal::PlanarCurve>> loops{
              {{&ends[0], 2 * kPi, 0}}, {{&ends[1], 0, 2 * kPi}}};
          uint64_t checks = 10000000;
          const auto region = internal::ValidateAnalyticRegion(
              loops, ring.torus, true, origin, 1e-7, checks, &ring);
          ASSERT_TRUE(region.ok()) << region.error().message;
          EXPECT_FALSE(region.value().outer_loop);
          const auto volume = region.value().patch.volume6;
          EXPECT_LE(volume.low, expected);
          EXPECT_GE(volume.high, expected);
          EXPECT_LT(volume.high - volume.low, offset > 0 ? 30 : 1);
          // Reversed loops bound the rest of the ring.
          for (auto& loop : loops) std::swap(loop[0].start, loop[0].end);
          checks = 10000000;
          const auto rest = internal::ValidateAnalyticRegion(
              loops, ring.torus, true, origin, 1e-7, checks, &ring);
          ASSERT_TRUE(rest.ok()) << rest.error().message;
          const double whole = 12 * kPi * kPi * axial * 3;
          EXPECT_LE(rest.value().patch.volume6.low, whole - expected);
          EXPECT_GE(rest.value().patch.volume6.high, whole - expected);
          // An inward face with these loops is the first region again.
          checks = 10000000;
          const auto inward = internal::ValidateAnalyticRegion(
              loops, ring.torus, false, origin, 1e-7, checks, &ring);
          ASSERT_TRUE(inward.ok()) << inward.error().message;
          EXPECT_LE(inward.value().patch.volume6.low, expected);
          EXPECT_GE(inward.value().patch.volume6.high, expected);
          std::swap(loops[0][0].start, loops[0][0].end);
          checks = 10000000;
          EXPECT_FALSE(internal::ValidateAnalyticRegion(loops, ring.torus, true,
                                                        origin, 1e-7, checks,
                                                        &ring)
                           .ok());
          // A ring of another height does not contain the loops.
          std::swap(loops[0][0].start, loops[0][0].end);
          ring.axial_radius *= 1.001;
          checks = 10000000;
          EXPECT_FALSE(internal::ValidateAnalyticRegion(loops, ring.torus, true,
                                                        origin, 1e-7, checks,
                                                        &ring)
                           .ok());
        }
}
TEST(AnalyticRegion, IntegratesASphereOctantAwayFromThePoles) {
  const double third = 1 / std::sqrt(3.), half = 1 / std::sqrt(2.);
  const std::array<Vector3, 4> corner{
      {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0}}};
  std::vector<GeometryPayload> arcs;
  for (unsigned i = 0; i < 3; ++i)
    arcs.push_back(CircleGeometry{{1, 2, 3}, corner[(i + 2) % 3], corner[i], 2});
  std::vector<std::vector<internal::PlanarCurve>> loops(1);
  for (const auto& arc : arcs)
    loops[0].push_back({&arc, 0, std::numbers::pi / 2});
  uint64_t checks = 10000000;
  // The pole of this frame is a corner of the face.
  EXPECT_FALSE(internal::ValidateAnalyticRegion(
                   loops, SphereGeometry{{1, 2, 3}, 2, {0, 0, 1}, {1, 0, 0}},
                   true, {}, 1e-7, checks)
                   .ok());
  const SphereGeometry sphere{
      {1, 2, 3}, 2, {half, -half, 0}, {third, third, third}};
  checks = 10000000;
  const auto region = internal::ValidateAnalyticRegion(loops, sphere, true, {},
                                                       1e-7, checks);
  ASSERT_TRUE(region.ok()) << region.error().message;
  EXPECT_EQ(region.value().outer_loop, 0u);
  // Twice the flux of the position vector: radius times area plus the center
  // times the integral of the normal, which is pi for each axis.
  const double expected =
      2 * (2 * 2 * std::numbers::pi + (1 + 2 + 3) * std::numbers::pi);
  EXPECT_LE(region.value().patch.volume6.low, expected);
  EXPECT_GE(region.value().patch.volume6.high, expected);
  checks = 10000000;
  // The other side of the same loop needs an axis through the octant.
  checks = 10000000;
  EXPECT_FALSE(internal::ValidateAnalyticRegion(loops, sphere, false, {}, 1e-7,
                                                checks)
                   .ok());
  // Either side is a cap around one pole. The whole flux of the sphere is three
  // times its volume. The normal of the surface counts in both cases.
  for (const double direction : {1., -1.})
    for (const bool natural : {false, true}) {
      const double k = direction * third;
      const SphereGeometry turned{{1, 2, 3}, 2, {k, k, k}, {half, -half, 0}};
      checks = 10000000;
      const auto cap = internal::ValidateAnalyticRegion(loops, turned, natural,
                                                        {}, 1e-7, checks);
      ASSERT_TRUE(cap.ok()) << cap.error().message;
      EXPECT_FALSE(cap.value().outer_loop);
      const double flux =
          natural ? expected : 2 * 4 * std::numbers::pi * 8 - expected;
      EXPECT_LE(cap.value().patch.volume6.low, flux);
      EXPECT_GE(cap.value().patch.volume6.high, flux);
    }
  // The whole sphere without this octant and the opposite one.
  std::vector<GeometryPayload> opposite;
  for (unsigned i = 0; i < 3; ++i)
    opposite.push_back(
        CircleGeometry{{1, 2, 3},
                       corner[(i + 2) % 3],
                       {-corner[i].x, -corner[i].y, -corner[i].z},
                       2});
  loops.emplace_back();
  for (const auto& arc : opposite)
    loops[1].push_back({&arc, 0, std::numbers::pi / 2});
  std::swap(loops[0][0], loops[0][2]);
  for (auto& curve : loops[0]) std::swap(curve.start, curve.end);
  checks = 10000000;
  const auto whole =
      internal::ValidateAnalyticRegion(loops, sphere, true, {}, 1e-7, checks);
  ASSERT_TRUE(whole.ok()) << whole.error().message;
  // The octants have the fluxes 4 pi + 6 pi and 4 pi - 6 pi.
  const double flux = 2 * (32 - 8) * std::numbers::pi;
  EXPECT_LE(whole.value().patch.volume6.low, flux);
  EXPECT_GE(whole.value().patch.volume6.high, flux);
}
TEST(AnalyticRegion, IntegratesConesUpToTheirApex) {
  // The apex of z = r - 1 or z = 1 - r, cut by the plane z = x / 4 + 1 / 2 or
  // its reflection. The cut is an ellipse, given by its four quarters.
  const double half = std::sqrt(.5);
  for (const bool narrowing : {false, true})
    for (const bool natural : {false, true}) {
      const double side = narrowing ? -1 : 1;
      const ConeGeometry cone{{0, 0, 0},   {0, 0, 1}, 1,
                              side * half, half,      {1, 0, 0}};
      // r = 3 / 2 + x / 4 from the axis of the cone: a focus of the ellipse.
      const double e = .25, p = 1.5, major = p / (1 - e * e),
                   minor = p / std::sqrt(1 - e * e), middle = major * e;
      const Vector3 center{middle, 0, side * (middle / 4 + .5)};
      const double tilt = std::hypot(1., .25);
      const EllipseGeometry cut{center,
                                {-side * .25 / tilt, 0, 1 / tilt},
                                {1 / tilt, 0, side * .25 / tilt},
                                major * tilt,
                                minor};
      const GeometryPayload geometry{cut};
      const bool forward = natural == narrowing;
      std::vector<std::vector<internal::PlanarCurve>> loops(1);
      for (unsigned i = 0; i < 4; ++i) {
        const double a = i * std::numbers::pi / 2,
                     b = (i + 1) * std::numbers::pi / 2;
        loops[0].push_back(
            forward ? internal::PlanarCurve{&geometry, a, b}
                    : internal::PlanarCurve{&geometry, 2 * std::numbers::pi - a,
                                            2 * std::numbers::pi - b});
      }
      // From the apex, only the plane of the cut has a flux: three times the
      // volume of the cone. The distance of the apex along Z is 3 / 2 at the
      // axis, and the cut covers the area of the ellipse seen along Z.
      const Vector3 apex{0, 0, -side};
      uint64_t checks = 10000000;
      const auto at_apex = internal::ValidateAnalyticRegion(
          loops, cone, natural, apex, 1e-7, checks, nullptr, true);
      ASSERT_TRUE(at_apex.ok()) << at_apex.error().message;
      EXPECT_LE(at_apex.value().patch.volume6.low, 1e-12);
      EXPECT_GE(at_apex.value().patch.volume6.high, -1e-12);
      // Moving the origin by h along the axis changes the flux by h times the
      // projected area, with the sign of the normal along Z.
      const double h = 2, area = std::numbers::pi * major * minor;
      const Vector3 origin{0, 0, apex.z + h};
      checks = 10000000;
      const auto region = internal::ValidateAnalyticRegion(
          loops, cone, natural, origin, 1e-7, checks, nullptr, true);
      ASSERT_TRUE(region.ok()) << region.error().message;
      const double expected = 2 * side * h * area;
      EXPECT_LE(region.value().patch.volume6.low, expected);
      EXPECT_GE(region.value().patch.volume6.high, expected);
      EXPECT_LT(
          region.value().patch.volume6.high - region.value().patch.volume6.low,
          .1);
      // The other direction leaves the outer part, which has no end.
      checks = 10000000;
      EXPECT_FALSE(internal::ValidateAnalyticRegion(loops, cone, !natural,
                                                    origin, 1e-7, checks,
                                                    nullptr, true)
                       .ok());
      // One loop is not enough without the apex.
      checks = 10000000;
      EXPECT_FALSE(internal::ValidateAnalyticRegion(loops, cone, natural,
                                                    origin, 1e-7, checks)
                       .ok());
    }
}
// Two circles around a cylinder with radius 2, and a window between them whose
// round end is at this height above the first circle, with the same tangent.
struct TouchingWindow {
  std::vector<GeometryPayload> geometry;
  std::vector<std::vector<internal::PlanarCurve>> loops;
};
// A cubic curve through these angles and heights on the cylinder.
NurbsCurveGeometry OnMantle(const std::vector<std::array<double, 2>>& points) {
  NurbsCurveGeometry out;
  const auto spans = static_cast<uint32_t>(points.size() - 1);
  out.axis.degree = 3;
  out.axis.control_count = 3 * spans + 1;
  out.controls.dimension = 3;
  const auto at = [&](std::size_t i) {
    const auto [u, v] = points[i];
    return Vector3{2 * std::cos(u), 2 * std::sin(u), v};
  };
  const auto slope = [&](std::size_t i) {
    const std::size_t a = i ? i - 1 : 0,
                      c = std::min<std::size_t>(i + 1, spans);
    const double n = static_cast<double>(c - a),
                 du = (points[c][0] - points[a][0]) / n,
                 dv = (points[c][1] - points[a][1]) / n, u = points[i][0];
    return Vector3{-2 * std::sin(u) * du, 2 * std::cos(u) * du, dv};
  };
  const auto add = [&](Vector3 p) {
    out.controls.values.insert(out.controls.values.end(), {p.x, p.y, p.z});
  };
  add(at(0));
  for (std::size_t i = 0; i < spans; ++i) {
    const auto p = at(i), q = at(i + 1), a = slope(i), c = slope(i + 1);
    add({p.x + a.x / 3, p.y + a.y / 3, p.z + a.z / 3});
    add({q.x - c.x / 3, q.y - c.y / 3, q.z - c.z / 3});
    add(q);
  }
  for (uint32_t i = 0; i <= spans; ++i) {
    out.axis.knots.push_back(i);
    out.axis.multiplicities.push_back(i == 0 || i == spans ? 4 : 3);
  }
  return out;
}
TouchingWindow WindowAtACircle(double shift) {
  constexpr unsigned kPoints = 400;
  constexpr double kPi = std::numbers::pi, kRadius = .4;
  std::vector<std::array<double, 2>> window;
  // Clockwise, as a hole; it starts at the circle.
  for (unsigned i = 0; i <= kPoints; ++i) {
    const double t = -kPi / 2 - 2 * kPi * i / kPoints;
    window.push_back(
        {kRadius * std::cos(t), kRadius * (1 + std::sin(t)) + shift});
  }
  const auto whole = 2 * kPi;
  TouchingWindow out;
  out.geometry = {CircleGeometry{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 2},
                  CircleGeometry{{0, 0, 3}, {0, 0, 1}, {1, 0, 0}, 2},
                  OnMantle({window.begin(), window.begin() + kPoints / 2 + 1}),
                  OnMantle({window.begin() + kPoints / 2, window.end()})};
  const double half = kPoints / 2;
  out.loops = {{{&out.geometry[0], 0, whole}},
               {{&out.geometry[2], 0, half}, {&out.geometry[3], 0, half}},
               {{&out.geometry[1], whole, 0}}};
  return out;
}
TEST(AnalyticRegion, AcceptsLoopsThatTouchACircleWithTheirTangent) {
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 2, {1, 0, 0}};
  const std::vector<std::pair<std::size_t, std::size_t>> touching{{0, 1}};
  const auto validate = [&](double shift, bool natural, bool touches = true) {
    const auto source = WindowAtACircle(shift);
    uint64_t checks = 100000000;
    return internal::ValidateAnalyticRegion(
        source.loops, cylinder, natural, {}, 1e-6, checks, nullptr, 0, 1,
        touches ? std::span(touching)
                : std::span<const std::pair<std::size_t, std::size_t>>{});
  };
  const auto region = validate(0, true);
  ASSERT_TRUE(region.ok()) << region.error().message;
  EXPECT_FALSE(region.value().outer_loop);
  // The window is an ellipse in the plane of the angle and the height.
  const double area =
      2 * (2 * std::numbers::pi * 3 - std::numbers::pi * .4 * .4);
  const auto& volume = region.value().patch.volume6;
  EXPECT_LE(volume.low, 2 * 2 * area + 1e-3);
  EXPECT_GE(volume.high, 2 * 2 * area - 1e-3);
  EXPECT_LT(volume.high - volume.low, .5);
  // The loops have the wrong direction for this normal.
  EXPECT_FALSE(validate(0, false).ok());
  // Without the common vertex, they are too close to each other.
  EXPECT_FALSE(validate(0, true, false).ok());
  // The window crosses the circle.
  EXPECT_FALSE(validate(-1e-3, true).ok());
}
// A strip that runs around the cylinder of radius 2 like a thread.
struct ThreadStrip {
  std::vector<GeometryPayload> geometry;
  std::vector<std::vector<internal::PlanarCurve>> loops;
};
ThreadStrip Thread(double turns, double pitch, double width) {
  constexpr unsigned kPointsPerTurn = 200;
  const auto count = static_cast<unsigned>(turns * kPointsPerTurn);
  const double sweep = turns * 2 * std::numbers::pi, rise = turns * pitch;
  std::vector<std::array<double, 2>> lower, upper;
  for (unsigned i = 0; i <= count; ++i) {
    const double t = static_cast<double>(i) / count;
    lower.push_back({t * sweep, t * rise});
    upper.push_back({t * sweep, t * rise + width});
  }
  ThreadStrip out;
  out.geometry = {
      OnMantle(lower),
      LineGeometry{{2 * std::cos(sweep), 2 * std::sin(sweep), rise}, {0, 0, 1}},
      OnMantle(upper), LineGeometry{{2, 0, 0}, {0, 0, 1}}};
  const double end = count;
  out.loops = {{{&out.geometry[0], 0, end},
                {&out.geometry[1], 0, width},
                {&out.geometry[2], end, 0},
                {&out.geometry[3], width, 0}}};
  return out;
}
TEST(AnalyticRegion, BoundsThreadsOfSeveralTurns) {
  const CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 2, {1, 0, 0}};
  constexpr double kPitch = .5;
  for (const double turns : {1.5, 2.5, 4.25}) {
    SCOPED_TRACE(turns);
    constexpr double kWidth = .3;
    const auto strip = Thread(turns, kPitch, kWidth);
    // Twice the flux of the position vector: the radius times the area.
    const double expected = 2 * 2 * (2 * turns * 2 * std::numbers::pi * kWidth);
    uint64_t checks = 100000000;
    const auto region = internal::ValidateAnalyticRegion(
        strip.loops, cylinder, true, {}, 1e-6, checks);
    ASSERT_TRUE(region.ok()) << region.error().message;
    EXPECT_EQ(region.value().outer_loop, 0u);
    EXPECT_LE(region.value().patch.volume6.low, expected + 1e-3);
    EXPECT_GE(region.value().patch.volume6.high, expected - 1e-3);
    checks = 100000000;
    const auto patch = internal::ValidateAnalyticPatch(strip.loops[0], cylinder,
                                                       true, {}, 1e-6, checks);
    ASSERT_TRUE(patch.ok()) << patch.error().message;
    EXPECT_LE(patch.value().volume6.low, expected + 1e-3);
    EXPECT_GE(patch.value().volume6.high, expected - 1e-3);
    // The strip is wider than its pitch and covers itself.
    const auto wide = Thread(turns, kPitch, kPitch + .1);
    checks = 100000000;
    EXPECT_FALSE(internal::ValidateAnalyticRegion(wide.loops, cylinder, true,
                                                  {}, 1e-6, checks)
                     .ok());
    checks = 100000000;
    EXPECT_FALSE(internal::ValidateAnalyticPatch(wide.loops[0], cylinder, true,
                                                 {}, 1e-6, checks)
                     .ok());
  }
}
}  // namespace
}  // namespace openswstep
