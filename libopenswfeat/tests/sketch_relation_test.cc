// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/sketch.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using Type = SketchRelationType;
constexpr const char* kPoint = "sgPointHandle";
constexpr const char* kLine = "sgLineHandle";
constexpr const char* kArc = "sgArcHandle";
constexpr uint32_t kDistance = 1, kHorizontal = 4, kParallel = 7,
                   kCoincident = 9, kDiameter = 15, kOffsetEdge = 16,
                   kSketchOffset = 47, kPatternCount = 76;

// Two lines, a circle and a copy of an edge. The curves have the numbers 0, 1
// and 2.
SketchWriter Start(HeadForm form = HeadForm::kNew) {
  SketchWriter in;
  in.form = form;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moProfileFeature_c", 30, "Sketch1");
  in.Count(6);
  in.Point(0, 0);
  in.Point(4, 0);
  in.Point(0, 3);
  in.Point(4, 3);
  in.Point(9, 9);
  in.Point(10, 9);
  in.Count(3);
  in.Line(0, 1);
  in.Line(0, 1, {.is_external = true});
  in.Line(2, 3);
  in.Count(1);
  in.Arc({.start = 5, .end = 5, .center = 4});
  return in;
}

// Nothing if the constraints are not read.
std::optional<SketchConstraints> Read(SketchWriter in) {
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || stream->features.size() < 2 || !stream->features[1].sketch) {
    ADD_FAILURE() << "The stream must have a folder and a sketch";
    return {};
  }
  const auto& constraints = stream->features[1].sketch->constraints;
  EXPECT_EQ(stream->unreadable_constraints, constraints ? 0 : 1);
  return constraints;
}

class SketchConstraintsFormTest : public testing::TestWithParam<HeadForm> {};

TEST_P(SketchConstraintsFormTest, ReadsDimensionsAndRelations) {
  auto in = Start(GetParam());
  StoredLink driven{kDiameter, {{kArc, 0}}};
  driven.is_driven = true;
  in.Dimension(1, "D1", 2, driven);
  in.Dimension(2, "D2", 3, {kDistance, {{kLine, 0}, {kLine, 2}}});
  in.Dimension(0, "D3", 5, {kDistance, {{kPoint, 0}, {kPoint, 3}}});
  in.Relation(1, {kHorizontal, {{kLine, 0}}});
  in.Relation(2, {kParallel, {{kLine, 2}, {kLine, 1}}});
  in.Relation(0, {kCoincident, {{kPoint, 4}, {kArc, 0}}});
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  using Form = DimensionForm;
  EXPECT_EQ(constraints->dimensions,
            (std::vector<SketchDimension>{
                {{"D1", Length{2}, Form::kDiameter, {}},
                 Type::kDiameter,
                 true,
                 {CurveReference{2}}},
                {{"D2", Length{3}, Form::kDistance, {}},
                 Type::kDistance,
                 false,
                 {CurveReference{0}, CurveReference{1}}},
                {{"D3", Length{5}, Form::kDistance, {}},
                 Type::kDistance,
                 false,
                 {SketchPoint{0, 0}, SketchPoint{4, 3}}},
            }));
  EXPECT_EQ(constraints->relations,
            (std::vector<SketchRelation>{
                {Type::kHorizontal, {CurveReference{0}}},
                {Type::kParallel, {CurveReference{1}, ExternalReference{}}},
                {Type::kCoincident, {SketchPoint{9, 9}, CurveReference{2}}},
            }));
  EXPECT_TRUE(constraints->unreadable_dimensions.empty());
}
INSTANTIATE_TEST_SUITE_P(Forms, SketchConstraintsFormTest,
                         testing::Values(HeadForm::kNew, HeadForm::kOld));

using State = openswfeat::SketchConstraintState;

// The state does not depend on whether a dimension is driven.
TEST_P(SketchConstraintsFormTest, ReadsStates) {
  constexpr std::array kStates{State::kSolved, State::kOverDefining,
                               State::kUnsolved};
  constexpr uint16_t kFirstState = 2;
  for (const bool is_driven : {false, true}) {
    for (std::size_t i = 0; i < kStates.size(); ++i) {
      const auto state = static_cast<uint16_t>(kFirstState + i);
      StoredLink link{kDistance, {{kPoint, 0}, {kPoint, 3}}, state};
      link.is_driven = is_driven;
      auto in = Start(GetParam());
      in.Dimension(1, "D1", 5, link);
      in.Relation(1, {kHorizontal, {{kLine, 0}}, state});
      const auto constraints = Read(std::move(in));
      ASSERT_TRUE(constraints);
      ASSERT_EQ(constraints->dimensions.size(), 1);
      EXPECT_EQ(constraints->dimensions[0].is_driven, is_driven);
      EXPECT_EQ(constraints->dimensions[0].state, kStates[i]);
      ASSERT_EQ(constraints->relations.size(), 1);
      EXPECT_EQ(constraints->relations[0].state, kStates[i]);
    }
  }
}

