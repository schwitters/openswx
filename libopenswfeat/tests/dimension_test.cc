// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/dimension.h"

#include <gtest/gtest.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "dimension_stream.h"
#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr const char* kLength = "moLengthParameter_c";
constexpr const char* kAngle = "moAngleParameter_c";
constexpr const char* kDistance = "ParallelPlaneDistanceDim_c";

DimensionWriter Start() {
  DimensionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  return in;
}

std::vector<std::string> Names(const Feature& feature) {
  std::vector<std::string> result;
  for (const auto& dimension : feature.dimensions)
    result.push_back(dimension.name);
  return result;
}

using Strings = std::vector<std::string>;

TEST(DimensionTest, ReadsValuesOfAllKinds) {
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  in.Dimension(kDistance, kLength, "D1", 0.012, 33);
  in.Dimension("AngleDim_c", kAngle, "D2", 0.5, 34);
  in.Count("D3", 7, 35);
  in.Dimension("moScalerDim_c", "moScalerParameter_c", "D4", 0.45, 36);
  in.Dimension("ThreeDRadiusDim_c", kLength, "D5", 0.003, 37);
  in.Dimension("ThreeDdiameterDim_c", kLength, "D6", 0.005, 38);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->dimensions_without_feature, 0);
  const auto& boss = stream->features.at(1);
  EXPECT_TRUE(boss.unreadable_dimensions.empty());
  using Form = DimensionForm;
  const std::vector<Dimension> expected{
      {"D1", Length{0.012}, Form::kDistance, {}},
      {"D2", Angle{0.5}, Form::kUnknown, {}},
      {"D3", Count{7}, Form::kUnknown, {}},
      {"D4", Factor{0.45}, Form::kUnknown, {}},
      {"D5", Length{0.003}, Form::kRadius, {}},
      {"D6", Length{0.005}, Form::kDiameter, {}},
  };
  EXPECT_EQ(boss.dimensions, expected);
}

TEST(DimensionTest, LaterDimensionsHaveOnlyTheNumberOfTheClass) {
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  in.Dimension(kDistance, kLength, "D1", 0.01, 33);
  in.Feature("moExtrusion_c", 50, "Other");
  in.Dimension(kDistance, kLength, "D1", 0.02, 43);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.at(2).dimensions.size(), 1);
  EXPECT_EQ(stream->features[2].dimensions[0].value,
            DimensionValue(Length{0.02}));
}

TEST(DimensionTest, ThicknessOfAShellIsADistance) {
  auto in = Start();
  in.Feature("moShell_c", 40, "Shell");
  in.Dimension("ThreeDRadiusDim_c", kLength, "D1", 0.002, 33);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.at(1).dimensions.size(), 1);
  EXPECT_EQ(stream->features[1].dimensions[0].form, DimensionForm::kDistance);
}

struct ToleranceCase {
  uint32_t stored_type;
  std::optional<Tolerance> expected;
};
class ToleranceTest : public testing::TestWithParam<ToleranceCase> {};

// The stream also keeps values that the type does not use.
TEST_P(ToleranceTest, ReadsWhatTheTypeUses) {
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  in.WithTolerance("D1", 0.01, {GetParam().stored_type, 0.0003, -0.0001}, 33);
  in.Dimension(kDistance, kLength, "D2", 0.02, 34);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& dimensions = stream->features.at(1).dimensions;
  ASSERT_EQ(dimensions.size(), 2);
  EXPECT_EQ(dimensions[0].tolerance, GetParam().expected);
  EXPECT_FALSE(dimensions[1].tolerance);
}
INSTANTIATE_TEST_SUITE_P(
    Types, ToleranceTest,
    testing::Values(
        ToleranceCase{0, {}},
        ToleranceCase{1, Tolerance{ToleranceType::kBasic, 0, 0, "", ""}},
        ToleranceCase{
            2, Tolerance{ToleranceType::kBilateral, 0.0003, -0.0001, "", ""}},
        ToleranceCase{
            3, Tolerance{ToleranceType::kLimit, 0.0003, -0.0001, "", ""}},
        ToleranceCase{
            4, Tolerance{ToleranceType::kSymmetric, 0.0003, -0.0003, "", ""}},
        ToleranceCase{5, Tolerance{ToleranceType::kMin, 0, 0, "", ""}},
        ToleranceCase{7, Tolerance{ToleranceType::kFit, 0, 0, "H7", "g6"}},
        ToleranceCase{8, Tolerance{ToleranceType::kFitWithTolerance, 0.0003,
                                   -0.0001, "H7", "g6"}},
        ToleranceCase{11, Tolerance{ToleranceType::kGeneral, 0, 0, "", ""}},
        ToleranceCase{12, Tolerance{ToleranceType::kUnknown, 0, 0, "", ""}}));

