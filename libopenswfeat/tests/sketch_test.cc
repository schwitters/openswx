// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/sketch.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <optional>
#include <string>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr const char* kSketchClass = "moProfileFeature_c";
constexpr std::array<double, 9> kTopRotation{1, 0, 0, 0, 0, 1, 0, -1, 0};

SketchWriter Start(HeadForm form = HeadForm::kNew) {
  SketchWriter in;
  in.form = form;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature(kSketchClass, 30, "Sketch1");
  return in;
}

// Reads a stream with a single sketch.
std::optional<Sketch> Read(SketchWriter in) {
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || stream->features.size() != 2) {
    ADD_FAILURE() << "The stream must have a folder and a sketch";
    return {};
  }
  EXPECT_EQ(stream->sketches_without_geometry, 0);
  EXPECT_EQ(stream->unreadable_sketches, stream->features[1].sketch ? 0 : 1);
  return stream->features[1].sketch;
}

// Four points of which the first is the centre of the others.
void AppendPoints(SketchWriter& in) {
  in.Count(4);
  in.Point(1, 1);
  in.Point(3, 1);
  in.Point(1, 3);
  in.Point(5, 6, 1);
}

class SketchFormTest : public testing::TestWithParam<HeadForm> {};

TEST_P(SketchFormTest, ReadsLinesArcsAndPoints) {
  auto in = Start(GetParam());
  AppendPoints(in);
  in.Count(2);
  in.Line(0, 1);
  in.Line(1, 3, {.is_construction = true});
  in.Count(3);
  in.Arc({.start = 1, .end = 2, .center = 0});
  in.Arc({.start = 2, .end = 1, .center = 0, .is_clockwise = true});
  in.Arc({.start = 1, .end = 1, .center = 0});
  in.Placement(3, {}, {0, 0, 0});
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  const SketchPoint center{1, 1}, right{3, 1}, top{1, 3}, placed{5, 6};
  EXPECT_EQ(sketch->curves, (std::vector<SketchCurve>{
                                {SketchLine{center, right}, false},
                                {SketchLine{right, placed}, true},
                                {SketchArc{center, right, top, false}, false},
                                {SketchArc{center, top, right, true}, false},
                                {SketchCircle{center, 2}, false},
                            }));
  EXPECT_EQ(sketch->points, std::vector{placed});
  EXPECT_EQ(sketch->placement,
            (SketchPlacement{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}));
}
INSTANTIATE_TEST_SUITE_P(Forms, SketchFormTest,
                         testing::Values(HeadForm::kNew, HeadForm::kOld,
                                         HeadForm::kOldest));

TEST(SketchTest, ReadsEllipses) {
  auto in = Start();
  AppendPoints(in);
  in.Count(2);
  in.Arc({.start = 1, .end = 1, .center = 0, .axis_ends = {{1, 2}}});
  in.Arc({.start = 1, .end = 2, .center = 0, .axis_ends = {{1, 2}}});
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  const SketchPoint center{1, 1}, right{3, 1}, top{1, 3};
  ASSERT_EQ(sketch->curves.size(), 2);
  EXPECT_EQ(
      sketch->curves[0].geometry,
      (decltype(SketchCurve::geometry){SketchEllipse{center, right, top, {}}}));
  EXPECT_EQ(sketch->curves[1].geometry,
            (decltype(SketchCurve::geometry){SketchEllipse{
                center, right, top, SketchArc{center, right, top, false}}}));
}

TEST(SketchTest, ListsCurvesThatItDoesNotRead) {
  auto in = Start();
  AppendPoints(in);
  in.Count(5);
  in.Other(2, {});
  in.Other(0x40, {});
  in.Other(0, {2, 0, 5, 0, 0xfe, 0xff, 0xff, 0xff, 0xfe, 0xff, 0xff, 0xff});
  in.Other(9, {});
  in.Other(1, {0xff, 0xff, 1, 0});  // without a centre
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->curves, (std::vector<SketchCurve>{
                                {UnreadCurve::kSpline, false},
                                {UnreadCurve::kSpline, false},
                                {UnreadCurve::kParabola, false},
                                {UnreadCurve::kOther, false},
                                {UnreadCurve::kOther, false},
                            }));
}

TEST(SketchTest, LeavesOutDeletedAndExternalEntries) {
  auto in = Start();
  in.Count(4);
  in.Point(0, 0, 1, {.is_external = true});
  in.Point(1, 0);
  in.Point(2, 0, 1, {.is_deleted = true});
  in.Point(3, 0);
  in.Count(4);
  in.Line(1, 3, {.is_external = true});
  in.Line(1, 3);
  in.Line(9, 9, {.is_deleted = true});
  in.Line(0, 1);
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_TRUE(sketch->points.empty());
  EXPECT_EQ(sketch->curves, (std::vector<SketchCurve>{
                                {SketchLine{{1, 0}, {3, 0}}, false},
                                {SketchLine{{0, 0}, {1, 0}}, false},
                            }));
}

TEST(SketchTest, StopsAtAnotherSketch) {
  auto in = Start();
  AppendPoints(in);
  in.Count(1);
  in.Line(0, 1);
  in.Slot();
  in.Count(1);
  in.Line(1, 2);
  AppendPoints(in);
  in.Count(1);
  in.Line(2, 3);
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->curves.size(), 2);
  EXPECT_EQ(sketch->points.size(), 1);
}

TEST(SketchTest, IgnoresRoundingErrorsOfTheHeight) {
  auto in = Start();
  in.Count(1);
  in.Point(1, 2, 1, {}, 1e-17);
  EXPECT_TRUE(Read(std::move(in)));
}

