// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "hole_specification.h"

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests
using internal::HoleSpecification;

constexpr double kTip = 2.06, kCone = 1.57;

void AppendDouble(Bytes& out, double value) {
  const auto bits = std::bit_cast<uint64_t>(value);
  AppendU32(out, static_cast<uint32_t>(bits));
  AppendU32(out, static_cast<uint32_t>(bits >> 32));
}

struct StoredSpecification {
  uint32_t shape = 220;
  uint32_t category = 0;
  std::array<double, 5> parameters{};
  uint32_t entries = 1;
  uint32_t is_slot = 0;
  double slot_length = 0.01;
};

// What follows behind the shape.
Bytes BehindShape(const StoredSpecification& stored) {
  Bytes out;
  AppendU32(out, stored.category);
  AppendU32(out, 0);
  for (const auto* text : {"ISO", "Tapped hole", "M6"}) AppendText(out, text);
  for (const double value : stored.parameters) AppendDouble(out, value);
  AppendText(out, "");
  AppendZeros(out, 8);
  AppendText(out, "M6 Tapped Hole");
  AppendText(out, "M6");
  AppendZeros(out, 8);
  AppendText(out, "");
  AppendU32(out, 2);
  AppendU32(out, stored.entries);
  AppendZeros(out, stored.entries * std::size_t{12} + 52);
  AppendText(out, "");
  AppendZeros(out, 32);
  AppendText(out, "");
  AppendText(out, "");
  AppendU32(out, stored.is_slot);
  AppendDouble(out, stored.slot_length);
  return out;
}

Bytes Write(const StoredSpecification& stored) {
  Bytes out;
  AppendU32(out, 1);
  AppendText(out, "Bohrerdurchmesser");
  AppendText(out, "Bohrungstiefe");
  AppendU32(out, stored.shape);
  const Bytes rest = BehindShape(stored);
  out.insert(out.end(), rest.begin(), rest.end());
  return out;
}

std::optional<HoleSpecification> Read(const StoredSpecification& stored) {
  return internal::ReadHoleSpecification(Write(stored), 0);
}

std::vector<Dimension> Dimensions(const std::vector<DimensionValue>& rest) {
  std::vector<Dimension> result{{"Bohrerdurchmesser", Length{0.005}, {}, {}},
                                {"Bohrungstiefe", Length{0.02}, {}, {}}};
  for (const auto& value : rest)
    result.push_back({"D" + std::to_string(result.size()), value, {}, {}});
  return result;
}

TEST(HoleSpecificationTest, ReadsAllFields) {
  for (const uint32_t entries : {0, 1, 5}) {
    const auto read = Read({.shape = 220,
                            .category = 9,
                            .parameters = {0.001, 1, 2, 3, 4},
                            .entries = entries,
                            .is_slot = 1,
                            .slot_length = 0.03});
    ASSERT_TRUE(read);
    EXPECT_EQ(read->diameter_name, "Bohrerdurchmesser");
    EXPECT_EQ(read->depth_name, "Bohrungstiefe");
    EXPECT_EQ(read->shape, 220);
    EXPECT_EQ(read->category, 9);
    EXPECT_EQ(read->standard, "ISO");
    EXPECT_EQ(read->fastener, "Tapped hole");
    EXPECT_EQ(read->size, "M6");
    EXPECT_EQ(read->parameters, (std::array<double, 5>{0.001, 1, 2, 3, 4}));
    EXPECT_EQ(read->slot_length, 0.03) << entries;
  }
}

TEST(HoleSpecificationTest, OnlySlotsHaveALength) {
  ASSERT_TRUE(Read({}));
  EXPECT_FALSE(Read({})->slot_length);
  EXPECT_FALSE(Read({.entries = 5000})->slot_length);
  EXPECT_FALSE(Read({.is_slot = 1, .slot_length = -1})->slot_length);
  EXPECT_FALSE(Read({.is_slot = 1,
                     .slot_length = std::numeric_limits<double>::quiet_NaN()})
                   ->slot_length);
}

TEST(HoleSpecificationTest, NothingIfTheFieldsDoNotFit) {
  EXPECT_FALSE(Read({.parameters = {std::numeric_limits<double>::infinity()}}));
  const Bytes data = Write({});
  EXPECT_FALSE(internal::ReadHoleSpecification(data, 1));
  EXPECT_FALSE(internal::ReadHoleSpecification(data, data.size()));
}

