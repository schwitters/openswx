// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/extrusion.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

ExtrusionWriter Start() {
  ExtrusionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  return in;
}

struct EndCase {
  uint32_t stored;
  EndCondition expected;
};
class EndConditionTest : public testing::TestWithParam<EndCase> {};

TEST_P(EndConditionTest, ReadsBothDirections) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "First");
  in.Extrusion({.end = 0});
  in.Feature("moCut_c", 40, "Single");
  in.Extrusion({.end = GetParam().stored});
  in.Feature("moCut_c", 50, "Second");
  in.Extrusion({.second_end = GetParam().stored, .is_single = false});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->unreadable_extrusions, 0);
  const auto& features = stream->features;
  ASSERT_EQ(features.size(), 4);
  EXPECT_FALSE(features[0].extrusion);
  EXPECT_EQ(features[1].extrusion, Extrusion{EndCondition::kBlind});
  EXPECT_EQ(features[2].extrusion, Extrusion{GetParam().expected});
  EXPECT_EQ(features[3].extrusion,
            (Extrusion{EndCondition::kBlind, GetParam().expected}));
}
INSTANTIATE_TEST_SUITE_P(
    Values, EndConditionTest,
    testing::Values(EndCase{0, EndCondition::kBlind},
                    EndCase{1, EndCondition::kThroughAll},
                    EndCase{2, EndCondition::kThroughNext},
                    EndCase{3, EndCondition::kUpToVertex},
                    EndCase{4, EndCondition::kUpToSurface},
                    EndCase{5, EndCondition::kOffsetFromSurface},
                    EndCase{6, EndCondition::kMidPlane},
                    EndCase{7, EndCondition::kUnknown},
                    EndCase{9, EndCondition::kThroughAllBoth},
                    EndCase{11, EndCondition::kUpToNext}));

TEST(ExtrusionTest, DirectionAndSide) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "Boss");
  in.Extrusion({.is_reversed = true});
  in.Feature("moCut_c", 40, "Cut");
  in.Extrusion({.cuts_outside = true});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& boss = stream->features.at(1).extrusion;
  const auto& cut = stream->features.at(2).extrusion;
  ASSERT_TRUE(boss && cut);
  EXPECT_TRUE(boss->is_reversed);
  EXPECT_FALSE(boss->cuts_outside);
  EXPECT_FALSE(cut->is_reversed);
  EXPECT_TRUE(cut->cuts_outside);
}

struct StartCase {
  uint32_t stored;
  StartCondition expected;
};
class StartConditionTest : public testing::TestWithParam<StartCase> {};

// The flags of the third extrusion are zeros, which prove nothing on their own.
TEST_P(StartConditionTest, ReadsEachExtrusion) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "First");
  in.Extrusion({.start = 0});
  in.Feature("moCut_c", 40, "Second");
  in.Extrusion({.start = GetParam().stored, .start_flags = {1, 1, 1}});
  in.Feature("moCut_c", 50, "Third");
  in.Extrusion({.start = GetParam().stored, .start_flags = {0, 0, 0}});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->unreadable_extrusions, 0);
  for (const auto& [index, expected] :
       {std::pair{1, StartCondition::kSketchPlane},
        std::pair{2, GetParam().expected}, std::pair{3, GetParam().expected}}) {
    const auto& extrusion =
        stream->features.at(static_cast<std::size_t>(index)).extrusion;
    ASSERT_TRUE(extrusion);
    EXPECT_EQ(extrusion->start, expected) << index;
  }
}
INSTANTIATE_TEST_SUITE_P(
    Values, StartConditionTest,
    testing::Values(StartCase{0, StartCondition::kSketchPlane},
                    StartCase{5, StartCondition::kOffset},
                    StartCase{1, StartCondition::kSurface},
                    StartCase{2, StartCondition::kVertex},
                    StartCase{3, StartCondition::kUnknown},
                    StartCase{9, StartCondition::kUnknown}));

struct DirectionCase {
  uint32_t start;
  std::optional<uint32_t> stored;
  uint8_t text_size;
  std::optional<bool> expected;
};
class OffsetDirectionTest : public testing::TestWithParam<DirectionCase> {};

