// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/component_pattern.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "component_stream.h"
#include "feature_stream.h"
#include "openswfeat/pattern.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kNone = 0xffffffff;
constexpr uint32_t kGuideId = 31, kPatternId = 40, kOtherPatternId = 41;
constexpr uint32_t kListTag = 0x8009;
constexpr uint16_t kVersion = 18000;
constexpr uint32_t kSeed = 300, kOtherSeed = 301, kCopy = 302, kOtherCopy = 303;
constexpr double kFullCircle = 2 * std::numbers::pi;

const std::array<double, 3> kOrigin{1, 2, 3}, kAlongY{0, 1, 0};

ComponentReference ToReference(uint32_t number) {
  // The tests use these numbers for all components.
  return {FeatureId{number - 250}, "part-" + std::to_string(number)};
}

struct StoredItem {
  uint32_t pattern = kPatternId;
  uint32_t first = 1;
  uint32_t second = 0;
  uint32_t seed = kSeed;
  /// As in patterns that follow points.
  bool is_list = false;
};

struct StoredPart {
  uint32_t number = kSeed;
  std::array<double, 3> translation{};
  bool is_turned = false;
  std::optional<StoredItem> item = {};
  int placements = 1;
};

class ComponentWriter : public ExtrusionWriter {
 public:
  void Component(const StoredPart& part) {
    const auto reference = ToReference(part.number);
    AppendText(out, reference.name);
    AppendZeros(out, 4);
    AppendU32(out, 0x40000001);
    AppendU32(out, reference.id.value);
    AppendU16(out, 5);
    for (int i = 0; i < part.placements; ++i) Placement(part);
    AppendU16(out, 5);
    AppendText(out, reference.name);
    AppendU16(out, part.number);
    AppendU32(out, kNone);
    AppendU32(out, kNone);
    AppendText(out, "");
    AppendZeros(out, 10);
    AppendU32(out, kNone);
    if (part.item) Item(*part.item);
    AppendZeros(out, 30);
  }

 private:
  void Placement(const StoredPart& part) {
    out.push_back(1);
    out.push_back(part.is_turned ? 1 : 0);
    // The image of each axis: x turns to y, and y to -x.
    if (part.is_turned)
      for (const double value : {0, 1, 0, -1, 0, 0, 0, 0, 1}) Number(value);
    for (const double value : part.translation) Number(value);
    Number(1);
  }
  void Item(const StoredItem& item) {
    AppendU32(out, item.pattern);
    Object("moLPatternItemId_c");
    AppendU32(out, item.first);
    if (item.is_list) {
      AppendU16(out, item.seed);
      AppendZeros(out, 8);
      AppendU16(out, 5);
      return;
    }
    AppendU32(out, item.second);
    AppendZeros(out, 9);
    AppendU16(out, item.seed);
  }
};

Bytes Write(const std::vector<StoredPart>& parts) {
  ComponentWriter in;
  for (const auto& part : parts) in.Component(part);
  return in.out;
}

const std::vector<FeatureId> kPatterns{FeatureId{kPatternId},
                                       FeatureId{kOtherPatternId}};

StoredPart Copy(uint32_t number, const StoredItem& item) {
  return {.number = number, .item = item};
}

