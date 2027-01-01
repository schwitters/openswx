// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "modern_file_builder.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/pattern.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kHoleId = 30, kGuideId = 31, kOtherGuideId = 32;
constexpr uint32_t kSketchId = 33;
constexpr uint32_t kListTag = 0x8009, kNone = 0xffffffff;
constexpr uint16_t kVersion = 18000;
constexpr uint16_t kOldVersion = 0;  // older files do not store it
constexpr double kFullCircle = 2 * std::numbers::pi;

struct StoredOptions {
  uint32_t mode = 1;
  std::vector<std::pair<uint32_t, uint32_t>> skipped;
};

struct StoredLine {
  uint32_t feature = kGuideId;
  std::array<double, 3> origin{1, 2, 3};
  std::array<double, 3> direction{0, 1, 0};
  uint16_t version = kVersion;
};

struct StoredSketchPattern {
  StoredOptions options;
  uint32_t sketch = kSketchId;
  bool has_selected_point = false;
  std::array<double, 3> point{0.1, 0.2, 0.3};
  std::array<double, 3> selected_point{0.1, 0.2, 0.3};
  uint16_t version = kVersion;
  uint32_t end = 0;
};

class PatternWriter : public DimensionWriter {
 public:
  /// @param parts How many features have to follow that it contains.
  explicit PatternWriter(const std::string& class_name, uint32_t parts = 0) {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moHoleWzd_c", kHoleId, "Hole");
    hole_ = next() - 2;  // The name is an object, too.
    Feature("moRefAxis_c", kGuideId, "Guide");
    Feature("moRefPlane_c", kOtherGuideId, "Other guide");
    if (class_name == "moSketchPattern_c")
      Feature("moProfileFeature_c", kSketchId, "Points");
    if (parts > 0)
      FeatureWithParts(class_name, 43, "Pattern", parts);
    else
      Feature(class_name, 40, "Pattern");
  }

  /// The hole and the options.
  void Repeated(const StoredOptions& options = {}) {
    AppendU16(out, kListTag);
    AppendU16(out, 1);
    AppendU16(out, hole_);
    ListEnd(options);
  }
  void RepeatedFace() {
    for (const uint32_t count : {0U, 1U}) {
      AppendU16(out, kListTag);
      AppendU16(out, count);
    }
    Object("moSingleFaceRef_w");
    Object("moCompFace_c");
    Tag(kOtherTag);
    AppendZeros(out, 20);
  }
  void Zeros(std::size_t size) { AppendZeros(out, size); }
  void Flag(bool value) { out.push_back(value ? 1 : 0); }
  void Flag32(bool value) { AppendU32(out, value ? 1 : 0); }

  void Number(const std::string& name, uint32_t value) {
    Count(name, value, number);
    AppendText(out, "");
    Zeros(length_fields);
  }
  void Length(const std::string& name, double value) {
    Dimension("ParallelPlaneDistanceDim_c", "moLengthParameter_c", name, value,
              number);
    AppendText(out, "");
    Zeros(length_fields);
  }
  void Angle(const std::string& name, double value) {
    ShownDimension();
    Dimension("AngularDim_c", "moAngleParameter_c", name, value, 1);
    AppendText(out, "");
    constexpr std::size_t kAngleFieldsSize = 89;
    Zeros(kAngleFieldsSize);
  }
  void Line(const StoredLine& line = {}) {
    Place(line.feature, line.version, {0.1, 0.2}, line.origin, line.direction);
  }
  void Plane(uint32_t feature = kGuideId) {
    Place(feature, kVersion, {1, 1, 1, 1}, {4, 5, 6}, {0, 0, 1});
  }
  void Points(const StoredSketchPattern& pattern) {
    Object("moProfileRef_w");
    Object("moCompProfile_c");
    Tag(kOtherTag);
    ReferenceFields({.feature = pattern.sketch,
                     .is_on_body = false,
                     .version = pattern.version});
    for (int i = 0; i < 3; ++i) AppendU32(out, 0xffffcfc7);
    Zeros(20);
    if (pattern.version != kOldVersion) AppendU32(out, kNone);
    AppendU32(out, 0x65);
    if (pattern.has_selected_point) {
      Object("moPointRef_w");
      Tag(kOtherTag);
      ReferenceFields({.feature = pattern.sketch,
                       .is_on_body = false,
                       .point = pattern.selected_point,
                       .version = pattern.version});
    } else {
      AppendU16(out, 0);
    }
    Vector(pattern.point);
    AppendU32(out, pattern.end);
  }
  /// A reference with one tag less.
  void Body() {
    AppendU16(out, 0x8104);
    AppendU16(out, 0x8105);
    ReferenceFields({.feature = kHoleId, .is_on_body = false});
    Zeros(20);
  }
  void Vector(const std::array<double, 3>& vector) {
    for (const double value : vector) DimensionWriter::Number(value);
  }