// A cosmetic thread is stored inside its hole, whose dimensions follow it.
TEST(DimensionTest, FindsTheFeatureAroundAnotherOne) {
  auto in = Start();
  in.Feature("moCut_c", 40, "Hole");
  in.Feature("moCosmeticThread_c", 50, "Thread");
  in.Dimension(kDistance, kLength, "D1", 0.01, 43);
  in.Dimension(kDistance, kLength, "D2", 0.02, 33);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Names(stream->features.at(1)), Strings{"D2"});
  EXPECT_EQ(Names(stream->features.at(2)), Strings{"D1"});
}

// A dimension that was added later has a number that fits to the bend.
TEST(DimensionTest, OuterFeaturesCompleteThoseInside) {
  auto in = Start();
  in.Feature("moEdgeFlange_c", 40, "Flange");
  in.Feature("moOneBend_c", 50, "Bend");
  in.Dimension(kDistance, kLength, "D1", 0.01, 45);
  in.Dimension(kDistance, kLength, "D1", 0.02, 35);
  in.Dimension(kDistance, kLength, "D2", 0.03, 48);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Names(stream->features.at(1)), (Strings{"D1", "D2"}));
  EXPECT_EQ(Names(stream->features.at(2)), Strings{"D1"});
}

// Dimensions that were added later have numbers that do not fit to the
// revolution, but a thread has neither an angle nor such a diameter.
TEST(DimensionTest, ThreadsHaveNoDimensionsOfARevolution) {
  constexpr const char* kDiameter = "moRevolvedRadiusDim_c";
  for (const std::string class_name : {"moRevolution_c", "moCut_c"}) {
    auto in = Start();
    in.Feature(class_name, 40, "Around");
    in.Feature("moCosmeticThread_c", 60, "Thread");
    in.Feature("moCosmeticThread_c", 62, "Other thread");
    in.Dimension("ThreeDdiameterDim_c", kLength, "D2", 0.006, 61);
    in.Dimension(kDiameter, kLength, "D2", 0.02, 70);
    in.Dimension("AngleDim_c", kAngle, "D1", 1.5, 71);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const auto& thread = stream->features.at(3);
    ASSERT_EQ(Names(thread), Strings{"D2"});
    EXPECT_EQ(thread.dimensions[0].value, DimensionValue(Length{0.006}));
    EXPECT_TRUE(thread.unreadable_dimensions.empty());
    EXPECT_TRUE(stream->features.at(2).dimensions.empty());
    // It is not known which dimensions of a cut these would be.
    const bool is_revolution = class_name == "moRevolution_c";
    EXPECT_EQ(Names(stream->features.at(1)),
              is_revolution ? (Strings{"D2", "D1"}) : Strings{});
    EXPECT_EQ(stream->dimensions_without_feature, is_revolution ? 0 : 2);
  }
}

// A thread only has a length and then a diameter. The numbers do not fit to
// the feature around it.
TEST(DimensionTest, LengthsBehindAThreadBelongToTheFeatureAroundIt) {
  for (const std::string class_name : {"moCut_c", "moShell_c"}) {
    auto in = Start();
    in.Feature(class_name, 40, "Around");
    in.Feature("moCosmeticThread_c", 60, "Thread");
    in.Dimension(kDistance, kLength, "D1", 0.01, 58);
    in.Dimension("ThreeDdiameterDim_c", kLength, "D2", 0.006, 59);
    in.Dimension(kDistance, kLength, "D1", 0.02, 70);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(Names(stream->features.at(2)), (Strings{"D1", "D2"}));
    // A shell has no threads inside.
    const bool is_cut = class_name == "moCut_c";
    EXPECT_EQ(Names(stream->features.at(1)),
              is_cut ? Strings{"D1"} : Strings{});
    EXPECT_EQ(stream->dimensions_without_feature, is_cut ? 0 : 1);
  }
}

