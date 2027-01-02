// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/sheet_metal.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kBaseId = 32, kLaterId = 77;
const std::vector<StoredStep> kTop{
    {"moEndFace3IntSurfIdRep_c", kBaseId, {1, 0, 0}}};
const std::vector<StoredStep> kLeft{
    {"moFromSktEnt3IntSurfIdRep_c", kBaseId, {5, 0xffffffff, 0}}};
// Made by a feature that is not in front of the rip.
const std::vector<StoredStep> kLater{
    {"moEndFace3IntSurfIdRep_c", kLaterId, {1, 0, 0}}};

struct StoredRip {
  /// One for each edge.
  std::vector<uint32_t> directions{2};
  std::vector<StoredStep> second_face = kLeft;
  /// The number in front of the edges if it is not theirs.
  std::optional<uint32_t> count;
  double gap = 0.0001;
  uint16_t behind_direction = 0;
};

class RipWriter : public EdgeWriter {
 public:
  RipWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moSMBaseFlange_c", kBaseId, "Base");
    Extrusion({.start = 0});
  }

  void Rip(const StoredRip& rip) {
    Feature("moRip_c", 50, "Rip");
    AppendU16(out, rip.count.value_or(rip.directions.size()));
    for (const uint32_t direction : rip.directions) {
      Object("smRipEdgeDirEntry_c");
      Object("moCompEdge_c");
      Tag(kOtherTag);
      AppendU32(out, 2);
      AppendZeros(out, 39);
      out.insert(out.end(), 16, 0xff);
      AppendZeros(out, 20);
      AppendU32(out, 18000);
      AppendZeros(out, 1);
      Edge({.faces = {kTop, rip.second_face}});
      AppendZeros(out, 30);
      AppendU32(out, direction);
      AppendU16(out, rip.behind_direction);
    }
    Tag(kOtherTag);
    AppendU16(out, 1);
    AppendU16(out, 200);
    Number(rip.gap);
    AppendU16(out, 0);
  }
};

struct Result {
  std::optional<Rip> rip;
  std::size_t incomplete = 0;
};

Result Read(const std::vector<StoredRip>& rips) {
  RipWriter in;
  for (const auto& rip : rips) in.Rip(rip);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream) return {};
  return {stream->features.back().rip, stream->incomplete_sheet_metal};
}
Result Read(const StoredRip& rip) { return Read(std::vector{rip}); }

// The base flange of the stream has no parameters.
std::size_t CountOthers() {
  RipWriter in;
  const auto stream = internal::ReadFeatureStream(in.out);
  return stream ? stream->incomplete_sheet_metal : 0;
}

TEST(RipTest, HasItsEdgesAndGap) {
  const auto read = Read(StoredRip{});
  ASSERT_TRUE(read.rip);
  EXPECT_EQ(read.rip->gap, 0.0001);
  ASSERT_EQ(read.rip->edges.size(), 1);
  const auto& edge = read.rip->edges[0].edge;
  EXPECT_EQ(edge.first_face.front().feature_id, FeatureId{kBaseId});
  EXPECT_EQ(edge.second_face.front().numbers.front(), 5);
  EXPECT_TRUE(edge.first_face.front().feature_index);
  EXPECT_EQ(read.incomplete, CountOthers());
}

TEST(RipTest, EachEdgeHasItsDirection) {
  const auto read = Read(StoredRip{.directions = {0, 1, 2, 0}});
  ASSERT_TRUE(read.rip);
  std::vector<RipDirection> directions;
  for (const auto& edge : read.rip->edges) directions.push_back(edge.direction);
  EXPECT_EQ(directions,
            (std::vector{RipDirection::kCurrent, RipDirection::kOther,
                         RipDirection::kBoth, RipDirection::kCurrent}));
}

TEST(RipTest, UncertainEdgesAreCounted) {
  const auto read =
      Read(StoredRip{.directions = {0, 1}, .second_face = kLater});
  ASSERT_TRUE(read.rip);
  EXPECT_TRUE(read.rip->edges.empty());
  EXPECT_EQ(read.rip->unreadable, 2);
  EXPECT_EQ(read.incomplete, CountOthers() + 1);
}

TEST(RipTest, UncertainSettingsAreReported) {
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  const std::vector<StoredRip> rips{
      {.directions = {}}, {.directions = {3}}, {.directions = {3, 1}},
      {.count = 2},       {.gap = 0},          {.gap = -0.001},
      {.gap = 2},         {.gap = kNan},       {.behind_direction = 7}};
  for (std::size_t i = 0; i < rips.size(); ++i) {
    const auto read = Read(rips[i]);
    EXPECT_FALSE(read.rip) << i;
    EXPECT_EQ(read.incomplete, CountOthers() + 1) << i;
  }
}

TEST(RipTest, CopiesMustAgree) {
  EXPECT_TRUE(Read({StoredRip{}, StoredRip{}}).rip);
  EXPECT_FALSE(Read({StoredRip{}, StoredRip{.gap = 0.0002}}).rip);
}

}  // namespace
}  // namespace openswfeat