  // Of the fields behind the last text of a number or distance.
  std::size_t length_fields = 54;
  // Of the dimensions that follow.
  uint32_t number = 1;

 private:
  void ListEnd(const StoredOptions& options) {
    AppendU16(out, kListTag);
    AppendU16(out, 0);
    AppendU32(out, 1);
    if (options.skipped.empty()) {
      AppendU16(out, 0);
    } else {
      Object("suObArray");
      AppendU16(out, options.skipped.size());
      for (const auto& [first, second] : options.skipped) {
        Object("moLPatternItemId_c");
        AppendU32(out, first);
        AppendU32(out, second);
        Zeros(9);
      }
    }
    AppendU32(out, options.mode);
    Zeros(1);
    AppendU16(out, kListTag);
    Zeros(20);
  }
  void Place(uint32_t feature, uint16_t version, std::vector<double> numbers,
             const std::array<double, 3>& origin,
             const std::array<double, 3>& direction) {
    numbers.insert(numbers.end(), origin.begin(), origin.end());
    numbers.insert(numbers.end(), direction.begin(), direction.end());
    constexpr std::size_t kSizeOfPoint = 3;
    Reference({.feature = feature,
               .is_on_body = false,
               .point = std::array{numbers[0], numbers[1], numbers[2]},
               .version = version});
    for (std::size_t i = kSizeOfPoint; i < numbers.size(); ++i)
      DimensionWriter::Number(numbers[i]);
  }

  uint32_t hole_ = 0;
};

struct Result {
  Feature feature;
  std::size_t incomplete = 0;
};

// Returns the last feature.
std::optional<Result> Read(const Bytes& data) {
  const auto stream = internal::ReadFeatureStream(data);
  if (!stream) return std::nullopt;
  return Result{stream->features.back(), stream->incomplete_patterns};
}

struct StoredLinear {
  StoredOptions options;
  /// Of the first direction, and then of the second one.
  std::array<bool, 2> has_sizes{true, true};
  std::array<bool, 2> is_reversed{};
  std::array<bool, 2> has_end{};
  bool has_second = false;
  bool only_seed = false;
  bool has_end_reference = true;
  std::size_t length_fields = 54;
  StoredLine line;
};

// Writes what follows the name of the pattern.
void WriteRest(const StoredLinear& pattern, PatternWriter& in) {
  in.length_fields = pattern.length_fields;
  in.Repeated(pattern.options);
  for (std::size_t i = 0; i < pattern.has_sizes.size(); ++i) {
    if (pattern.has_sizes[i]) {
      in.Number(i == 0 ? "D1" : "D2", i == 0 ? 4 : 3);
      in.Length(i == 0 ? "D3" : "D4", i == 0 ? 0.006 : 0.007);
    } else {
      in.Zeros(4);
    }
  }
  for (const bool is_reversed : pattern.is_reversed) in.Flag(is_reversed);
  in.Zeros(4);
  in.Line(pattern.line);
  in.Zeros(1);
  if (pattern.has_second)
    in.Line({.feature = kOtherGuideId, .direction = {1, 0, 0}});
  in.Zeros(pattern.has_second ? 1 : 2);
  in.Flag(pattern.only_seed);
  for (const bool has_end : pattern.has_end) in.Flag32(has_end);
  if (pattern.has_end[0] || pattern.has_end[1]) {
    if (pattern.has_end_reference) in.Plane(kOtherGuideId);
    in.Zeros(20);
    in.Length("D5", 0.001);
    in.Length("D6", 0.002);
  }
  in.Zeros(40);
}

