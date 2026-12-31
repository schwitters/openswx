// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/offset_surface.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>
#include <vector>

#include "../../libopenparasolid/tests/model_test_helpers.h"
#include "openparasolid/evaluate.h"

namespace openswstep {
namespace {
using namespace openparasolid;
using namespace openparasolid::test;
constexpr double kTolerance = 1e-5, kWidth = .02;
constexpr NodeId kOffset{20};

ModelField Sense(char sense = '+') {
  return ByteValue("sense", sense, FieldType::kCharacter);
}
void AddOffset(ModelFixture& f, uint32_t id, uint32_t basis, double distance) {
  f.Add(60, id,
        {Pointer("surface", basis, 1006), Numbers("offset", {distance}),
         Sense()});
}
// Surface 10 has a quadratic profile along U, whose curvature jumps at the
// inner knot, and is straight along V. Surface 20 is its offset.
ModelFixture Fixture(double distance, bool closed = false) {
  ModelFixture f;
  f.Add(124, 10, {Pointer("nurbs", 11, 126), Sense()});
  f.Add(126, 11,
        {Integer("u_degree", 2, FieldType::kShort),
         Integer("v_degree", 1, FieldType::kShort),
         Integer("n_u_vertices", 4),
         Integer("n_v_vertices", 2),
         Integer("n_u_knots", 3),
         Integer("n_v_knots", 2),
         Logical("u_periodic", false),
         Logical("v_periodic", false),
         Logical("u_closed", closed),
         Logical("v_closed", false),
         ByteValue("u_knot_type", 2),
         ByteValue("v_knot_type", 2),
         ByteValue("surface_form", 1),
         Logical("rational", false),
         Integer("vertex_dim", 3, FieldType::kShort),
         Pointer("bspline_vertices", 12, 45),
         Pointer("u_knots", 13, 128),
         Pointer("v_knots", 14, 128),
         Pointer("u_knot_mult", 15, 127),
         Pointer("v_knot_mult", 16, 127)});
  std::vector<ScalarValue> controls;
  for (const auto& [x, z] : {std::array{0., 0.}, std::array{.01, 0.},
                             std::array{.03, .004}, std::array{.04, .012}})
    for (const double y : {0., kWidth})
      for (const double value : {x, y, z}) controls.emplace_back(value);
  f.Add(45, 12, {Array("vertices", FieldType::kDouble, controls)});
  f.Add(128, 13, {Array("knots", FieldType::kDouble, {0., .5, 1.})});
  f.Add(128, 14, {Array("knots", FieldType::kDouble, {0., 1.})});
  f.Add(127, 15,
        {Array("multiplicities", FieldType::kShort,
               {int64_t{3}, int64_t{1}, int64_t{3}})});
  f.Add(127, 16,
        {Array("multiplicities", FieldType::kShort, {int64_t{2}, int64_t{2}})});
  AddOffset(f, kOffset.value, 10, distance);
  return f;
}
constexpr std::array<double, 4> kFace{.1, .9, .2, .8};
// A dense polygon along a rectangle in the parameters of the offset surface.
NurbsCurveGeometry Boundary(const Model& model, double lift = 0,
                            std::array<double, 4> face = kFace) {
  constexpr unsigned kParts = 100;
  const auto [u0, u1, v0, v1] = face;
  const std::array<std::array<double, 2>, 5> corners{
      {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}, {u0, v0}}};
  NurbsCurveGeometry out;
  out.axis.degree = 1;
  out.controls.dimension = 3;
  for (unsigned i = 0; i <= 4 * kParts; ++i) {
    const unsigned side = std::min(i / kParts, 3u);
    const double t = static_cast<double>(i - side * kParts) / kParts;
    const auto &a = corners[side], &c = corners[side + 1];
    const auto at = EvaluateSurface(model, kOffset, std::lerp(a[0], c[0], t),
                                    std::lerp(a[1], c[1], t));
    EXPECT_TRUE(at.ok());
    if (!at.ok()) return out;
    const auto& p = at.value().position;
    out.controls.values.insert(out.controls.values.end(),
                               {p.x, p.y, p.z + lift});
    out.axis.knots.push_back(i);
    out.axis.multiplicities.push_back(i % (4 * kParts) ? 1 : 2);
  }
  out.axis.control_count = 4 * kParts + 1;
  return out;
}
Result<NurbsSurfaceGeometry> Fit(const Model& model,
                                 const NurbsCurveGeometry& boundary,
                                 uint64_t checks = 1000000000) {
  const GeometryPayload payload{boundary};
  const std::vector<internal::PlanarCurve> curves{
      {&payload, boundary.axis.knots.front(), boundary.axis.knots.back()}};
  return internal::FitOffsetFace(model, kOffset, curves, kTolerance, checks);
}
// The largest distance from the offset at equal parameters.
double Deviation(const Model& model, const NurbsSurfaceGeometry& s) {
  constexpr unsigned kSamples = 60;
  double widest = 0;
  for (unsigned i = 0; i <= kSamples; ++i)
    for (unsigned j = 0; j <= kSamples; ++j) {
      const double u = std::lerp(s.u.knots.front(), s.u.knots.back(),
                                 static_cast<double>(i) / kSamples),
                   v = std::lerp(s.v.knots.front(), s.v.knots.back(),
                                 static_cast<double>(j) / kSamples);
      const auto a = EvaluateSurface(s, u, v),
                 c = EvaluateSurface(model, kOffset, u, v);
      EXPECT_TRUE(a.ok() && c.ok());
      if (!a.ok() || !c.ok()) return 1;
      const auto &p = a.value().position, &q = c.value().position;
      widest = std::max(widest, std::hypot(p.x - q.x, p.y - q.y, p.z - q.z));
    }
  return widest;
}
TEST(OffsetSurface, FollowsTheOffsetAcrossAJumpOfTheCurvature) {
  for (const double distance : {.002, -.003}) {
    const auto model = ModelBuilder::Build(Fixture(distance).report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    EXPECT_TRUE(internal::IsSplineOffset(model.value(), kOffset));
    const auto fitted = Fit(model.value(), Boundary(model.value()));
    ASSERT_TRUE(fitted.ok()) << distance << ": " << fitted.error().message;
    const auto& s = fitted.value();
    EXPECT_LE(Deviation(model.value(), s), kTolerance / 16);
    // The knot of the basis, and a small margin around the face.
    EXPECT_EQ(std::ranges::count(s.u.knots, .5), 1);
    for (const auto& [axis, low, high] :
         {std::tuple{&s.u, kFace[0], kFace[1]},
          std::tuple{&s.v, kFace[2], kFace[3]}}) {
      EXPECT_LT(axis->knots.front(), low);
      EXPECT_GT(axis->knots.front(), low - .05);
      EXPECT_GT(axis->knots.back(), high);
      EXPECT_LT(axis->knots.back(), high + .05);
    }
  }
}
TEST(OffsetSurface, EndsAtTheSidesOfTheBasis) {
  const auto model = ModelBuilder::Build(Fixture(.002).report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  const auto fitted =
      Fit(model.value(), Boundary(model.value(), 0, {0, 1, 0, .5}));
  ASSERT_TRUE(fitted.ok()) << fitted.error().message;
  EXPECT_NEAR(fitted.value().u.knots.front(), 0, 1e-9);
  EXPECT_NEAR(fitted.value().u.knots.back(), 1, 1e-9);
  EXPECT_NEAR(fitted.value().v.knots.front(), 0, 1e-9);
}
TEST(OffsetSurface, CoversCompletePeriods) {
  // Only the flag counts here.
  const auto model = ModelBuilder::Build(Fixture(.002, true).report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  const auto fitted = Fit(model.value(), Boundary(model.value()));
  ASSERT_TRUE(fitted.ok()) << fitted.error().message;
  EXPECT_EQ(fitted.value().u.knots.front(), 0);
  EXPECT_EQ(fitted.value().u.knots.back(), 1);
}
TEST(OffsetSurface, SeesThroughSeveralOffsets) {
  auto f = Fixture(.002);
  AddOffset(f, 21, 20, .001);
  f.Add(50, 30,
        {Numbers("origin", {0, 0, 0}, FieldType::kVector),
         Numbers("normal", {0, 0, 1}, FieldType::kVector),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector), Sense()});
  AddOffset(f, 31, 30, .001);
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  EXPECT_TRUE(internal::IsSplineOffset(model.value(), NodeId{21}));
  // The basis itself, a plane and its offset, and a missing node.
  for (const uint32_t other : {10u, 30u, 31u, 99u})
    EXPECT_FALSE(internal::IsSplineOffset(model.value(), NodeId{other}))
        << other;
}
TEST(OffsetSurface, RejectsOtherBoundariesAndSmallBudgets) {
  const auto model = ModelBuilder::Build(Fixture(.002).report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  // Beside the surface.
  EXPECT_FALSE(Fit(model.value(), Boundary(model.value(), 1e-3)).ok());
  uint64_t checks = 1000000000;
  EXPECT_FALSE(
      internal::FitOffsetFace(model.value(), kOffset, {}, kTolerance, checks)
          .ok());
  const std::vector<internal::PlanarCurve> missing{{nullptr, 0, 1}};
  EXPECT_FALSE(internal::FitOffsetFace(model.value(), kOffset, missing,
                                       kTolerance, checks)
                   .ok());
  const auto boundary = Boundary(model.value());
  // For the boundary, and for the surface behind it.
  for (const uint64_t budget : {1000u, 1650000u}) {
    const auto limited = Fit(model.value(), boundary, budget);
    ASSERT_FALSE(limited.ok()) << budget;
    EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  }
}
}  // namespace
}  // namespace openswstep
