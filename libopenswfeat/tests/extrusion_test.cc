// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/extrusion.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "extrusion_stream.h"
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
                    EndCase{7, EndCondition::kUpToBody},
                    EndCase{8, EndCondition::kUnknown},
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

// The attributes of the only extrusion.
std::optional<Extrusion> ReadSingle(StoredExtrusion stored,
                                    const std::string& name = "moCut_c") {
  if (!stored.start) stored.start = 0;
  auto in = Start();
  in.Feature(name, 40, "Extrusion");
  in.Extrusion(stored);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || stream->features.size() != 2) return std::nullopt;
  return stream->features[1].extrusion;
}

TEST(ExtrusionTest, ReadsMerge) {
  for (const uint32_t stored : {0, 1}) {
    const auto extrusion = ReadSingle({.start_flags = {stored, 0, 0}});
    ASSERT_TRUE(extrusion);
    EXPECT_EQ(extrusion->merges_result, stored == 1);
  }
}

struct DraftCase {
  StoredDrafts stored;
  bool is_single;
  DraftType first;
  DraftType second;
};
class DraftTest : public testing::TestWithParam<DraftCase> {};

TEST_P(DraftTest, ReadsBothDirections) {
  const auto& [stored, is_single, first, second] = GetParam();
  const auto extrusion = ReadSingle({.is_single = is_single, .drafts = stored});
  ASSERT_TRUE(extrusion);
  EXPECT_EQ(extrusion->draft.type, first);
  EXPECT_EQ(extrusion->second_draft.type, second);
}
INSTANTIATE_TEST_SUITE_P(
    Values, DraftTest,
    testing::Values(
        DraftCase{{}, false, DraftType::kNone, DraftType::kNone},
        DraftCase{{{0, 0, 1, 1}}, false, DraftType::kNone, DraftType::kNone},
        DraftCase{{{1, 0, 1, 0}, {true, false}},
                  true,
                  DraftType::kOutward,
                  DraftType::kNone},
        DraftCase{{{1, 1, 0, 1}, {true, true}},
                  false,
                  DraftType::kInward,
                  DraftType::kOutward},
        DraftCase{{{0, 1, 1, 0}, {false, true}},
                  false,
                  DraftType::kNone,
                  DraftType::kInward},
        // The dimensions of drafts that are not used can remain.
        DraftCase{{{0, 0, 1, 1}, {true, true}},
                  false,
                  DraftType::kNone,
                  DraftType::kNone},
        // The second direction is not used.
        DraftCase{{{1, 1, 0, 0}, {true, true}},
                  true,
                  DraftType::kInward,
                  DraftType::kNone},
        // A draft needs its dimension.
        DraftCase{
            {{1, 0, 0, 0}}, false, DraftType::kUnknown, DraftType::kUnknown},
        DraftCase{{{2, 0, 0, 0}, {true, false}},
                  false,
                  DraftType::kUnknown,
                  DraftType::kUnknown}));

struct WallCase {
  uint32_t stored;
  WallType expected;
};
class WallTest : public testing::TestWithParam<WallCase> {};

TEST_P(WallTest, ReadsTypeAndCaps) {
  for (const bool has_caps : {false, true}) {
    const auto extrusion = ReadSingle(
        {.wall = StoredWall{.type = GetParam().stored, .has_caps = has_caps}},
        "moBossThin_c");
    ASSERT_TRUE(extrusion);
    EXPECT_EQ(extrusion->wall.type, GetParam().expected);
    EXPECT_EQ(extrusion->wall.cap_thickness.has_value(),
              has_caps && GetParam().expected != WallType::kUnknown);
  }
}
INSTANTIATE_TEST_SUITE_P(Values, WallTest,
                         testing::Values(WallCase{0, WallType::kOneSide},
                                         WallCase{1, WallType::kOtherSide},
                                         WallCase{2, WallType::kMidPlane},
                                         WallCase{3, WallType::kBothSides},
                                         WallCase{4, WallType::kUnknown}));