Bytes Write(const StoredLinear& pattern) {
  PatternWriter in("moLPattern_c");
  WriteRest(pattern, in);
  return in.out;
}

ParentReference ToGuide(uint32_t id = kGuideId) {
  ParentReference reference;
  reference.type = ParentType::kFeature;
  reference.feature_id = FeatureId{id};
  return reference;
}

// The directions that Write() writes.
LinearDirection FirstDirection() {
  return {.direction = Direction{0, 1, 0},
          .reference = ToGuide(),
          .count = 4,
          .spacing = 0.006};
}
LinearDirection SecondDirection() {
  return {.direction = Direction{1, 0, 0},
          .reference = ToGuide(kOtherGuideId),
          .count = 3,
          .spacing = 0.007};
}

// The references without what these tests do not check.
void Simplify(std::optional<ParentReference>& reference) {
  if (reference) reference->point.reset();
}

std::optional<LinearPattern> ReadLinear(const StoredLinear& pattern,
                                        std::size_t incomplete = 0) {
  const auto result = Read(Write(pattern));
  EXPECT_TRUE(result);
  if (!result) return std::nullopt;
  EXPECT_EQ(result->incomplete, incomplete);
  auto read = result->feature.linear_pattern;
  if (!read) return std::nullopt;
  read->first.reference.point.reset();
  Simplify(read->first.end_reference);
  if (read->second) {
    read->second->reference.point.reset();
    Simplify(read->second->end_reference);
  }
  return read;
}

const PatternOptions kPlain{false, std::vector<SkippedInstance>{}};

TEST(LinearPatternTest, HasDirectionCountAndSpacing) {
  EXPECT_EQ(ReadLinear({}),
            (LinearPattern{FirstDirection(), {}, false, kPlain}));
}

TEST(LinearPatternTest, ReadsOlderFiles) {
  EXPECT_EQ(ReadLinear({.length_fields = 50, .line = {.version = kOldVersion}}),
            (LinearPattern{FirstDirection(), {}, false, kPlain}));
}

TEST(LinearPatternTest, HasSecondDirection) {
  EXPECT_EQ(
      ReadLinear({.has_second = true}),
      (LinearPattern{FirstDirection(), SecondDirection(), false, kPlain}));
}

TEST(LinearPatternTest, SecondDirectionCanRepeatOnlyTheSeed) {
  const auto pattern = ReadLinear({.has_second = true, .only_seed = true});
  ASSERT_TRUE(pattern);
  EXPECT_TRUE(pattern->second_repeats_only_seed);
}

TEST(LinearPatternTest, DirectionsAreReversed) {
  const auto pattern =
      ReadLinear({.is_reversed = {true, false}, .has_second = true});
  ASSERT_TRUE(pattern && pattern->second);
  EXPECT_TRUE(pattern->first.is_reversed);
  EXPECT_EQ(pattern->first.direction, (Direction{0, -1, 0}));
  EXPECT_FALSE(pattern->second->is_reversed);
  EXPECT_EQ(pattern->second->direction, (Direction{1, 0, 0}));
}

TEST(LinearPatternTest, EndsAtReferences) {
  const auto pattern = ReadLinear({.has_end = {true, false}});
  ASSERT_TRUE(pattern);
  EXPECT_EQ(pattern->first.extent, LinearExtent::kUpToReference);
  EXPECT_EQ(pattern->first.end_reference, ToGuide(kOtherGuideId));
  EXPECT_EQ(pattern->first.end_offset, 0.001);
}

TEST(LinearPatternTest, EndWithoutReferenceIsIncomplete) {
  const auto pattern =
      ReadLinear({.has_end = {true, false}, .has_end_reference = false}, 1);
  ASSERT_TRUE(pattern);
  EXPECT_EQ(pattern->first.extent, LinearExtent::kUpToReference);
  EXPECT_FALSE(pattern->first.end_reference);
}