TEST(SketchConstraintsTest, StatesHaveNames) {
  EXPECT_EQ(std::string(ToString(State::kSolved)), "solved");
  EXPECT_EQ(std::string(ToString(State::kOverDefining)), "over defining");
  EXPECT_EQ(std::string(ToString(State::kUnsolved)), "unsolved");
}

TEST(SketchConstraintsTest, CanBeEmpty) {
  EXPECT_EQ(Read(Start()), SketchConstraints{});
}

TEST(SketchConstraintsTest, ReadsPatternCountsAndAngles) {
  auto in = Start();
  in.Dimension(1, "D1", 0.5, {2, {{kLine, 0}, {kLine, 2}}});
  in.PatternCount("D2", 7, {kPatternCount, {}});
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  ASSERT_EQ(constraints->dimensions.size(), 2);
  EXPECT_EQ(constraints->dimensions[0].dimension.value,
            DimensionValue(Angle{0.5}));
  EXPECT_EQ(constraints->dimensions[1].dimension.value,
            DimensionValue(Count{7}));
  EXPECT_TRUE(constraints->dimensions[1].references.empty());
}

TEST(SketchConstraintsTest, LeavesOutOutdatedEntries) {
  auto in = Start();
  in.Dimension(2, "D1", 9, {kDistance, {{kPoint, 0}, {kPoint, 3}}, 2, true});
  in.Dimension(0, "D1", 5, {kDistance, {{kPoint, 0}, {kPoint, 3}}});
  in.Relation(3, {kHorizontal, {{kLine, 0}}, 4, true});
  in.Relation(0, {kHorizontal, {{kLine, 0}}, 6, true});
  in.Relation(0, {kHorizontal, {{kLine, 2}}});
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  ASSERT_EQ(constraints->dimensions.size(), 1);
  EXPECT_EQ(constraints->dimensions[0].dimension.value,
            DimensionValue(Length{5}));
  EXPECT_EQ(constraints->relations.size(), 1);
}

TEST(SketchConstraintsTest, UncertainDimensionsAreListed) {
  auto in = Start();
  in.Dimension(4, "D1", 1, {kDistance, {{kPoint, 0}, {kPoint, 1}}});
  in.Dimension(0, "D1", 2, {kDistance, {{kPoint, 0}, {kPoint, 1}}});
  // From something to itself, but not zero
  in.Dimension(0, "D2", 3, {kDistance, {{kPoint, 1}, {kPoint, 1}}});
  in.Dimension(0, "D3", 4, {kDistance, {{kPoint, 0}, {kPoint, 1}}});
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  ASSERT_EQ(constraints->dimensions.size(), 1);
  EXPECT_EQ(constraints->dimensions[0].dimension.name, "D3");
  EXPECT_EQ(constraints->unreadable_dimensions,
            (std::vector<std::string>{"D1", "D2"}));
}

// Ordinate dimensions have such a dimension for their origin. SolidWorks says
// that it is driven.
TEST(SketchConstraintsTest, ReadsDimensionsFromSomethingToItself) {
  auto in = Start();
  in.Dimension(2, "D2", 5, {kDistance, {{kPoint, 0}, {kPoint, 3}}});
  in.Dimension(0, "D1", 0, {kDistance, {{kPoint, 3}, {kPoint, 3}}});
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  EXPECT_TRUE(constraints->unreadable_dimensions.empty());
  ASSERT_EQ(constraints->dimensions.size(), 2);
  const auto& origin = constraints->dimensions[1];
  EXPECT_EQ(origin.dimension.value, DimensionValue(Length{0}));
  EXPECT_TRUE(origin.is_driven);
  EXPECT_EQ(origin.references, (std::vector<SketchReference>{
                                   SketchPoint{4, 3}, SketchPoint{4, 3}}));
  EXPECT_FALSE(constraints->dimensions[0].is_driven);
}