TEST(ExtrusionTest, WallOfThinClassIsNeverMissing) {
  const auto thin = ReadSingle({}, "moCutThin_c");
  const auto solid = ReadSingle({}, "moCut_c");
  ASSERT_TRUE(thin && solid);
  EXPECT_EQ(thin->wall.type, WallType::kUnknown);
  EXPECT_EQ(solid->wall.type, WallType::kNone);
}

TEST(ExtrusionTest, TakesSizesFromDimensions) {
  Extrusion extrusion;
  extrusion.draft.type = DraftType::kInward;
  extrusion.second_draft.type = DraftType::kOutward;
  extrusion.wall.type = WallType::kMidPlane;
  // D4 is not an angle, and the wall has no second side.
  internal::SetSizes({{"D3", Angle{0.1}},
                      {"D4", Length{0.2}},
                      {"D5", Length{0.001}},
                      {"D6", Length{0.002}}},
                     extrusion);
  EXPECT_EQ(extrusion.draft, (Draft{DraftType::kInward, 0.1}));
  EXPECT_EQ(extrusion.second_draft, Draft{DraftType::kOutward});
  EXPECT_EQ(extrusion.wall, (ThinWall{WallType::kMidPlane, 0.001}));

  Extrusion without;
  internal::SetSizes({{"D3", Angle{0.1}}, {"D5", Length{0.001}}}, without);
  EXPECT_EQ(without, Extrusion{});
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

// Reads the last of three features.
std::optional<Extrusion> ReadWithReferences(const StoredExtrusion& extrusion,
                                            const Bytes& configuration = {}) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "First");
  in.Extrusion({.start = 0});
  in.Feature("moExtrusion_c", 40, "Second");
  in.Extrusion({.start = 0});
  in.Feature("moCut_c", 50, "Third");
  in.Extrusion(extrusion);
  const auto stream = internal::ReadFeatureStream(in.out, configuration);
  if (!stream || stream->features.size() < 4) return std::nullopt;
  return stream->features[3].extrusion;
}

constexpr std::array<double, 3> kStoredPoint{0.005, -0.09, 0.03};
constexpr Point kPoint{0.005, -0.09, 0.03};

TEST(ExtrusionReferenceTest, ReadsFacesOfBothEndsAndOfTheStart) {
  const auto extrusion =
      ReadWithReferences({.end = 4,
                          .second_end = 5,
                          .is_single = false,
                          .start = 1,
                          .end_references = {{.feature = 32}, {.feature = 40}},
                          .start_reference = {{.feature = 32}}});
  ASSERT_TRUE(extrusion);
  EXPECT_EQ(extrusion->end_reference,
            (LimitReference{FeatureId{32}, std::nullopt}));
  EXPECT_EQ(extrusion->second_end_reference,
            (LimitReference{FeatureId{40}, std::nullopt}));
  EXPECT_EQ(extrusion->start_reference,
            (LimitReference{FeatureId{32}, std::nullopt}));
}

TEST(ExtrusionReferenceTest, ReadsTheSelectedDirection) {
  const auto extrusion =
      ReadWithReferences({.end = 4,
                          .is_reversed = true,
                          .start = 0,
                          .end_references = {{.feature = 40}},
                          .direction = {{.feature = 32}}});
  ASSERT_TRUE(extrusion);
  EXPECT_EQ(extrusion->end, EndCondition::kUpToSurface);
  EXPECT_TRUE(extrusion->is_reversed);
  ASSERT_TRUE(extrusion->direction);
  EXPECT_EQ(extrusion->direction->reference,
            (LimitReference{FeatureId{32}, std::nullopt}));
  EXPECT_EQ(extrusion->end_reference,
            (LimitReference{FeatureId{40}, std::nullopt}));
}

TEST(ExtrusionReferenceTest, DirectionWithoutAKnownFeature) {
  const auto extrusion =
      ReadWithReferences({.start = 0, .direction = {{.feature = 77}}});
  ASSERT_TRUE(extrusion);
  ASSERT_TRUE(extrusion->direction);
  EXPECT_FALSE(extrusion->direction->reference);
}