TEST(LinearPatternTest, HasOptions) {
  const auto pattern =
      ReadLinear({.options = {2, {{1, 0}, {2, 1}}}, .has_second = true});
  ASSERT_TRUE(pattern);
  EXPECT_EQ(
      pattern->options,
      (PatternOptions{true, std::vector<SkippedInstance>{{1, 0}, {2, 1}}}));
}

TEST(LinearPatternTest, UnknownOptionsAreIncomplete) {
  // An unknown kind, and an instance of a circular pattern.
  EXPECT_EQ(ReadLinear({.options = {3, {}}}, 1)->options, PatternOptions{});
  EXPECT_EQ(ReadLinear({.options = {1, {{1, kNone}}}}, 1)->options,
            (PatternOptions{false, std::nullopt}));
}

TEST(LinearPatternTest, SizesOfSecondDirectionCanBeMissing) {
  EXPECT_EQ(ReadLinear({.has_sizes = {true, false}}),
            (LinearPattern{FirstDirection(), {}, false, kPlain}));
}

TEST(LinearPatternTest, SizesOfSecondDirectionAreNotThoseOfTheFirst) {
  auto expected = FirstDirection();
  expected.count.reset();
  expected.spacing.reset();
  EXPECT_EQ(ReadLinear({.has_sizes = {false, true}, .length_fields = 50}, 1),
            (LinearPattern{expected, {}, false, kPlain}));
}

TEST(LinearPatternTest, SizesThatCanBelongToBothAreNotUsed) {
  // Older and newer files cannot be told apart here. The direction is certain.
  auto direction = FirstDirection();
  direction.count.reset();
  direction.spacing.reset();
  const LinearPattern expected{direction, {}, false, kPlain};
  EXPECT_EQ(ReadLinear({.has_sizes = {false, true}}, 1), expected);
  EXPECT_EQ(ReadLinear({.has_sizes = {true, false}, .length_fields = 50}, 1),
            expected);
}

TEST(LinearPatternTest, DirectionOfAnotherLengthIsNotCertain) {
  const auto pattern = ReadLinear({.line = {.direction = {0, 2, 0}}}, 1);
  ASSERT_TRUE(pattern);
  EXPECT_FALSE(pattern->first.direction);
  EXPECT_EQ(pattern->first.count, 4);
  EXPECT_EQ(pattern->first.spacing, 0.006);
}

TEST(LinearPatternTest, WithoutDimensionsIsAbsent) {
  PatternWriter in("moLPattern_c");
  in.Repeated();
  const auto result = Read(in.out);
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->feature.linear_pattern);
  EXPECT_EQ(result->incomplete, 1);
}

// The copies of a thread are stored in front of everything else of the pattern.
TEST(LinearPatternTest, HasCopiesInside) {
  const auto write = [](const std::string& other) {
    PatternWriter in("moLPattern_c", 2);
    in.Feature("moDerivedCosmeticThread_c", 41, "Thread 2");
    in.Feature(other, 42, "Thread 3");
    in.number = 41;
    in.Length("D1", 0.008);  // of the last thread
    in.number = 42;
    WriteRest({}, in);
    return in.out;
  };
  const auto stream =
      internal::ReadFeatureStream(write("moDerivedCosmeticThread_c"));
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->incomplete_patterns, 0);
  EXPECT_EQ(stream->unreadable_patterns, 0);
  const auto& pattern = stream->features.at(4);
  ASSERT_TRUE(pattern.linear_pattern);
  EXPECT_EQ(pattern.linear_pattern->first.count, 4);
  EXPECT_EQ(pattern.linear_pattern->first.spacing, 0.006);
  EXPECT_EQ(pattern.linear_pattern->options, kPlain);
  ASSERT_TRUE(pattern.repeated_features);
  EXPECT_EQ(pattern.repeated_features->features.size(), 1);

  // It is not known where the pattern goes on behind other features.
  const auto unknown = internal::ReadFeatureStream(write("moExtrusion_c"));
  ASSERT_TRUE(unknown);
  EXPECT_FALSE(unknown->features.at(4).repeated_features);
  EXPECT_EQ(unknown->incomplete_patterns, 1);
}

