// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/sheet_metal.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kBaseId = 32, kCornerId = 50, kSketchId = 51;
constexpr uint32_t kListTag = 9;
constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr double kRightAngle = std::numbers::pi / 2;
const std::vector<StoredStep> kTop{
    {"moEndFace3IntSurfIdRep_c", kBaseId, {1, 0, 0}}};
const std::vector<StoredStep> kSide{
    {"moFromSktEnt3IntSurfIdRep_c", kBaseId, {5, 0xffffffff, 0}}};

struct StoredTrim {
  uint32_t only_internal = 0;
  std::size_t corners = 1;
  uint32_t relief = 0;
  double relief_size = 0.004;
};

struct StoredCorners {
  std::size_t faces = 0;
  std::size_t edges = 1;
  /// The numbers in front of them if they are not theirs.
  std::optional<std::size_t> face_count;
  std::optional<std::size_t> edge_count;
  uint32_t type = 1;
  double size = 0.003;
  std::optional<StoredTrim> trim;
};

struct StoredCross {
  uint32_t first = 1;
  double angle = kRightAngle;
  double radius = 0.001;
  uint32_t reversed = 0;
  bool has_face = true;
  bool has_sketch = true;
  int copies = 1;
};

class CornerWriter : public EdgeWriter {
 public:
  CornerWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moSMBaseFlange_c", kBaseId, "Base");
    Extrusion({.start = 0});
  }

  void Corners(const StoredCorners& corners) {
    Feature("moBreakCornerFeat_c", kCornerId, "Corners");
    AppendZeros(out, 30);
    Tag(kListTag);
    AppendU16(out, corners.face_count.value_or(corners.faces));
    for (std::size_t i = 0; i < corners.faces; ++i) FaceReference();
    Tag(kListTag);
    AppendU16(out, corners.edge_count.value_or(corners.edges));
    for (std::size_t i = 0; i < corners.edges; ++i) EdgeReference();
    Size(corners.type, corners.size);
    if (corners.trim) Trim(*corners.trim);
  }
  void Cross(const StoredCross& cross) {
    Feature("moCrossBreak_c", kCornerId, "Cross");
    AppendZeros(out, 30);
    if (cross.has_sketch) Feature("moProfileFeature_c", kSketchId, "Lines");
    if (cross.has_face) FaceReference();
    for (int i = 0; i < cross.copies; ++i) {
      AppendU16(out, 5);
      Object("moCrossBreakData_c");
      AppendU32(out, cross.first);
      Number(cross.angle);
      Number(cross.radius);
      AppendText(out, "");
      AppendU32(out, cross.reversed);
    }
  }

 private:
  void Trim(const StoredTrim& trim) {
    AppendU32(out, trim.only_internal);
    Tag(kListTag);
    AppendU16(out, trim.corners);
    for (std::size_t i = 0; i < trim.corners; ++i) EdgeReference();
    Size(trim.relief, trim.relief_size);
  }
  // A type and a size in front of their dimension.
  void Size(uint32_t type, double size) {
    AppendU32(out, type);
    Number(size);
    Tag(kOtherTag);
    AppendZeros(out, 30);
  }
  void FaceReference() {
    Object("moCompFace_c");
    Tag(kOtherTag);
    ReferenceFields(
        {.face = kTop, .list_class = "moFaceRef_c", .list_number = 1});
  }
  void EdgeReference() {
    Object("moCompEdge_c");
    Tag(kOtherTag);
    ReferenceFields({.face = kTop,
                     .other_face = kSide,
                     .list_class = "moEdgeRef_c",
                     .list_number = 1});
  }
};

struct Result {
  Feature feature;
  std::size_t incomplete = 0;
};

Result Read(const CornerWriter& in) {
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream) return {};
  for (const auto& feature : stream->features)
    if (feature.id == FeatureId{kCornerId})
      return {feature, stream->incomplete_sheet_metal};
  return {};
}
Result Read(const StoredCorners& corners) {
  CornerWriter in;
  in.Corners(corners);
  return Read(in);
}
Result Read(const StoredCross& cross) {
  CornerWriter in;
  in.Cross(cross);
  return Read(in);
}

TEST(CornerBreakTest, HasItsEdgesAndSize) {
  const auto read = Read(StoredCorners{.edges = 2});
  const auto& corners = read.feature.corner_break;
  ASSERT_TRUE(corners);
  EXPECT_EQ(corners->type, CornerBreakType::kFillet);
  EXPECT_EQ(corners->size, 0.003);
  EXPECT_FALSE(corners->trim);
  ASSERT_EQ(corners->entities.size(), 2);
  EXPECT_EQ(corners->entities[0].type, ParentType::kEdge);
  ASSERT_TRUE(corners->entities[0].edge);
  EXPECT_EQ(corners->entities[0].edge->second_face.front().numbers.front(), 5);
  EXPECT_EQ(read.incomplete, 0);
}

