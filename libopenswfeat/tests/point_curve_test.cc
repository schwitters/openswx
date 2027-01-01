// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/point_curve.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kSystem = 30, kPlane = 31;

struct StoredCurve {
  std::vector<Point> points{{0.1, 0.2, 0.3}, {0.4, 0, -0.5}, {0.6, 0.7, 0}};
  /// The number in front of the points if it is not that of the points.
  std::optional<uint32_t> count;
  std::optional<uint32_t> coordinate_system;
  std::string_view path = "curve.sldcrv";
  /// Replaces one of the zeros behind the body.
  uint8_t behind_body = 0;
  /// How often the contents are there.
  int copies = 1;
};

class CurveWriter : public ExtrusionWriter {
 public:
  CurveWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moCoordSys_c", kSystem, "System");
    Feature("moRefPlane_c", kPlane, "Plane");
  }

  void Curve(const StoredCurve& curve) {
    Feature("moCurveInFile_c", 40, "Curve");
    for (int i = 0; i < curve.copies; ++i) Contents(curve);
  }

 private:
  void Contents(const StoredCurve& curve) {
    const Bytes mark{0x23, 0x1d, 0xd5, 0x71, 0xda, 0x81, 0x48, 0xa2,
                     0xa8, 0x58, 0x98, 0xb2, 0x1b, 0x89, 0xef, 0x99};
    const Bytes body{0x78, 0x01, 0x05, 0x06, 0x07};
    openswx::test::AppendAll(out, mark);
    AppendU32(out, 50);
    AppendU32(out, body.size());
    openswx::test::AppendAll(out, body);
    out.push_back(curve.behind_body);
    AppendZeros(out, 7);
    AppendU32(out, 6);
    AppendZeros(out, 2);
    AppendText(out, curve.path);
    AppendU32(out, curve.count.value_or(curve.points.size()));
    for (const auto& point : curve.points)
      for (const double value : {point.x, point.y, point.z}) Number(value);
    if (curve.coordinate_system) {
      Object("moPointRef_w");
      Object("moCompCoordSys_c");
      Tag(kOtherTag);
      ReferenceFields(
          {.feature = *curve.coordinate_system, .is_on_body = false});
    }
    AppendZeros(out, 20);
  }
};

struct Result {
  std::optional<PointCurve> curve;
  std::size_t unreadable = 0;
};

Result Read(const std::vector<StoredCurve>& curves) {
  CurveWriter in;
  for (const auto& curve : curves) in.Curve(curve);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream) return {};
  return {stream->features.back().point_curve, stream->unreadable_point_curves};
}
Result Read(const StoredCurve& curve) { return Read(std::vector{curve}); }

TEST(PointCurveTest, HasItsPoints) {
  const StoredCurve stored;
  const auto read = Read(stored);
  ASSERT_TRUE(read.curve);
  EXPECT_EQ(read.curve->points, stored.points);
  EXPECT_FALSE(read.curve->coordinate_system);
  EXPECT_EQ(read.unreadable, 0);
}

TEST(PointCurveTest, DoesNotNeedAFile) {
  EXPECT_TRUE(Read(StoredCurve{.path = ""}).curve);
}

TEST(PointCurveTest, CanBeInACoordinateSystem) {
  const auto read = Read(StoredCurve{.coordinate_system = kSystem});
  ASSERT_TRUE(read.curve);
  EXPECT_EQ(read.curve->coordinate_system, FeatureId{kSystem});
  EXPECT_EQ(read.unreadable, 0);
}

TEST(PointCurveTest, UncertainContentsAreReported) {
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  const std::vector<StoredCurve> curves{{.points = {}},
                                        {.points = {{1, 2, 3}}},
                                        {.points = {{1, 2, 3}, {1, kNan, 3}}},
                                        {.points = {{1, 2, 3}, {1, 2, 1e7}}},
                                        {.count = 0xffffffff},
                                        {.count = 1000},
                                        {.coordinate_system = kPlane},
                                        {.coordinate_system = 77},
                                        {.behind_body = 1},
                                        {.copies = 0},
                                        {.copies = 2}};
  for (std::size_t i = 0; i < curves.size(); ++i) {
    const auto read = Read(curves[i]);
    EXPECT_FALSE(read.curve) << i;
    EXPECT_EQ(read.unreadable, 1) << i;
  }
}

TEST(PointCurveTest, CopiesMustAgree) {
  EXPECT_TRUE(Read({StoredCurve{}, StoredCurve{}}).curve);
  const auto read =
      Read({StoredCurve{}, StoredCurve{.coordinate_system = kSystem}});
  EXPECT_FALSE(read.curve);
  EXPECT_EQ(read.unreadable, 1);
}

// The number of the last class fits to both of the others.
TEST(PointCurveTest, ContentsProveTheClass) {
  for (const bool has_points : {false, true}) {
    CurveWriter in;
    in.BytesLikeObjects(5, 3);
    in.Feature("moCurveInFile_c", 38, "First");
    in.Feature("moPLine_c", 39, "Second");
    in.Curve({.copies = has_points ? 1 : 0});
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const auto& feature = stream->features.back();
    EXPECT_EQ(feature.class_name, has_points ? "moCurveInFile_c" : "");
    EXPECT_EQ(feature.point_curve.has_value(), has_points);
  }
}

}  // namespace
}  // namespace openswfeat