// Only the constraints tell which state of a dimension is the current one.
TEST(SketchConstraintsTest, TellTheCurrentStateOfADimension) {
  auto in = Start();
  in.Dimension(3, "Width", 1, {kDistance, {{kPoint, 0}, {kPoint, 1}}, 2, true});
  in.Dimension(0, "Width", 2, {kDistance, {{kPoint, 0}, {kPoint, 1}}});
  in.Dimension(0, "Height", 3, {kDistance, {{kPoint, 0}, {kPoint, 1}}});
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& sketch = stream->features.at(1);
  EXPECT_TRUE(sketch.unreadable_dimensions.empty());
  ASSERT_EQ(sketch.dimensions.size(), 2);
  EXPECT_EQ(sketch.dimensions[0].name, "Width");
  EXPECT_EQ(sketch.dimensions[0].value, DimensionValue(Length{2}));
  EXPECT_EQ(sketch.dimensions[1].name, "Height");
}

// SolidWorks keeps the dimensions that the user has deleted.
TEST(SketchConstraintsTest, DeletedDimensionsAreNotOfTheSketch) {
  const StoredLink active{kDistance, {{kPoint, 0}, {kPoint, 1}}};
  const StoredLink deleted{kDistance, {{kPoint, 0}, {kPoint, 1}}, 2, true};
  auto in = Start();
  in.Dimension(5, "Width", 1, active);
  in.Dimension(0, "Deleted", 2, deleted);
  in.Dimension(0, "Deleted twice", 3, deleted);
  in.Dimension(0, "Deleted twice", 4, deleted);
  // From something to itself, but not zero, which is not certain.
  in.Dimension(0, "Uncertain", 5, {kDistance, {{kPoint, 1}, {kPoint, 1}}});
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& sketch = stream->features.at(1);
  EXPECT_TRUE(sketch.unreadable_dimensions.empty());
  ASSERT_EQ(sketch.dimensions.size(), 2);
  EXPECT_EQ(sketch.dimensions[0].name, "Width");
  EXPECT_EQ(sketch.dimensions[1].name, "Uncertain");
}

TEST(SketchConstraintsTest, ReadsOffsetsWithoutReferences) {
  auto in = Start();
  in.Dimension(1, "D1", 0.5, {kOffsetEdge, {}});
  in.Dimension(1, "D2", 0.7, {kSketchOffset, {}});
  in.Dimension(1, "D3", 5, {kDistance, {{kPoint, 0}, {kPoint, 3}}});
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  ASSERT_EQ(constraints->dimensions.size(), 3);
  EXPECT_EQ(constraints->dimensions[0].type, Type::kOffsetEdge);
  EXPECT_EQ(constraints->dimensions[0].dimension.value,
            DimensionValue(Length{0.5}));
  EXPECT_EQ(constraints->dimensions[1].type, Type::kSketchOffset);
}

TEST(SketchConstraintsTest, ReadsDimensionsWithoutNumber) {
  auto in = Start();
  in.parameter_number = 0xffffffff;
  in.Dimension(1, "D1", 5, {kDistance, {{kPoint, 0}, {kPoint, 3}}});
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  EXPECT_EQ(constraints->dimensions.size(), 1);
}

TEST(SketchConstraintsTest, ReferencesIntoBlocksAreUnknown) {
  auto in = Start();
  StoredLink link{kDistance, {{kPoint, 0}, {kPoint, 0}}};
  link.block = 2000;
  in.Dimension(1, "D1", 5, link);
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  ASSERT_EQ(constraints->dimensions.size(), 1);
  EXPECT_EQ(
      constraints->dimensions[0].references,
      (std::vector<SketchReference>{UnknownReference{}, UnknownReference{}}));
}