TEST(SketchTest, ReadsRotatedPlacement) {
  auto in = Start();
  AppendPoints(in);
  // Of another object
  in.Placement(0, kTopRotation, {7, 8, 9}, false);
  in.Placement(2, kTopRotation, {0, 0, -5});
  in.Placement(0, kTopRotation, {7, 8, 9}, false);
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  ASSERT_TRUE(sketch->placement);
  EXPECT_EQ(*sketch->placement,
            (SketchPlacement{{0, 5, 0}, {1, 0, 0}, {0, 0, -1}}));
  EXPECT_EQ(ToPart(*sketch->placement, {2, 3}), (Point{2, 5, -3}));
}

TEST(SketchTest, UncertainPlacementIsAbsent) {
  auto rotation = kTopRotation;
  rotation[0] = 2;
  for (const bool is_marked : {false, true}) {
    auto in = Start();
    AppendPoints(in);
    in.Placement(2, rotation, {0, 0, 0}, is_marked);
    const auto sketch = Read(std::move(in));
    ASSERT_TRUE(sketch);
    EXPECT_FALSE(sketch->placement);
  }
}

TEST(SketchTest, SearchesBehindGroupsOfDimensions) {
  auto in = Start();
  in.Feature("moAlignGroup_c", 31, "Group");
  AppendPoints(in);
  in.Feature("moExtrusion_c", 40, "Boss");
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 4);
  EXPECT_FALSE(stream->features[0].sketch);
  EXPECT_TRUE(stream->features[1].sketch);
  EXPECT_FALSE(stream->features[2].sketch);
  EXPECT_FALSE(stream->features[3].sketch);
}

TEST(SketchTest, CountsSketchesWithoutGeometry) {
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  AppendPoints(in);  // does not belong to a sketch
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_FALSE(stream->features[1].sketch);
  EXPECT_EQ(stream->sketches_without_geometry, 1);
  EXPECT_EQ(stream->unreadable_sketches, 0);
}

TEST(SketchTest, SketchesThatAreStoredTwiceMustAgree) {
  for (const double x : {1.0, 2.0}) {
    SketchWriter in;
    in.Feature("moSensorFolder_c", 22, "Sensors");
    for (const double value : {1.0, x}) {
      in.Feature(kSketchClass, 30, "Sketch1");
      in.Count(1);
      in.Point(value, 0, 1);
    }
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    ASSERT_EQ(stream->features.size(), 2);
    EXPECT_EQ(stream->features[1].sketch.has_value(), x == 1);
    EXPECT_EQ(stream->unreadable_sketches, x == 1 ? 0 : 1);
  }
}

TEST(SketchTest, ContradictionsAreUnreadable) {
  const auto with_points = [](auto append) {
    auto in = Start();
    AppendPoints(in);
    in.Count(1);
    append(in);
    return Read(std::move(in));
  };
  EXPECT_TRUE(with_points([](auto& in) { in.Line(0, 3); }));
  EXPECT_FALSE(with_points([](auto& in) { in.Line(0, 4); }));
  // The ends of an arc must have the same distance to the centre.
  EXPECT_FALSE(with_points(
      [](auto& in) { in.Arc({.start = 1, .end = 3, .center = 0}); }));
  EXPECT_FALSE(with_points(
      [](auto& in) { in.Arc({.start = 1, .end = 2, .center = 8}); }));
  EXPECT_FALSE(with_points([](auto& in) {
    in.Arc({.start = 1, .end = 2, .center = 0, .axis_ends = {{1, 9}}});
  }));
  EXPECT_FALSE(with_points([](auto& in) {
    in.Count(5);  // more than there are
    in.Line(0, 1);
  }));

  auto height = Start();
  height.Count(1);
  height.Point(1, 2, 0, {}, 0.5);
  EXPECT_FALSE(Read(std::move(height)));
  auto far = Start();
  far.Count(1);
  far.Point(1e9, 2);
  EXPECT_FALSE(Read(std::move(far)));
  auto too_many = Start();
  too_many.Count(3);
  too_many.Point(1, 2);
  EXPECT_FALSE(Read(std::move(too_many)));
  auto mixed = Start();
  mixed.Count(2);
  mixed.Point(1, 2);
  mixed.Line(0, 0);
  EXPECT_FALSE(Read(std::move(mixed)));
}

// No part of a sketch may be read behind the end of the data.
TEST(SketchTest, CutStreams) {
  auto in = Start();
  AppendPoints(in);
  in.Count(1);
  in.Arc({.start = 1, .end = 2, .center = 0, .axis_ends = {{1, 2}}});
  in.Placement(2, kTopRotation, {0, 0, -5});
  for (std::size_t size = 0; size < in.out.size(); ++size) {
    const Bytes cut(in.out.begin(),
                    in.out.begin() + static_cast<std::ptrdiff_t>(size));
    const auto stream = internal::ReadFeatureStream(cut);
    if (stream) EXPECT_LE(stream->features.size(), 2);
  }
}

TEST(SketchTest, UnreadCurvesHaveNames) {
  EXPECT_EQ(std::string(ToString(UnreadCurve::kOther)), "other");
  EXPECT_EQ(std::string(ToString(UnreadCurve::kParabola)), "parabola");
  EXPECT_EQ(std::string(ToString(UnreadCurve::kSpline)), "spline");
  EXPECT_EQ(std::string(ToString(static_cast<UnreadCurve>(99))), "invalid");
}

}  // namespace
}  // namespace openswfeat
