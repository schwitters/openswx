// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/sweep.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/loft.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

const std::string kSketch = "moProfileFeature_c";
constexpr uint32_t kBlockId = 32, kProfileId = 33, kPathId = 34, kShapeId = 35;
constexpr std::size_t kShapeIndex = 4;
constexpr double kUnusedLength = 0.01;  // stored without a meaning

struct StoredSweep {
  uint8_t propagates = 0;
  uint8_t end_faces = 0;
  uint32_t orientation = 0;
  uint8_t tangency = 0;
  uint8_t smoothing = 0;
  uint32_t start = 0;
  uint32_t end = 0;
  uint8_t faces = 0;
  uint8_t is_thin = 0;
  uint32_t wall = 0;
  uint32_t merges = 1;
  uint32_t direction = 1;
  double twist = 0;
  uint8_t twist_reversed = 0;
  uint8_t minimum_twist = 0;
  uint32_t circular = 0;
  double diameter = 0;
  uint16_t object = 0;
  uint8_t no_alignment = 1;
};

struct StoredLoft {
  uint8_t closed = 0;
  uint8_t tangency = 1;
  uint8_t flags = 0;
  uint8_t start = 0;
  uint8_t start_reversed = 0;
  uint8_t end = 0;
  uint8_t end_reversed = 0;
  uint32_t unknown = 0;
  double start_length = 1;
  double end_length = 1;
  uint8_t is_thin = 0;
  uint32_t wall = 0;
  uint32_t merges = 1;
};

class SweepWriter : public DimensionWriter {
 public:
  explicit SweepWriter(const std::string& class_name) {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moICE_c", kBlockId, "Block");
    Feature(kSketch, kProfileId, "Profile");
    Feature(kSketch, kPathId, "Path");
    Feature(class_name, kShapeId, "Shape");
  }
  /// @param has_end Older files do not store how a reference ends.
  void Reference(uint32_t id, bool has_end = true) {
    constexpr uint32_t kTime = 0x5f000000, kMark = 0xffffcfc7;
    AppendU32(out, id);
    AppendU32(out, kTime);
    for (int i = 0; i < 3; ++i) {
      AppendU32(out, 3);
      AppendU32(out, 0);
    }
    for (int i = 0; i < (has_end ? 3 : 2); ++i) AppendU32(out, kMark);
    AppendZeros(out, 24);
    AppendF64(1);
    AppendZeros(out, 1);
    out.insert(out.end(), 8, 0xff);
    AppendZeros(out, 6);
    AppendU16(out, 0);  // guide curves
  }
  void Contact() {
    AppendZeros(out, 3 * sizeof(double));
    AppendU32(out, 0);
    AppendU32(out, 1);
    AppendU32(out, 0xffffffff);
    AppendU16(out, 2);
  }
  void Inputs(bool has_end = true) {
    Reference(kProfileId, has_end);
    Contact();
    Reference(kPathId, has_end);
  }
  void Options(const StoredSweep& sweep) {
    U8(sweep.propagates);
    U8(sweep.end_faces);
    AppendU32(out, sweep.orientation);
    AppendF64(1);
    U8(sweep.tangency);
    U8(sweep.smoothing);
    AppendU32(out, sweep.start);
    AppendU32(out, sweep.end);
    AppendZeros(out, 4);
    AppendU32(out, 5);
    U8(sweep.faces);
    Wall(sweep.is_thin, sweep.wall);
    AppendU32(out, sweep.merges);
    AppendU32(out, sweep.direction);
    AppendF64(sweep.twist);
    AppendF64(0);
    AppendZeros(out, 4);
    U8(sweep.twist_reversed);
    U8(sweep.minimum_twist);
    AppendU32(out, sweep.circular);
    AppendF64(sweep.diameter);
    AppendU16(out, sweep.object);
    AppendU16(out, 0);
    U8(sweep.no_alignment);
    AppendZeros(out, 20);
  }
  void Options(const StoredLoft& loft) {
    AppendZeros(out, 4);
    U8(loft.closed);
    U8(loft.tangency);
    U8(loft.flags);
    AppendF64(1);
    U8(loft.start);
    U8(loft.start_reversed);
    AppendZeros(out, 2);
    U8(loft.end);
    U8(loft.end_reversed);
    AppendZeros(out, 2);
    AppendZeros(out, 4);
    AppendU32(out, loft.unknown);
    AppendF64(loft.start_length);
    AppendF64(loft.end_length);
    Wall(loft.is_thin, loft.wall);
    AppendU32(out, loft.merges);
    AppendZeros(out, 20);
  }
  void Length(std::string_view name, double value) {
    Dimension("ParallelPlaneDistanceDim_c", "moLengthParameter_c", name, value,
              kShapeId);
  }
  void Angle(std::string_view name, double value) {
    Dimension("moAngularDim_c", "moAngleParameter_c", name, value, kShapeId);
  }

