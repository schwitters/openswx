// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/simple_hole.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../src/simple_hole.h"
#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kBlockId = 32, kHoleId = 48;
constexpr double kPi = 3.14159265358979323846;

Dimension LengthNamed(const char* name, double metres) {
  Dimension dimension;
  dimension.name = name;
  dimension.value = Length{metres};
  return dimension;
}

SketchCurve Circle(double radius, bool is_construction = false) {
  return {.geometry = SketchCircle{.center = {}, .radius = radius},
          .is_construction = is_construction};
}

struct Result {
  Feature feature;
  std::size_t incomplete = 0;
};

// Reads a hole behind an extruded block.
std::optional<Result> Read(const StoredExtrusion& hole) {
  ExtrusionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moICE_c", kBlockId, "Block");
  in.Extrusion({.start = 0});
  in.Feature("moSketchHole", kHoleId, "Hole");
  in.Extrusion(hole);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || !stream->features.back().simple_hole) return std::nullopt;
  EXPECT_EQ(stream->unreadable_extrusions, 0);
  return Result{stream->features.back(), stream->incomplete_simple_holes};
}

TEST(SimpleHoleTest, ReadsTheEnd) {
  const auto result = Read(
      {.end = 1, .is_reversed = true, .start = 0, .drafts = StoredDrafts{}});
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->feature.extrusion);
  const auto& hole = *result->feature.simple_hole;
  EXPECT_EQ(hole.end, EndCondition::kThroughAll);
  EXPECT_TRUE(hole.is_reversed);
  EXPECT_EQ(hole.draft, Draft{DraftType::kNone});
  EXPECT_FALSE(hole.offset);
}

TEST(SimpleHoleTest, ReadsTheEndBehindTheSketchInside) {
  ExtrusionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  for (const uint32_t id : {kHoleId, kHoleId + 10}) {
    in.Feature("moSketchHole", id, "Hole" + std::to_string(id));
    in.Feature("moProfileFeature_c", id + 1, "Sketch" + std::to_string(id));
    in.Extrusion({.end = 1, .start = 0, .drafts = StoredDrafts{}});
  }
  in.Feature("moProfileFeature_c", kHoleId + 20, "Sketch");
  in.Feature("moICE_c", kHoleId + 21, "Block");
  in.Extrusion({.end = 2, .start = 0, .drafts = StoredDrafts{}});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->unreadable_extrusions, 0);
  ASSERT_EQ(stream->features.size(), 7);
  for (const std::size_t i : {1U, 3U}) {
    ASSERT_TRUE(stream->features[i].simple_hole) << i;
    EXPECT_EQ(stream->features[i].simple_hole->end, EndCondition::kThroughAll);
  }
  ASSERT_TRUE(stream->features[6].extrusion);
  EXPECT_EQ(stream->features[6].extrusion->end, EndCondition::kThroughNext);
}

TEST(SimpleHoleTest, ReportsAHoleWithoutASketch) {
  const auto result = Read({.end = 1, .start = 0, .drafts = StoredDrafts{}});
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->feature.simple_hole->diameter);
  EXPECT_EQ(result->incomplete, 1);
}

TEST(SimpleHoleTest, ReadsTheReferenceAndTheOffset) {
  for (const auto& [translates, reversed] :
       {std::pair{0U, 0U}, {0U, 1U}, {1U, 0U}, {1U, 1U}}) {
    const auto result =
        Read({.end = 5,
              .start = 0,
              .end_references = {{.feature = kBlockId}},
              .drafts = StoredDrafts{.translates_surface = translates,
                                     .offset_reversed = reversed}});
    ASSERT_TRUE(result);
    const auto& hole = *result->feature.simple_hole;
    ASSERT_TRUE(hole.end_reference);
    EXPECT_EQ(hole.end_reference->feature_id, FeatureId{kBlockId});
    EXPECT_EQ(hole.offset, (SurfaceOffset{reversed == 1, translates == 1}));
  }
}

TEST(SimpleHoleTest, DoesNotGuessTheOptionsOfAnOffset) {
  const std::vector<StoredDrafts> uncertain{{.translates_surface = 2},
                                            {.offset_reversed = 2}};
  for (const auto& drafts : uncertain) {
    const auto result = Read({.end = 5,
                              .start = 0,
                              .end_references = {{.feature = kBlockId}},
                              .drafts = drafts});
    ASSERT_TRUE(result);
    EXPECT_FALSE(result->feature.simple_hole->offset);
    EXPECT_EQ(result->incomplete, 1);
  }
}

TEST(SimpleHoleTest, ReportsAHoleWithoutAnEnd) {
  ExtrusionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moSketchHole", kHoleId, "Hole");
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->features.back().simple_hole, SimpleHole{});
  EXPECT_EQ(stream->incomplete_simple_holes, 1);
}