// Such as those of an inserted part.
TEST(DimensionTest, CompleteThreadsGetNoFurtherDimensions) {
  auto in = Start();
  in.Feature("moCut_c", 40, "Around");
  in.Feature("moCosmeticThread_c", 60, "Thread");
  in.Dimension("ThreeDdiameterDim_c", kLength, "D2", 0.006, 59);
  in.Dimension("ThreeDdiameterDim_c", kLength, "D2.Other", 0.008, 70);
  in.Dimension("ThreeDRadiusDim_c", kLength, "D3.Other", 0.009, 71);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Names(stream->features.at(2)), Strings{"D2"});
  EXPECT_TRUE(stream->features.at(1).dimensions.empty());
  EXPECT_EQ(stream->dimensions_without_feature, 2);
}

TEST(DimensionTest, FeaturesCanHaveTwoDimensionsWithTheSameName) {
  auto in = Start();
  in.Feature("moBreakCornerFeat_c", 40, "Corner");
  in.Dimension("ThreeDRadiusDim_c", kLength, "D1", 0.005, 35);
  in.Dimension(kDistance, kLength, "D1", 0.001, 36);
  in.Dimension("ThreeDRadiusDim_c", kLength, "D1", 0.005, 37);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& corner = stream->features.at(1);
  ASSERT_EQ(Names(corner), (Strings{"D1", "D1"}));
  EXPECT_EQ(corner.dimensions[0].value, DimensionValue(Length{0.005}));
  EXPECT_EQ(corner.dimensions[1].value, DimensionValue(Length{0.001}));
  EXPECT_TRUE(corner.unreadable_dimensions.empty());
}

TEST(DimensionTest, CopiesMustAgreeOnDimensionsWithTheSameName) {
  const auto read = [](double second_value) {
    auto in = Start();
    for (const double value : {0.02, second_value}) {
      in.Feature("moFlatPattern_c", 40, "Flat");
      in.Dimension(kDistance, kLength, "D1", 0.01, 33);
      in.Dimension(kDistance, kLength, "D1", value, 34);
    }
    const auto stream = internal::ReadFeatureStream(in.out);
    EXPECT_TRUE(stream);
    return stream ? stream->features.at(1) : Feature{};
  };
  EXPECT_EQ(Names(read(0.02)), (Strings{"D1", "D1"}));
  const auto different = read(0.03);
  EXPECT_TRUE(different.dimensions.empty());
  EXPECT_EQ(different.unreadable_dimensions, Strings{"D1"});
}

struct ForeignNumberCase {
  std::string class_name;
  bool has_dimension = false;
  bool has_ends = false;
  uint32_t number = 0;
};
class ForeignNumberTest : public testing::TestWithParam<ForeignNumberCase> {};

// Dimensions from another part have the numbers of that part, which can fit to
// a feature in front by chance.
TEST_P(ForeignNumberTest, DoNotReachCompleteFeatures) {
  auto in = Start();
  in.Feature(GetParam().class_name, 40, "First");
  if (GetParam().has_dimension)
    in.Dimension(kDistance, kLength, "D2", 0.01, 39);
  if (GetParam().has_ends) {
    in.Object("moEndSpec_c");
    AppendZeros(in.out, 40);
  }
  in.Feature("Fillet_c", 50, "Fillet");
  in.Dimension("ThreeDRadiusDim_c", kLength, "D1", 0.002, GetParam().number);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Names(stream->features.at(2)), Strings{"D1"});
}
INSTANTIATE_TEST_SUITE_P(
    Features, ForeignNumberTest,
    testing::Values(
        ForeignNumberCase{
            .class_name = "moShell_c", .has_dimension = true, .number = 35},
        ForeignNumberCase{
            .class_name = "moCut_c", .has_ends = true, .number = 35},
        ForeignNumberCase{.class_name = "moHoleWzd_c", .number = 35},
        ForeignNumberCase{.class_name = "moShell_c", .number = 25}));