TEST(ExtrusionReferenceTest, EndsBehindTheDirectionMustBeCertain) {
  EXPECT_FALSE(ReadWithReferences(
      {.start = 0, .direction = {{.feature = 32}}, .direction_ends = 2}));
}

constexpr uint32_t kNoNumber = 0xffffffff;

// Feature, kind and numbers of each step.
using Steps =
    std::vector<std::tuple<uint32_t, uint32_t, std::vector<uint32_t>>>;

Steps ReadFace(const std::vector<StoredStep>& face,
               const Bytes& configuration = {}) {
  const auto extrusion = ReadWithReferences(
      {.end = 4,
       .start = 0,
       .end_references = {{.feature = face.front().feature, .face = face}}},
      configuration);
  Steps result;
  if (!extrusion || !extrusion->end_reference) {
    ADD_FAILURE() << "no reference";
    return result;
  }
  // The feature is always known.
  EXPECT_EQ(extrusion->end_reference->feature_id,
            FeatureId{face.front().feature});
  for (const auto& step : extrusion->end_reference->face) {
    EXPECT_EQ(step.time.time_since_epoch().count(), 0x6b33861f);
    result.emplace_back(step.feature_id.value, step.kind, step.numbers);
  }
  return result;
}

TEST(ReferencedFaceTest, HasTheStepsOfTheFace) {
  EXPECT_EQ(ReadFace({{"moEndFace3IntSurfIdRep_c", 32, {1, 0, 0}}}),
            (Steps{{32, 81, {1, 0, 0}}}));
  EXPECT_EQ(ReadFace({{"moFromSktEnt3IntSurfIdRep_c", 32, {5, kNoNumber, 0}}}),
            (Steps{{32, 83, {5, kNoNumber, 0}}}));
  EXPECT_EQ(ReadFace({{"moLPatternSurfIdRep_c", 40, {2, 0}},
                      {"moFromSktEntSurfIdRep_c", 32, {7}}}),
            (Steps{{40, 57, {2, 0}}, {32, 74, {7}}}));
}

TEST(ReferencedFaceTest, KnowsTheFeatureOfEachStep) {
  const auto extrusion = ReadWithReferences(
      {.end = 4,
       .start = 0,
       .end_references = {{.feature = 40,
                           .face = {{"moMirPatternSurfIdRep_c", 40, {}},
                                    {"moEndFaceSurfIdRep_c", 32, {1, 0}}}}}});
  ASSERT_TRUE(extrusion && extrusion->end_reference);
  const auto& face = extrusion->end_reference->face;
  ASSERT_EQ(face.size(), 2);
  EXPECT_EQ(face[0].feature_index, 2);
  EXPECT_EQ(face[1].feature_index, 1);
}

TEST(ReferencedFaceTest, AbsentIfTheClassIsNotKnown) {
  EXPECT_EQ(ReadFace({{"moBackDraftSurfIdRep_c", 32, {1}}}), Steps{});
  EXPECT_EQ(ReadFace({{uint32_t{20}, 32, {1}}}), Steps{});
  // A pattern without the face that it repeats, and a face with one inside.
  EXPECT_EQ(ReadFace({{"moLPatternSurfIdRep_c", 32, {1, 0}}}), Steps{});
  EXPECT_EQ(ReadFace({{"moEndFaceSurfIdRep_c", 32, {1, 0}},
                      {"moFromSktEntSurfIdRep_c", 32, {7}}}),
            Steps{});
}

// The stream of the configuration shows the names, but not the numbers.
Bytes Declarations(const std::vector<std::string>& names) {
  ObjectWriter in(1);
  for (const auto& name : names) {
    in.Object(name);
    AppendZeros(in.out, 8);
  }
  return in.out;
}

