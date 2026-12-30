// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/face_history.h"

#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace openswfeat {
namespace {

constexpr uint32_t kTime = 1700000000;

std::vector<Feature> Features() {
  std::vector<Feature> result;
  for (const auto& [id, class_name] :
       {std::pair<uint32_t, std::string>{32, "moExtrusion_c"},
        {40, "moICE_c"},
        {47, "moLPattern_c"},
        {50, "moMirrorPattern_c"},
        {60, "moStock_c"},
        {61, "moSM3dBend_c"},
        {62, ""}}) {
    Feature feature;
    feature.id = FeatureId{id};
    feature.class_name = class_name;
    result.push_back(feature);
  }
  return result;
}

FaceHistory Read(const std::vector<uint32_t>& face_id) {
  return ReadFaceHistory(face_id, Features());
}

TEST(FaceHistoryTest, FaceOfOneFeature) {
  const auto history = Read({83, 40, kTime, 0, 2, 0xffffffff, 5});
  EXPECT_EQ(history.status, FaceHistoryStatus::kComplete);
  ASSERT_EQ(history.steps.size(), 1);
  const auto& step = history.steps[0];
  EXPECT_EQ(step.kind, 83);
  EXPECT_EQ(step.feature_id, FeatureId{40});
  EXPECT_EQ(step.time.time_since_epoch().count(), kTime);
  EXPECT_EQ(step.numbers, (std::vector<uint32_t>{2, 0xffffffff, 5}));
  EXPECT_EQ(step.feature_index, 1);
  EXPECT_FALSE(step.in_source_part);
}

TEST(FaceHistoryTest, MirroredPattern) {
  const auto history = Read({59, 50, kTime, 0,        //
                             57, 47, kTime, 0, 3, 0,  //
                             40, 32, kTime, 0, 1, 0});
  EXPECT_EQ(history.status, FaceHistoryStatus::kComplete);
  ASSERT_EQ(history.steps.size(), 3);
  EXPECT_EQ(history.steps[0].feature_index, 3);
  EXPECT_EQ(history.steps[1].feature_index, 2);
  EXPECT_EQ(history.steps[1].numbers, (std::vector<uint32_t>{3, 0}));
  EXPECT_EQ(history.steps[2].feature_index, 0);
}

// The source part has a feature 40 as well, but it is not the one of this part.
TEST(FaceHistoryTest, DerivedPart) {
  const auto history = Read({55, 60, kTime, 0, 57, 47, kTime, 0, 1, 0,  //
                             83, 40, kTime, 0, 2, 0xffffffff, 0});
  EXPECT_EQ(history.status, FaceHistoryStatus::kComplete);
  ASSERT_EQ(history.steps.size(), 3);
  EXPECT_EQ(history.steps[0].feature_index, 4);
  EXPECT_FALSE(history.steps[0].in_source_part);
  for (const std::size_t i : {1, 2}) {
    EXPECT_TRUE(history.steps[i].in_source_part);
    EXPECT_FALSE(history.steps[i].feature_index);
  }
}

TEST(FaceHistoryTest, BendIsNoDerivedPart) {
  const auto history = Read({55, 61, kTime, 0, 40, 32, kTime, 0, 1, 0});
  ASSERT_EQ(history.steps.size(), 2);
  EXPECT_FALSE(history.steps[1].in_source_part);
  EXPECT_EQ(history.steps[1].feature_index, 0);
  // It could be a derived part.
  const auto open = Read({55, 62, kTime, 0, 40, 32, kTime, 0, 1, 0});
  ASSERT_EQ(open.steps.size(), 2);
  EXPECT_TRUE(open.steps[1].in_source_part);
}

TEST(FaceHistoryTest, CurvePatternOfAnIndirectSide) {
  const auto history = Read({54, 50, kTime, 0, 1, 0,  //
                             56, 47, kTime, 0,        //
                             82, 32, kTime, 0, 3, 104, 1});
  EXPECT_EQ(history.status, FaceHistoryStatus::kComplete);
  ASSERT_EQ(history.steps.size(), 3);
  EXPECT_TRUE(IsMatedFace(history.steps,
                          {{"moCurvePatternSurfIdRep_c", 50, {1, 0}},
                           {"moIndirectSurfIdRep_c", 47, {}},
                           {"moSideFace3IntSurfIdRep_c", 32, {3, 104, 1}}}));
}

TEST(FaceHistoryTest, IncompleteLists) {
  const auto unknown = Read({99, 40, kTime, 0, 1, 2});
  EXPECT_EQ(unknown.status, FaceHistoryStatus::kUnknownKind);
  ASSERT_EQ(unknown.steps.size(), 1);
  EXPECT_EQ(unknown.steps[0].feature_index, 1);

  EXPECT_EQ(Read({}).status, FaceHistoryStatus::kMalformed);
  EXPECT_TRUE(Read({83, 40, kTime}).steps.empty());
  EXPECT_EQ(Read({83, 40, kTime, 0, 2}).status,
            FaceHistoryStatus::kMalformed);  // numbers missing
  EXPECT_EQ(Read({59, 50, kTime, 0}).status,
            FaceHistoryStatus::kMalformed);  // next missing
  EXPECT_EQ(Read({74, 32, kTime, 0, 1, 7}).status,
            FaceHistoryStatus::kMalformed);  // too long
  const auto absent = Read({74, 33, kTime, 0, 1});
  EXPECT_EQ(absent.status, FaceHistoryStatus::kComplete);
  EXPECT_FALSE(absent.steps[0].feature_index);
}

TEST(FaceHistoryTest, ComparesFaces) {
  const auto pattern = Read({59, 50, kTime, 0, 74, 40, kTime, 0, 7}).steps;
  ASSERT_EQ(pattern.size(), 2);
  EXPECT_TRUE(IsSameFace(pattern, pattern));
  auto other = pattern;
  // The place in the tree is not a part of the face.
  other[1].feature_index.reset();
  EXPECT_TRUE(IsSameFace(pattern, other));
  other[1].numbers = {8};
  EXPECT_FALSE(IsSameFace(pattern, other));
  other = pattern;
  other[0].time += std::chrono::seconds{1};
  EXPECT_FALSE(IsSameFace(pattern, other));
  EXPECT_FALSE(IsSameFace(pattern, std::span(pattern).first(1)));
  EXPECT_FALSE(IsSameFace({}, {}));
}

TEST(IsMatedFaceTest, FindsTheFaceOfAMate) {
  FaceStep pattern, side;
  pattern.feature_id = FeatureId{40};
  pattern.kind = 57;
  pattern.numbers = {2, 0};
  side.feature_id = FeatureId{32};
  side.kind = 74;
  side.numbers = {7};
  const std::vector<FaceStep> history{pattern, side};
  const openswx::MateFace mated{{"moLPatternSurfIdRep_c", 40, {2, 0}},
                                {"moFromSktEntSurfIdRep_c", 32, {7}}};
  EXPECT_TRUE(IsMatedFace(history, mated));
  EXPECT_FALSE(IsMatedFace(std::span(history).first(1), mated));
  EXPECT_FALSE(IsMatedFace({}, openswx::MateFace{}));
  auto other = mated;
  other[1].numbers = {8};
  EXPECT_FALSE(IsMatedFace(history, other));
  other = mated;
  other[1].feature_id = 33;
  EXPECT_FALSE(IsMatedFace(history, other));
  other = mated;
  other[1].class_name = "moFilletSurfIdRep_c";
  EXPECT_FALSE(IsMatedFace(history, other));
  other[1].class_name = "moOtherSurfIdRep_c";
  EXPECT_FALSE(IsMatedFace(history, other));
}

}  // namespace
}  // namespace openswfeat