 private:
  void U8(uint8_t value) { out.push_back(value); }
  void Wall(uint8_t is_thin, uint32_t type) {
    U8(is_thin);
    AppendF64(kUnusedLength);
    AppendF64(kUnusedLength);
    AppendU32(out, type);
  }
};

struct ReadShape {
  Feature feature;
  std::size_t incomplete = 0;
};

ReadShape Read(const Bytes& data) {
  const auto stream = internal::ReadFeatureStream(data);
  if (!stream || stream->features.size() <= kShapeIndex) {
    ADD_FAILURE() << "no features";
    return {};
  }
  return {stream->features[kShapeIndex], stream->incomplete_sweeps};
}

ReadShape ReadSweep(const StoredSweep& stored) {
  SweepWriter in("moSweep_c");
  in.Inputs();
  in.Options(stored);
  return Read(in.out);
}

ReadShape ReadLoft(const StoredLoft& stored) {
  SweepWriter in("moBlend_c");
  in.Reference(kProfileId);
  in.Reference(kPathId);
  in.Options(stored);
  return Read(in.out);
}

TEST(SweepTest, HasDefaultOptions) {
  for (const std::string name : {"moSweep_c", "moSweepCut_c"}) {
    SweepWriter in(name);
    in.Inputs();
    in.Options(StoredSweep{});
    const auto [feature, incomplete] = Read(in.out);
    Sweep expected;
    expected.orientation = ProfileOrientation::kFollowPath;
    expected.path_alignment = PathAlignment::kNone;
    expected.direction = SweepDirection::kDefault;
    expected.merges_smooth_faces = true;
    expected.start_tangency = EndTangency::kNone;
    expected.end_tangency = EndTangency::kNone;
    expected.merges_result = true;
    expected.wall.type = WallType::kNone;
    EXPECT_EQ(feature.sweep, expected) << name;
    EXPECT_FALSE(feature.loft);
    EXPECT_EQ(incomplete, 0) << name;
  }
}

TEST(SweepTest, HasFlags) {
  const auto read = ReadSweep({.propagates = 1,
                               .end_faces = 1,
                               .tangency = 1,
                               .smoothing = 1,
                               .start = 1,
                               .faces = 2,
                               .merges = 0});
  ASSERT_TRUE(read.feature.sweep);
  const auto& sweep = *read.feature.sweep;
  EXPECT_TRUE(sweep.propagates_along_tangent_edges);
  EXPECT_TRUE(sweep.aligns_with_end_faces);
  EXPECT_TRUE(sweep.keeps_tangency);
  EXPECT_TRUE(sweep.uses_advanced_smoothing);
  EXPECT_FALSE(sweep.merges_smooth_faces);
  EXPECT_FALSE(sweep.merges_result);
  EXPECT_EQ(sweep.start_tangency, EndTangency::kNormalToProfile);
  EXPECT_EQ(sweep.end_tangency, EndTangency::kNone);
}

TEST(SweepTest, HasAnOrientation) {
  for (const auto& [stored, expected] :
       {std::pair{1U, ProfileOrientation::kKeepNormal},
        {2U, ProfileOrientation::kFollowFirstGuide},
        {3U, ProfileOrientation::kFollowTwoGuides},
        {4U, ProfileOrientation::kUnknown}}) {
    const auto read = ReadSweep({.orientation = stored});
    ASSERT_TRUE(read.feature.sweep) << stored;
    EXPECT_EQ(read.feature.sweep->orientation, expected) << stored;
    EXPECT_FALSE(read.feature.sweep->twist_angle) << stored;
    EXPECT_EQ(read.incomplete,
              expected == ProfileOrientation::kUnknown ? 1 : 0);
  }
}

