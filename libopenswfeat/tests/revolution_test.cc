// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/revolution.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "feature_stream.h"
#include "revolution_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

RevolutionWriter Start() {
  RevolutionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  return in;
}

// Only a blind end tells the number of the class, and the first object has the
// name of the class instead.
void AddBlindRevolutions(RevolutionWriter& in) {
  for (const uint32_t id : {28, 30}) {
    in.Feature("moRevolution_c", id, "Blind" + std::to_string(id));
    in.Revolution({});
  }
}

// What the writer stores if a test does not ask for something else.
Revolution WithDefaults(Revolution revolution) {
  if (revolution.is_reversed) revolution.merges_result = true;
  revolution.wall = {WallType::kNone};
  return revolution;
}

struct EndCase {
  StoredRevolution stored;
  Revolution expected;
};
class RevolutionEndTest : public testing::TestWithParam<EndCase> {};

TEST_P(RevolutionEndTest, ReadsBossAndCut) {
  auto in = Start();
  in.Feature("moRevolution_c", 30, "First");
  in.Revolution({});
  in.Feature("moRevolution_c", 40, "Boss");
  in.Revolution({});
  in.Feature("moRevCut_c", 50, "Cut");
  in.Revolution(GetParam().stored);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->unreadable_revolutions, 0);
  ASSERT_EQ(stream->features.size(), 4);
  EXPECT_FALSE(stream->features[0].revolution);
  EXPECT_EQ(stream->features[1].revolution,
            WithDefaults({EndCondition::kBlind, {}, false}));
  EXPECT_EQ(stream->features[2].revolution,
            WithDefaults({EndCondition::kBlind, {}, false}));
  EXPECT_EQ(stream->features[3].revolution, WithDefaults(GetParam().expected));
}
INSTANTIATE_TEST_SUITE_P(
    Values, RevolutionEndTest,
    testing::Values(
        EndCase{{.is_reversed = true}, {EndCondition::kBlind, {}, true}},
        EndCase{{.end = 6}, {EndCondition::kMidPlane, {}, false}},
        EndCase{{.end = 3, .reaches_object = true},
                {EndCondition::kUpToVertex, {}, false}},
        EndCase{{.end = 4, .is_reversed = true, .reaches_object = true},
                {EndCondition::kUpToSurface, {}, true}},
        EndCase{{.end = 5, .reaches_object = true},
                {EndCondition::kOffsetFromSurface, {}, false}},
        EndCase{{.is_single = false},
                {EndCondition::kBlind, EndCondition::kBlind, false}},
        EndCase{{.second_end = 4, .is_single = false},
                {EndCondition::kBlind, EndCondition::kUnknown, false}},
        EndCase{{.end = 7}, {EndCondition::kUpToBody, {}, false}},
        EndCase{{.end = 8}, {EndCondition::kUnknown, {}, false}},
        EndCase{{.has_axis = false}, {EndCondition::kBlind, {}, {}}}));

TEST(RevolutionTest, CountsWhatHasNoFeature) {
  auto in = Start();
  in.Feature("moProfileFeature_c", 30, "Sketch");
  in.Revolution({});
  in.Feature("moRevolution_c", 40, "Boss");
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  for (const auto& feature : stream->features) EXPECT_FALSE(feature.revolution);
  EXPECT_EQ(stream->unreadable_revolutions, 2);
}

TEST(RevolutionTest, DoesNotChooseBetweenDifferentEnds) {
  auto in = Start();
  in.Feature("moRevolution_c", 30, "Boss");
  in.Revolution({});
  in.Revolution({.end = 6});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_FALSE(stream->features.at(1).revolution);
  EXPECT_EQ(stream->unreadable_revolutions, 1);
}

TEST(RevolutionReferenceTest, ReadsFaceAndVertex) {
  auto in = Start();
  AddBlindRevolutions(in);
  in.Feature("moExtrusion_c", 32, "Block");
  in.Feature("moRevolution_c", 40, "Face");
  in.Revolution({.end = 5, .reference = {{.feature = 32}}});
  in.Feature("moRevCut_c", 50, "Vertex");
  in.Revolution(
      {.end = 3, .reference = {{.feature = 32, .point = {{0, 0.5, 0.25}}}}});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 6);
  EXPECT_EQ(stream->features[4].revolution,
            WithDefaults({EndCondition::kOffsetFromSurface, std::nullopt, false,
                          LimitReference{FeatureId{32}, std::nullopt}}));
  EXPECT_EQ(stream->features[5].revolution,
            WithDefaults({EndCondition::kUpToVertex, std::nullopt, false,
                          LimitReference{std::nullopt, Point{0, 0.5, 0.25}}}));
}

TEST(RevolutionReferenceTest, HasToBeDirectlyBehindTheEnds) {
  for (const std::size_t gap : {0, 500}) {
    auto in = Start();
    in.Feature("moExtrusion_c", 32, "Block");
    in.Feature("moRevolution_c", 40, "Boss");
    in.Revolution({.end = 4, .reference = {{.feature = 32}}, .gap = gap});
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const auto& revolution = stream->features.at(2).revolution;
    ASSERT_TRUE(revolution);
    EXPECT_EQ(revolution->end, EndCondition::kUpToSurface);
    EXPECT_EQ(revolution->end_reference.has_value(), gap == 0);
  }
}