TEST(ComponentStreamTest, ReadsNumberAndPlacement) {
  const auto components = internal::ReadComponents(
      Write({{.translation = {1, 2, 3}, .is_turned = true}}), kPatterns);
  ASSERT_EQ(components.size(), 1U);
  const auto& component = components.front();
  EXPECT_EQ(component.component, ToReference(kSeed));
  EXPECT_EQ(component.number, kSeed);
  EXPECT_FALSE(component.made_by);
  EXPECT_FALSE(component.origin);
  EXPECT_EQ(component.placement,
            (BodyTransform{.rotation = {{{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}},
                           .translation = {1, 2, 3}}));
}

TEST(ComponentStreamTest, ReadsWhichPatternMadeIt) {
  for (const bool is_list : {false, true}) {
    const auto components = internal::ReadComponents(
        Write({{}, Copy(kCopy, {.first = 3, .second = 2, .is_list = is_list})}),
        kPatterns);
    ASSERT_EQ(components.size(), 2U);
    const auto& copy = components.back();
    EXPECT_EQ(copy.made_by, FeatureId{kPatternId});
    ASSERT_TRUE(copy.origin);
    EXPECT_EQ(copy.origin->seed_number, kSeed);
    EXPECT_EQ(copy.origin->position.first, 3U);
    EXPECT_EQ(copy.origin->position.second,
              is_list ? std::nullopt : std::optional(2U));
  }
}

TEST(ComponentStreamTest, IgnoresOtherNumbersThanThoseOfPatterns) {
  const auto components = internal::ReadComponents(
      Write({{}, Copy(kCopy, {.pattern = kGuideId})}), kPatterns);
  ASSERT_EQ(components.size(), 2U);
  EXPECT_FALSE(components.back().made_by);
}

TEST(ComponentStreamTest, HasNoOriginWithAnUnknownSeed) {
  const auto components = internal::ReadComponents(
      Write({{}, Copy(kCopy, {.seed = kOtherSeed})}), kPatterns);
  ASSERT_EQ(components.size(), 2U);
  EXPECT_EQ(components.back().made_by, FeatureId{kPatternId});
  EXPECT_FALSE(components.back().origin);
}

TEST(ComponentStreamTest, HasNoPlacementIfItIsNotCertain) {
  for (const int count : {0, 2}) {
    const auto components =
        internal::ReadComponents(Write({{.placements = count}}), kPatterns);
    ASSERT_EQ(components.size(), 1U);
    EXPECT_FALSE(components.front().placement);
  }
}

TEST(ComponentStreamTest, SurvivesTruncatedStreams) {
  const auto data = Write({{}, Copy(kCopy, {})});
  for (std::size_t size = 0; size < data.size(); ++size)
    EXPECT_LE(
        internal::ReadComponents(std::span(data).first(size), kPatterns).size(),
        2U);
}

struct StoredDirection {
  uint32_t count = 3;
  double spacing = 0.5;
  bool is_reversed = false;
  bool is_in_component = false;
  /// Older files do not have the mark behind the version.
  uint16_t version = kVersion;
  bool has_end = false;
  bool has_copy = true;
};

struct StoredList {
  std::vector<uint32_t> seeds{kSeed};
  /// The components of a pattern among the seeds are in the second list.
  std::vector<uint32_t> components{kSeed};
  std::vector<std::pair<uint32_t, uint32_t>> skipped = {};
  std::size_t zeros = 20;
};

class PatternWriter : public DimensionWriter {
 public:
  explicit PatternWriter(const std::string& class_name) {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moRefAxis_c", kGuideId, "Guide");
    Feature(class_name, kPatternId, "Pattern");
  }

  void Lists(const StoredList& list) {
    Numbers(list.seeds);
    Zeros(list.zeros);
    Object("moLPatternData_c");
    AppendU16(out, 40);
    Numbers(list.components);
    AppendU16(out, kListTag);
    AppendU16(out, list.skipped.size());
    for (const auto& [first, second] : list.skipped) {
      Object("moLPatternItemId_c");
      AppendU32(out, first);
      AppendU32(out, second);
      Zeros(9);
    }
    Object("su_CDWordArray");
    AppendU16(out, 0);
  }
  void Numbers(const std::vector<uint32_t>& numbers) {
    AppendU16(out, kListTag);
    AppendU16(out, numbers.size());
    for (const uint32_t number : numbers) AppendU16(out, number);
  }

  void Linear(const std::array<std::string, 2>& names,
              const StoredDirection& direction) {
    Count(names[0], direction.count, 1);
    AppendText(out, "");
    Zeros(54);
    Dimension("ParallelPlaneDistanceDim_c", "moLengthParameter_c", names[1],
              direction.spacing, 1);
    AppendText(out, "");
    Zeros(54);
    Line(direction);
    Zeros(3);
    Flag(direction.has_end);
    if (!direction.has_end) return;
    Reference({.feature = kGuideId, .is_on_body = false, .point = kOrigin});
    Dimension("ParallelPlaneDistanceDim_c", "moLengthParameter_c", "D7", 0.25,
              1);
    AppendText(out, "");
    Zeros(54);
  }
  void Angle(const std::string& name, double value) {
    ShownDimension();
    Dimension("AngularDim_c", "moAngleParameter_c", name, value, 1);
    AppendText(out, "");
    Zeros(89);
  }
  void Line(const StoredDirection& direction) {
    if (direction.is_in_component)
      InComponent(direction.version);
    else
      Reference({.feature = kGuideId,
                 .is_on_body = false,
                 .point = std::array{0.0, 0.1, kOrigin[0]},
                 .version = direction.version});
    if (direction.is_in_component) {
      DimensionWriter::Number(0);
      DimensionWriter::Number(0.1);
      DimensionWriter::Number(kOrigin[0]);
    }
    DimensionWriter::Number(kOrigin[1]);
    DimensionWriter::Number(kOrigin[2]);
    Vector(kAlongY);
    Zeros(1);
    Flag(direction.is_reversed);
    Zeros(16);
    Flag(true);
    Flag(false);
    Vector(kAlongY);
    Zeros(48);
    if (!direction.has_copy) return;
    Vector(kOrigin);
    Vector(kAlongY);
  }
  void Vector(const std::array<double, 3>& vector) {
    for (const double value : vector) DimensionWriter::Number(value);
  }
  void Zeros(std::size_t size) { AppendZeros(out, size); }
  void Flag(bool value) { AppendU32(out, value ? 1 : 0); }

 private:
  void InComponent(uint16_t version) {
    constexpr uint16_t kMarkedVersion = 18000;
    for (const uint32_t tag : {0x8103U, 0x8104U, 0x8105U, 2U, 99U})
      AppendU16(out, tag);
    Zeros(44);
    out.insert(out.end(), 16, 0xff);
    Zeros(20);
    if (version >= kMarkedVersion) AppendU16(out, version);
    Zeros(30);
    AppendU16(out, version);
    Zeros(14);
    if (version >= kMarkedVersion) AppendU32(out, kNone);
  }
};

struct Result {
  Feature feature;
  std::size_t incomplete = 0;
};

// Returns the last feature.
std::optional<Result> Read(const Bytes& data, const Bytes& components) {
  const auto stream = internal::ReadFeatureStream(data, components);
  if (!stream) return std::nullopt;
  return Result{stream->features.back(), stream->incomplete_component_patterns};
}

const std::vector<StoredPart> kTwoCopies{
    {},
    Copy(kCopy, {.first = 1}),
    Copy(kOtherCopy, {.first = 2}),
};

Bytes WriteLinear(const std::vector<StoredDirection>& directions,
                  const StoredList& list = {}) {
  PatternWriter in("moLocalLPattern_c");
  in.Lists(list);
  const std::array<std::array<std::string, 2>, 2> names{
      {{"D1", "D3"}, {"D2", "D4"}}};
  for (std::size_t i = 0; i < directions.size(); ++i)
    in.Linear(names[i], directions[i]);
  in.Zeros(8);
  return in.out;
}

GeneratedComponent Generated(uint32_t number, uint32_t first, uint32_t second,
                             uint32_t seed = kSeed) {
  return {
      .component = ToReference(number),
      .seed = ToReference(seed),
      .position = PatternPosition{first, second},
      .placement = BodyTransform{
          .rotation = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}, .translation = {}}};
}