TEST(SweepTest, HasADirection) {
  for (const auto& [stored, expected] :
       {std::pair{0U, SweepDirection::kDefault},
        {2U, SweepDirection::kFirst},
        {3U, SweepDirection::kSecond},
        {4U, SweepDirection::kBoth},
        {5U, SweepDirection::kUnknown}}) {
    const auto read = ReadSweep({.direction = stored});
    ASSERT_TRUE(read.feature.sweep) << stored;
    EXPECT_EQ(read.feature.sweep->direction, expected) << stored;
    EXPECT_EQ(read.incomplete, expected == SweepDirection::kUnknown ? 1 : 0);
  }
}

TEST(SweepTest, OnlyProvedAlignmentsAreKnown) {
  struct Case {
    uint8_t minimum_twist;
    uint16_t object;
    uint8_t no_alignment;
    PathAlignment expected;
  };
  for (const auto& [minimum_twist, object, no_alignment, expected] :
       {Case{1, 0, 0, PathAlignment::kMinimumTwist},
        Case{0, 0, 0, PathAlignment::kUnknown},
        Case{0, 0x8000 | kOtherTag, 1, PathAlignment::kUnknown},
        Case{1, 0, 1, PathAlignment::kUnknown}}) {
    const auto read = ReadSweep({.minimum_twist = minimum_twist,
                                 .object = object,
                                 .no_alignment = no_alignment});
    ASSERT_TRUE(read.feature.sweep);
    EXPECT_EQ(read.feature.sweep->path_alignment, expected);
    EXPECT_EQ(read.incomplete, 0);
  }
}

TEST(SweepTest, HasATwist) {
  for (const auto& [stored, expected] :
       {std::pair{8U, ProfileOrientation::kTwistAlongPath},
        {9U, ProfileOrientation::kTwistKeepingNormal}}) {
    const auto read =
        ReadSweep({.orientation = stored, .twist = 0.7, .twist_reversed = 1});
    ASSERT_TRUE(read.feature.sweep);
    EXPECT_EQ(read.feature.sweep->orientation, expected);
    EXPECT_EQ(read.feature.sweep->twist_angle, 0.7);
    EXPECT_TRUE(read.feature.sweep->is_twist_reversed);
    EXPECT_EQ(read.incomplete, 0);
  }
}

TEST(SweepTest, TwistsMustAgreeWithTheirDimension) {
  for (const double angle : {0.7, 0.8}) {
    SweepWriter in("moSweep_c");
    in.Inputs();
    in.Options(StoredSweep{.orientation = 8, .twist = 0.7});
    in.Angle("D4", angle);
    const auto [feature, incomplete] = Read(in.out);
    ASSERT_EQ(feature.dimensions.size(), 1);
    ASSERT_TRUE(feature.sweep);
    EXPECT_EQ(feature.sweep->twist_angle.has_value(), angle == 0.7);
    EXPECT_EQ(incomplete, angle == 0.7 ? 0 : 1);
  }
}

TEST(SweepTest, CanHaveACircularProfile) {
  for (const double diameter : {0.004, 0.005}) {
    SweepWriter in("moSweep_c");
    in.Contact();
    in.Reference(kPathId);
    in.Options(StoredSweep{.circular = 1, .diameter = 0.004});
    in.Length("D3", diameter);
    const auto [feature, incomplete] = Read(in.out);
    ASSERT_TRUE(feature.sweep);
    EXPECT_TRUE(feature.sweep->has_circular_profile);
    EXPECT_EQ(feature.sweep->circular_profile_diameter.has_value(),
              diameter == 0.004);
    EXPECT_EQ(incomplete, diameter == 0.004 ? 0 : 1);
  }
}

TEST(SweepTest, CanBeThin) {
  for (const bool has_second : {true, false}) {
    SweepWriter in("moSweep_c");
    in.Inputs();
    in.Options(StoredSweep{.is_thin = 1, .wall = 3});
    in.Length("D1", 0.001);
    if (has_second) in.Length("D2", 0.002);
    const auto [feature, incomplete] = Read(in.out);
    ASSERT_TRUE(feature.sweep);
    EXPECT_EQ(feature.sweep->wall.type, WallType::kBothSides);
    EXPECT_EQ(feature.sweep->wall.thickness, 0.001);
    EXPECT_EQ(feature.sweep->wall.second_thickness.has_value(), has_second);
    EXPECT_EQ(incomplete, has_second ? 0 : 1);
  }
}