TEST(SimpleHoleTest, TakesTheLengthForTheDepthOrTheOffset) {
  const std::vector<Dimension> dimensions{LengthNamed("D1", 0.012)};
  Extrusion extrusion;
  for (const auto end : {EndCondition::kBlind, EndCondition::kMidPlane}) {
    extrusion.end = end;
    const auto hole = internal::ToSimpleHole(extrusion, dimensions);
    EXPECT_EQ(hole.depth, 0.012);
    EXPECT_FALSE(hole.offset_distance);
  }
  extrusion.end = EndCondition::kOffsetFromSurface;
  const auto offset = internal::ToSimpleHole(extrusion, dimensions);
  EXPECT_FALSE(offset.depth);
  EXPECT_EQ(offset.offset_distance, 0.012);
  extrusion.end = EndCondition::kBlind;
  EXPECT_FALSE(internal::ToSimpleHole(extrusion, {LengthNamed("D1", 0.01),
                                                  LengthNamed("D2", 0.02)})
                   .depth);
  extrusion.end = EndCondition::kThroughAll;
  const auto through = internal::ToSimpleHole(extrusion, dimensions);
  EXPECT_FALSE(through.depth);
  EXPECT_FALSE(through.offset_distance);
}

// The dimension is behind the sketch, but belongs to the hole.
TEST(SimpleHoleTest, ReadsTheDepthBehindTheSketchInside) {
  DimensionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moSketchHole", kHoleId, "Hole");
  in.Feature("moProfileFeature_c", kHoleId - 1, "Sketch");
  in.Extrusion({.end = 0, .start = 0, .drafts = StoredDrafts{}});
  in.Dimension("ParallelPlaneDistanceDim_c", "moLengthParameter_c", "D2", 0.012,
               100);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->dimensions_without_feature, 0);
  ASSERT_TRUE(stream->features.at(1).simple_hole);
  EXPECT_EQ(stream->features[1].simple_hole->depth, 0.012);
  EXPECT_TRUE(stream->features[2].dimensions.empty());
}

TEST(SimpleHoleTest, FindsTheDiameterOfASingleCircle) {
  Sketch sketch;
  EXPECT_FALSE(internal::FindDiameter(sketch));
  sketch.curves = {Circle(0.01, true), Circle(0.002)};
  EXPECT_EQ(internal::FindDiameter(sketch), 0.004);
  sketch.curves.push_back(Circle(0.003));
  EXPECT_FALSE(internal::FindDiameter(sketch));
  sketch.curves = {{.geometry = SketchLine{}}};
  EXPECT_FALSE(internal::FindDiameter(sketch));
}

TEST(SimpleHoleTest, DoesNotTakeACircleThatContradictsItsDimension) {
  Sketch sketch;
  sketch.curves = {Circle(0.002)};
  auto& dimensions = sketch.constraints.emplace().dimensions;
  dimensions.push_back({.dimension = LengthNamed("D2", 0.03),
                        .type = SketchRelationType::kDistance});
  dimensions.push_back({.dimension = LengthNamed("D1", 0.004),
                        .type = SketchRelationType::kDiameter});
  EXPECT_EQ(internal::FindDiameter(sketch), 0.004);
  dimensions.back().dimension.value = Length{0.005};
  EXPECT_FALSE(internal::FindDiameter(sketch));
}

TEST(SimpleHoleTest, IsCompleteWithAllValuesOfItsEnd) {
  SimpleHole hole{.diameter = 0.004, .draft = {DraftType::kNone}};
  EXPECT_FALSE(IsComplete(hole));
  hole.end = EndCondition::kThroughAll;
  EXPECT_TRUE(IsComplete(hole));
  hole.end = EndCondition::kUpToSurface;
  EXPECT_FALSE(IsComplete(hole));
  hole.end_reference.emplace();
  EXPECT_TRUE(IsComplete(hole));
  hole.end = EndCondition::kOffsetFromSurface;
  EXPECT_FALSE(IsComplete(hole));
  hole.offset_distance = 0.006;
  hole.offset.emplace();
  EXPECT_TRUE(IsComplete(hole));
  hole.end = EndCondition::kBlind;
  EXPECT_FALSE(IsComplete(hole));
  hole.depth = 0.012;
  EXPECT_TRUE(IsComplete(hole));
  hole.draft = {DraftType::kInward};
  EXPECT_FALSE(IsComplete(hole));
  hole.draft.angle = kPi / 60;
  EXPECT_TRUE(IsComplete(hole));
  hole.diameter.reset();
  EXPECT_FALSE(IsComplete(hole));
}

}  // namespace
}  // namespace openswfeat