TEST(DimensionTest, CountsDimensionsOfUnknownFeatures) {
  auto in = Start();
  in.Dimension(kDistance, kLength, "D1", 0.01, 21);
  in.Feature("moProfileFeature_c", 40, "Sketch");
  in.Dimension(kDistance, kLength, "D1", 0.02, 33);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->dimensions_without_feature, 2);
  for (const auto& feature : stream->features)
    EXPECT_TRUE(feature.dimensions.empty());
}

TEST(DimensionTest, DoesNotChooseBetweenDifferentValues) {
  auto in = Start();
  in.Feature("moFlatPattern_c", 40, "Flat");
  in.Dimension(kDistance, kLength, "D1", 0.01, 33);
  in.Dimension(kDistance, kLength, "D2", 0.01, 34);
  in.Feature("moFlatPattern_c", 40, "Flat");
  in.Dimension(kDistance, kLength, "D1", 0.01, 33);
  in.Dimension(kDistance, kLength, "D2", 0.02, 34);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 2);
  EXPECT_EQ(Names(stream->features[1]), Strings{"D1"});
  EXPECT_EQ(stream->features[1].unreadable_dimensions, Strings{"D2"});
}

TEST(DimensionTest, OfSketchesOnlyReadsUniqueNames) {
  auto in = Start();
  in.Feature("moProfileFeature_c", 40, "Sketch");
  in.OfSketch(kLength, "D1", 0.01, 33);
  in.OfSketch(kLength, "Drill Depth", 0.02, 34);
  in.OfSketch(kLength, "Changed", 0.03, 35);
  in.OfSketch(kLength, "Changed", 0.04, 36);
  in.Feature("moExtrusion_c", 50, "Boss");
  in.OfSketch(kLength, "Of no sketch", 0.05, 43);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& sketch = stream->features.at(1);
  EXPECT_EQ(Names(sketch), Strings{"Drill Depth"});
  EXPECT_EQ(sketch.dimensions[0].form, DimensionForm::kUnknown);
  EXPECT_EQ(sketch.unreadable_dimensions, Strings{"Changed"});
  EXPECT_TRUE(stream->features.at(2).dimensions.empty());
}

// Classes that the stream of the configuration declares.
TEST(DimensionTest, ClassesOfTheConfiguration) {
  constexpr uint32_t kFirst = kStart - 20, kSecond = kStart - 10;
  const auto declare = [](const std::vector<std::string>& names) {
    ObjectWriter in(1);
    for (const auto& name : names) in.Object(name);
    return in.out;
  };
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  in.WithTag(kFirst, "D1", 0.01, 33);
  auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_TRUE(stream->features.at(1).dimensions.empty());
  EXPECT_EQ(stream->features[1].unreadable_dimensions, Strings{"D1"});

  stream = internal::ReadFeatureStream(in.out, declare({kLength}));
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.at(1).dimensions.size(), 1);
  EXPECT_EQ(stream->features[1].dimensions[0].value,
            DimensionValue(Length{0.01}));

  // It could be either class, but the dimension is a distance.
  stream = internal::ReadFeatureStream(in.out, declare({kLength, kAngle}));
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.at(1).dimensions.size(), 1);
  EXPECT_EQ(stream->features[1].dimensions[0].value,
            DimensionValue(Length{0.01}));

  // The second number is an angle, which contradicts the distance.
  in.WithTag(kSecond, "D2", 0.02, 34);
  stream = internal::ReadFeatureStream(in.out, declare({kLength, kAngle}));
  ASSERT_TRUE(stream);
  EXPECT_EQ(Names(stream->features.at(1)), Strings{"D1"});
  EXPECT_EQ(stream->features[1].unreadable_dimensions, Strings{"D2"});
}

// The size of the value tells a count from a length.
TEST(DimensionTest, ValueProvesTheClass) {
  constexpr uint32_t kFirst = kStart - 20, kOtherDimension = kStart - 30;
  ObjectWriter declarations(1);
  for (const char* name : {kLength, "moIntegerParameter_c"})
    declarations.Object(name);
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  in.WithTags(kOtherDimension, kFirst, "D1", 3U, 33);
  in.WithTags(kOtherDimension, kFirst, "D2", 0.25, 34);
  const auto stream = internal::ReadFeatureStream(in.out, declarations.out);
  ASSERT_TRUE(stream);
  const auto& dimensions = stream->features.at(1).dimensions;
  ASSERT_EQ(dimensions.size(), 2);
  EXPECT_EQ(dimensions[0].value, DimensionValue(Count{3}));
  EXPECT_EQ(dimensions[1].value, DimensionValue(Length{0.25}));
}