TEST(SweepTest, AnEdgeCanBeThePath) {
  const auto face = [](uint32_t feature, uint32_t kind) {
    return std::vector<StoredStep>{
        {"moEndFace3IntSurfIdRep_c", feature, {kind, 0, 0}}};
  };
  // The feature of the second face, which can be unknown, and the edges
  for (const auto& [feature_id, edges] :
       {std::pair{kBlockId, 1}, {77U, 1}, {kBlockId, 2}}) {
    SweepWriter in("moSweep_c");
    in.Reference(kProfileId);
    in.Contact();
    for (int i = 0; i < edges; ++i)
      in.Edge({.faces = {face(kBlockId, 1), face(feature_id, 2)}});
    in.Options(StoredSweep{});
    const auto [feature, incomplete] = Read(in.out);
    const bool is_known = feature_id == kBlockId && edges == 1;
    ASSERT_TRUE(feature.sweep);
    ASSERT_EQ(feature.sweep->path_edge.has_value(), is_known);
    EXPECT_EQ(incomplete, is_known ? 0 : 1);
    ASSERT_EQ(feature.sketches.size(), 1);
    EXPECT_EQ(feature.sketches[0].role, SketchRole::kProfile);
    if (is_known)
      EXPECT_EQ(feature.sweep->path_edge->first_face.front().feature_index, 1);
  }
}

TEST(SweepTest, AGuideCurveIsNotTakenForThePath) {
  const std::vector<StoredStep> face{
      {"moEndFace3IntSurfIdRep_c", kBlockId, {1, 0, 0}}};
  SweepWriter in("moSweep_c");
  in.Reference(kProfileId);
  in.Contact();
  in.Edge({.faces = {face, face}});
  in.Reference(kPathId);  // of the guide curve
  in.Options(StoredSweep{});
  const auto [feature, incomplete] = Read(in.out);
  ASSERT_TRUE(feature.sweep);
  EXPECT_FALSE(feature.sweep->path_edge);
  ASSERT_EQ(feature.sketches.size(), 1);
  EXPECT_EQ(feature.sketches[0].role, SketchRole::kProfile);
  EXPECT_EQ(incomplete, 1);
}

TEST(SweepTest, AbsentIfTheOptionsDoNotFit) {
  const std::vector<StoredSweep> cases{
      {.propagates = 2}, {.end_faces = 2},    {.tangency = 2},
      {.smoothing = 2},  {.faces = 1},        {.is_thin = 2},
      {.wall = 4},       {.merges = 2},       {.twist_reversed = 2},
      {.circular = 2},   {.minimum_twist = 2}};
  for (std::size_t i = 0; i < cases.size(); ++i) {
    const auto read = ReadSweep(cases[i]);
    EXPECT_FALSE(read.feature.sweep) << i;
    EXPECT_EQ(read.incomplete, 1) << i;
  }
}

TEST(SweepTest, WithoutAReferenceEndTheOptionsMustBeUnique) {
  for (const int count : {1, 2}) {
    SweepWriter in("moSweep_c");
    in.Inputs(false);
    for (int i = 0; i < count; ++i)
      in.Options(StoredSweep{.orientation = 1, .twist = 0.5});
    const auto read = Read(in.out);
    EXPECT_EQ(read.feature.sweep.has_value(), count == 1);
    EXPECT_EQ(read.incomplete, count == 1 ? 0 : 1);
  }
}

TEST(SweepTest, StoredSweepsMustAgree) {
  for (const uint32_t orientation : {0U, 1U}) {
    SweepWriter in("moSweep_c");
    in.Inputs();
    in.Options(StoredSweep{});
    in.Feature("moSweep_c", kShapeId, "Shape");
    in.Inputs();
    in.Options(StoredSweep{.orientation = orientation});
    const auto read = Read(in.out);
    EXPECT_EQ(read.feature.sweep.has_value(), orientation == 0);
    EXPECT_EQ(read.incomplete, orientation == 0 ? 0 : 1);
  }
}