// A stream "Contents/Config-N" with an equation for a spacing.
Bytes EquationForSpacing(const std::string& name, double value) {
  DimensionWriter in;
  in.Object("moRelMgr_c");
  AppendU16(in.out, 1);
  in.Object("moRelation_c");
  AppendText(in.out, '"' + name + "@Pattern\" = 1");
  in.out.insert(in.out.end(), {0, 2, 0, 0, 0, 0});
  in.Object("moRelEquationSide_c");
  AppendU16(in.out, 1);
  in.Object("moRelDimension_c");
  AppendZeros(in.out, 4);
  in.Object("moDimRefWrapper_c");
  in.Number(value);
  in.Dimension("ParallelPlaneDistanceDim_c", "moLengthParameter_c", name, value,
               39);
  AppendText(in.out, '"' + name + "@Pattern\"");
  AppendZeros(in.out, 16);
  AppendText(in.out, "right side");
  AppendZeros(in.out, 8);
  AppendU32(in.out, 5);
  AppendU16(in.out, 0);
  AppendU32(in.out, 1);
  AppendText(in.out, "uuUNDEFINED");
  for (const uint32_t field : {1, 0, 0}) AppendU32(in.out, field);
  AppendU16(in.out, 0);
  AppendText(in.out, "");
  AppendZeros(in.out, 18);
  return in.out;
}

// Reads a pattern without its spacing, which only the equation has.
std::optional<FeatureTree> ReadWithEquation(const Bytes& equation) {
  PatternWriter in("moLPattern_c");
  in.Repeated();
  in.Number("D1", 4);
  in.Zeros(50);
  AppendText(in.out, "");  // of the spacing
  in.Zeros(54 + 6);
  in.Line();
  in.Zeros(3);
  in.Flag(false);
  in.Zeros(8 + 40);
  const auto file = openswx::test::MakeModernFile(
      {{"_MO_VERSION_18000/History", {0}},
       {"Contents/CMgrHdr2", ConfigurationList({{"A", 0}})},
       {"Contents/Config-0", equation},
       {"Contents/Config-0-ResolvedFeatures", in.out}});
  const auto inspection = openswx::InspectContainer(file);
  EXPECT_TRUE(inspection.ok());
  auto tree = ReadFeatureTree(inspection.value());
  EXPECT_TRUE(tree.ok());
  return tree.ok() ? std::optional(tree.value()) : std::nullopt;
}

bool ReportsPattern(const FeatureTree& tree) {
  return std::ranges::count(tree.limitations,
                            LimitationCode::kIncompletePatterns,
                            &Limitation::code) > 0;
}

TEST(LinearPatternTest, EquationHasTheSpacing) {
  const auto tree = ReadWithEquation(EquationForSpacing("D3", 0.006));
  ASSERT_TRUE(tree);
  const auto& pattern =
      tree->configurations.at(0).features.value().back().linear_pattern;
  ASSERT_TRUE(pattern);
  EXPECT_EQ(pattern->first.count, 4);
  EXPECT_EQ(pattern->first.spacing, 0.006);
  EXPECT_TRUE(pattern->first.direction);
  EXPECT_EQ(pattern->options, kPlain);
  EXPECT_EQ(pattern->first.extent, LinearExtent::kSpacing);
  EXPECT_FALSE(ReportsPattern(*tree));
}

TEST(LinearPatternTest, EquationForAnotherDimensionIsNotTheSpacing) {
  const auto tree = ReadWithEquation(EquationForSpacing("D4", 0.006));
  ASSERT_TRUE(tree);
  const auto& pattern =
      tree->configurations.at(0).features.value().back().linear_pattern;
  ASSERT_TRUE(pattern);
  EXPECT_FALSE(pattern->first.spacing);
  EXPECT_TRUE(ReportsPattern(*tree));
}

TEST(LinearPatternTest, CutStreamsAreSafe) {
  const auto data = Write(
      {.options = {2, {{1, 0}}}, .has_end = {true, true}, .has_second = true});
  for (std::size_t size = 0; size < data.size(); size += 3)
    static_cast<void>(Read(Bytes(data.begin(), data.begin() + size)));
}

struct StoredCircular {
  StoredOptions options;
  std::array<bool, 2> is_equal{true, true};
  /// Whether there is a dimension for the whole angle.
  std::array<bool, 2> has_angle{true, false};
  bool is_reversed = false;
  bool is_symmetric = false;
  bool has_second = false;
  std::size_t more_zeros = 0;
  uint8_t last_flag = 0;
  StoredLine line;
};

