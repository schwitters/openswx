// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/sketch.h"

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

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
                                         HeadForm::kOldest,
                                         HeadForm::kOldestWithOtherNumbers));

TEST(SketchTest, ReadsColouredEntries) {
  constexpr uint32_t kBlue = 0xff0000, kNoColour = 0x01000000;
  const auto read = [](uint32_t colour) {
    auto in = Start();
    in.Count(2);
    in.Point(1, 1, 0, {.colour = 0});
    in.Point(3, 1, 0, {.colour = 0});
    in.Count(1);
    in.Line(0, 1, {.colour = colour});
    return Read(std::move(in));
  };
  const auto sketch = read(kBlue);
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->curves,
            (std::vector<SketchCurve>{
                {SketchLine{SketchPoint{1, 1}, SketchPoint{3, 1}}, false}}));
  const auto other = read(kNoColour);
  ASSERT_TRUE(other);
  EXPECT_TRUE(other->curves.empty());
}

TEST_P(SketchFormTest, ReadsEntriesWithNames) {
  auto in = Start(GetParam());
  in.Count(2);
  in.Point(1, 1, 0, {.name = "Point of the axis"});
  in.Point(3, 1);
  in.Count(1);
  in.Line(0, 1, {.name = "Axis"});
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->curves,
            (std::vector<SketchCurve>{
                {SketchLine{SketchPoint{1, 1}, SketchPoint{3, 1}}, false}}));
}

TEST(SketchTest, ReadsShortCountOfPoints) {
  auto in = Start();
  in.ShortCount(2);
  in.Point(1, 1, 0, {.is_external = true});
  in.Point(3, 1);
  in.Count(1);
  in.Line(0, 1);
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->curves,
            (std::vector<SketchCurve>{
                {SketchLine{SketchPoint{1, 1}, SketchPoint{3, 1}}, false}}));
}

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
  in.Count(4);
  in.Other(2, {});
  in.Other(0x40, {});
  in.Other(9, {});
  in.Other(1, {0xff, 0xff, 1, 0});  // without a centre
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->curves, (std::vector<SketchCurve>{
                                {UnreadCurve::kSpline, false},
                                {UnreadCurve::kSpline, false},
                                {UnreadCurve::kOther, false},
                                {UnreadCurve::kSpline, false},
                            }));
}

TEST(SketchTest, LeavesOutEntriesThatAreNotShown) {
  auto in = Start();
  in.Count(4);
  in.Point(0, 0, 1, {.is_external = true});
  in.Point(1, 0);
  in.Point(2, 0, 1, {.is_deleted = true});
  in.Point(3, 0);
  in.Count(5);
  in.Line(1, 3, {.is_external = true});
  in.Line(1, 3);
  in.Line(9, 9, {.is_deleted = true});
  in.Line(1, 3, {.is_hidden = true});
  in.Line(0, 1);
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_TRUE(sketch->points.empty());
  EXPECT_EQ(sketch->curves, (std::vector<SketchCurve>{
                                {SketchLine{{1, 0}, {3, 0}}, false},
                                {SketchLine{{0, 0}, {1, 0}}, false},
                            }));
}

// The object of an external entry can bring its own sketch with it.
TEST(SketchTest, SkipsSketchesInsideOfEntries) {
  constexpr int kDepth = 3;
  for (int depth = 0; depth <= kDepth; ++depth) {
    auto in = Start();
    in.Count(3);
    in.Point(1, 0);
    for (int i = 0; i < depth; ++i) {
      in.Point(0, 0, 1, {.is_external = true});
      in.Count(3);
      in.Point(7, 7);
    }
    in.Point(0, 0, 1, {.is_external = true});
    for (int i = 0; i < depth; ++i) {
      in.Point(8, 8);
      in.Count(1);
      in.Line(0, 2);
    }
    in.Point(3, 0);
    in.Count(1);
    in.Line(0, 2);
    const auto sketch = Read(std::move(in));
    ASSERT_TRUE(sketch) << depth;
    EXPECT_EQ(sketch->curves,
              (std::vector<SketchCurve>{{SketchLine{{1, 0}, {3, 0}}, false}}))
        << depth;
  }
}

