// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/pattern.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kHoleId = 30, kGuideId = 31, kFaceId = 32, kPatternId = 40;
constexpr uint32_t kListTag = 0x8009;
constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
const std::vector<Point> kFirstGroup{{0.01, 0, 0}, {0, 0.01, 0}};
const std::vector<Point> kSecondGroup{{0.02, 0, 0}};

struct StoredFill {
  bool has_direction = true;
  uint32_t has_loops = 1;
  uint32_t shape = 0;
  uint16_t boundaries = 1;
  /// The number in front of them if it is not theirs.
  std::optional<uint16_t> boundary_count;
  double distance = 0.02;
  double spacing = 0.01;
  double margin = 0.003;
  /// The second dimension with this name behind the boundaries.
  bool repeats_margin = false;
  uint32_t number = 4;
  std::vector<std::vector<Point>> groups{kFirstGroup, kSecondGroup};
  double weight = 1.0;
  uint32_t mode = 1;
  bool has_skipped = false;
};

class FillWriter : public DimensionWriter {
 public:
  explicit FillWriter(const StoredFill& fill) {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moHoleWzd_c", kHoleId, "Hole");
    const uint32_t hole = next() - 2;  // The name is an object, too.
    Feature("moRefAxis_c", kGuideId, "Guide");
    Feature("moRefPlane_c", kFaceId, "Area");
    Feature("moAPattern_c", kPatternId, "Pattern");
    Repeated(hole, fill);
    if (fill.has_direction) Plane(kGuideId);
    Length("D5", 0);
    Length("D6", 0);
    Boundaries(fill);
    Sizes(fill);
    Groups(fill);
    Length("D7", 1);
  }

 private:
  void Repeated(uint32_t hole, const StoredFill& fill) {
    AppendU16(out, kListTag);
    AppendU16(out, 1);
    AppendU16(out, hole);
    AppendU16(out, kListTag);
    AppendU16(out, 0);
    AppendU32(out, 1);
    if (fill.has_skipped) {
      Object("suObArray");
      AppendU16(out, 1);
      Object("moLPatternItemId_c");
      AppendU32(out, 2);
      AppendU32(out, 0xffffffff);
      AppendZeros(out, 9);
    } else {
      AppendU16(out, 0);
    }
    AppendU32(out, fill.mode);
    AppendZeros(out, 1);
    AppendU16(out, kListTag);
    AppendZeros(out, 20);
  }
  void Plane(uint32_t feature) {
    Object("moPlaneRef_w");
    Object("moCompRefPlane_c");
    Tag(kOtherTag);
    ReferenceFields({.feature = feature, .is_on_body = false});
  }
  void Boundaries(const StoredFill& fill) {
    AppendZeros(out, 20);
    AppendU32(out, fill.has_loops);
    AppendU16(out, fill.boundary_count.value_or(fill.boundaries));
    for (uint16_t i = 0; i < fill.boundaries; ++i) Plane(kFaceId);
    AppendU32(out, 77);
    AppendU32(out, 1);
    AppendU32(out, fill.shape);
  }
  void Sizes(const StoredFill& fill) {
    if (fill.has_loops == 0) {
      Length("D1", fill.spacing);
      ShownDimension();
      Dimension("AngularDim_c", "moAngleParameter_c", "D2", 0.5, 1);
      AppendZeros(out, 20);
    } else {
      Length("D4", fill.distance);
      Length("D5", fill.spacing);
    }
    Length("D3", fill.margin);
    if (fill.repeats_margin) Length("D3", fill.margin);
    Count("D9", fill.number, 1);
    AppendZeros(out, 20);
  }
  void Length(const std::string& name, double value) {
    ShownDimension();
    Dimension("ParallelPlaneDistanceDim_c", "moLengthParameter_c", name, value,
              1);
    AppendZeros(out, 20);
  }
  void Groups(const StoredFill& fill) {
    AppendU32(out, fill.groups.size());
    uint32_t number = fill.groups.size();
    for (const auto& group : fill.groups) {
      AppendU32(out, number--);
      AppendU32(out, group.size());
      for (const auto& point : group) Instance(point, fill.weight);
    }
    AppendZeros(out, 1);
  }
  void Instance(const Point& point, double weight) {
    AppendU32(out, 3);
    AppendZeros(out, 1);
    for (const double value : {point.x, point.y, point.z, weight})
      Number(value);
    AppendZeros(out, 1);
  }
};

struct Result {
  std::optional<FillPattern> pattern;
  std::size_t incomplete = 0;
};

Result Read(const Bytes& data) {
  const auto stream = internal::ReadFeatureStream(data);
  if (!stream) return {};
  return {stream->features.back().fill_pattern, stream->incomplete_patterns};
}
Result Read(const StoredFill& fill) { return Read(FillWriter(fill).out); }