TEST(ComponentPatternTest, HasSeedsAndInstances) {
  const auto result = Read(WriteLinear({{}}), Write(kTwoCopies));
  ASSERT_TRUE(result);
  EXPECT_EQ(result->incomplete, 0U);
  const auto& repeated = result->feature.repeated_components;
  ASSERT_TRUE(repeated);
  EXPECT_EQ(repeated->seeds, std::vector{ToReference(kSeed)});
  EXPECT_TRUE(repeated->seed_patterns.empty());
  EXPECT_EQ(repeated->unreadable, 0U);
  EXPECT_FALSE(repeated->mirror);
  EXPECT_EQ(repeated->generated,
            (std::vector{Generated(kCopy, 1, 0), Generated(kOtherCopy, 2, 0)}));
}

TEST(ComponentPatternTest, HasDirectionCountAndSpacing) {
  for (const bool is_reversed : {false, true}) {
    const auto result =
        Read(WriteLinear({{.is_reversed = is_reversed}}), Write(kTwoCopies));
    ASSERT_TRUE(result);
    const auto& pattern = result->feature.linear_pattern;
    ASSERT_TRUE(pattern);
    EXPECT_FALSE(pattern->second);
    EXPECT_FALSE(pattern->options.copies_geometry);
    EXPECT_EQ(pattern->options.skipped, std::vector<SkippedInstance>{});
    const auto& first = pattern->first;
    EXPECT_EQ(first.direction, (Direction{0, is_reversed ? -1.0 : 1.0, 0}));
    EXPECT_EQ(first.is_reversed, is_reversed);
    EXPECT_EQ(first.count, 3U);
    EXPECT_EQ(first.spacing, 0.5);
    EXPECT_EQ(first.extent, LinearExtent::kSpacing);
    EXPECT_EQ(first.reference.type, ParentType::kFeature);
    EXPECT_EQ(first.reference.feature_id, FeatureId{kGuideId});
  }
}

