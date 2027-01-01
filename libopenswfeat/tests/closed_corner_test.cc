// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/sheet_metal.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using StoredFace = std::vector<StoredStep>;

constexpr uint32_t kBlockId = 32, kCornerId = 40;
constexpr uint32_t kListTag = 9;
constexpr uint32_t kNoNumber = 0xffffffff;
const StoredFace kTop{{"moEndFace3IntSurfIdRep_c", kBlockId, {1, 0, 0}}};

StoredFace SideFace(uint32_t entity) {
  return {{"moFromSktEnt3IntSurfIdRep_c", kBlockId, {entity, kNoNumber, 0}}};
}

struct StoredCorner {
  /// In front of the list. The file does not tell what it is.
  bool has_other_reference = true;
  std::vector<StoredFace> extended{SideFace(2)};
  /// Without the list, there are zeros instead.
  std::optional<std::vector<StoredFace>> matched;
  uint32_t type = 1;
  double gap = 0.0001;
  double ratio = 1;
  uint32_t region = 1;
  uint32_t second = 1;
  uint32_t third = 0;
  std::optional<uint16_t> planes;
  std::array<double, 3> normal{0, 0.6, 0.8};
  /// How often the settings are there.
  int copies = 1;
};

class CornerWriter : public DimensionWriter {
 public:
  CornerWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moICE_c", kBlockId, "Block");
    Extrusion({.start = 0});
  }

  void Corner(const StoredCorner& corner) {
    Feature("moCornerFeat_c", kCornerId, "Corner");
    AppendZeros(out, 30);
    if (corner.has_other_reference) Face(kTop);
    List(corner.extended);
    if (corner.matched)
      List(*corner.matched);
    else
      AppendZeros(out, 6);
    for (int i = 0; i < corner.copies; ++i) Settings(corner);
  }

 private:
  void List(const std::vector<StoredFace>& faces) {
    Tag(kListTag);
    AppendU16(out, static_cast<uint16_t>(faces.size()));
    for (const auto& face : faces) Face(face);
  }
  void Face(const StoredFace& face) {
    Object("moCompFace_c");
    Tag(kOtherTag);
    ReferenceFields(
        {.face = face, .list_class = "moFaceRef_c", .list_number = 1});
  }
  void Settings(const StoredCorner& corner) {
    AppendU32(out, corner.type);
    Number(corner.gap);
    Number(corner.ratio);
    for (const uint32_t number : {corner.region, corner.second, corner.third})
      AppendU32(out, number);
    const auto planes =
        corner.planes.value_or(static_cast<uint16_t>(corner.extended.size()));
    AppendU16(out, planes);
    for (uint16_t i = 0; i < planes; ++i) {
      Object("moPlanarFaceGeom_c");
      for (const double value : {0.1, 0.2, 0.3}) Number(value);
      for (const double value : corner.normal) Number(value);
    }
  }
};

struct Result {
  std::optional<ClosedCorner> corner;
  std::size_t incomplete = 0;
};

Result Read(const Bytes& data) {
  const auto stream = internal::ReadFeatureStream(data);
  if (!stream) return {};
  return {stream->features.back().closed_corner,
          stream->incomplete_sheet_metal};
}

Result Read(const std::vector<StoredCorner>& corners) {
  CornerWriter in;
  for (const auto& corner : corners) in.Corner(corner);
  return Read(in.out);
}
Result Read(const StoredCorner& corner) { return Read(std::vector{corner}); }

/// Number of the sketch entity of each face.
std::vector<uint32_t> Entities(const std::vector<ParentReference>& faces) {
  std::vector<uint32_t> result;
  for (const auto& face : faces) {
    EXPECT_EQ(face.type, ParentType::kFace);
    EXPECT_EQ(face.feature_id, FeatureId{kBlockId});
    result.push_back(face.face.at(0).numbers.at(0));
  }
  return result;
}

TEST(ClosedCornerTest, HasTypeGapRatioAndBendRegion) {
  const auto read =
      Read(StoredCorner{.type = 2, .gap = 0.0003, .ratio = 0.75, .region = 0});
  ASSERT_TRUE(read.corner);
  EXPECT_EQ(read.corner->type, ClosedCornerType::kOverlap);
  EXPECT_EQ(read.corner->gap, 0.0003);
  EXPECT_EQ(read.corner->ratio, 0.75);
  EXPECT_EQ(read.corner->opens_bend_region, true);
  EXPECT_EQ(Entities(read.corner->extended_faces), (std::vector<uint32_t>{2}));
  EXPECT_TRUE(read.corner->matched_faces.empty());
  EXPECT_EQ(read.incomplete, 0);
}

