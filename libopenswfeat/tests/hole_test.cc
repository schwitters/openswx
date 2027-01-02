// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/hole.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

const std::string kHole = "moHoleWzd_c";
const std::vector<StoredStep> kFace{
    {"moEndFace3IntSurfIdRep_c", 32, {0, 1, 0}}};

HoleWriter Start() {
  HoleWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  return in;
}

struct EndCase {
  uint32_t stored;
  StoredReference reference;
  EndCondition expected;
};
class HoleEndTest : public testing::TestWithParam<EndCase> {};

// The class of the reference is declared by the first hole.
TEST_P(HoleEndTest, ReadsEachHole) {
  auto in = Start();
  for (const uint32_t id : {30, 40, 50}) {
    in.Feature(kHole, id, "Hole" + std::to_string(id));
    in.Hole({.end = GetParam().stored, .reference = GetParam().reference});
  }
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->unreadable_holes, 0);
  ASSERT_EQ(stream->features.size(), 4);
  EXPECT_FALSE(stream->features[0].hole);
  for (std::size_t i = 1; i < 4; ++i)
    EXPECT_EQ(stream->features[i].hole, Hole{GetParam().expected}) << i;
}
INSTANTIATE_TEST_SUITE_P(
    Values, HoleEndTest,
    testing::Values(
        EndCase{0, StoredReference::kNone, EndCondition::kBlind},
        EndCase{1, StoredReference::kNone, EndCondition::kThroughAll},
        EndCase{1, StoredReference::kFace, EndCondition::kThroughAll},
        EndCase{2, StoredReference::kFace, EndCondition::kThroughNext},
        EndCase{3, StoredReference::kVertex, EndCondition::kUpToVertex},
        EndCase{4, StoredReference::kFace, EndCondition::kUpToSurface},
        EndCase{5, StoredReference::kFace, EndCondition::kOffsetFromSurface},
        EndCase{7, StoredReference::kNone, EndCondition::kUpToBody},
        EndCase{8, StoredReference::kNone, EndCondition::kUnknown},
        EndCase{11, StoredReference::kNone, EndCondition::kUpToNext}));

TEST(HoleTest, SkipsWhatIsStoredInside) {
  auto in = Start();
  in.Feature(kHole, 30, "Hole");
  in.Feature("moProfileFeature_c", 31, "Sketch");
  in.Feature("moAlignGroup_c", 32, "Group");
  in.Feature("moCosmeticThread_c", 33, "Thread");
  in.Hole({.end = 1});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->features.at(1).hole, Hole{EndCondition::kThroughAll});
}

TEST(HoleTest, DoesNotTakeTheEndOfAnotherFeature) {
  auto in = Start();
  in.Feature(kHole, 30, "Hole");
  in.Feature("Fillet_c", 40, "Fillet");
  in.Hole({.end = 1});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  for (const auto& feature : stream->features) EXPECT_FALSE(feature.hole);
  EXPECT_EQ(stream->unreadable_holes, 1);
}

TEST(HoleTest, NeedsZerosNamesAndKnownFields) {
  for (const StoredHole& hole :
       {StoredHole{.end = 1, .zeros = 10}, StoredHole{.end = 1000},
        StoredHole{.end = 1, .type = 5000},
        StoredHole{.end = 1, .names = {"Hole Dia."}}}) {
    auto in = Start();
    in.Feature(kHole, 30, "Hole");
    in.Hole(hole);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_FALSE(stream->features.at(1).hole);
    EXPECT_EQ(stream->unreadable_holes, 1);
  }
}

TEST(HoleTest, CanHaveATextInFrontOfTheEnd) {
  for (const auto& [zeros, is_readable] :
       {std::pair{std::size_t{14}, true}, {18, true}, {12, false}}) {
    for (const auto reference :
         {StoredReference::kNone, StoredReference::kFace}) {
      auto in = Start();
      in.Feature(kHole, 30, "Hole");
      in.Hole({.end = 1,
               .reference = reference,
               .zeros = zeros,
               .text_in_front = "0A1B2C3D"});
      const auto stream = internal::ReadFeatureStream(in.out);
      ASSERT_TRUE(stream);
      EXPECT_EQ(stream->features.at(1).hole.has_value(), is_readable) << zeros;
      if (is_readable)
        EXPECT_EQ(stream->features.at(1).hole, Hole{EndCondition::kThroughAll});
    }
  }
}

// The same hole can be stored several times.
TEST(HoleTest, DoesNotChooseBetweenDifferentEnds) {
  for (const uint32_t second_end : {0, 1}) {
    auto in = Start();
    for (const uint32_t end : {uint32_t{0}, second_end}) {
      in.Feature(kHole, 30, "Hole");
      in.Hole({.end = end});
    }
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(stream->features.at(1).hole.has_value(), second_end == 0);
    EXPECT_EQ(stream->unreadable_holes, second_end);
  }
}