TEST(ComponentPatternTest, HasNoReferenceIfItIsInAComponent) {
  constexpr uint16_t kOldVersion = 13000;
  for (const uint16_t version : {kVersion, kOldVersion}) {
    const auto result =
        Read(WriteLinear({{.is_in_component = true, .version = version}}),
             Write(kTwoCopies));
    ASSERT_TRUE(result);
    ASSERT_TRUE(result->feature.linear_pattern);
    const auto& first = result->feature.linear_pattern->first;
    EXPECT_EQ(first.direction, (Direction{0, 1, 0}));
    EXPECT_EQ(first.reference.type, ParentType::kUnknown);
    EXPECT_EQ(result->incomplete, 0U);
  }
}

TEST(ComponentPatternTest, ReachesUpToAReference) {
  const auto result = Read(WriteLinear({{.has_end = true}}), Write(kTwoCopies));
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->feature.linear_pattern);
  const auto& first = result->feature.linear_pattern->first;
  EXPECT_EQ(first.extent, LinearExtent::kUpToReference);
  ASSERT_TRUE(first.end_reference);
  EXPECT_EQ(first.end_reference->feature_id, FeatureId{kGuideId});
  EXPECT_EQ(first.end_offset, 0.25);
}

TEST(ComponentPatternTest, TellsWhetherOnlyTheSeedIsRepeated) {
  const std::vector<StoredDirection> two{{.count = 2}, {.count = 2}};
  auto parts = kTwoCopies;
  parts[2].item = StoredItem{.first = 0, .second = 1};
  const auto only_seed = Read(WriteLinear(two), Write(parts));
  ASSERT_TRUE(only_seed && only_seed->feature.linear_pattern);
  EXPECT_TRUE(only_seed->feature.linear_pattern->second_repeats_only_seed);

  parts[2].item = StoredItem{.first = 1, .second = 1};
  const auto all = Read(WriteLinear(two), Write(parts));
  ASSERT_TRUE(all && all->feature.linear_pattern);
  EXPECT_FALSE(all->feature.linear_pattern->second_repeats_only_seed);

  const auto unknown = Read(WriteLinear(two), Write({{}}));
  ASSERT_TRUE(unknown && unknown->feature.linear_pattern);
  EXPECT_FALSE(unknown->feature.linear_pattern->second_repeats_only_seed);
  EXPECT_EQ(unknown->incomplete, 1U);

  // The instance that would tell it has been removed.
  parts.pop_back();
  const auto skipped =
      Read(WriteLinear(two, {.skipped = {{1, 1}}}), Write(parts));
  ASSERT_TRUE(skipped && skipped->feature.linear_pattern);
  EXPECT_FALSE(skipped->feature.linear_pattern->second_repeats_only_seed);
}

