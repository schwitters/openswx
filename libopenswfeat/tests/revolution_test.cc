// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/revolution.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

RevolutionWriter Start() {
  RevolutionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  return in;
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
            (Revolution{EndCondition::kBlind, {}, false}));
  EXPECT_EQ(stream->features[2].revolution,
            (Revolution{EndCondition::kBlind, {}, false}));
  EXPECT_EQ(stream->features[3].revolution, GetParam().expected);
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
        EndCase{{.end = 7}, {EndCondition::kUnknown, {}, false}},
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

TEST(RevolutionTest, DamagedStreams) {
  auto in = Start();
  in.Feature("moRevolution_c", 30, "Boss");
  in.Revolution({.is_reversed = true});
  in.Feature("moRevCut_c", 40, "Cut");
  in.Revolution({.is_single = false});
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