TEST(CornerBreakTest, CanHaveFacesAndEdges) {
  const auto face = Read(StoredCorners{.faces = 1, .edges = 0, .type = 2});
  ASSERT_TRUE(face.feature.corner_break);
  EXPECT_EQ(face.feature.corner_break->type, CornerBreakType::kChamfer);
  ASSERT_EQ(face.feature.corner_break->entities.size(), 1);
  EXPECT_EQ(face.feature.corner_break->entities[0].type, ParentType::kFace);
  EXPECT_EQ(face.incomplete, 0);

  const auto both = Read(StoredCorners{.faces = 1, .edges = 2});
  ASSERT_TRUE(both.feature.corner_break);
  EXPECT_EQ(both.feature.corner_break->entities.size(), 3);
}

TEST(CornerBreakTest, TypeZeroIsAFillet) {
  const auto read = Read(StoredCorners{.type = 0});
  ASSERT_TRUE(read.feature.corner_break);
  EXPECT_EQ(read.feature.corner_break->type, CornerBreakType::kFillet);
}

TEST(CornerBreakTest, TrimsCornersWithoutSelection) {
  const auto read = Read(StoredCorners{
      .edges = 0,
      .type = 2,
      .trim = StoredTrim{.only_internal = 1, .corners = 3, .relief = 1}});
  ASSERT_TRUE(read.feature.corner_break);
  const auto& trim = read.feature.corner_break->trim;
  ASSERT_TRUE(trim);
  EXPECT_TRUE(read.feature.corner_break->entities.empty());
  EXPECT_TRUE(trim->only_internal);
  EXPECT_EQ(trim->relief, CornerTrimRelief::kSquare);
  EXPECT_EQ(trim->relief_size, 0.004);
  EXPECT_EQ(trim->corners.size(), 3);
  EXPECT_EQ(read.incomplete, 0);
}

TEST(CornerBreakTest, UncertainCornersAreReported) {
  const std::vector<StoredCorners> corners{
      {.edge_count = 2},
      {.faces = 1, .edges = 0, .face_count = 2},
      {.faces = 1, .edges = 0, .edge_count = 1},
      {.type = 3},
      {.size = 0},
      {.size = -0.001},
      {.size = kNan},
      {.edges = 0},
      {.edges = 0, .trim = StoredTrim{.only_internal = 2}},
      {.edges = 0, .trim = StoredTrim{.corners = 0}},
      {.edges = 0, .trim = StoredTrim{.relief = 3}},
      {.edges = 0, .trim = StoredTrim{.relief_size = kNan}}};
  for (std::size_t i = 0; i < corners.size(); ++i) {
    const auto read = Read(corners[i]);
    EXPECT_FALSE(read.feature.corner_break) << i;
    EXPECT_EQ(read.incomplete, 1) << i;
  }
}

TEST(CrossBreakTest, HasItsAngleRadiusAndFace) {
  for (const bool has_sketch : {true, false}) {
    const auto read =
        Read(StoredCross{.reversed = 1, .has_sketch = has_sketch});
    const auto& cross = read.feature.cross_break;
    ASSERT_TRUE(cross);
    EXPECT_EQ(cross->angle, kRightAngle);
    EXPECT_EQ(cross->radius, 0.001);
    EXPECT_TRUE(cross->is_reversed);
    EXPECT_EQ(cross->face.feature_id, FeatureId{kBaseId});
    EXPECT_EQ(read.incomplete, 0);
  }
}

TEST(CrossBreakTest, UncertainValuesAreReported) {
  const std::vector<StoredCross> crosses{
      {.first = 2},      {.angle = 0},     {.angle = 4},    {.angle = kNan},
      {.radius = -0.01}, {.radius = kNan}, {.reversed = 2}, {.copies = 2}};
  for (std::size_t i = 0; i < crosses.size(); ++i) {
    const auto read = Read(crosses[i]);
    EXPECT_FALSE(read.feature.cross_break) << i;
    EXPECT_EQ(read.incomplete, 1) << i;
  }
  const auto read = Read(StoredCross{.has_face = false});
  ASSERT_TRUE(read.feature.cross_break);
  EXPECT_EQ(read.feature.cross_break->face.type, ParentType::kUnknown);
  EXPECT_EQ(read.incomplete, 1);
}

}  // namespace
}  // namespace openswfeat