// The value is in the stream of the configuration. Several dimensions can use
// the same one, even if it has a name like D1.
TEST(SketchConstraintsTest, ReadsSharedDimensions) {
  constexpr uint32_t kClass = kStart - 40;  // of the lengths
  constexpr const char* kLength = "moLengthParameter_c";
  const Bytes list =
      SharedDimensions({{kLength, "D5", 3}, {kLength, "Width", 4}}, 2);
  const StoredLink link{kDistance, {{kPoint, 0}, {kPoint, 1}}};
  auto in = Start();
  in.DimensionWithTag(4, kClass, "D1", 5, link);
  in.SharedDimension(0, kClass + 1, link);
  in.SharedDimension(0, kClass + 3, link);
  in.SharedDimension(0, kClass + 1, link);
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out, list);
  ASSERT_TRUE(stream && stream->features.at(1).sketch);
  const auto& constraints = stream->features[1].sketch->constraints;
  ASSERT_TRUE(constraints);
  EXPECT_TRUE(constraints->unreadable_dimensions.empty());
  std::vector<std::pair<std::string, DimensionValue>> found;
  for (const auto& item : constraints->dimensions)
    found.emplace_back(item.dimension.name, item.dimension.value);
  EXPECT_EQ(found, (std::vector<std::pair<std::string, DimensionValue>>{
                       {"D1", Length{5}},
                       {"D5", Length{3}},
                       {"Width", Length{4}},
                       {"D5", Length{3}}}));

  // Without the list, neither names nor values of the others are known.
  const auto without = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(without && without->features.at(1).sketch);
  const auto& unknown = without->features[1].sketch->constraints;
  ASSERT_TRUE(unknown);
  EXPECT_EQ(unknown->dimensions.size(), 1);
  EXPECT_EQ(unknown->unreadable_dimensions, std::vector<std::string>{""});
}

// The list does not tell the numbers, because an earlier object declares the
// class.
TEST(SketchConstraintsTest, UsesOfSharedDimensionsProveTheirNumbers) {
  constexpr const char* kLength = "moLengthParameter_c";
  constexpr uint16_t kNumber = 0x100;
  const Bytes list = SharedDimensionsWithEarlier(
      {kLength, "D1", 9}, {0x58},
      {{kLength, "Width", 3}, {kLength, "Height", 4}});
  const StoredLink link{kDistance, {{kPoint, 0}, {kPoint, 1}}};
  auto in = Start();
  in.SharedDimension(2, kNumber + 1, link);
  in.SharedDimension(0, kNumber + 3, link);
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out, list);
  ASSERT_TRUE(stream && stream->features.at(1).sketch);
  const auto& constraints = stream->features[1].sketch->constraints;
  ASSERT_TRUE(constraints);
  ASSERT_EQ(constraints->dimensions.size(), 2);
  EXPECT_EQ(constraints->dimensions[0].dimension.name, "Width");
  EXPECT_EQ(constraints->dimensions[1].dimension.name, "Height");
}

// Both dimensions cannot have the name.
TEST(SketchConstraintsTest, SharedDimensionWithAUsedNameIsUncertain) {
  constexpr uint32_t kClass = kStart - 40;
  const Bytes list = SharedDimensions({{"moLengthParameter_c", "D1", 3}}, 1);
  const StoredLink link{kDistance, {{kPoint, 0}, {kPoint, 1}}};
  auto in = Start();
  in.DimensionWithTag(2, kClass, "D1", 5, link);
  in.SharedDimension(0, kClass + 1, link);
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out, list);
  ASSERT_TRUE(stream && stream->features.at(1).sketch);
  const auto& constraints = stream->features[1].sketch->constraints;
  ASSERT_TRUE(constraints);
  EXPECT_TRUE(constraints->dimensions.empty());
  EXPECT_EQ(constraints->unreadable_dimensions, std::vector<std::string>{"D1"});
}

TEST(SketchConstraintsTest, UnknownReferences) {
  auto in = Start();
  in.Relation(3, {kHorizontal, {{kLine, 8}}});
  in.Relation(0, {kHorizontal, {{kPoint, 8}}});
  in.Relation(0, {kHorizontal, {{"sgOtherHandle", 0}}});
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  ASSERT_EQ(constraints->relations.size(), 3);
  for (const auto& relation : constraints->relations)
    EXPECT_EQ(relation.references,
              std::vector<SketchReference>{UnknownReference{}});
}

TEST(SketchConstraintsTest, IncompleteListsAreUnreadable) {
  const StoredLink link{kHorizontal, {{kLine, 0}}};
  auto too_few = Start();
  too_few.Relation(3, link);
  too_few.Relation(0, link);
  EXPECT_FALSE(Read(std::move(too_few)));
  auto too_many = Start();
  too_many.Relation(1, link);
  too_many.Relation(0, link);
  EXPECT_FALSE(Read(std::move(too_many)));
  auto dimension = Start();
  dimension.Dimension(2, "D1", 1, {kDistance, {{kPoint, 0}, {kPoint, 1}}});
  EXPECT_FALSE(Read(std::move(dimension)));
  auto state = Start();
  state.Relation(1, {kHorizontal, {{kLine, 0}}, 5});
  EXPECT_FALSE(Read(std::move(state)));
}