TEST(ClosedCornerTest, TypesHaveNumbers) {
  const std::array types{ClosedCornerType::kButt, ClosedCornerType::kOverlap,
                         ClosedCornerType::kUnderlap};
  for (uint32_t i = 0; i < types.size(); ++i) {
    const auto read = Read(StoredCorner{.type = i + 1});
    ASSERT_TRUE(read.corner);
    EXPECT_EQ(read.corner->type, types[i]);
    EXPECT_EQ(read.corner->opens_bend_region, false);
  }
}

TEST(ClosedCornerTest, CanHaveSeveralFacesAndThoseTheyMeet) {
  const auto read = Read(StoredCorner{.extended = {SideFace(2), SideFace(3)},
                                      .matched = {{SideFace(4)}}});
  ASSERT_TRUE(read.corner);
  EXPECT_EQ(Entities(read.corner->extended_faces),
            (std::vector<uint32_t>{2, 3}));
  EXPECT_EQ(Entities(read.corner->matched_faces), (std::vector<uint32_t>{4}));
  EXPECT_EQ(read.incomplete, 0);
}

TEST(ClosedCornerTest, TwoListsWithOneFaceAreKeptApart) {
  for (const bool has_other_reference : {false, true}) {
    const auto read =
        Read(StoredCorner{.has_other_reference = has_other_reference,
                          .matched = {{SideFace(3)}}});
    ASSERT_TRUE(read.corner);
    EXPECT_EQ(Entities(read.corner->extended_faces),
              (std::vector<uint32_t>{2}));
    EXPECT_EQ(Entities(read.corner->matched_faces), (std::vector<uint32_t>{3}));
  }
}

TEST(ClosedCornerTest, SecondListCanBeEmpty) {
  const auto read = Read(StoredCorner{.matched = std::vector<StoredFace>{}});
  ASSERT_TRUE(read.corner);
  EXPECT_EQ(read.corner->extended_faces.size(), 1);
  EXPECT_TRUE(read.corner->matched_faces.empty());
}

TEST(ClosedCornerTest, UnknownBendRegionIsIncomplete) {
  const auto read = Read(StoredCorner{.region = 4});
  ASSERT_TRUE(read.corner);
  EXPECT_FALSE(read.corner->opens_bend_region);
  EXPECT_EQ(read.incomplete, 1);
}

TEST(ClosedCornerTest, UncertainSettingsAreNotRead) {
  for (const auto& corner :
       {StoredCorner{.type = 0}, StoredCorner{.type = 4},
        StoredCorner{.gap = -1}, StoredCorner{.ratio = 1.5},
        StoredCorner{.region = 6}, StoredCorner{.second = 2},
        StoredCorner{.third = 3}, StoredCorner{.planes = 0},
        StoredCorner{.planes = 2}, StoredCorner{.normal = {0, 0, 2}},
        StoredCorner{.copies = 2}}) {
    const auto read = Read(corner);
    EXPECT_FALSE(read.corner);
    EXPECT_EQ(read.incomplete, 1);
  }
}

TEST(ClosedCornerTest, CopiesMustAgree) {
  EXPECT_TRUE(Read({StoredCorner{}, StoredCorner{}}).corner);
  const auto read = Read({StoredCorner{}, StoredCorner{.gap = 0.0002}});
  EXPECT_FALSE(read.corner);
  EXPECT_EQ(read.incomplete, 1);
}

TEST(ClosedCornerTest, CutStreamsAreSafe) {
  CornerWriter in;
  in.Corner({.matched = {{SideFace(3)}}});
  for (std::size_t size = 0; size < in.out.size(); size += 3)
    static_cast<void>(Read(Bytes(in.out.begin(), in.out.begin() + size)));
}

TEST(ClosedCornerTest, TypesHaveNames) {
  EXPECT_STREQ(ToString(ClosedCornerType::kButt), "butt");
  EXPECT_STREQ(ToString(ClosedCornerType::kOverlap), "overlap");
  EXPECT_STREQ(ToString(ClosedCornerType::kUnderlap), "underlap");
}

}  // namespace
}  // namespace openswfeat
