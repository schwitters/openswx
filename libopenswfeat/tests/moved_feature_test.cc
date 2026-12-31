// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

// Features that SolidWorks stores in the stream of the configuration, because
// an equation needs them.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/feature_tree.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

const std::string kSketch = "moProfileFeature_c";
const std::string kBoss = "moExtrusion_c";
constexpr uint32_t kFirstNumber = 2;  // of the stream of a configuration
constexpr uint32_t kSketchId = 6, kBossId = 23, kCutId = 40;

/// A stream "Contents/Config-N" and the numbers of the objects in it.
struct Configuration {
  Bytes data;
  uint32_t boss = 0;
  uint32_t sketch = 0;
};

// The number of an object that declares its class. The class has the one in
// front of it.
uint32_t NumberOfDeclared(const ObjectWriter& in) { return in.next() + 1; }

template <typename Writer>
Writer StartConfiguration() {
  Writer in(kFirstNumber);
  in.out.clear();  // the stream starts with its first class
  in.Object("moPart_c");
  in.Feature("moEnvFolder_c", 74, "Lights");
  return in;
}

void AppendEnds(ObjectWriter& in, uint32_t end) {
  in.Object("moEndSpec_c");
  AppendU16(in.out, 0);
  for (const uint32_t flag : {1, 0, 0}) AppendU32(in.out, flag);
  AppendU16(in.out, 0);
  AppendU32(in.out, end);
  AppendU32(in.out, 0);
  AppendZeros(in.out, 16);
}

void AppendLine(SketchWriter& in) {
  in.Count(2);
  in.Point(1, 1);
  in.Point(3, 1);
  in.Count(1);
  in.Line(0, 1);
}

// The boss has its sketch inside. The sketch of an equation goes on behind it.
Configuration BossWithSketch() {
  auto in = StartConfiguration<SketchWriter>();
  Configuration result;
  result.boss = NumberOfDeclared(in);
  in.FeatureWithParts(kBoss, kBossId, "Boss", 1);
  result.sketch = NumberOfDeclared(in);
  in.Feature(kSketch, kSketchId, "Sketch1");
  AppendLine(in);
  in.Placement(3, {}, {0, 0, 0});
  AppendEnds(in, 1);
  in.Line(0, 1);
  AppendZeros(in.out, 40);
  result.data = in.out;
  return result;
}

// A tree in which the numbers are in front of the cut.
Bytes TreeWith(const std::vector<uint32_t>& numbers) {
  ExtrusionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moOriginProfileFeature_c", 5, "Origin");
  for (const uint32_t number : numbers) AppendU16(in.out, number);
  in.Feature("moCut_c", kCutId, "Cut");
  in.Extrusion({});
  return in.out;
}

std::vector<uint32_t> Ids(const internal::FeatureStream& stream) {
  std::vector<uint32_t> result;
  for (const auto& feature : stream.features)
    result.push_back(feature.id.value);
  return result;
}

TEST(MovedFeatureTest, AreAtTheirPlaceInTheTree) {
  const auto configuration = BossWithSketch();
  const auto stream = internal::ReadFeatureStream(
      TreeWith({configuration.sketch, configuration.boss}), configuration.data);
  ASSERT_TRUE(stream);
  ASSERT_EQ(Ids(*stream),
            (std::vector<uint32_t>{22, 5, kSketchId, kBossId, kCutId}));
  EXPECT_EQ(stream->features_without_place, 0);
  const auto& sketch = stream->features[2];
  EXPECT_EQ(sketch.class_name, kSketch);
  ASSERT_TRUE(sketch.sketch);
  // The line behind the ends belongs to the sketch of the equation.
  EXPECT_EQ(sketch.sketch->curves.size(), 1);
  EXPECT_TRUE(sketch.sketch->placement);
  const auto& boss = stream->features[3];
  EXPECT_EQ(boss.class_name, kBoss);
  ASSERT_TRUE(boss.extrusion);
  EXPECT_EQ(boss.extrusion->end, EndCondition::kThroughAll);
  ASSERT_EQ(boss.sketches.size(), 1);
  EXPECT_EQ(boss.sketches[0].role, SketchRole::kProfile);
  EXPECT_EQ(boss.sketches[0].id, FeatureId{kSketchId});
  EXPECT_EQ(boss.sketches[0].index, 2);
  EXPECT_TRUE(stream->features[4].extrusion);
  EXPECT_EQ(stream->unreadable_extrusions, 0);
  EXPECT_EQ(stream->unreadable_sketches, 0);
}