// A full turn tells an angle from a length, also for the other parameters.
TEST(DimensionTest, FullTurnProvesTheClass) {
  constexpr uint32_t kFirst = kStart - 20, kOtherDimension = kStart - 30;
  constexpr double kFullTurn = 2 * std::numbers::pi;
  ObjectWriter declarations(1);
  for (const char* name : {kLength, kAngle}) declarations.Object(name);
  const auto read = [&](double value) {
    auto in = Start();
    in.Feature("moExtrusion_c", 40, "Boss");
    in.WithTags(kOtherDimension, kFirst, "D1", 0.25, 33);
    in.WithTags(kOtherDimension, kFirst, "D2", value, 34);
    const auto stream = internal::ReadFeatureStream(in.out, declarations.out);
    EXPECT_TRUE(stream);
    return stream ? stream->features.at(1) : Feature{};
  };
  const auto boss = read(kFullTurn);
  ASSERT_EQ(Names(boss), (Strings{"D1", "D2"}));
  EXPECT_EQ(boss.dimensions[0].value, DimensionValue(Angle{0.25}));
  EXPECT_EQ(boss.dimensions[1].value, DimensionValue(Angle{kFullTurn}));
  EXPECT_EQ(read(6.28).unreadable_dimensions, (Strings{"D1", "D2"}));
}

TEST(DimensionTest, ReportsInvalidValues) {
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  in.Dimension(kDistance, kLength, "D1",
               std::numeric_limits<double>::quiet_NaN(), 33);
  in.Dimension(kDistance, kLength, "D2", 0.01, 0);  // no number
  in.WithTolerance("D3", 0.01, {2, std::numeric_limits<double>::infinity(), 0},
                   35);
  in.Dimension(kDistance, kLength, "D4", 0.01, 36);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Names(stream->features.at(1)), Strings{"D4"});
  EXPECT_EQ(stream->features[1].unreadable_dimensions,
            (Strings{"D1", "D2", "D3"}));
}

TEST(DimensionTest, ReadsBothStatesOfAParameter) {
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  in.state = 1;
  in.Dimension(kDistance, kLength, "D1", 0.01, 33);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Names(stream->features.at(1)), Strings{"D1"});
}

TEST(SharedDimensionTest, ReadsTheListOfTheConfiguration) {
  const auto dimensions = internal::ReadSharedDimensions(SharedDimensions(
      {{kLength, "Thickness", 0.002}, {kLength, "D1", 1}, {kLength, "s", 0.1}},
      3));
  ASSERT_TRUE(dimensions);
  const std::vector<Dimension> expected{
      {"Thickness", Length{0.002}, DimensionForm::kUnknown, {}},
      {"D1", Length{1}, DimensionForm::kUnknown, {}},
      {"s", Length{0.1}, DimensionForm::kUnknown, {}},
  };
  ASSERT_EQ(dimensions->parameters.size(), expected.size());
  EXPECT_TRUE(dimensions->is_complete);
  EXPECT_TRUE(dimensions->earlier.empty());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(dimensions->parameters[i].dimension, expected[i]);
    EXPECT_EQ(dimensions->parameters[i].class_name, kLength);
    EXPECT_EQ(dimensions->parameters[i].has_default_name, i == 1);
  }
  // Each entry takes two numbers.
  EXPECT_EQ(dimensions->parameters[0].number_behind_class, 1);
  EXPECT_EQ(dimensions->parameters[2].number_behind_class, 5);
}

TEST(DimensionTest, ReadsFitsWithAFlag) {
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  in.WithTolerance("D1", 0.01, {.type = 4, .flag = 1}, 33);
  in.WithTolerance("D2", 0.01, {.type = 4, .flag = 2}, 34);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Names(stream->features.at(1)), Strings{"D1"});
}