TEST(SketchTest, CutSketchesInsideOfEntriesAreUnreadable) {
  auto in = Start();
  in.Count(3);
  in.Point(0, 0, 1, {.is_external = true});
  in.Count(2);
  in.Point(7, 7);
  in.Point(8, 8);
  in.Point(3, 0);  // the third point is missing
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_FALSE(stream->features.at(1).sketch);
  EXPECT_EQ(stream->unreadable_sketches, 1);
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

TEST(SketchTest, PlacementOnAFaceInTheFrontPlaneIsEmpty) {
  auto in = Start();
  AppendPoints(in);
  in.EmptyPlacement();
  const auto sketch = Read(in);
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->placement,
            (SketchPlacement{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}));

  // Another one wins, in any order.
  in.Placement(2, kTopRotation, {0, 0, -5});
  in.EmptyPlacement();
  const auto other = Read(std::move(in));
  ASSERT_TRUE(other);
  EXPECT_EQ(other->placement,
            (SketchPlacement{{0, 5, 0}, {1, 0, 0}, {0, 0, -1}}));
}

TEST(SketchTest, ReadsPlacementWithAnUnknownNumber) {
  auto in = Start();
  AppendPoints(in);
  in.Placement(2, kTopRotation, {0, 0, -5}, true, 7);
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->placement,
            (SketchPlacement{{0, 5, 0}, {1, 0, 0}, {0, 0, -1}}));
}

// Such as the sketches inside of form tools.
TEST(SketchTest, ReadsPlacementWithoutAFeature) {
  constexpr uint32_t kNoFeature = 0xffffffff, kNoTime = 2'592'000;
  for (const uint32_t time : {kNoTime, kNoTime + 1}) {
    auto in = Start();
    AppendPoints(in);
    in.placed_on = {.feature = kNoFeature, .time = time};
    in.Placement(0, kTopRotation, {0, 0, -5});
    const auto sketch = Read(std::move(in));
    ASSERT_TRUE(sketch);
    ASSERT_EQ(sketch->placement.has_value(), time == kNoTime);
    if (sketch->placement)
      EXPECT_EQ(*sketch->placement,
                (SketchPlacement{{0, 5, 0}, {1, 0, 0}, {0, 0, -1}}));
  }
}

// Another feature is stored inside of the sketch, in front of its placement.
TEST(SketchTest, ReadsPlacementBehindAnotherFeature) {
  struct Case {
    std::array<double, 3> normal;
    double later_z;
    bool is_found;
  };
  for (const auto& [normal, later_z, is_found] :
       {Case{{0, 1, 0}, -5, true}, Case{{0, 1, 0}, -6, false},
        Case{{0, 2, 0}, -5, false}}) {
    auto in = Start();
    AppendPoints(in);
    in.Plane(normal, kTopRotation, {0, 0, -5});
    in.Feature("moExtrusion_c", 70, "Inside");
    in.Placement(0, kTopRotation, {0, 0, later_z});
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream && stream->features.at(1).sketch);
    const auto& placement = stream->features[1].sketch->placement;
    ASSERT_EQ(placement.has_value(), is_found) << normal[1] << later_z;
    if (is_found)
      EXPECT_EQ(*placement,
                (SketchPlacement{{0, 5, 0}, {1, 0, 0}, {0, 0, -1}}));
  }
}

TEST(SketchTest, PrefersThePlacementToThePlane) {
  auto in = Start();
  AppendPoints(in);
  in.Plane({0, 1, 0}, kTopRotation, {0, 0, -5});
  in.Placement(0, kTopRotation, {1, 0, -5});
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch && sketch->placement);
  EXPECT_EQ(sketch->placement->origin, (Point{-1, 5, 0}));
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

// What SolidWorks stores behind the name of a sketch up to its points.
SketchWriter BeforePoints(uint32_t tag = 0x8107) {
  constexpr std::size_t kFieldsSize = 139, kFieldsOfFeature = 54;
  auto in = Start();
  AppendZeros(in.out, kFieldsSize - kFieldsOfFeature);
  in.out.push_back(1);
  AppendZeros(in.out, 17);
  AppendU16(in.out, tag);
  return in;
}

TEST(SketchTest, CanBeEmpty) {
  constexpr uint32_t kKnownObject = 5;
  for (const uint32_t tag : {0x8107U, kKnownObject}) {
    auto in = BeforePoints(tag);
    AppendZeros(in.out, 40);
    in.Placement(2, kTopRotation, {0, 0, -5});
    const auto sketch = Read(std::move(in));
    ASSERT_TRUE(sketch);
    EXPECT_TRUE(sketch->curves.empty());
    EXPECT_TRUE(sketch->points.empty());
    EXPECT_TRUE(sketch->constraints);
    ASSERT_TRUE(sketch->placement);
    EXPECT_EQ(sketch->placement->origin, (Point{0, 5, 0}));
  }
}