// The class of the reference is declared by the first hole.
TEST(HoleReferenceTest, ReadsFaceAndVertex) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "Block");
  in.Feature(kHole, 40, "Face");
  in.Hole({.end = 4,
           .reference = StoredReference::kFace,
           .fields = {{.feature = 32, .face = kFace}}});
  in.Feature(kHole, 50, "Vertex");
  in.Hole({.end = 3,
           .reference = StoredReference::kVertex,
           .fields = {{.feature = 32, .point = {{0.5, 0, -0.25}}}}});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 4);
  const auto& face = stream->features[2].hole;
  ASSERT_TRUE(face && face->end_reference);
  EXPECT_EQ(face->end, EndCondition::kUpToSurface);
  EXPECT_EQ(face->end_reference->feature_id, FeatureId{32});
  EXPECT_FALSE(face->end_reference->point);
  ASSERT_EQ(face->end_reference->face.size(), 1);
  EXPECT_EQ(face->end_reference->face[0].numbers,
            (std::vector<uint32_t>{0, 1, 0}));
  EXPECT_EQ(face->end_reference->face[0].feature_index, 1);
  EXPECT_EQ(stream->features[3].hole,
            (Hole{EndCondition::kUpToVertex,
                  LimitReference{std::nullopt, Point{0.5, 0, -0.25}}}));
}

// A hole keeps the face when its end is changed to another condition.
TEST(HoleReferenceTest, AbsentIfTheEndHasNone) {
  auto in = Start();
  in.Feature("moExtrusion_c", 32, "Block");
  in.Feature(kHole, 40, "Hole");
  in.Hole({.end = 1,
           .reference = StoredReference::kFace,
           .fields = {{.feature = 32}}});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->features.at(2).hole, Hole{EndCondition::kThroughAll});
}

TEST(HoleReferenceTest, AbsentIfTheFeatureIsNotInFront) {
  auto in = Start();
  in.Feature(kHole, 40, "Hole");
  in.Hole({.end = 4,
           .reference = StoredReference::kFace,
           .fields = {{.feature = 32}}});
  in.Feature("moExtrusion_c", 32, "Block");
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->features.at(1).hole, Hole{EndCondition::kUpToSurface});
}

// The same hole can be stored several times.
TEST(HoleReferenceTest, AbsentIfStoredWithDifferentOnes) {
  for (const uint32_t second : {32, 33}) {
    auto in = Start();
    in.Feature("moExtrusion_c", 32, "First");
    in.Feature("moExtrusion_c", 33, "Second");
    for (const uint32_t feature : {uint32_t{32}, second}) {
      in.Feature(kHole, 40, "Hole");
      in.Hole({.end = 4,
               .reference = StoredReference::kFace,
               .fields = {{.feature = feature}}});
    }
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const auto& hole = stream->features.at(3).hole;
    ASSERT_TRUE(hole);
    EXPECT_EQ(hole->end, EndCondition::kUpToSurface);
    EXPECT_EQ(hole->end_reference.has_value(), second == 32);
    EXPECT_EQ(stream->unreadable_holes, 0);
  }
}

// An assembly with a hole that can change one component.
HoleWriter HoleInAssembly(const StoredHole& hole) {
  constexpr uint32_t kListTag = 8;
  auto in = Start();
  in.Feature(kHole, 30, "Hole");
  in.Object("moAsmFeatData_c");
  AppendU32(in.out, 1);
  in.Tag(kListTag);
  AppendU16(in.out, 0);
  in.Hole(hole);
  return in;
}

TEST(HoleInAssemblyTest, ReadsTheEndBehindTheComponents) {
  for (const uint32_t is_limited : {0, 1})
    for (const uint32_t propagates : {0, 1})
      for (const auto reference :
           {StoredReference::kNone, StoredReference::kFace,
            StoredReference::kVertex}) {
        const auto in = HoleInAssembly({.end = 1,
                                        .reference = reference,
                                        .component = 129,
                                        .options = {{is_limited, propagates}}});
        const auto stream = internal::ReadFeatureStream(in.out);
        ASSERT_TRUE(stream);
        EXPECT_EQ(stream->unreadable_holes, 0);
        EXPECT_EQ(stream->features.at(1).hole, Hole{EndCondition::kThroughAll});
      }
}

TEST(HoleInAssemblyTest, SkipsALargePackedShape) {
  const auto in = HoleInAssembly({.end = 1,
                                  .reference = StoredReference::kFace,
                                  .component = 129,
                                  .options = {{1, 0}},
                                  .packed_size = 5000});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->features.at(1).hole, Hole{EndCondition::kThroughAll});
}

TEST(HoleInAssemblyTest, NeedsKnownOptions) {
  const auto in = HoleInAssembly({.end = 1, .options = {{2, 0}}});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_FALSE(stream->features.at(1).hole);
  EXPECT_EQ(stream->unreadable_holes, 1);
}

// Without components, the same bytes are not the end of a hole.
TEST(HoleInAssemblyTest, PartsHaveNoComponents) {
  for (const StoredHole& hole :
       {StoredHole{.end = 1, .options = {{1, 0}}},
        StoredHole{
            .end = 1, .reference = StoredReference::kFace, .component = 129}}) {
    auto in = Start();
    in.Feature(kHole, 30, "Hole");
    in.Hole(hole);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_FALSE(stream->features.at(1).hole);
    EXPECT_EQ(stream->unreadable_holes, 1);
  }
}

TEST(HoleTest, DamagedStreams) {
  auto in = Start();
  in.Feature(kHole, 30, "First");
  in.Hole({.end = 4,
           .reference = StoredReference::kFace,
           .fields = {{.feature = 22, .face = kFace}}});
  in.Feature(kHole, 40, "Second");
  in.Hole({.end = 3, .reference = StoredReference::kVertex});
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