TEST(ComponentPatternTest, LeavesOutSkippedInstances) {
  const auto result =
      Read(WriteLinear({{}}, {.skipped = {{2, 0}}}), Write(kTwoCopies));
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->feature.linear_pattern);
  EXPECT_EQ(result->feature.linear_pattern->options.skipped,
            (std::vector<SkippedInstance>{{2, 0}}));
  ASSERT_TRUE(result->feature.repeated_components);
  EXPECT_EQ(result->feature.repeated_components->generated,
            std::vector{Generated(kCopy, 1, 0)});
}

TEST(ComponentPatternTest, RepeatsAnotherPattern) {
  constexpr uint32_t kNumberOfPattern = 77;
  std::vector<StoredPart> parts{{},
                                Copy(kOtherSeed, {.pattern = kOtherPatternId}),
                                Copy(kCopy, {}),
                                Copy(kOtherCopy, {.seed = kOtherSeed})};
  PatternWriter in("moLocalLPattern_c");
  in.Lists(
      {.seeds = {kSeed, kNumberOfPattern}, .components = {kSeed, kOtherSeed}});
  in.Linear({"D1", "D3"}, {.count = 2});
  // The other pattern is behind this one, so that this one is not the last.
  in.Feature("moLocalLPattern_c", kOtherPatternId, "Other");
  const auto stream = internal::ReadFeatureStream(in.out, Write(parts));
  ASSERT_TRUE(stream);
  const auto& repeated =
      stream->features[stream->features.size() - 2].repeated_components;
  ASSERT_TRUE(repeated);
  EXPECT_EQ(repeated->seeds,
            (std::vector{ToReference(kSeed), ToReference(kOtherSeed)}));
  EXPECT_EQ(repeated->seed_patterns, std::vector{FeatureId{kOtherPatternId}});
  EXPECT_EQ(repeated->unreadable, 0U);
  EXPECT_EQ(repeated->generated,
            (std::vector{Generated(kCopy, 1, 0),
                         Generated(kOtherCopy, 1, 0, kOtherSeed)}));
}

TEST(ComponentPatternTest, ReadsOlderLists) {
  for (const std::size_t zeros : {12U, 16U, 20U}) {
    const auto result =
        Read(WriteLinear({{}}, {.zeros = zeros}), Write(kTwoCopies));
    ASSERT_TRUE(result);
    EXPECT_EQ(result->incomplete, 0U);
    EXPECT_TRUE(result->feature.repeated_components);
  }
}

TEST(ComponentPatternTest, ReportsWhatIsMissing) {
  // The second place of the line is missing.
  const auto no_copy =
      Read(WriteLinear({{.has_copy = false}}), Write(kTwoCopies));
  ASSERT_TRUE(no_copy);
  EXPECT_FALSE(no_copy->feature.linear_pattern);
  EXPECT_TRUE(no_copy->feature.repeated_components);
  EXPECT_EQ(no_copy->incomplete, 1U);

  const auto no_components = Read(WriteLinear({{}}), {});
  ASSERT_TRUE(no_components);
  EXPECT_TRUE(no_components->feature.linear_pattern);
  EXPECT_FALSE(no_components->feature.repeated_components);
  EXPECT_EQ(no_components->incomplete, 1U);

  const auto unknown_seed =
      Read(WriteLinear({{}}, {.seeds = {kSeed, 77}, .components = {kSeed, 77}}),
           Write(kTwoCopies));
  ASSERT_TRUE(unknown_seed);
  ASSERT_TRUE(unknown_seed->feature.repeated_components);
  EXPECT_EQ(unknown_seed->feature.repeated_components->unreadable, 1U);
  EXPECT_EQ(unknown_seed->incomplete, 1U);
}

