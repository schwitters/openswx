// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/reference_geometry.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using Numbers = std::vector<double>;

constexpr const char* kPlaneClass = "moRefPlane_c";
constexpr const char* kAxisClass = "moRefAxis_c";
constexpr double kNotANumber = std::numeric_limits<double>::quiet_NaN();

class ReferenceWriter : public ExtrusionWriter {
 public:
  ReferenceWriter() { Feature("moSensorFolder_c", 22, "Sensors"); }

  // The fields in front of the geometry.
  void Object(uint32_t kind = 1, std::size_t zeros = 10) {
    AppendZeros(out, 100);
    Write({0.1, 0.05, 0.01});
    AppendU32(out, kind);
    AppendZeros(out, zeros);
    FeatureWriter::Object("moSomeData_c");
  }
  void Write(const Numbers& numbers) {
    for (const double number : numbers) Number(number);
  }
  void Plane(const Numbers& origin_and_normal, const Numbers& rotation,
             const Numbers& translation, double scale = 1) {
    Write(origin_and_normal);
    out.push_back(rotation.empty() ? 0 : 1);
    Write(rotation);
    Write(translation);
    Write({scale});
  }
};

// A plane through (5, 1, 2) with the normal (0.6, 0, 0.8).
const Numbers kPlane = {5, 1, 2, 0.6, 0, 0.8};
const Numbers kRotation = {0.8, 0, 0.6, 0, 1, 0, -0.6, 0, 0.8};
const Numbers kTranslation = {-2.8, -1, -4.6};
// From z = -1 to z = 4 with an origin at z = 1.
const Numbers kAxis = {2, 3, -1, 2, 3, 4, 2, 3, 0, 0, 1, 2, 3, 1};

struct Result {
  std::optional<ReferencePlane> plane;
  std::optional<ReferenceAxis> axis;
  std::size_t unreadable = 0;
};

Result Read(const Bytes& data) {
  const auto stream = internal::ReadFeatureStream(data);
  EXPECT_TRUE(stream);
  if (!stream) return {};
  const auto& feature = stream->features.back();
  return {feature.reference_plane, feature.reference_axis,
          stream->unreadable_reference_geometry};
}

TEST(ReferenceGeometryTest, ReadsPlanes) {
  for (const uint32_t kind : {0, 1, 5}) {
    for (const std::size_t zeros : {6, 10}) {
      ReferenceWriter in;
      in.Feature(kPlaneClass, 30, "Plane1");
      in.Object(kind, zeros);
      in.Plane(kPlane, kRotation, kTranslation);
      const auto result = Read(in.out);
      EXPECT_EQ(result.plane,
                (ReferencePlane{{5, 1, 2}, {0.6, 0, 0.8}, {0.8, 0, -0.6}}))
          << kind << " " << zeros;
      EXPECT_FALSE(result.axis);
      EXPECT_EQ(result.unreadable, 0);
    }
  }
}

TEST(ReferenceGeometryTest, ReadsPlanesWithoutRotation) {
  ReferenceWriter in;
  in.Feature(kPlaneClass, 30, "Plane1");
  in.Object();
  in.Plane({0, 0, 3, 0, 0, 1}, {}, {0, 0, -3});
  EXPECT_EQ(Read(in.out).plane,
            (ReferencePlane{{0, 0, 3}, {0, 0, 1}, {1, 0, 0}}));
}

TEST(ReferenceGeometryTest, ReadsAxes) {
  ReferenceWriter in;
  in.Feature(kAxisClass, 30, "Axis1");
  in.Object();
  in.Write(kAxis);
  const auto result = Read(in.out);
  EXPECT_EQ(result.axis, (ReferenceAxis{{2, 3, 1}, {0, 0, 1}}));
  EXPECT_FALSE(result.plane);
  EXPECT_EQ(result.unreadable, 0);
}