TEST(HoleSpecificationTest, TruncatedData) {
  const Bytes data = Write({.category = 9, .is_slot = 1});
  for (std::size_t size = 0; size < data.size(); ++size) {
    const auto read =
        internal::ReadHoleSpecification(std::span(data).first(size), 0);
    if (read) EXPECT_FALSE(read->slot_length) << size;
  }
}

TEST(HoleTypeTest, DependsOnCategoryAndShape) {
  const auto type = [](uint32_t category, uint32_t shape) {
    HoleSpecification specification;
    specification.category = category;
    specification.shape = shape;
    return internal::ToHoleType(specification);
  };
  EXPECT_EQ(type(0, 230), HoleType::kSimple);
  EXPECT_EQ(type(1, 210), HoleType::kCounterbore);
  EXPECT_EQ(type(2, 224), HoleType::kCountersink);
  EXPECT_EQ(type(3, 243), HoleType::kTap);
  EXPECT_EQ(type(3, 220), HoleType::kTap);
  EXPECT_EQ(type(4, 260), HoleType::kPipeTap);
  EXPECT_EQ(type(5, 7), HoleType::kCounterbore);
  EXPECT_EQ(type(5, 9), HoleType::kCounterdrill);
  EXPECT_EQ(type(7, 200), HoleType::kCounterboreSlot);
  EXPECT_EQ(type(8, 235), HoleType::kCountersinkSlot);
  EXPECT_EQ(type(9, 221), HoleType::kSlot);
  // They contradict each other, or one of them is not known.
  EXPECT_EQ(type(0, 210), HoleType::kUnknown);
  EXPECT_EQ(type(1, 220), HoleType::kUnknown);
  EXPECT_EQ(type(6, 220), HoleType::kUnknown);
  EXPECT_EQ(type(0, 999), HoleType::kUnknown);
}

struct ShapeCase {
  std::string name;
  StoredSpecification stored;
  EndCondition end;
  std::vector<DimensionValue> values;
  HoleDimensions expected;
};
class HoleShapeTest : public testing::TestWithParam<ShapeCase> {};