TEST(ReferencedFaceTest, FindsClassesOfTheConfiguration) {
  constexpr uint32_t kEarlier = 20;
  const auto read = [&](const std::vector<std::string>& names,
                        const std::vector<uint32_t>& numbers) {
    return ReadFace({{kEarlier, 32, numbers}}, Declarations(names));
  };
  const std::string side = "moFromSktEntSurfIdRep_c",
                    end = "moEndFaceSurfIdRep_c",
                    side3 = "moFromSktEnt3IntSurfIdRep_c",
                    end3 = "moEndFace3IntSurfIdRep_c",
                    bend = "moUnBendSurfIdRep_c";
  EXPECT_EQ(read({side}, {7}), (Steps{{32, 74, {7}}}));
  // The next face shows how many numbers there are.
  EXPECT_EQ(read({side, end, side3}, {7}), (Steps{{32, 74, {7}}}));
  EXPECT_EQ(read({side, end, side3}, {1, 0}), (Steps{{32, 40, {1, 0}}}));
  EXPECT_EQ(read({side3, end3}, {1, 0, 0}), (Steps{{32, 81, {1, 0, 0}}}));
  EXPECT_EQ(read({side3, end3}, {1, kNoNumber, 0}), Steps{});
  EXPECT_EQ(read({end, bend}, {1, 0}), Steps{});
  EXPECT_EQ(read({side, "moBackDraftSurfIdRep_c"}, {7}), Steps{});
}

TEST(ExtrusionReferenceTest, ReferenceOfOnlyTheSecondEnd) {
  const auto extrusion =
      ReadWithReferences({.end = 0,
                          .second_end = 4,
                          .is_single = false,
                          .start = 0,
                          .end_references = {{.feature = 40}}});
  ASSERT_TRUE(extrusion);
  EXPECT_FALSE(extrusion->end_reference);
  ASSERT_TRUE(extrusion->second_end_reference);
  EXPECT_EQ(extrusion->second_end_reference->feature_id, FeatureId{40});
}

TEST(ExtrusionReferenceTest, VertexOnlyHasThePoint) {
  const auto extrusion = ReadWithReferences(
      {.end = 3,
       .start = 0,
       .end_references = {{.feature = 40, .point = kStoredPoint}}});
  ASSERT_TRUE(extrusion);
  EXPECT_EQ(extrusion->end_reference, (LimitReference{std::nullopt, kPoint}));
}

TEST(ExtrusionReferenceTest, SketchPointHasTheSketchAndThePoint) {
  const auto extrusion = ReadWithReferences(
      {.end = 0,
       .start = 2,
       .start_reference = {
           {.feature = 40, .is_on_body = false, .point = kStoredPoint}}});
  ASSERT_TRUE(extrusion);
  EXPECT_EQ(extrusion->start_reference,
            (LimitReference{FeatureId{40}, kPoint}));
}

TEST(ExtrusionReferenceTest, AbsentIfNotCertain) {
  using References = std::vector<StoredReferenceFields>;
  const std::pair<const char*, References> cases[] = {
      {"none stored", {}},
      {"more than ends", {{.feature = 32}, {.feature = 40}}},
      {"not a feature", {{.feature = 77}}},
      {"the extrusion itself", {{.feature = 50}}},
      {"old plane", {{.feature = 40, .is_on_body = false, .version = 5000}}},
  };
  for (const auto& [name, references] : cases) {
    const auto extrusion = ReadWithReferences(
        {.end = 4, .start = 0, .end_references = references});
    ASSERT_TRUE(extrusion) << name;
    EXPECT_EQ(extrusion->end, EndCondition::kUpToSurface) << name;
    EXPECT_FALSE(extrusion->end_reference) << name;
  }
}

// Files of all versions have the same numbers.
TEST(ExtrusionReferenceTest, OldFilesHaveThePoint) {
  for (const uint16_t version : {uint16_t{5000}, uint16_t{0}}) {
    const auto extrusion = ReadWithReferences(
        {.end = 3,
         .start = 0,
         .end_references = {
             {.feature = 40, .point = kStoredPoint, .version = version}}});
    ASSERT_TRUE(extrusion);
    EXPECT_EQ(extrusion->end_reference, (LimitReference{std::nullopt, kPoint}));
  }
}