TEST(SketchTest, IsNotEmptyWithUnreadablePoints) {
  for (const uint32_t tag : {0x8107U, 0U}) {
    auto in = BeforePoints(tag);
    AppendU32(in.out, tag == 0 ? 0 : 3);
    AppendZeros(in.out, 40);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_FALSE(stream->features.at(1).sketch);
    EXPECT_EQ(stream->sketches_without_geometry, 1);
  }
}

// A flat pattern has its sketches first without their geometry.
TEST(SketchTest, EmptyCopyDoesNotReplaceTheGeometry) {
  auto in = BeforePoints();
  AppendZeros(in.out, 40);
  in.Feature(kSketchClass, 30, "Sketch1");
  AppendPoints(in);
  in.Count(1);
  in.Line(0, 1);
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->curves.size(), 1);
}

// A stream "Contents/Config-N" with equations for a dimension of a sketch. The
// first one has the sketch, and so has the second one if it is not empty.
Bytes EquationsWithSketches(const std::vector<std::string>& targets) {
  constexpr uint32_t kFirstNumber = 2, kDistance = 1, kHorizontal = 4;
  constexpr double kWidth = 4;
  SketchWriter in(kFirstNumber);
  in.out.clear();  // the stream starts with its first class
  in.Object("moPart_c");
  in.Object("moRelMgr_c");
  AppendU16(in.out, targets.size());
  for (const auto& target : targets) {
    in.Object("moRelation_c");
    AppendText(in.out, '"' + target + "\" = 4000");
    in.out.insert(in.out.end(), {0, 2, 0, 0, 0, 0});
    in.Object("moRelEquationSide_c");
    AppendU16(in.out, 1);
    in.Object("moRelDimension_c");
    AppendZeros(in.out, 4);
    in.Object("moDimRefWrapper_c");
    const auto width = std::bit_cast<uint64_t>(kWidth);
    AppendU32(in.out, static_cast<uint32_t>(width));
    AppendU32(in.out, static_cast<uint32_t>(width >> 32));
    in.Object("moSkDimHandleValG2_c");
    AppendZeros(in.out, 40);
    in.Count(2);
    in.Point(0, 0);
    in.Point(kWidth, 0);
    in.Count(1);
    in.Line(0, 1);
    in.Dimension(1, "D1", kWidth,
                 {kDistance, {{"sgPointHandle", 0}, {"sgPointHandle", 1}}});
    in.Relation(1, {kHorizontal, {{"sgLineHandle", 0}}});
    // This is not where SolidWorks has the placement.
    in.Placement(0, kTopRotation, {7, 8, 9});
    AppendText(in.out, '"' + target + '"');
    AppendZeros(in.out, 16);
    AppendText(in.out, " = 4000");
    AppendZeros(in.out, 18);
    AppendText(in.out, "");
    AppendZeros(in.out, 12);
  }
  AppendU16(in.out, 0);
  AppendText(in.out, "");
  AppendZeros(in.out, 18);
  return in.out;
}

// The stream of the features only has the placement.
SketchWriter WithoutGeometry() {
  auto in = Start();
  in.Placement(2, kTopRotation, {0, 0, -5});
  return in;
}

TEST(SketchTest, ReadsSketchesOfEquations) {
  const auto stream = internal::ReadFeatureStream(
      WithoutGeometry().out, EquationsWithSketches({"D1@Sketch1"}));
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->sketches_without_geometry, 0);
  EXPECT_EQ(stream->unreadable_sketches, 0);
  EXPECT_EQ(stream->unreadable_constraints, 0);
  ASSERT_TRUE(stream->features.at(1).sketch);
  const auto& sketch = *stream->features[1].sketch;
  EXPECT_EQ(sketch.curves.size(), 1);
  ASSERT_TRUE(sketch.placement);
  EXPECT_EQ(sketch.placement->origin, (Point{0, 5, 0}));
  ASSERT_TRUE(sketch.constraints);
  ASSERT_EQ(sketch.constraints->dimensions.size(), 1);
  const auto& width = sketch.constraints->dimensions[0];
  EXPECT_EQ(width.dimension.value, DimensionValue(Length{4}));
  EXPECT_EQ(width.references, (std::vector<SketchReference>{
                                  SketchPoint{0, 0}, SketchPoint{4, 0}}));
  ASSERT_EQ(sketch.constraints->relations.size(), 1);
  EXPECT_EQ(sketch.constraints->relations[0].references,
            std::vector<SketchReference>{CurveReference{0}});
}

TEST(SketchTest, SketchesOfEquationsNeedAPlacementOfTheFeature) {
  const auto stream = internal::ReadFeatureStream(
      Start().out, EquationsWithSketches({"D1@Sketch1"}));
  ASSERT_TRUE(stream);
  ASSERT_TRUE(stream->features.at(1).sketch);
  EXPECT_FALSE(stream->features[1].sketch->placement);
}