TEST(ComponentPatternTest, SurvivesTruncatedStreams) {
  const auto data = WriteLinear({{.has_end = true}, {}});
  const auto components = Write(kTwoCopies);
  for (std::size_t size = 0; size < data.size(); size += 7) {
    const auto stream =
        internal::ReadFeatureStream(std::span(data).first(size), components);
    if (stream) EXPECT_LE(stream->features.size(), 3U);
  }
}

struct StoredCircular {
  bool is_equal = false;
  double angle = 0.5;
  double whole_angle = kFullCircle;
  bool has_second = false;
  bool is_symmetric = false;
};

Bytes Write(const StoredCircular& pattern) {
  PatternWriter in("moLocalCirPattern_c");
  in.Lists({});
  in.Count("D1", 4, 1);
  AppendText(in.out, "");
  in.Zeros(54);
  in.Angle(pattern.is_equal ? "D3" : "D2", pattern.angle);
  in.Line({});
  in.Zeros(40);
  in.Flag(pattern.is_equal);
  in.Flag(pattern.is_equal);
  in.Zeros(8);
  in.DimensionWriter::Number(pattern.whole_angle);
  in.Zeros(4);
  if (!pattern.has_second) {
    in.Zeros(14);
    return in.out;
  }
  AppendU16(in.out, 0x8007);
  in.ShownDimension();
  in.Count("D4", 4, 1);
  AppendText(in.out, "");
  in.Zeros(54);
  in.Angle("D5", pattern.angle);
  in.Line({});
  in.Zeros(40);
  in.DimensionWriter::Number(pattern.whole_angle);
  in.Flag(pattern.is_symmetric);
  return in.out;
}

std::optional<CircularPattern> ReadCircular(const StoredCircular& pattern,
                                            std::size_t incomplete = 0) {
  const auto result = Read(Write(pattern), Write(kTwoCopies));
  EXPECT_TRUE(result);
  if (!result) return std::nullopt;
  EXPECT_EQ(result->incomplete, incomplete);
  return result->feature.circular_pattern;
}

TEST(CircularComponentPatternTest, HasAxisAndSteps) {
  const auto pattern = ReadCircular({});
  ASSERT_TRUE(pattern);
  EXPECT_EQ(pattern->origin, (Point{1, 2, 3}));
  EXPECT_EQ(pattern->axis, (Direction{0, 1, 0}));
  EXPECT_EQ(pattern->reference.feature_id, FeatureId{kGuideId});
  EXPECT_EQ(pattern->first,
            (CircularDirection{CircularSpacing::kStep, 4, 0.5}));
  EXPECT_FALSE(pattern->second);
}

TEST(CircularComponentPatternTest, HasEqualSpacing) {
  const CircularDirection expected{CircularSpacing::kEqual, 4, 1.5};
  const auto whole =
      ReadCircular({.is_equal = true, .angle = 1.5, .whole_angle = 1.5});
  ASSERT_TRUE(whole);
  EXPECT_EQ(whole->first, expected);
  // The dimension can also be the angle of a step.
  const auto step =
      ReadCircular({.is_equal = true, .angle = 0.5, .whole_angle = 1.5});
  ASSERT_TRUE(step);
  EXPECT_EQ(step->first, expected);
}

TEST(CircularComponentPatternTest, HasASecondDirection) {
  for (const bool is_symmetric : {false, true}) {
    const auto pattern =
        ReadCircular({.has_second = true, .is_symmetric = is_symmetric});
    ASSERT_TRUE(pattern);
    EXPECT_EQ(pattern->second, pattern->first);
    EXPECT_EQ(pattern->is_symmetric, is_symmetric);
  }
}

TEST(CircularComponentPatternTest, IsAbsentIfTheAnglesContradict) {
  EXPECT_FALSE(ReadCircular({.whole_angle = 1.0}, 1));
  EXPECT_FALSE(
      ReadCircular({.is_equal = true, .angle = 0.7, .whole_angle = 1.5}, 1));
}