TEST(SketchConstraintsTest, NumbersOfFollowingEntries) {
  for (const uint16_t number : {0, 1, 2, 0x7fff, 0x8000, 0x8001, 0xffff}) {
    auto in = Start();
    in.Dimension(2, "D1", 1, {kDistance, {{kPoint, 0}, {kPoint, 1}}});
    in.Dimension(number, "D2", 2, {kDistance, {{kPoint, 0}, {kPoint, 2}}});
    const bool is_known = number <= 1 || number == 0x8000 || number == 0xffff;
    EXPECT_EQ(Read(std::move(in)).has_value(), is_known) << number;
  }
  // It is not a count.
  auto in = Start();
  in.Dimension(0x8000, "D1", 1, {kDistance, {{kPoint, 0}, {kPoint, 1}}});
  EXPECT_FALSE(Read(std::move(in)));
}

// SolidWorks keeps outdated dimensions without a name. They count, too.
TEST(SketchConstraintsTest, DimensionsWithoutName) {
  for (const bool is_outdated : {true, false}) {
    const StoredLink link{
        kDistance, {{kPoint, 0}, {kPoint, 1}}, 2, is_outdated};
    auto in = Start();
    in.UnnamedDimension(3, 0, link);
    in.Dimension(0, "D1", 5, {kDistance, {{kPoint, 0}, {kPoint, 3}}});
    in.UnnamedDimension(0, 7, link);
    const auto constraints = Read(std::move(in));
    ASSERT_TRUE(constraints);
    ASSERT_EQ(constraints->dimensions.size(), 1);
    EXPECT_EQ(constraints->dimensions[0].dimension.name, "D1");
    EXPECT_EQ(constraints->unreadable_dimensions,
              is_outdated ? std::vector<std::string>{}
                          : std::vector<std::string>{""});
  }
}

TEST(SketchConstraintsTest, OutdatedUsesOfUnknownParametersCount) {
  auto in = Start();
  in.SharedDimension(2, 700, {kDistance, {{kPoint, 0}, {kPoint, 1}}, 2, true});
  in.Dimension(0, "D1", 5, {kDistance, {{kPoint, 0}, {kPoint, 3}}});
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  EXPECT_EQ(constraints->dimensions.size(), 1);
  EXPECT_TRUE(constraints->unreadable_dimensions.empty());
}

TEST(SketchConstraintsTest, TextInFrontOfTheValueIsNotTheName) {
  const StoredLink link{kDistance, {{kPoint, 0}, {kPoint, 1}}};
  auto in = Start();
  in.DimensionWithText(1, "D1", "Text", 5, link);
  const auto constraints = Read(std::move(in));
  ASSERT_TRUE(constraints);
  ASSERT_EQ(constraints->dimensions.size(), 1);
  EXPECT_EQ(constraints->dimensions[0].dimension.name, "D1");
  EXPECT_EQ(constraints->dimensions[0].dimension.value,
            DimensionValue(Length{5}));

  // An object of another class is not understood, so an entry is missing.
  auto other = Start();
  other.DimensionWithText(2, "D1", "Text", 5, link, kNameTag + 1);
  other.Dimension(0, "D2", 5, link);
  EXPECT_FALSE(Read(std::move(other)));
}

// No part may be read behind the end of the data.
TEST(SketchConstraintsTest, CutStreams) {
  auto in = Start();
  in.Dimension(1, "D1", 5, {kDistance, {{kPoint, 0}, {kPoint, 3}}});
  in.UnnamedDimension(1, 5, {kDistance, {{kPoint, 0}, {kPoint, 3}}});
  in.DimensionWithText(1, "D2", "Text", 5,
                       {kDistance, {{kPoint, 0}, {kPoint, 3}}});
  in.Relation(1, {kHorizontal, {{kLine, 0}}});
  for (std::size_t size = 0; size < in.out.size(); ++size) {
    const Bytes cut(in.out.begin(),
                    in.out.begin() + static_cast<std::ptrdiff_t>(size));
    const auto stream = internal::ReadFeatureStream(cut);
    if (stream) EXPECT_LE(stream->features.size(), 2);
  }
}

TEST(SketchConstraintsTest, TypesHaveNames) {
  EXPECT_EQ(std::string(ToString(Type::kUnknown)), "unknown");
  EXPECT_EQ(std::string(ToString(Type::kCoincident)), "coincident");
  EXPECT_EQ(std::string(ToString(Type::kSameCurveLength)), "same curve length");
  EXPECT_EQ(std::string(ToString(static_cast<Type>(200))), "invalid");
}

}  // namespace
}  // namespace openswfeat