// The number of the class could also be that of an extrusion.
TEST(SketchTest, SketchesOfEquationsShowTheClass) {
  SketchWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  for (int i = 0; i < 5; ++i) AppendU16(in.out, 0x8000 | kOtherTag);
  in.Feature("moExtrusion_c", 32, "Boss1");
  in.Feature(kSketchClass, 40, "Other");
  in.Tag(kStart + 3 + 3);
  in.Tag(kNameTag);
  AppendText(in.out, "Sketch1");
  AppendZeros(in.out, 8);
  AppendU32(in.out, 50);
  AppendZeros(in.out, 40);
  auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 4);
  EXPECT_EQ(stream->features[3].possible_classes.size(), 2);

  stream = internal::ReadFeatureStream(in.out,
                                       EquationsWithSketches({"D1@Sketch1"}));
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->features.at(3).class_name, kSketchClass);
  EXPECT_TRUE(stream->features[3].possible_classes.empty());
  EXPECT_TRUE(stream->features[3].sketch);
}

TEST(SketchTest, DoesNotUseSketchesOfOtherFeatures) {
  const auto stream = internal::ReadFeatureStream(
      WithoutGeometry().out, EquationsWithSketches({"D1@Sketch2"}));
  ASSERT_TRUE(stream);
  EXPECT_FALSE(stream->features.at(1).sketch);
  EXPECT_EQ(stream->sketches_without_geometry, 1);
}

TEST(SketchTest, DoesNotChooseBetweenSketchesOfEquations) {
  const auto stream = internal::ReadFeatureStream(
      WithoutGeometry().out,
      EquationsWithSketches({"D1@Sketch1", "D1@Sketch1"}));
  ASSERT_TRUE(stream);
  EXPECT_FALSE(stream->features.at(1).sketch);
  EXPECT_EQ(stream->sketches_without_geometry, 0);
  EXPECT_EQ(stream->unreadable_sketches, 1);
}

// A truncated list of equations cannot tell where the sketches are.
TEST(SketchTest, IgnoresSketchesOfUnreadableEquations) {
  auto equations = EquationsWithSketches({"D1@Sketch1"});
  equations.resize(equations.size() - 30);
  const auto stream =
      internal::ReadFeatureStream(WithoutGeometry().out, equations);
  ASSERT_TRUE(stream);
  EXPECT_FALSE(stream->features.at(1).sketch);
  EXPECT_EQ(stream->sketches_without_geometry, 1);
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

constexpr uint32_t kCurrent = 0, kRolledBack = 1;  // state of a feature

TEST(SketchTest, CopiesOfRolledBackModelsDoNotCount) {
  SketchWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  for (const auto& [x, state] :
       {std::pair{1, kRolledBack}, {2, kCurrent}, {3, kRolledBack}}) {
    in.Feature(kSketchClass, 30, "Sketch1", false, state);
    in.Count(1);
    in.Point(x, 0, 1);
  }
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->points, (std::vector{SketchPoint{2, 0}}));
}

// @param copies For each one the position of its point, and whether it is
// marked as the current one.
std::optional<Sketch> ReadCopies(
    const std::vector<std::pair<double, bool>>& copies) {
  SketchWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  for (const auto& [x, is_marked] : copies) {
    in.Feature(kSketchClass, 30, "Sketch1");
    if (!is_marked) in.MarkAsOtherCopy();
    in.Count(1);
    in.Point(x, 0, 1);
  }
  return Read(std::move(in));
}

TEST(SketchTest, OnlyTheMarkedCopyCounts) {
  const std::vector<std::vector<std::pair<double, bool>>> cases = {
      {{1, false}, {5, true}},
      {{5, true}, {1, false}},
      {{1, false}, {2, false}, {5, true}},
      {{5, false}}};
  for (const auto& copies : cases) {
    const auto sketch = ReadCopies(copies);
    ASSERT_TRUE(sketch);
    EXPECT_EQ(sketch->points, (std::vector{SketchPoint{5, 0}}));
  }
}

TEST(SketchTest, SeveralOrNoMarkedCopiesMustAgree) {
  EXPECT_FALSE(ReadCopies({{1, true}, {5, true}}));
  EXPECT_FALSE(ReadCopies({{1, false}, {5, true}, {2, true}}));
  EXPECT_FALSE(ReadCopies({{1, false}, {5, false}}));
  EXPECT_TRUE(ReadCopies({{5, true}, {5, true}}));
}