TEST(RevolutionReferenceTest, AbsentIfStoredWithDifferentOnes) {
  auto in = Start();
  AddBlindRevolutions(in);
  in.Feature("moExtrusion_c", 32, "First");
  in.Feature("moExtrusion_c", 33, "Second");
  for (const uint32_t feature : {32, 33}) {
    in.Feature("moRevolution_c", 40, "Boss");
    in.Revolution({.end = 4, .reference = {{.feature = feature}}});
  }
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& revolution = stream->features.at(5).revolution;
  ASSERT_TRUE(revolution);
  EXPECT_FALSE(revolution->end_reference);
  EXPECT_EQ(stream->unreadable_revolutions, 0);
}

// The attributes of the only revolution behind a sketch with the number 30.
std::optional<Revolution> ReadSingle(const StoredRevolution& stored,
                                     const std::string& name = "moRevCut_c") {
  auto in = Start();
  in.Feature("moProfileFeature_c", 30, "Sketch");
  in.Feature(name, 40, "Revolution");
  in.Revolution(stored);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || stream->features.size() != 3) return std::nullopt;
  return stream->features[2].revolution;
}

class RevolutionAxisTest : public testing::TestWithParam<bool> {};

TEST_P(RevolutionAxisTest, ReadsLineAndSketch) {
  const StoredAxis axis{30, {0.5, -0.25, 0.125}, {0.0, -0.6, 0.8}, GetParam()};
  const auto revolution = ReadSingle({.axis = axis});
  ASSERT_TRUE(revolution);
  EXPECT_EQ(revolution->axis,
            (RevolutionAxis{Point{0.5, -0.25, 0.125}, Direction{0.0, -0.6, 0.8},
                            FeatureId{30}}));
}
INSTANTIATE_TEST_SUITE_P(Versions, RevolutionAxisTest, testing::Bool());

TEST(RevolutionTest, AxisWithoutKnownFeature) {
  const auto revolution = ReadSingle({.axis = StoredAxis{.feature = 99}});
  ASSERT_TRUE(revolution && revolution->axis);
  EXPECT_FALSE(revolution->axis->feature_id);
}

TEST(RevolutionTest, NoAxisWithoutUnitDirection) {
  const auto revolution =
      ReadSingle({.axis = StoredAxis{.direction = {0.0, 1.0, 1.0}}});
  ASSERT_TRUE(revolution);
  EXPECT_FALSE(revolution->axis);
}

TEST(RevolutionTest, ReadsMerge) {
  for (const uint32_t stored : {0, 1, 2}) {
    const auto revolution = ReadSingle({.merges_result = stored});
    ASSERT_TRUE(revolution);
    EXPECT_EQ(revolution->merges_result.has_value(), stored <= 1);
    EXPECT_EQ(revolution->merges_result.value_or(false), stored == 1);
  }
}

TEST(RevolutionTest, ReadsFieldsBehindText) {
  const auto revolution = ReadSingle({.is_reversed = true, .has_text = true});
  ASSERT_TRUE(revolution);
  EXPECT_EQ(revolution->is_reversed, true);
  EXPECT_EQ(revolution->merges_result, true);
}

TEST(RevolutionTest, ReadsWallAtTheEnd) {
  auto revolution =
      ReadSingle({.wall = StoredWall{.type = 3, .has_radius = false}},
                 "moRevolutionThin_c");
  ASSERT_TRUE(revolution);
  EXPECT_EQ(revolution->wall, ThinWall{WallType::kBothSides});
  internal::SetSizes({{"D3", Length{0.001}}, {"D4", Length{0.002}}},
                     *revolution);
  EXPECT_EQ(revolution->wall, (ThinWall{WallType::kBothSides, 0.001, 0.002}));
}

TEST(RevolutionTest, OnlyKeepsWhatIsStoredTheSame) {
  auto in = Start();
  in.Feature("moProfileFeature_c", 30, "Sketch");
  for (const uint32_t merges : {0, 1}) {
    in.Feature("moRevolution_c", 40, "Boss");
    in.Revolution({.merges_result = merges, .axis = StoredAxis{.feature = 30}});
  }
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& revolution = stream->features.at(2).revolution;
  ASSERT_TRUE(revolution);
  EXPECT_FALSE(revolution->merges_result);
  EXPECT_TRUE(revolution->axis);
}

TEST(RevolutionTest, DamagedStreams) {
  auto in = Start();
  in.Feature("moRevolution_c", 30, "Boss");
  in.Revolution({.is_reversed = true,
                 .axis = StoredAxis{.feature = 22},
                 .wall = StoredWall{.has_radius = false}});
  in.Feature("moRevCut_c", 40, "Cut");
  in.Revolution({.end = 4, .reference = {{.feature = 30}}});
  for (std::size_t size = 0; size < in.out.size(); ++size)
    if (const auto stream =
            internal::ReadFeatureStream(std::span(in.out).first(size))) {
      EXPECT_LE(stream->features.size(), 3);
    }
  for (std::size_t i = 0; i < in.out.size(); ++i) {
    Bytes data = in.out;
    data[i] ^= 0xff;
    if (const auto stream = internal::ReadFeatureStream(data)) {
      EXPECT_LE(stream->features.size(), 3);
    }
  }
}

}  // namespace
}  // namespace openswfeat