TEST_P(HoleShapeTest, AssignsTheDimensions) {
  const auto& [name, stored, end, values, expected] = GetParam();
  const auto specification = Read(stored);
  ASSERT_TRUE(specification);
  const auto dimensions = Dimensions(values);
  EXPECT_EQ(internal::ToHoleDimensions(*specification, end, dimensions),
            expected);
  // Without the last one something is missing.
  EXPECT_FALSE(internal::ToHoleDimensions(
      *specification, end, std::span(dimensions).first(dimensions.size() - 1)));
}
constexpr auto kBlind = EndCondition::kBlind;
constexpr auto kThrough = EndCondition::kThroughAll;
INSTANTIATE_TEST_SUITE_P(
    Values, HoleShapeTest,
    testing::Values(
        ShapeCase{"simple",
                  {.shape = 220, .parameters = {0.001}},
                  kBlind,
                  {Angle{kTip}},
                  {.diameter = 0.005, .depth = 0.02, .drill_angle = kTip}},
        ShapeCase{"through", {.shape = 230}, kThrough, {}, {.diameter = 0.005}},
        ShapeCase{"all countersinks",
                  {.shape = 217, .category = 1, .parameters = {0.001}},
                  kThrough,
                  {Length{0.01}, Length{0.006}, Length{0.012}, Angle{kCone},
                   Length{0.007}, Angle{1.4}, Length{0.008}, Angle{1.5}},
                  {.diameter = 0.005,
                   .counterbore = Counterbore{0.01, 0.006},
                   .near_countersink = Countersink{0.012, kCone},
                   .middle_countersink = Countersink{0.007, 1.4},
                   .far_countersink = Countersink{0.008, 1.5},
                   .head_clearance = HeadClearance{0.001, true}}},
        ShapeCase{"countersink with included clearance",
                  {.shape = 224, .category = 2, .parameters = {1, 0, 0.002}},
                  kBlind,
                  {Length{0.012}, Angle{kCone}, Angle{kTip}},
                  {.diameter = 0.005,
                   .depth = 0.02,
                   .drill_angle = kTip,
                   .near_countersink = Countersink{0.012, kCone},
                   .head_clearance = HeadClearance{0.002, true}}},
        ShapeCase{"countersink with added clearance",
                  {.shape = 223, .category = 2, .parameters = {1, 1, 0.002}},
                  kBlind,
                  {Length{0.012}, Angle{kCone}, Angle{kTip}, Length{0.002}},
                  {.diameter = 0.005,
                   .depth = 0.02,
                   .drill_angle = kTip,
                   .near_countersink = Countersink{0.012, kCone},
                   .head_clearance = HeadClearance{0.002, false}}},
        ShapeCase{"thread",
                  {.shape = 240, .category = 3},
                  kBlind,
                  {Length{0.006}, Length{0.015}, Angle{kTip}},
                  {.diameter = 0.005,
                   .depth = 0.02,
                   .drill_angle = kTip,
                   .thread = HoleThread{0.006, 0.015, {}}}},
        ShapeCase{"tapered thread",
                  {.shape = 270, .category = 4},
                  kThrough,
                  {Length{0.009}, Angle{0.06}, Length{0.01}},
                  {.diameter = 0.005, .thread = HoleThread{0.009, 0.01, 0.06}}},
        ShapeCase{"legacy counterdrill",
                  {.shape = 9, .category = 5, .parameters = {0.001}},
                  kBlind,
                  {Length{0.01}, Length{0.006}, Angle{kTip}, Angle{kCone}},
                  {.diameter = 0.005,
                   .depth = 0.02,
                   .drill_angle = kTip,
                   .counterdrill = Counterdrill{0.01, 0.006, kCone}}},
        ShapeCase{
            "legacy countersink",
            {.shape = 3, .category = 5},
            kThrough,
            {Angle{kCone}, Length{0.012}},
            {.diameter = 0.005, .near_countersink = Countersink{0.012, kCone}}},
        ShapeCase{
            "slot",
            {.shape = 230, .category = 9, .is_slot = 1, .slot_length = 0.03},
            kThrough,
            {},
            {.diameter = 0.005, .slot_length = 0.03}}),
    [](const auto& instance) {
      std::string name = instance.param.name;
      for (char& c : name)
        if (c == ' ') c = '_';
      return name;
    });

TEST(HoleDimensionsTest, AbsentIfSomethingContradicts) {
  const auto simple = Read({.shape = 220});
  ASSERT_TRUE(simple);
  const auto read = [](const HoleSpecification& specification,
                       const std::vector<Dimension>& dimensions) {
    return internal::ToHoleDimensions(specification, kBlind, dimensions);
  };
  EXPECT_TRUE(read(*simple, Dimensions({Angle{kTip}})));
  // More dimensions are those that the user added.
  EXPECT_TRUE(read(*simple, Dimensions({Angle{kTip}, Length{1}})));
  EXPECT_FALSE(read(*simple, Dimensions({Length{kTip}})));
  EXPECT_FALSE(read(*simple, {}));
  auto renamed = Dimensions({Angle{kTip}});
  renamed[1].name = "D1";
  EXPECT_FALSE(read(*simple, renamed));
  const auto slot = Read({.shape = 220, .category = 9});
  ASSERT_TRUE(slot);
  EXPECT_FALSE(read(*slot, Dimensions({Angle{kTip}})));  // without a length
  const auto unknown = Read({.shape = 999});
  ASSERT_TRUE(unknown);
  EXPECT_FALSE(read(*unknown, Dimensions({Angle{kTip}})));
}

// A hole in a stream, with its position sketch.
constexpr uint32_t kPlaneId = 25, kBlockId = 32, kNoFeature = 0xffffffff;
class PlacedHoleWriter : public HoleWriter {
 public:
  PlacedHoleWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moRefPlane_c", kPlaneId, "Plane");
    Feature("moExtrusion_c", kBlockId, "Block");
  }
  void Placed(const std::vector<StoredReferenceFields>& references,
              const std::string& sketch = "moProfileFeature_c",
              const Bytes& specification = BehindShape({.category = 0})) {
    FeatureWithParts("moHoleWzd_c", 40, "Hole", 2);
    Feature(sketch, 41, "Position");
    for (const auto& reference : references) {
      Object("moSomeRef_w");
      Object(reference.is_on_body ? "moCompFace_c" : "moCompRefPlane_c");
      AppendU16(out, 0x8105);
      ReferenceFields(reference);
      AppendZeros(out, 20);
    }
    Feature("moProfileFeature_c", 42, "Profile");
    Hole({.end = 1, .type = 230, .specification = specification});
  }
};