TEST(ExtrusionReferenceTest, DamagedPointIsAbsent) {
  constexpr double kNotANumber = std::numeric_limits<double>::quiet_NaN();
  const StoredReferenceFields cases[] = {
      {.feature = 40, .point = {{0.0, kNotANumber, 0.0}}},
      {.feature = 40, .point = {{0.0, 0.0, 1e30}}},
  };
  for (const auto& reference : cases) {
    const auto extrusion = ReadWithReferences(
        {.end = 3, .start = 0, .end_references = {reference}});
    ASSERT_TRUE(extrusion);
    EXPECT_FALSE(extrusion->end_reference);
  }
}

// The stream can end anywhere.
TEST(ExtrusionReferenceTest, TruncatedStream) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "First");
  in.Extrusion({.start = 0});
  in.Feature("moCut_c", 40, "Second");
  const std::size_t begin = in.out.size();
  in.Extrusion({.end = 3,
                .start = 2,
                .end_references = {{.feature = 32, .point = kStoredPoint}},
                .start_reference = {{.feature = 32, .point = kStoredPoint}}});
  for (std::size_t size = begin; size < in.out.size(); ++size) {
    const auto stream =
        internal::ReadFeatureStream(std::span(in.out).first(size));
    ASSERT_TRUE(stream) << size;
  }
}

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

TEST(ExtrusionTest, DraftsProveTheStart) {
  for (const auto& [drafts, expected] :
       {std::pair{StoredDrafts{}, StartCondition::kOffset},
        std::pair{StoredDrafts{.flags = {1, 0, 0, 0}},
                  StartCondition::kUnknown}}) {
    auto in = Start();
    in.Feature("moExtrusion_c", 32, "First");
    in.Extrusion({.start = 0});
    in.Feature("moCut_c", 40, "Second");
    in.Extrusion({.start = 5, .start_flags = {0, 0, 0}, .drafts = drafts});
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream && stream->features.at(2).extrusion);
    EXPECT_EQ(stream->features[2].extrusion->start, expected);
  }
}

TEST(ExtrusionTest, ReadsTheStartOfAnExtrusionUpToABody) {
  constexpr uint32_t kAnyNumber = 1260;
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "First");
  in.Extrusion({.start = 0});
  in.Feature("moExtrusion_c", 40, "Second");
  in.Extrusion({.start = 5});
  in.Feature("moExtrusion_c", 50, "Third");
  in.Extrusion({.end = 7, .start = 5, .start_flags = {0, kAnyNumber, 0}});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream && stream->features.at(3).extrusion);
  const auto& extrusion = *stream->features[3].extrusion;
  EXPECT_EQ(extrusion.end, EndCondition::kUpToBody);
  EXPECT_EQ(extrusion.start, StartCondition::kOffset);
  EXPECT_FALSE(extrusion.merges_result);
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

// The object of the first depth behind them proves two blind directions.
TEST(ExtrusionTest, RecognisesTwoBlindDirectionsWithDimensions) {
  const auto append = [](ExtrusionWriter& in, const std::string& shown) {
    in.Object("moEndSpec_c");
    AppendZeros(in.out, 24);
    in.Object(shown);
    AppendZeros(in.out, 40);
  };
  for (const std::string shown : {"moDisplayDistanceDim_c", "moOther_c"}) {
    auto in = Start();
    in.Object("moOther_c");
    in.Feature("moExtrusion_c", 32, "Boss");
    append(in, "moDisplayDistanceDim_c");
    in.Feature("moCut_c", 40, "Cut");
    append(in, shown);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const auto& cut = stream->features.at(2).extrusion;
    ASSERT_EQ(cut.has_value(), shown == "moDisplayDistanceDim_c");
    if (cut) {
      EXPECT_EQ(cut->end, EndCondition::kBlind);
      EXPECT_EQ(cut->second_end, EndCondition::kBlind);
    }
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