struct StoredMirror {
  std::vector<uint32_t> codes{1};
  uint32_t center = 2;
  bool has_center = true;
};

Bytes Write(const StoredMirror& mirror) {
  PatternWriter in("moMirrorCompFeat_c");
  in.Numbers({kSeed});
  in.Zeros(20);
  in.Reference({.feature = kGuideId,
                .is_on_body = false,
                .point = std::array{1., 1., 1.}});
  in.DimensionWriter::Number(1);
  in.Vector(kOrigin);
  in.Vector(kAlongY);
  in.Zeros(30);
  for (const uint32_t code : mirror.codes) {
    in.Object("moMirrorCompFeatData_c");
    AppendU16(in.out, 40);
    AppendU32(in.out, code);
    AppendText(in.out, "");
    AppendText(in.out, "");
    in.Zeros(20);
  }
  if (!mirror.has_center) return in.out;
  AppendU32(in.out, mirror.center);
  in.Zeros(2);
  AppendU32(in.out, 1);
  AppendU32(in.out, ToReference(kSeed).id.value);
  AppendU32(in.out, 104);
  return in.out;
}

const std::vector<StoredPart> kOneCopy{{},
                                       Copy(kCopy, {.first = 0, .second = 1})};

TEST(ComponentMirrorTest, HasPlaneAndOptions) {
  const auto result = Read(Write(StoredMirror{}), Write(kOneCopy));
  ASSERT_TRUE(result);
  EXPECT_EQ(result->incomplete, 0U);
  const auto& mirror = result->feature.mirror;
  ASSERT_TRUE(mirror);
  EXPECT_EQ(mirror->kind, MirroredKind::kComponents);
  EXPECT_EQ(mirror->origin, (Point{1, 2, 3}));
  EXPECT_EQ(mirror->normal, (Direction{0, 1, 0}));
  EXPECT_EQ(mirror->plane.feature_id, FeatureId{kGuideId});
  EXPECT_FALSE(mirror->copies_geometry);
  const auto& repeated = result->feature.repeated_components;
  ASSERT_TRUE(repeated);
  EXPECT_EQ(repeated->generated, std::vector{Generated(kCopy, 0, 1)});
  EXPECT_EQ(repeated->mirror,
            (ComponentMirror{{MirroredOrientation::kReversedX},
                             MirroredCenter::kOrigin}));
}

TEST(ComponentMirrorTest, ReportsUnknownOptions) {
  const StoredMirror unknown_code{.codes = {4}};
  const StoredMirror too_many_codes{.codes = {1, 1}};
  for (const auto& stored : {unknown_code, too_many_codes}) {
    const auto result = Read(Write(stored), Write(kOneCopy));
    ASSERT_TRUE(result && result->feature.repeated_components);
    EXPECT_EQ(result->incomplete, 1U);
    EXPECT_EQ(result->feature.repeated_components->mirror,
              (ComponentMirror{{std::nullopt}, MirroredCenter::kOrigin}));
  }
  const StoredMirror unknown_center{.center = 3};
  const StoredMirror older{.has_center = false};
  for (const auto& stored : {unknown_center, older}) {
    const auto result = Read(Write(stored), Write(kOneCopy));
    ASSERT_TRUE(result && result->feature.repeated_components);
    EXPECT_EQ(result->incomplete, 1U);
    EXPECT_EQ(result->feature.repeated_components->mirror,
              (ComponentMirror{{MirroredOrientation::kReversedX}, {}}));
  }
}

TEST(ComponentMirrorTest, HasNames) {
  EXPECT_STREQ(ToString(MirroredOrientation::kReversedZ), "reversed z");
  EXPECT_STREQ(ToString(MirroredOrientation::kReversedAll), "reversed all");
  EXPECT_STREQ(ToString(MirroredCenter::kCenterOfMass), "center of mass");
  EXPECT_STREQ(ToString(MirroredCenter::kOrigin), "origin");
  EXPECT_STREQ(ToString(MirroredKind::kComponents), "components");
}

}  // namespace
}  // namespace openswfeat