constexpr uint32_t kOriginal = 30, kFurtherUse = 31;

// A sketch with a line, which is used for a second time.
//
// @param distance From the number of the sketch to the one that the further use
// refers to.
std::optional<internal::FeatureStream> ReadFurtherUse(uint32_t use = 1,
                                                      uint32_t distance = 0) {
  SketchWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  // The class is declared here, and has the number in front.
  const uint32_t original = in.next() + 1;
  in.Feature(kSketchClass, kOriginal, "Sketch1");
  AppendPoints(in);
  in.Count(1);
  in.Line(0, 1);
  in.Placement(2, kTopRotation, {0, 0, -5});
  in.FurtherUse(kSketchClass, kFurtherUse, "Sketch1<2>", use,
                original + distance);
  AppendZeros(in.out, 40);
  return internal::ReadFeatureStream(in.out);
}

TEST(SketchTest, FurtherUseHasTheGeometryOfTheOriginal) {
  const auto stream = ReadFurtherUse();
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 3);
  const auto& original = stream->features[1].sketch;
  const auto& use = stream->features[2].sketch;
  ASSERT_TRUE(original);
  ASSERT_TRUE(use);
  EXPECT_FALSE(original->original);
  EXPECT_EQ(use->original, FeatureId{kOriginal});
  EXPECT_EQ(use->curves.size(), 1);
  EXPECT_EQ(use->curves, original->curves);
  EXPECT_EQ(use->points, original->points);
  EXPECT_TRUE(use->placement);
  EXPECT_EQ(use->placement, original->placement);
  EXPECT_EQ(stream->sketches_without_geometry, 0);
}

TEST(SketchTest, FurtherUseNeedsItsOriginal) {
  constexpr uint32_t kTooLargeUse = 100000;
  for (const auto& [use, distance] :
       {std::pair{1U, 1U}, {1U, 5000U}, {0U, 0U}, {kTooLargeUse, 0U}}) {
    const auto stream = ReadFurtherUse(use, distance);
    ASSERT_TRUE(stream);
    ASSERT_EQ(stream->features.size(), 3);
    EXPECT_TRUE(stream->features[1].sketch);
    EXPECT_FALSE(stream->features[2].sketch);
    EXPECT_EQ(stream->sketches_without_geometry, 1);
  }
}

struct FlatPatternCopy {
  double size = 0;
  uint32_t state_of_frame = kCurrent;
};

// @return The sketches with the bend lines and with the frame.
std::vector<std::optional<Sketch>> ReadFlatPattern(
    const std::vector<FlatPatternCopy>& copies) {
  SketchWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  for (const auto& [size, state] : copies) {
    in.Feature("moFlatPattern_c", 40, "Flat");
    in.Feature(kSketchClass, 41, "Lines");
    in.Count(1);
    in.Point(size, 1, 1);
    in.Feature(kSketchClass, 42, "Frame", false, state);
    in.Count(1);
    in.Point(size, 2, 1);
  }
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || stream->features.size() != 4) {
    ADD_FAILURE() << "The stream must have a flat pattern with two sketches";
    return {{}, {}};
  }
  return {stream->features[2].sketch, stream->features[3].sketch};
}

TEST(SketchTest, LastCurrentCopyOfAFlatPatternCounts) {
  const std::vector<std::vector<FlatPatternCopy>> cases = {
      {{1, kRolledBack}, {5}},
      {{1}, {5}},
      {{1}, {5}, {2, kRolledBack}},
      {{1, kRolledBack}, {2}, {5}, {5, kRolledBack}}};
  for (const auto& copies : cases) {
    const auto sketches = ReadFlatPattern(copies);
    ASSERT_TRUE(sketches[0]);
    EXPECT_EQ(sketches[0]->points, (std::vector{SketchPoint{5, 1}}));
    ASSERT_TRUE(sketches[1]);
    EXPECT_EQ(sketches[1]->points, (std::vector{SketchPoint{5, 2}}));
  }
}

TEST(SketchTest, DoesNotChooseBetweenOutdatedFlatPatterns) {
  for (const auto& sketch :
       ReadFlatPattern({{1, kRolledBack}, {2, kRolledBack}}))
    EXPECT_FALSE(sketch);
  for (const auto& sketch :
       ReadFlatPattern({{1, kRolledBack}, {1, kRolledBack}}))
    EXPECT_TRUE(sketch);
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
  EXPECT_EQ(std::string(ToString(UnreadCurve::kSpline)), "spline");
  EXPECT_EQ(std::string(ToString(static_cast<UnreadCurve>(99))), "invalid");
}

}  // namespace
}  // namespace openswfeat
