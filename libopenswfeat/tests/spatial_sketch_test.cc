// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/sketch.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using Type = SketchRelationType;

// The points 1 and 2 are on a circle around point 0 in the plane x = 1. Point 3
// is on its axis.
SketchWriter Start() {
  SketchWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("mo3DProfileFeature_c", 30, "3DSketch1");
  in.Count(5);
  in.Point(1, 1, 0, {}, 1);
  in.Point(1, 3, 0, {}, 1);
  in.Point(1, 1, 0, {}, 3);
  in.Point(3, 1, 0, {}, 1);
  in.Point(7, 8, 1, {}, 9);
  return in;
}

// Nothing if the sketch cannot be read.
std::optional<Sketch> Read(SketchWriter in) {
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || stream->features.size() != 2) {
    ADD_FAILURE() << "The stream must have a folder and a sketch";
    return {};
  }
  EXPECT_EQ(stream->unreadable_sketches, stream->features[1].sketch ? 0 : 1);
  return stream->features[1].sketch;
}

TEST(SpatialSketchTest, ReadsCurvesAndPoints) {
  auto in = Start();
  in.Count(1);
  in.Line(1, 3);
  in.Count(2);
  in.Arc({.start = 1, .end = 2, .center = 0, .axis = 3});
  in.Arc({.start = 1, .end = 1, .center = 0, .axis = 3});
  in.Count(1);
  in.Spline({.order = 2,
             .points = {0, 4},
             .knots = {0, 0, 1, 1},
             .poles = {{1, 1, 1}, {7, 8, 9}},
             .dimension = 3});
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->kind, SketchKind::kSpatial);
  EXPECT_EQ(sketch->points, (std::vector<SketchPoint>{{7, 8, 9}}));
  const Direction normal{1, 0, 0};
  EXPECT_EQ(
      sketch->curves,
      (std::vector<SketchCurve>{
          {SketchLine{{1, 3, 1}, {3, 1, 1}}, false},
          {SketchArc{{1, 1, 1}, {1, 3, 1}, {1, 1, 3}, false, normal}, false},
          {SketchCircle{{1, 1, 1}, 2, normal}, false},
          {SketchSpline{1,
                        {0, 0, 1, 1},
                        {{{1, 1, 1}}, {{7, 8, 9}}},
                        {{1, 1, 1}, {7, 8, 9}}},
           false},
      }));
}

TEST(SpatialSketchTest, HasTheCoordinatesOfThePart) {
  const auto sketch = Read(Start());
  ASSERT_TRUE(sketch && sketch->placement);
  const auto point = ToPart(*sketch->placement, {7, 8, 9});
  EXPECT_EQ(point.x, 7);
  EXPECT_EQ(point.y, 8);
  EXPECT_EQ(point.z, 9);
}

TEST(SpatialSketchTest, ReadsDimensionsWithPlane) {
  auto in = Start();
  in.Count(1);
  in.Line(1, 3);
  in.Dimension(2, "D1", 2, {1, {{"sgPointHandle", 0}, {"sgPointHandle", 1}}});
  in.Dimension(
      0, "D2", 3,
      {.type = 1, .references = {{"sgLineHandle", 0}}, .has_plane = true});
  in.Relation(1, {50, {{"sgLineHandle", 0}}});
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch && sketch->constraints);
  const auto& [dimensions, relations, unreadable] = *sketch->constraints;
  ASSERT_EQ(dimensions.size(), 2);
  EXPECT_EQ(dimensions[0].references,
            (std::vector<SketchReference>{SketchPoint{1, 1, 1},
                                          SketchPoint{1, 3, 1}}));
  EXPECT_EQ(dimensions[1].references,
            (std::vector<SketchReference>{CurveReference{0}}));
  EXPECT_EQ(
      relations,
      (std::vector<SketchRelation>{{Type::kAlongZ, {CurveReference{0}}}}));
  EXPECT_TRUE(unreadable.empty());
}

TEST(SpatialSketchTest, ArcsMustFitTheirAxis) {
  const auto read = [](const StoredArc& arc) {
    auto in = Start();
    in.Count(1);
    in.Arc(arc);
    return Read(std::move(in));
  };
  EXPECT_TRUE(read({.start = 1, .end = 2, .center = 0, .axis = 3}));
  EXPECT_FALSE(read({.start = 1, .end = 2, .center = 0, .axis = 4}));
  EXPECT_FALSE(read({.start = 1, .end = 2, .center = 0, .axis = 0}));
  EXPECT_FALSE(read({.start = 1, .end = 2, .center = 0, .axis = 9}));
  EXPECT_FALSE(read({.start = 1, .end = 2, .center = 0}));
  const auto ellipse =
      read({.start = 1, .end = 2, .center = 0, .axis_ends = {{1, 2}}});
  ASSERT_TRUE(ellipse);
  EXPECT_EQ(ellipse->curves,
            (std::vector<SketchCurve>{{UnreadCurve::kOther, false}}));
}

TEST(SpatialSketchTest, DimensionOfSplineMustFit) {
  auto in = Start();
  in.Count(1);
  in.Spline({.order = 2,
             .points = {0, 4},
             .knots = {0, 0, 1, 1},
             .poles = {{1, 1, 1}, {7, 8, 9}},
             .dimension = 2});
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->curves,
            (std::vector<SketchCurve>{{UnreadCurve::kSpline, false}}));
}

}  // namespace
}  // namespace openswfeat