TEST(SweepTest, SurvivesTruncation) {
  SweepWriter in("moSweep_c");
  const std::size_t begin = in.out.size();
  in.Inputs();
  in.Options(StoredSweep{});
  for (std::size_t size = begin; size < in.out.size(); ++size) {
    const auto stream =
        internal::ReadFeatureStream(std::span(in.out).first(size));
    ASSERT_TRUE(stream);
    EXPECT_LE(stream->incomplete_sweeps, 1) << size;
  }
}

TEST(LoftTest, HasOptions) {
  const auto read = ReadLoft({.closed = 1,
                              .flags = 0x21,
                              .start = 1,
                              .start_reversed = 1,
                              .end = 3,
                              .start_length = 1.5});
  ASSERT_TRUE(read.feature.loft);
  Loft expected;
  expected.start = {EndTangency::kNormalToProfile, 1.5, true};
  expected.end = {EndTangency::kAdjacentFaces, 1, false};
  expected.guide_influence = GuideInfluence::kGlobal;
  expected.is_closed = true;
  expected.keeps_tangency = true;
  expected.uses_advanced_smoothing = true;
  expected.merges_result = true;
  expected.wall.type = WallType::kNone;
  EXPECT_EQ(read.feature.loft, expected);
  EXPECT_FALSE(read.feature.sweep);
  EXPECT_EQ(read.incomplete, 0);
}

TEST(LoftTest, HasAGuideInfluence) {
  for (const auto& [stored, expected] :
       {std::pair{0, GuideInfluence::kNextGuide},
        {0x10, GuideInfluence::kNextSharp},
        {0x40, GuideInfluence::kNextEdge}}) {
    const auto read = ReadLoft({.flags = static_cast<uint8_t>(stored)});
    ASSERT_TRUE(read.feature.loft) << stored;
    EXPECT_EQ(read.feature.loft->guide_influence, expected) << stored;
    EXPECT_FALSE(read.feature.loft->uses_advanced_smoothing);
  }
}

TEST(LoftTest, EndsCanBeUncertain) {
  const auto read = ReadLoft({.unknown = 5});
  ASSERT_TRUE(read.feature.loft);
  EXPECT_FALSE(read.feature.loft->start);
  EXPECT_FALSE(read.feature.loft->end);
  EXPECT_EQ(read.incomplete, 1);
  const auto unknown = ReadLoft({.end = 9});
  ASSERT_TRUE(unknown.feature.loft && unknown.feature.loft->end);
  EXPECT_EQ(unknown.feature.loft->end->tangency, EndTangency::kUnknown);
  EXPECT_EQ(unknown.incomplete, 1);
}

TEST(LoftTest, CanBeThin) {
  SweepWriter in("moBlendCut_c");
  in.Reference(kProfileId);
  in.Reference(kPathId);
  in.Options(StoredLoft{.is_thin = 1, .wall = 2});
  in.Length("D1", 0.001);
  const auto [feature, incomplete] = Read(in.out);
  ASSERT_TRUE(feature.loft);
  EXPECT_EQ(feature.loft->wall.type, WallType::kMidPlane);
  EXPECT_EQ(feature.loft->wall.thickness, 0.001);
  EXPECT_EQ(incomplete, 0);
}

TEST(LoftTest, AbsentIfTheOptionsDoNotFit) {
  const std::vector<StoredLoft> cases{
      {.closed = 2},         {.tangency = 2},     {.flags = 0x30},
      {.start_reversed = 2}, {.end_reversed = 2}, {.start_length = 0},
      {.end_length = 1e9},   {.is_thin = 2},      {.wall = 4},
      {.merges = 2}};
  for (std::size_t i = 0; i < cases.size(); ++i) {
    const auto read = ReadLoft(cases[i]);
    EXPECT_FALSE(read.feature.loft) << i;
    EXPECT_EQ(read.incomplete, 1) << i;
  }
}

TEST(SweepTest, ValuesHaveNames) {
  EXPECT_STREQ(ToString(ProfileOrientation::kUnknown), "unknown");
  EXPECT_STREQ(ToString(ProfileOrientation::kFollowTwoGuides),
               "follow two guides");
  EXPECT_STREQ(ToString(PathAlignment::kNone), "none");
  EXPECT_STREQ(ToString(SweepDirection::kSecond), "second");
  EXPECT_STREQ(ToString(EndTangency::kDirectionVector), "direction vector");
  EXPECT_STREQ(ToString(GuideInfluence::kNextEdge), "next edge");
}

}  // namespace
}  // namespace openswfeat