// A feature that uses a shared dimension only has its number.
TEST(SharedDimensionTest, BelongsToTheFeaturesThatUseIt) {
  constexpr uint32_t kClass = kStart - 40;  // of the lengths
  const Bytes list = SharedDimensions(
      {{kLength, "Thickness", 0.002}, {kLength, "Width", 0.1}}, 2);
  const auto use = [](DimensionWriter& in, const std::string& class_name,
                      uint32_t uses, uint32_t number) {
    in.Object(class_name);
    AppendU32(in.out, uses);
    AppendU16(in.out, number);
    AppendZeros(in.out, 20);
  };
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  // These show the numbers of both classes.
  in.WithTag(kClass, "D2", 0.01, 33);
  in.WithTag(kClass, "D3", 0.01, 34);
  use(in, kDistance, 1, kClass + 1);
  in.Feature("moCut_c", 50, "Cut");
  use(in, kDistance, 1, kClass + 3);
  in.Feature("moCut_c", 60, "Others");
  use(in, kDistance, 0, kClass + 1);     // nothing uses it
  use(in, kDistance, 1, kClass + 2);     // no dimension has this number
  use(in, "AngleDim_c", 1, kClass + 1);  // not a length
  const auto stream = internal::ReadFeatureStream(in.out, list);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 4);
  EXPECT_EQ(Names(stream->features[1]), (Strings{"D2", "D3", "Thickness"}));
  EXPECT_EQ(
      stream->features[1].dimensions.back(),
      (Dimension{"Thickness", Length{0.002}, DimensionForm::kDistance, {}}));
  EXPECT_EQ(Names(stream->features[2]), Strings{"Width"});
  EXPECT_TRUE(stream->features[3].dimensions.empty());

  // Without the list, the feature has no such dimension.
  const auto without = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(without);
  EXPECT_TRUE(without->features.at(2).dimensions.empty());
}

// The class of the dimension is not known, but the value is shown twice.
TEST(SharedDimensionTest, ValueProvesTheUse) {
  constexpr uint32_t kClass = kStart - 40, kUnknownClass = kStart - 20;
  const Bytes list = SharedDimensions({{kLength, "Thickness", 0.002}}, 1);
  const auto append = [](Bytes& out, double value) {
    const auto bits = std::bit_cast<uint64_t>(value);
    AppendU32(out, static_cast<uint32_t>(bits));
    AppendU32(out, static_cast<uint32_t>(bits >> 32));
  };
  for (const double shown : {0.002, 0.003}) {
    auto in = Start();
    in.Feature("moExtrusion_c", 40, "Boss");
    in.WithTag(kClass, "D2", 0.01, 33);
    in.Feature("moCut_c", 50, "Cut");
    in.Tag(kUnknownClass);
    AppendU32(in.out, 1);
    AppendU16(in.out, kClass + 1);
    AppendZeros(in.out, 20);
    AppendU32(in.out, 0xffffffff);
    append(in.out, 0.002);
    AppendZeros(in.out, 16);
    append(in.out, shown);
    AppendZeros(in.out, 20);
    const auto stream = internal::ReadFeatureStream(in.out, list);
    ASSERT_TRUE(stream);
    EXPECT_EQ(Names(stream->features.at(2)),
              shown == 0.002 ? Strings{"Thickness"} : Strings{});
  }
}

TEST(SharedDimensionTest, EmptyList) {
  const auto dimensions =
      internal::ReadSharedDimensions(SharedDimensions({}, 0));
  ASSERT_TRUE(dimensions);
  EXPECT_TRUE(dimensions->parameters.empty());
}

// SolidWorks only stores the number of an object that it has already stored.
TEST(SharedDimensionTest, EntriesThatAreStoredEarlier) {
  for (const bool has_default_name : {true, false}) {
    const auto dimensions =
        internal::ReadSharedDimensions(SharedDimensionsWithEarlier(
            {kLength, has_default_name ? "D1" : "Pitch", 3}, {0x58},
            {{kLength, "Width", 4}}));
    ASSERT_TRUE(dimensions);
    ASSERT_EQ(dimensions->parameters.size(), 1);
    EXPECT_EQ(dimensions->parameters[0].dimension.name, "Width");
    EXPECT_EQ(dimensions->earlier, std::vector<uint32_t>{0x58});
    // The entry could be the earlier one with a name of its own.
    EXPECT_EQ(dimensions->is_complete, has_default_name);
  }
  // Neither a class nor many numbers can be in the list.
  for (const auto& numbers : std::vector<std::vector<uint16_t>>{
           {0x8058}, {0x50, 0x51, 0x52, 0x53, 0x54}})
    EXPECT_FALSE(internal::ReadSharedDimensions(SharedDimensionsWithEarlier(
        {kLength, "D1", 3}, numbers, {{kLength, "Width", 4}})));
}