Bytes Write(const StoredCircular& pattern) {
  PatternWriter in("moCirPattern_c");
  in.Repeated(pattern.options);
  in.Number("D1", 6);
  in.Angle("D2", 0.5);
  in.Number("D4", 3);
  in.Angle("D5", 0.25);
  in.Line(pattern.line);
  in.Zeros(1);
  in.Flag(pattern.is_reversed);
  in.Zeros(pattern.more_zeros);
  for (std::size_t i = 0; i < pattern.has_angle.size(); ++i) {
    if (pattern.has_angle[i])
      in.Angle(i == 0 ? "D3" : "D6", i == 0 ? kFullCircle : 1.5);
    else
      in.Zeros(2);
    in.Flag(pattern.is_equal[i]);
  }
  for (const bool is_equal : pattern.is_equal) in.Flag(!is_equal);
  in.Flag(pattern.is_symmetric);
  in.Flag(pattern.has_second);
  in.out.back() |= pattern.last_flag;
  in.Zeros(10);
  return in.out;
}

std::optional<CircularPattern> ReadCircular(const StoredCircular& pattern,
                                            std::size_t incomplete = 0) {
  const auto result = Read(Write(pattern));
  EXPECT_TRUE(result);
  if (!result) return std::nullopt;
  EXPECT_EQ(result->incomplete, incomplete);
  auto read = result->feature.circular_pattern;
  if (read) read->reference.point.reset();
  return read;
}

const CircularDirection kWholeCircle{CircularSpacing::kEqual, 6, kFullCircle};

CircularPattern FullCircle() {
  return {.origin = {1, 2, 3},
          .axis = {0, 1, 0},
          .reference = ToGuide(),
          .first = kWholeCircle,
          .options = kPlain};
}

TEST(CircularPatternTest, HasAxisCountAndAngle) {
  EXPECT_EQ(ReadCircular({}), FullCircle());
  EXPECT_EQ(ReadCircular({.line = {.version = kOldVersion}}), FullCircle());
}

TEST(CircularPatternTest, CanHaveMoreZeros) {
  EXPECT_EQ(ReadCircular({.more_zeros = 52}), FullCircle());
  EXPECT_FALSE(ReadCircular({.more_zeros = 51}, 1));
}

TEST(CircularPatternTest, IsReversed) {
  auto expected = FullCircle();
  expected.is_reversed = true;
  expected.axis = {0, -1, 0};
  EXPECT_EQ(ReadCircular({.is_reversed = true}), expected);
}

TEST(CircularPatternTest, HasSteps) {
  auto expected = FullCircle();
  expected.first = {CircularSpacing::kStep, 6, 0.5};
  for (const bool has_angle : {false, true})
    EXPECT_EQ(ReadCircular(
                  {.is_equal = {false, true}, .has_angle = {has_angle, false}}),
              expected);
}

TEST(CircularPatternTest, HasSecondDirection) {
  auto expected = FullCircle();
  expected.second = {CircularSpacing::kStep, 3, 0.25};
  EXPECT_EQ(ReadCircular({.is_equal = {true, false}, .has_second = true}),
            expected);
  expected.second = {CircularSpacing::kEqual, 3, 1.5};
  EXPECT_EQ(ReadCircular({.has_angle = {true, true}, .has_second = true}),
            expected);
}

TEST(CircularPatternTest, SymmetricDirectionsHaveTheSameValues) {
  auto expected = FullCircle();
  expected.second = kWholeCircle;
  expected.is_symmetric = true;
  EXPECT_EQ(ReadCircular({.is_symmetric = true, .has_second = true}), expected);
}

TEST(CircularPatternTest, MissingAngleIsIncomplete) {
  const auto pattern = ReadCircular({.has_angle = {false, false}}, 1);
  ASSERT_TRUE(pattern);
  EXPECT_EQ(pattern->first,
            (CircularDirection{CircularSpacing::kEqual, 6, std::nullopt}));
}

