// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/sketch.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kInstance = 31;
constexpr std::array<double, 9> kQuarterTurn{0, -1, 0, 1, 0, 0, 0, 0, 1};

// A sketch with a block that has a line and a point.
SketchWriter Start() {
  SketchWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moProfileFeature_c", 30, "Sketch1");
  in.Feature("moSketchBlockInst_c", kInstance, "Block1-1");
  in.Feature("moSketchBlockDef_c", 32, "Block1");
  in.Count(3);
  in.Point(1, 1);
  in.Point(3, 1);
  in.Point(5, 6, 1);
  in.Count(1);
  in.Line(0, 1);
  return in;
}

void AppendOwnLine(SketchWriter& in) {
  in.Count(2);
  in.Point(7, 7);
  in.Point(8, 7);
  in.Count(1);
  in.Line(0, 1);
}

std::optional<Sketch> Read(SketchWriter in) {
  in.Placement(3, {}, {0, 0, 0});
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || stream->features.size() != 4) {
    ADD_FAILURE() << "The stream must have a sketch with a block";
    return {};
  }
  EXPECT_EQ(stream->sketches_without_geometry, 0);
  EXPECT_EQ(stream->unreadable_sketches, stream->features[1].sketch ? 0 : 1);
  return stream->features[1].sketch;
}

TEST(SketchBlockTest, MovesTheGeometryOfTheBlock) {
  auto in = Start();
  in.Block({.instance = kInstance});
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(
      sketch->curves,
      (std::vector<SketchCurve>{{SketchLine{{11, 21}, {13, 21}}, false}}));
  EXPECT_EQ(sketch->points, (std::vector<SketchPoint>{{15, 26}}));
  EXPECT_EQ(sketch->placement,
            (SketchPlacement{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}));
  EXPECT_EQ(sketch->constraints, SketchConstraints{});
}

TEST(SketchBlockTest, GeometryOfTheSketchIsInFront) {
  auto in = Start();
  AppendOwnLine(in);
  in.Block({.instance = kInstance});
  const auto sketch = Read(std::move(in));
  ASSERT_TRUE(sketch);
  EXPECT_EQ(sketch->curves, (std::vector<SketchCurve>{
                                {SketchLine{{7, 7}, {8, 7}}, false},
                                {SketchLine{{11, 21}, {13, 21}}, false}}));
}

TEST(SketchBlockTest, OtherBlocksAreUnreadable) {
  for (const StoredBlock& block :
       {StoredBlock{.instance = kInstance, .rotation = kQuarterTurn},
        StoredBlock{.instance = kInstance, .scale = 2},
        StoredBlock{.instance = kInstance, .count = 2},
        StoredBlock{.instance = kInstance + 1}}) {
    auto in = Start();
    in.Block(block);
    EXPECT_FALSE(Read(std::move(in)));
  }
}

TEST(SketchBlockTest, NeedsTheEntryOfTheBlock) { EXPECT_FALSE(Read(Start())); }

TEST(SketchBlockTest, GeometryBehindTheBlockIsUnreadable) {
  auto in = Start();
  in.Block({.instance = kInstance});
  AppendZeros(in.out, 40);
  AppendOwnLine(in);
  EXPECT_FALSE(Read(std::move(in)));
}

}  // namespace
}  // namespace openswfeat