TEST(ReferenceGeometryTest, ReadsReversedAxes) {
  ReferenceWriter in;
  in.Feature(kAxisClass, 30, "Axis1");
  in.Object();
  // The start is behind the end.
  in.Write({0, 0, -1, 0, 0, 4, -2, -3, 0, 0, -1, 0, 0, 1});
  EXPECT_EQ(Read(in.out).axis, (ReferenceAxis{{0, 0, 1}, {0, 0, -1}}));
}

TEST(ReferenceGeometryTest, ReportsPlanesThatDoNotFit) {
  struct Case {
    std::string name;
    Numbers plane = kPlane;
    Numbers rotation = kRotation;
    Numbers translation = kTranslation;
    double scale = 1;
  };
  Numbers other_normal = kPlane, not_a_number = kPlane, skew = kRotation;
  other_normal[3] = -0.6;
  not_a_number[0] = kNotANumber;
  skew[0] = 0.7;
  for (const auto& [name, plane, rotation, translation, scale] :
       {Case{.name = "normal", .plane = other_normal},
        Case{.name = "not a number", .plane = not_a_number},
        Case{.name = "rotation", .rotation = skew},
        Case{.name = "translation", .translation = {0, 0, 0}},
        Case{.name = "scale", .scale = 2}}) {
    ReferenceWriter in;
    in.Feature(kPlaneClass, 30, "Plane1");
    in.Object();
    in.Plane(plane, rotation, translation, scale);
    const auto result = Read(in.out);
    EXPECT_FALSE(result.plane) << name;
    EXPECT_EQ(result.unreadable, 1) << name;
  }
}

TEST(ReferenceGeometryTest, ReportsAxesThatDoNotFit) {
  // One number at a time: an end, a distance, the direction and the origin.
  for (const std::size_t changed : {4, 6, 7, 9, 13}) {
    for (const double value : {0.5, kNotANumber}) {
      Numbers axis = kAxis;
      axis[changed] = value;
      ReferenceWriter in;
      in.Feature(kAxisClass, 30, "Axis1");
      in.Object();
      in.Write(axis);
      const auto result = Read(in.out);
      EXPECT_FALSE(result.axis) << changed;
      EXPECT_EQ(result.unreadable, 1) << changed;
    }
  }
}

TEST(ReferenceGeometryTest, ReportsAxesWithoutLength) {
  ReferenceWriter in;
  in.Feature(kAxisClass, 30, "Axis1");
  in.Object();
  in.Write({0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1});
  EXPECT_FALSE(Read(in.out).axis);
}

TEST(ReferenceGeometryTest, DoesNotGuessBetweenTwoPlanes) {
  ReferenceWriter in;
  in.Feature(kPlaneClass, 30, "Plane1");
  in.Object();
  in.Plane(kPlane, kRotation, kTranslation);
  in.Object();
  in.Plane({0, 0, 3, 0, 0, 1}, {}, {0, 0, -3});
  const auto result = Read(in.out);
  EXPECT_FALSE(result.plane);
  EXPECT_EQ(result.unreadable, 1);
}

TEST(ReferenceGeometryTest, ReportsTheEndOfTheStream) {
  ReferenceWriter in;
  in.Feature(kPlaneClass, 30, "Plane1");
  const std::size_t begin = in.out.size();
  in.Object();
  in.Plane(kPlane, kRotation, kTranslation);
  for (std::size_t size = begin; size < in.out.size(); ++size) {
    const Bytes data(in.out.begin(),
                     in.out.begin() + static_cast<std::ptrdiff_t>(size));
    EXPECT_FALSE(Read(data).plane) << size;
  }
}

TEST(ReferenceGeometryTest, BelongsOnlyToPlanesAndAxes) {
  ReferenceWriter in;
  in.Feature("moCut_c", 30, "Cut1");
  in.Object();
  in.Plane(kPlane, kRotation, kTranslation);
  const auto result = Read(in.out);
  EXPECT_FALSE(result.plane);
  EXPECT_EQ(result.unreadable, 0);
}

}  // namespace
}  // namespace openswfeat