TEST(CircularPatternTest, HasOptions) {
  const auto pattern = ReadCircular({.options = {2, {{2, kNone}, {4, kNone}}}});
  ASSERT_TRUE(pattern);
  EXPECT_EQ(pattern->options,
            (PatternOptions{true, std::vector<SkippedInstance>{
                                      {2, std::nullopt}, {4, std::nullopt}}}));
}

TEST(CircularPatternTest, UnknownSecondPositionIsNotRead) {
  const auto pattern = ReadCircular({.options = {1, {{2, 1}}}}, 1);
  ASSERT_TRUE(pattern);
  EXPECT_EQ(pattern->options, (PatternOptions{false, std::nullopt}));
}

TEST(CircularPatternTest, IsAbsentIfItIsNotCertain) {
  EXPECT_FALSE(ReadCircular({.last_flag = 2}, 1));
  EXPECT_FALSE(ReadCircular({.line = {.direction = {0, 0, 0}}}, 1));
}

TEST(CircularPatternTest, CutStreamsAreSafe) {
  const auto data = Write({.has_angle = {true, true}, .has_second = true});
  for (std::size_t size = 0; size < data.size(); size += 3)
    static_cast<void>(Read(Bytes(data.begin(), data.begin() + size)));
}

std::optional<Mirror> ReadMirror(const Bytes& data,
                                 std::size_t incomplete = 0) {
  const auto result = Read(data);
  EXPECT_TRUE(result);
  if (!result) return std::nullopt;
  EXPECT_EQ(result->incomplete, incomplete);
  auto read = result->feature.mirror;
  if (read) read->plane.point.reset();
  return read;
}

TEST(MirrorTest, HasPlaneAndOption) {
  for (const uint32_t mode : {1U, 2U}) {
    PatternWriter in("moMirrorPattern_c");
    in.Repeated({mode, {}});
    in.Plane();
    in.Zeros(20);
    EXPECT_EQ(ReadMirror(in.out), (Mirror{MirroredKind::kFeatures,
                                          {4, 5, 6},
                                          {0, 0, 1},
                                          ToGuide(),
                                          std::nullopt,
                                          mode == 2}));
  }
}

TEST(MirrorTest, RepeatsFaces) {
  PatternWriter in("moMirrorPattern_c");
  in.RepeatedFace();
  in.Plane();
  in.Zeros(20);
  const auto mirror = ReadMirror(in.out);
  ASSERT_TRUE(mirror);
  EXPECT_EQ(mirror->kind, MirroredKind::kFaces);
  EXPECT_FALSE(mirror->copies_geometry);
}

TEST(MirrorTest, WithoutPlaneIsAbsent) {
  PatternWriter in("moMirrorPattern_c");
  in.Repeated();
  EXPECT_FALSE(ReadMirror(in.out, 1));
}

struct StoredBodyMirror {
  uint16_t count = 2;
  uint32_t merges = 1;
  std::array<double, 3> normal{0, 0, 1};
};

Bytes Write(const StoredBodyMirror& mirror) {
  PatternWriter in("moMirrorSolid_c");
  in.Zeros(20);
  in.Vector({4, 5, 6});
  in.Vector(mirror.normal);
  AppendU16(in.out, 0);
  AppendU16(in.out, mirror.count);
  for (int i = 0; i < 2; ++i) in.Body();
  AppendU32(in.out, mirror.merges);
  in.Plane();
  in.Zeros(20);
  return in.out;
}

TEST(MirrorTest, RepeatsBodies) {
  for (const uint32_t merges : {0U, 1U})
    EXPECT_EQ(ReadMirror(Write(StoredBodyMirror{.merges = merges})),
              (Mirror{MirroredKind::kBodies,
                      {4, 5, 6},
                      {0, 0, 1},
                      ToGuide(),
                      merges == 1,
                      std::nullopt}));
}

TEST(MirrorTest, UnknownFieldsOfBodiesAreNotRead) {
  for (const auto& mirror :
       {StoredBodyMirror{.count = 0}, StoredBodyMirror{.count = 3},
        StoredBodyMirror{.merges = 2}, StoredBodyMirror{.normal = {0, 0, 2}}})
    EXPECT_FALSE(ReadMirror(Write(mirror), 1));
}

