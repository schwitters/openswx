// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/reference_geometry.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using Numbers = std::vector<double>;

constexpr const char* kPlaneClass = "moRefPlane_c";
constexpr const char* kAxisClass = "moRefAxis_c";
constexpr const char* kPointClass = "moRefPoint_c";
constexpr const char* kSystemClass = "moCoordSys_c";
constexpr double kNotANumber = std::numeric_limits<double>::quiet_NaN();

class ReferenceWriter : public ExtrusionWriter {
 public:
  ReferenceWriter() { Feature("moSensorFolder_c", 22, "Sensors"); }

  // The fields in front of the geometry.
  void Object(uint32_t kind = 1, std::size_t zeros = 10,
              const std::string& class_name = "moSomeData_c") {
    AppendZeros(out, 100);
    Write({0.1, 0.05, 0.01});
    AppendU32(out, kind);
    AppendZeros(out, zeros);
    FeatureWriter::Object(class_name);
  }
  // The fields in front of the object of a point or coordinate system.
  void Position(const Numbers& position) {
    AppendZeros(out, 100);
    AppendU32(out, 1);
    AppendZeros(out, 6);
    AppendU32(out, 7);
    AppendZeros(out, 44);
    Write(position);
    AppendU32(out, 4);
    AppendZeros(out, 10);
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
  std::optional<ReferencePoint> point;
  std::optional<CoordinateSystem> system;
  std::size_t unreadable = 0;
};

Result Read(const Bytes& data) {
  const auto stream = internal::ReadFeatureStream(data);
  EXPECT_TRUE(stream);
  if (!stream) return {};
  const auto& feature = stream->features.back();
  return {feature.reference_plane, feature.reference_axis,
          feature.reference_point, feature.coordinate_system,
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

TEST(ReferenceGeometryTest, ReadsHowPlanesAreMade) {
  for (const auto& [class_name, construction] :
       {std::pair{"moDefaultRefPlnData_c", PlaneConstruction::kStandard},
        std::pair{"moFaceRefPlnData_c", PlaneConstruction::kOffset},
        std::pair{"moRefAtAngleData_c", PlaneConstruction::kAngle},
        std::pair{"moRefThreePtsData_c", PlaneConstruction::kThreePoints},
        std::pair{"moConstraintMidPlaneRefplaneData_c",
                  PlaneConstruction::kMidPlane},
        std::pair{"moOtherRefPlnData_c", PlaneConstruction::kUnknown}}) {
    ReferenceWriter in;
    in.Feature(kPlaneClass, 30, "Plane1");
    in.Object(1, 10, class_name);
    in.Plane(kPlane, kRotation, kTranslation);
    const auto result = Read(in.out);
    ASSERT_TRUE(result.plane) << class_name;
    EXPECT_EQ(result.plane->construction, construction) << class_name;
  }
}

TEST(ReferenceGeometryTest, ReadsHowAxesAreMade) {
  for (const auto& [class_name, construction] :
       {std::pair{"moLineAxisData_c", AxisConstruction::kLine},
        std::pair{"moPlaneInterAxisData_c", AxisConstruction::kTwoPlanes},
        std::pair{"moTwoPtsAxisData_c", AxisConstruction::kTwoPoints},
        std::pair{"moSurfaceAxisData_c", AxisConstruction::kRoundFace},
        std::pair{"moPlanePtAxisData_c", AxisConstruction::kPointAndPlane},
        std::pair{"moOtherAxisData_c", AxisConstruction::kUnknown}}) {
    ReferenceWriter in;
    in.Feature(kAxisClass, 30, "Axis1");
    in.Object(1, 10, class_name);
    in.Write(kAxis);
    const auto result = Read(in.out);
    ASSERT_TRUE(result.axis) << class_name;
    EXPECT_EQ(result.axis->construction, construction) << class_name;
  }
}

TEST(ReferenceGeometryTest, ReadsPoints) {
  for (const auto& [class_name, construction] :
       {std::pair{"moCenterEdgeRefPointData_c",
                  PointConstruction::kCenterOfEdge},
        std::pair{"moFaceCenterRefPointData_c",
                  PointConstruction::kCenterOfFace},
        std::pair{"moFaceVertexProjectionPointData_c",
                  PointConstruction::kProjection},
        std::pair{"moFaceEdgePointData_c", PointConstruction::kIntersection},
        std::pair{"moAlongCurveRefPointData_c", PointConstruction::kAlongCurve},
        std::pair{"moOnePtRefPointData_c", PointConstruction::kUnknown}}) {
    ReferenceWriter in;
    in.Feature(kPointClass, 30, "Point1");
    in.Position({0.1, -0.2, 0.3});
    in.FeatureWriter::Object(class_name);
    AppendZeros(in.out, 40);
    const auto result = Read(in.out);
    EXPECT_EQ(result.point, (ReferencePoint{{0.1, -0.2, 0.3}, construction}))
        << class_name;
    EXPECT_EQ(result.unreadable, 0);
  }
}

TEST(ReferenceGeometryTest, ReportsPointsThatDoNotFit) {
  for (const double value : {1e6, kNotANumber}) {
    ReferenceWriter in;
    in.Feature(kPointClass, 30, "Point1");
    in.Position({0.1, value, 0.3});
    in.FeatureWriter::Object("moFaceEdgePointData_c");
    AppendZeros(in.out, 40);
    const auto result = Read(in.out);
    EXPECT_FALSE(result.point) << value;
    EXPECT_EQ(result.unreadable, 1) << value;
  }
}

// A coordinate system with objects for its directions.
struct SystemFields {
  std::array<uint16_t, 2> axes = {1, 2};
  Numbers first;
  Numbers second;
  std::array<uint8_t, 3> reversed = {};
  Numbers origin = {0.1, 0.2, 0.3};
  Numbers angles = {0, 0, 0};
  bool is_turned = false;
};

Bytes WriteSystem(const SystemFields& fields) {
  ReferenceWriter in;
  in.Feature(kSystemClass, 30, "System1");
  in.Position(fields.origin);
  const auto write_direction = [&](const Numbers& direction) {
    if (direction.empty()) {
      AppendZeros(in.out, 2);
      return;
    }
    in.FeatureWriter::Object("moLineCSysAxisData_c");
    AppendU16(in.out, 1);
    in.FeatureWriter::Object("moLineRef_w");
    AppendZeros(in.out, 40);
    in.Write(direction);
    in.out.push_back(0);
    in.Write(direction);
  };
  in.FeatureWriter::Object("moPointRef_w");
  AppendZeros(in.out, 40);
  in.Write(fields.origin);
  for (const uint16_t axis : fields.axes) AppendU16(in.out, axis);
  write_direction(fields.first);
  write_direction(fields.second);
  for (const uint8_t flag : fields.reversed) in.out.push_back(flag);
  in.Write({0.1, 0.2, 0.3});
  AppendU32(in.out, 0);
  AppendU32(in.out, fields.is_turned ? 1 : 0);
  in.Write(fields.angles);
  return in.out;
}

void ExpectNear(const Direction& actual, const Direction& expected) {
  constexpr double kTolerance = 1e-12;
  EXPECT_NEAR(actual.x, expected.x, kTolerance);
  EXPECT_NEAR(actual.y, expected.y, kTolerance);
  EXPECT_NEAR(actual.z, expected.z, kTolerance);
}

void ExpectSystem(const SystemFields& fields, const Direction& x,
                  const Direction& y, const Direction& z) {
  const auto result = Read(WriteSystem(fields));
  ASSERT_TRUE(result.system);
  EXPECT_EQ(result.system->origin, (Point{0.1, 0.2, 0.3}));
  ExpectNear(result.system->x_axis, x);
  ExpectNear(result.system->y_axis, y);
  ExpectNear(result.system->z_axis, z);
  EXPECT_EQ(result.unreadable, 0);
}

TEST(CoordinateSystemTest, ReadsTheAxesOfThePart) {
  ExpectSystem({}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1});
}

TEST(CoordinateSystemTest, ReadsAngles) {
  constexpr double kAngle = 0.3;
  const double cos = std::cos(kAngle), sin = std::sin(kAngle);
  ExpectSystem({.angles = {kAngle, 0, 0}, .is_turned = true}, {1, 0, 0},
               {0, cos, sin}, {0, -sin, cos});
  ExpectSystem({.angles = {0, kAngle, 0}, .is_turned = true}, {cos, 0, -sin},
               {0, 1, 0}, {sin, 0, cos});
  ExpectSystem({.angles = {0, 0, kAngle}, .is_turned = true}, {cos, sin, 0},
               {-sin, cos, 0}, {0, 0, 1});
}

TEST(CoordinateSystemTest, KeepsOneOfTwoDirections) {
  const Numbers first = {1, 0, 0}, second = {0.6, 0.8, 0};
  ExpectSystem({.axes = {1, 2}, .first = first, .second = second},
               {0.8, -0.6, 0}, {0.6, 0.8, 0}, {0, 0, 1});
  ExpectSystem({.axes = {2, 3}, .first = first, .second = second}, {0, 0, 1},
               {0.8, -0.6, 0}, {0.6, 0.8, 0});
  ExpectSystem({.axes = {1, 3}, .first = first, .second = second}, {1, 0, 0},
               {0, 0, -1}, {0, 1, 0});
}

TEST(CoordinateSystemTest, UsesTheYAxisOfThePartForOneDirection) {
  ExpectSystem({.axes = {2, 1}, .first = {0.6, 0.8, 0}}, {0.6, 0.8, 0},
               {-0.8, 0.6, 0}, {0, 0, 1});
  ExpectSystem({.axes = {2, 3}, .second = {0.6, 0.8, 0}}, {0, 0, -1},
               {-0.8, 0.6, 0}, {0.6, 0.8, 0});
}

TEST(CoordinateSystemTest, ReversesAxes) {
  const SystemFields fields = {.first = {1, 0, 0}, .second = {0, 1, 0}};
  SystemFields reversed = fields;
  reversed.reversed = {0xff, 0, 0};
  ExpectSystem(reversed, {-1, 0, 0}, {0, 1, 0}, {0, 0, -1});
  // This has no effect.
  reversed.reversed = {0, 0, 0xff};
  ExpectSystem(reversed, {1, 0, 0}, {0, 1, 0}, {0, 0, 1});
  // Older files keep the third axis.
  reversed.reversed = {1, 0, 0};
  ExpectSystem(reversed, {-1, 0, 0}, {0, 1, 0}, {0, 0, 1});
}

TEST(CoordinateSystemTest, ReportsWhatIsNotCertain) {
  const Numbers x = {1, 0, 0}, y = {0, 1, 0};
  for (const auto& [name, fields] :
       {std::pair{"same axes",
                  SystemFields{.axes = {1, 1}, .first = x, .second = y}},
        std::pair{"no axis",
                  SystemFields{.axes = {0, 2}, .first = x, .second = y}},
        std::pair{"z in front of x",
                  SystemFields{.axes = {3, 1}, .first = x, .second = y}},
        std::pair{"parallel", SystemFields{.first = x, .second = x}},
        std::pair{"along y", SystemFields{.axes = {2, 1}, .first = y}},
        std::pair{
            "one direction of an older file",
            SystemFields{.axes = {2, 1}, .first = x, .reversed = {1, 0, 0}}},
        std::pair{"length", SystemFields{.first = {2, 0, 0}, .second = y}},
        std::pair{"flag",
                  SystemFields{.first = x, .second = y, .reversed = {2, 0, 0}}},
        std::pair{"origin",
                  SystemFields{
                      .first = x, .second = y, .origin = {0.1, 0.2, 0.4}}}}) {
    const auto result = Read(WriteSystem(fields));
    EXPECT_FALSE(result.system) << name;
    EXPECT_EQ(result.unreadable, 1) << name;
  }
}

TEST(CoordinateSystemTest, ReportsTheEndOfTheStream) {
  const Bytes whole = WriteSystem({.first = {1, 0, 0}, .second = {0, 1, 0}});
  constexpr std::size_t kSystemSize = 300;
  ASSERT_GT(whole.size(), kSystemSize);
  for (std::size_t size = whole.size() - kSystemSize; size < whole.size();
       ++size) {
    const Bytes data(whole.begin(),
                     whole.begin() + static_cast<std::ptrdiff_t>(size));
    EXPECT_FALSE(Read(data).system) << size;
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
