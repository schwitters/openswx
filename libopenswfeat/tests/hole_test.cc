// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/hole.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

const std::string kHole = "moHoleWzd_c";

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
        EndCase{7, StoredReference::kNone, EndCondition::kUnknown},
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

TEST(HoleTest, DamagedStreams) {
  auto in = Start();
  in.Feature(kHole, 30, "First");
  in.Hole({.end = 4, .reference = StoredReference::kFace});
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