TEST(SharedDimensionTest, UsesShowTheNumbers) {
  using internal::NumberSharedDimensionsByUse;
  using Uses = std::vector<internal::SharedDimensionUse>;
  internal::SharedParameters shared;
  const auto add = [&](const char* name, DimensionValue value,
                       uint32_t number) {
    internal::SharedParameter parameter;
    parameter.dimension = {name, value, DimensionForm::kUnknown, {}};
    parameter.number_behind_class = number;
    shared.parameters.push_back(parameter);
  };
  add("Width", Length{1}, 1);
  add("Height", Length{2}, 3);
  add("Pitch", Length{3}, 7);
  shared.earlier = {50};
  // Only 1 and 7 have this distance.
  const auto numbers = NumberSharedDimensionsByUse(
      shared, Uses{{101, false}, {107, false}, {50, false}});
  ASSERT_EQ(numbers.size(), 3);
  EXPECT_EQ(numbers.at(103).name, "Height");
  // A single use can belong to each of them.
  EXPECT_TRUE(NumberSharedDimensionsByUse(shared, Uses{{101, false}}).empty());
  EXPECT_TRUE(NumberSharedDimensionsByUse(shared, Uses{}).empty());
  EXPECT_TRUE(NumberSharedDimensionsByUse(shared, Uses{{50, false}}).empty());
  // No entry fits, or none is an angle.
  EXPECT_TRUE(
      NumberSharedDimensionsByUse(shared, Uses{{101, false}, {110, false}})
          .empty());
  EXPECT_TRUE(
      NumberSharedDimensionsByUse(shared, Uses{{101, true}, {107, false}})
          .empty());
}

TEST(SharedDimensionTest, Unreadable) {
  const SharedDimension thickness{kLength, "Thickness", 0.002};
  // An entry is stored elsewhere.
  EXPECT_FALSE(internal::ReadSharedDimensions(SharedDimensions({}, 1)));
  EXPECT_FALSE(
      internal::ReadSharedDimensions(SharedDimensions({thickness}, 2)));
  // The number of the second class can be that of the length or of the angle.
  EXPECT_FALSE(internal::ReadSharedDimensions(SharedDimensions(
      {thickness, {kAngle, "Slope", 0.5}, {kAngle, "Other", 0.5}}, 3)));
  EXPECT_FALSE(internal::ReadSharedDimensions(SharedDimensions(
      {{kLength, "Thickness", std::numeric_limits<double>::quiet_NaN()}}, 1)));
  EXPECT_FALSE(internal::ReadSharedDimensions({}));
  // Without the end of the list, nothing is known.
  const Bytes data = SharedDimensions({thickness}, 1);
  ASSERT_TRUE(internal::ReadSharedDimensions(data));
  for (std::size_t size = 0; size + 8 < data.size(); ++size)
    EXPECT_FALSE(internal::ReadSharedDimensions(std::span(data).first(size)));
}

TEST(DimensionTest, DamagedStreams) {
  auto in = Start();
  in.Feature("moExtrusion_c", 40, "Boss");
  in.WithTolerance("D1", 0.01, {8, 0.1, -0.1}, 33);
  in.Count("D2", 3, 34);
  in.Dimension(kDistance, kLength, "D3", 0.02, 35);
  const auto count = [](std::span<const uint8_t> data) {
    const auto stream = internal::ReadFeatureStream(data);
    std::size_t result = 0;
    if (stream)
      for (const auto& feature : stream->features)
        result += feature.dimensions.size();
    return result;
  };
  EXPECT_EQ(count(in.out), 3);
  for (std::size_t size = 0; size < in.out.size(); ++size)
    EXPECT_LE(count(std::span(in.out).first(size)), 3);
  for (std::size_t i = 0; i < in.out.size(); ++i) {
    Bytes data = in.out;
    data[i] ^= 0xff;
    EXPECT_LE(count(data), 3);
  }
}

}  // namespace
}  // namespace openswfeat