TEST(MovedFeatureTest, AreCountedWithoutACertainPlace) {
  const auto configuration = BossWithSketch();
  const std::vector<uint32_t> ids{22, 5, kCutId};
  for (const auto& numbers : std::vector<std::vector<uint32_t>>{
           {},
           {1},                                          // no feature has it
           {configuration.boss, configuration.boss}}) {  // it cannot be twice
    const auto stream =
        internal::ReadFeatureStream(TreeWith(numbers), configuration.data);
    ASSERT_TRUE(stream);
    EXPECT_EQ(Ids(*stream), ids);
    EXPECT_EQ(stream->features_without_place, 2);
  }
}

TEST(MovedFeatureTest, OneOfThemCanHaveNoPlace) {
  const auto configuration = BossWithSketch();
  const auto stream = internal::ReadFeatureStream(
      TreeWith({configuration.boss}), configuration.data);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Ids(*stream), (std::vector<uint32_t>{22, 5, kBossId, kCutId}));
  EXPECT_EQ(stream->features_without_place, 1);
}

// The features of the tree win.
TEST(MovedFeatureTest, IgnoresFeaturesOfTheTree) {
  auto in = StartConfiguration<SketchWriter>();
  const uint32_t number = NumberOfDeclared(in);
  in.Feature(kSketch, kCutId, "Cut");
  const auto stream = internal::ReadFeatureStream(TreeWith({number}), in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Ids(*stream), (std::vector<uint32_t>{22, 5, kCutId}));
  EXPECT_EQ(stream->features_without_place, 0);
}

// Dimensions of other features can follow in the stream of the configuration.
TEST(MovedFeatureTest, OnlyHaveDimensionsWithACloseNumber) {
  constexpr const char* kDistance = "ParallelPlaneDistanceDim_c";
  constexpr const char* kLength = "moLengthParameter_c";
  auto in = StartConfiguration<DimensionWriter>();
  const uint32_t boss = NumberOfDeclared(in);
  in.FeatureWithParts(kBoss, kBossId, "Boss", 1);
  const uint32_t sketch = NumberOfDeclared(in);
  in.Feature(kSketch, kSketchId, "Sketch1");
  AppendEnds(in, 0);
  in.Dimension(kDistance, kLength, "D1", 0.02, kBossId - 3);
  in.Dimension(kDistance, kLength, "Pitch", 0.03, kBossId - 11);
  in.Dimension(kDistance, kLength, "Length", 0.04, kBossId + 1);
  const auto stream =
      internal::ReadFeatureStream(TreeWith({sketch, boss}), in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 5);
  const auto& dimensions = stream->features[3].dimensions;
  ASSERT_EQ(dimensions.size(), 1);
  EXPECT_EQ(dimensions[0].name, "D1");
  EXPECT_EQ(dimensions[0].value, DimensionValue(Length{0.02}));
  EXPECT_TRUE(stream->features[2].dimensions.empty());
}

TEST(MovedFeatureTest, DamagedStreams) {
  const auto configuration = BossWithSketch();
  const Bytes tree = TreeWith({configuration.sketch, configuration.boss});
  for (std::size_t size = 0; size < configuration.data.size(); ++size) {
    const auto stream = internal::ReadFeatureStream(
        tree, std::span(configuration.data).first(size));
    ASSERT_TRUE(stream) << size;
    EXPECT_GE(stream->features.size(), 3) << size;
  }
}

}  // namespace
}  // namespace openswfeat