// The feature behind it has a direction, too. It must not be taken.
TEST_P(OffsetDirectionTest, ReadsDirection) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "First");
  in.Extrusion({.start = GetParam().start,
                .offset_direction = GetParam().stored,
                .offset_text_size = GetParam().text_size});
  in.Feature("moCut_c", 40, "Second");
  in.Extrusion({.start = 5, .offset_direction = 1});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& first = stream->features.at(1).extrusion;
  const auto& second = stream->features.at(2).extrusion;
  ASSERT_TRUE(first && second);
  EXPECT_EQ(first->is_start_offset_reversed, GetParam().expected);
  EXPECT_EQ(second->is_start_offset_reversed, true);
}
INSTANTIATE_TEST_SUITE_P(Values, OffsetDirectionTest,
                         testing::Values(DirectionCase{5, 0, 0, false},
                                         DirectionCase{5, 1, 0, true},
                                         DirectionCase{5, 2, 0, std::nullopt},
                                         DirectionCase{5, 1, 3, std::nullopt},
                                         DirectionCase{5, {}, 0, std::nullopt},
                                         DirectionCase{0, 1, 0, std::nullopt}));

TEST(ExtrusionTest, StartIsUnknownWithoutProof) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "First");
  in.Extrusion({.start = 5});
  in.Feature("moCut_c", 40, "Zeros");
  in.Extrusion({.start = 5, .start_flags = {0, 0, 0}});
  in.Feature("moCut_c", 50, "None");
  in.Extrusion({});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto start = [&](std::size_t index) {
    const auto& extrusion = stream->features.at(index).extrusion;
    return extrusion ? std::optional(extrusion->start) : std::nullopt;
  };
  EXPECT_EQ(start(1), StartCondition::kOffset);
  EXPECT_EQ(start(2), StartCondition::kUnknown);
  EXPECT_EQ(start(3), StartCondition::kUnknown);
}

// Two blind directions are stored as zeros, which can be anything.
TEST(ExtrusionTest, RecognisesTwoDirections) {
  for (const uint32_t second_end : {0, 1}) {
    auto in = Start();
    in.Feature("moExtrusion_c", 32, "Boss");
    in.Extrusion({});
    in.Feature("moCut_c", 40, "Cut");
    in.Extrusion({.second_end = second_end, .is_single = false});
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const auto& cut = stream->features.at(2).extrusion;
    EXPECT_EQ(cut.has_value(), second_end == 1);
    EXPECT_EQ(stream->unreadable_extrusions, second_end == 1 ? 0 : 1);
  }
}

TEST(ExtrusionTest, SkipsTheThreadInsideACut) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "Boss");
  in.Extrusion({});
  in.Feature("moCut_c", 40, "Cut");
  in.Feature("moCosmeticThread_c", 45, "Thread");
  in.Extrusion({.end = 1});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->features.at(2).extrusion,
            Extrusion{EndCondition::kThroughAll});
  EXPECT_FALSE(stream->features.at(3).extrusion);
}

TEST(ExtrusionTest, CountsExtrusionsOfUnknownFeatures) {
  auto in = Start();
  in.Extrusion({});
  in.Feature("moProfileFeature_c", 32, "Sketch");
  in.Extrusion({.end = 1});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->unreadable_extrusions, 2);
  for (const auto& feature : stream->features) EXPECT_FALSE(feature.extrusion);
}

TEST(ExtrusionTest, DoesNotChooseBetweenDifferentEnds) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "Same");
  in.Extrusion({.end = 1});
  in.Extrusion({.end = 1});
  in.Feature("moExtrusion_c", 40, "Different");
  in.Extrusion({.end = 0});
  in.Extrusion({.end = 1});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->features.at(1).extrusion,
            Extrusion{EndCondition::kThroughAll});
  EXPECT_FALSE(stream->features.at(2).extrusion);
  EXPECT_EQ(stream->unreadable_extrusions, 1);
}

// Something else has the same fields and a number that the class could have.
TEST(ExtrusionTest, DoesNotGuessTheNumberOfTheClass) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "First");
  for (int i = 0; i < 5; ++i) AppendU16(in.out, 0x8000 | kOtherTag);
  const uint32_t number = in.next();
  in.Extrusion({});
  in.Feature("moExtrusion_c", 40, "Second");
  const std::size_t begin = in.out.size();
  in.Extrusion({.end = 1});
  const Bytes copy(in.out.begin() + static_cast<std::ptrdiff_t>(begin) + 2,
                   in.out.end());
  AppendU16(in.out, 0x8000 | (number + 1));
  openswx::test::AppendAll(in.out, copy);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_TRUE(stream->features.at(1).extrusion);
  EXPECT_FALSE(stream->features.at(2).extrusion);
  EXPECT_EQ(stream->unreadable_extrusions, 1);
}

TEST(ExtrusionTest, DamagedStreams) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "Boss");
  in.Extrusion({.end = 6, .start = 5});
  in.Feature("moCut_c", 40, "Cut");
  in.Extrusion({.end = 1, .second_end = 1, .is_single = false});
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