const StoredReferenceFields kMark{.feature = kNoFeature, .is_on_body = false};
const StoredReferenceFields kOnPlane{.feature = kPlaneId, .is_on_body = false};
StoredReferenceFields OnFace(uint32_t feature = kBlockId) {
  return {.face = {{"moEndFace3IntSurfIdRep_c", feature, {0, 1, 0}}},
          .list_class = "moFaceRef_c",
          .list_number = 1};
}

std::optional<ParentReference> ReadStart(
    const std::vector<StoredReferenceFields>& references,
    const std::string& sketch = "moProfileFeature_c") {
  PlacedHoleWriter in;
  in.Placed(references, sketch);
  const auto stream = internal::ReadFeatureStream(in.out);
  EXPECT_TRUE(stream);
  if (!stream) return {};
  const auto& hole = stream->features.at(3).hole;
  EXPECT_TRUE(hole);
  // It has no dimensions.
  EXPECT_EQ(stream->incomplete_holes, 1);
  return hole ? hole->start : std::nullopt;
}

TEST(HoleStartTest, IsTheLastFace) {
  const auto start = ReadStart({OnFace(), kMark, OnFace()});
  ASSERT_TRUE(start);
  EXPECT_EQ(start->type, ParentType::kFace);
  EXPECT_EQ(start->feature_id, FeatureId{kBlockId});
  ASSERT_EQ(start->face.size(), 1);
  EXPECT_EQ(start->face[0].numbers, (std::vector<uint32_t>{0, 1, 0}));
}

TEST(HoleStartTest, CanBeAPlane) {
  const auto start = ReadStart({kOnPlane});
  ASSERT_TRUE(start);
  EXPECT_EQ(start->type, ParentType::kFeature);
  EXPECT_EQ(start->feature_id, FeatureId{kPlaneId});
}

TEST(HoleStartTest, AbsentIfNotCertain) {
  EXPECT_FALSE(ReadStart({}));
  EXPECT_FALSE(ReadStart({OnFace()}));  // can be another reference
  EXPECT_FALSE(ReadStart({kMark}));
  EXPECT_FALSE(ReadStart({kMark, kOnPlane}));
  EXPECT_FALSE(ReadStart({kMark, OnFace(77)}));
  EXPECT_FALSE(ReadStart({kMark, OnFace()}, "mo3DProfileFeature_c"));
}

TEST(HoleStreamTest, ReadsTypeAndTexts) {
  PlacedHoleWriter in;
  in.Placed({kOnPlane});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& hole = stream->features.at(3).hole;
  ASSERT_TRUE(hole);
  EXPECT_EQ(hole->type, HoleType::kSimple);
  EXPECT_EQ(hole->standard, "ISO");
  EXPECT_EQ(hole->fastener, "Tapped hole");
  EXPECT_EQ(hole->size, "M6");
  EXPECT_FALSE(hole->dimensions);
}

// The same hole can be stored several times.
TEST(HoleStreamTest, UnknownTypeIfStoredDifferently) {
  for (const uint32_t category : {0, 3}) {
    PlacedHoleWriter in;
    in.Placed({kOnPlane});
    in.Placed({kOnPlane}, "moProfileFeature_c",
              BehindShape({.category = category}));
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const auto& hole = stream->features.at(3).hole;
    ASSERT_TRUE(hole);
    EXPECT_EQ(hole->type,
              category == 0 ? HoleType::kSimple : HoleType::kUnknown);
    EXPECT_EQ(hole->size, category == 0 ? "M6" : "");
  }
}

TEST(HoleStreamTest, SurvivesTruncation) {
  PlacedHoleWriter in;
  in.Placed({kMark, OnFace()});
  for (std::size_t size = 0; size < in.out.size(); ++size)
    if (const auto stream =
            internal::ReadFeatureStream(std::span(in.out).first(size))) {
      EXPECT_LE(stream->features.size(), 6);
    }
}

}  // namespace
}  // namespace openswfeat