TEST(MirrorTest, CutStreamsAreSafe) {
  const auto data = Write(StoredBodyMirror{});
  for (std::size_t size = 0; size < data.size(); size += 3)
    static_cast<void>(Read(Bytes(data.begin(), data.begin() + size)));
}

Bytes Write(const StoredSketchPattern& pattern) {
  PatternWriter in("moSketchPattern_c");
  in.Repeated(pattern.options);
  in.Points(pattern);
  return in.out;
}

TEST(SketchPatternTest, HasItsSketchAndTheCentroid) {
  for (const uint16_t version : {kVersion, kOldVersion}) {
    const auto stream =
        internal::ReadFeatureStream(Write({.version = version}));
    ASSERT_TRUE(stream);
    const auto& feature = stream->features.back();
    EXPECT_EQ(feature.sketch_pattern,
              (SketchPattern{PatternBase::kCentroid,
                             {0.1, 0.2, 0.3},
                             {false, std::vector<SkippedInstance>{}}}));
    EXPECT_EQ(feature.sketches,
              (std::vector<UsedSketch>{
                  {SketchRole::kPosition, FeatureId{kSketchId}, 4}}));
    EXPECT_EQ(stream->incomplete_patterns, 0);
    EXPECT_EQ(stream->unreadable_sketch_uses, 1);  // the hole has none
  }
}

TEST(SketchPatternTest, CanHaveASelectedPointAndOptions) {
  const auto read =
      Read(Write({.options = {2, {{3, kNone}}}, .has_selected_point = true}));
  ASSERT_TRUE(read);
  EXPECT_EQ(
      read->feature.sketch_pattern,
      (SketchPattern{PatternBase::kSelectedPoint,
                     {0.1, 0.2, 0.3},
                     {true, std::vector<SkippedInstance>{{3, std::nullopt}}}}));
  EXPECT_EQ(read->incomplete, 0);
}

TEST(SketchPatternTest, UncertainPointsAreNotRead) {
  for (const auto& pattern :
       {StoredSketchPattern{.point = {1e9, 0, 0}},
        StoredSketchPattern{.end = 1},
        StoredSketchPattern{.has_selected_point = true,
                            .selected_point = {0.1, 0.2, 0.4}}}) {
    const auto read = Read(Write(pattern));
    ASSERT_TRUE(read);
    EXPECT_FALSE(read->feature.sketch_pattern);
    EXPECT_EQ(read->incomplete, 1);
  }
}

TEST(SketchPatternTest, OtherFeaturesAreNoSketch) {
  const auto stream =
      internal::ReadFeatureStream(Write({.sketch = kOtherGuideId}));
  ASSERT_TRUE(stream);
  EXPECT_TRUE(stream->features.back().sketch_pattern);
  EXPECT_TRUE(stream->features.back().sketches.empty());
  EXPECT_EQ(stream->unreadable_sketch_uses, 2);
}

TEST(SketchPatternTest, CutStreamsAreSafe) {
  const auto data = Write({.has_selected_point = true});
  for (std::size_t size = 0; size < data.size(); size += 3)
    static_cast<void>(Read(Bytes(data.begin(), data.begin() + size)));
}

TEST(PatternSettingsTest, HaveNames) {
  EXPECT_STREQ(ToString(PatternBase::kCentroid), "centroid");
  EXPECT_STREQ(ToString(PatternBase::kSelectedPoint), "selected point");
  EXPECT_STREQ(ToString(LinearExtent::kSpacing), "spacing");
  EXPECT_STREQ(ToString(LinearExtent::kUpToReference), "up to reference");
  EXPECT_STREQ(ToString(CircularSpacing::kEqual), "equal");
  EXPECT_STREQ(ToString(CircularSpacing::kStep), "step");
  EXPECT_STREQ(ToString(MirroredKind::kUnknown), "unknown");
  EXPECT_STREQ(ToString(MirroredKind::kFeatures), "features");
  EXPECT_STREQ(ToString(MirroredKind::kFaces), "faces");
  EXPECT_STREQ(ToString(MirroredKind::kBodies), "bodies");
}

}  // namespace
}  // namespace openswfeat