TEST(FillPatternTest, HasLoopsAroundTheOriginal) {
  const auto read = Read(StoredFill{});
  ASSERT_TRUE(read.pattern);
  const auto& pattern = *read.pattern;
  EXPECT_EQ(pattern.layout, FillLayout::kCircular);
  EXPECT_EQ(pattern.direction.feature_id, FeatureId{kGuideId});
  ASSERT_EQ(pattern.boundaries.size(), 1);
  EXPECT_EQ(pattern.boundaries[0].feature_id, FeatureId{kFaceId});
  EXPECT_EQ(pattern.loop_spacing, 0.02);
  EXPECT_EQ(pattern.spacing, 0.01);  // the second dimension D5
  EXPECT_EQ(pattern.margin, 0.003);
  EXPECT_FALSE(pattern.stagger_angle);
  EXPECT_EQ(pattern.copies_geometry, false);
  EXPECT_EQ(pattern.instances,
            (std::vector<Point>{{0.01, 0, 0}, {0, 0.01, 0}, {0.02, 0, 0}}));
  EXPECT_EQ(read.incomplete, 0);
}

TEST(FillPatternTest, LoopsHaveAShape) {
  const auto square = Read(StoredFill{.shape = 1});
  ASSERT_TRUE(square.pattern);
  EXPECT_EQ(square.pattern->layout, FillLayout::kSquare);
  const auto polygon = Read(StoredFill{.shape = 2, .boundaries = 3, .mode = 2});
  ASSERT_TRUE(polygon.pattern);
  EXPECT_EQ(polygon.pattern->layout, FillLayout::kPolygon);
  EXPECT_EQ(polygon.pattern->boundaries.size(), 3);
  EXPECT_EQ(polygon.pattern->copies_geometry, true);
  EXPECT_EQ(polygon.incomplete, 0);
}

TEST(FillPatternTest, PerforationsHaveRows) {
  for (const uint32_t shape : {0, 1, 2}) {
    const auto read = Read(StoredFill{.has_loops = 0, .shape = shape});
    ASSERT_TRUE(read.pattern);
    EXPECT_EQ(read.pattern->layout, FillLayout::kPerforation);
    EXPECT_EQ(read.pattern->spacing, 0.01);
    EXPECT_EQ(read.pattern->stagger_angle, 0.5);
    EXPECT_FALSE(read.pattern->loop_spacing);
    EXPECT_EQ(read.incomplete, 0);
  }
}

TEST(FillPatternTest, UncertainAreasAreNotRead) {
  for (const auto& fill :
       {StoredFill{.has_loops = 2}, StoredFill{.shape = 3},
        StoredFill{.boundaries = 0}, StoredFill{.boundary_count = 2},
        StoredFill{.boundaries = 2, .boundary_count = 1}}) {
    const auto read = Read(fill);
    EXPECT_FALSE(read.pattern);
    EXPECT_EQ(read.incomplete, 1);
  }
}

TEST(FillPatternTest, UncertainInstancesAreAbsent) {
  for (const auto& fill :
       {StoredFill{.number = 5}, StoredFill{.groups = {}},
        StoredFill{.groups = {{{kNan, 0, 0}}}}, StoredFill{.weight = 2},
        StoredFill{.has_skipped = true}}) {
    const auto read = Read(fill);
    ASSERT_TRUE(read.pattern);
    EXPECT_FALSE(read.pattern->instances);
    EXPECT_EQ(read.incomplete, 1);
  }
}

TEST(FillPatternTest, UncertainSizesAreAbsent) {
  for (const auto& fill :
       {StoredFill{.margin = -0.001}, StoredFill{.margin = kNan},
        StoredFill{.repeats_margin = true}}) {
    const auto read = Read(fill);
    ASSERT_TRUE(read.pattern);
    EXPECT_FALSE(read.pattern->margin);
    EXPECT_EQ(read.incomplete, 1);
  }
}

TEST(FillPatternTest, AMissingDirectionIsUnknown) {
  const auto read = Read(StoredFill{.has_direction = false});
  ASSERT_TRUE(read.pattern);
  EXPECT_EQ(read.pattern->direction.type, ParentType::kUnknown);
  EXPECT_EQ(read.incomplete, 0);
}

TEST(FillPatternTest, CutStreamsAreSafe) {
  const auto data = FillWriter({}).out;
  for (std::size_t size = 0; size < data.size(); size += 3)
    static_cast<void>(Read(Bytes(data.begin(), data.begin() + size)));
}

}  // namespace
}  // namespace openswfeat
