// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/affected_component.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kListTag = 8, kStepTag = 9, kTextTag = 10;
constexpr uint32_t kNone = 0xffffffff;

// A component in a path, or the number of one that is stored already.
struct Step {
  uint32_t id = 0;
  std::string name;
  uint32_t number = 0;
};

// Newer files have more fields.
enum class Version { kOld, kNew };

class AssemblyWriter : public FeatureWriter {
 public:
  explicit AssemblyWriter(Version version = Version::kNew)
      : version_(version) {}

  void BeginList(uint32_t count) {
    Object("moAsmFeatData_c");
    AppendU32(out, 1);
    Tag(kListTag);
    AppendU16(out, count);
  }
  /// @return The number that others can refer to it with.
  uint32_t Chain(const std::vector<Step>& steps) {
    Object("moChainComponent_c");
    AppendMark();
    Object("moReferenceChain_c");
    const uint32_t number = next() - 1;
    AppendMark();
    Object("moExtFeatureList_c");
    AppendU32(out, steps.size());
    for (const auto& step : steps) Append(step);
    AppendU32(out, 77);
    AppendText(out, "");
    AppendU32(out, kNone);
    AppendU32(out, 205);
    return number;
  }
  void ChainNumber(uint32_t number) {
    Object("moChainComponent_c");
    AppendMark();
    AppendU16(out, number);
    AppendU32(out, 205);
  }
  void EndList(const std::vector<uint32_t>& changed, uint32_t is_limited = 1,
               uint32_t propagates = 0) {
    Tag(kListTag);
    AppendU16(out, 0);
    Tag(kListTag);
    AppendU16(out, changed.size());
    for (const uint32_t value : changed) AppendU16(out, value);
    AppendU32(out, is_limited);
    AppendU32(out, propagates);
    AppendZeros(out, 20);
  }
  /// Number of the last step that was stored.
  [[nodiscard]] uint32_t last_step() const { return last_step_; }

 private:
  void AppendMark() { AppendU16(out, version_ == Version::kNew ? 0 : 2); }
  void AppendName(const std::string& text) {
    Tag(kTextTag);
    AppendText(out, text);
  }
  void Append(const Step& step) {
    if (step.number != 0) {
      AppendU16(out, step.number);
      return;
    }
    last_step_ = next();
    Tag(kStepTag);
    AppendName("path");
    AppendName("assembly");
    AppendZeros(out, 7);
    for (int i = 0; i < 3; ++i) AppendText(out, "");
    if (version_ == Version::kNew) AppendZeros(out, 1);
    AppendText(out, "");
    AppendU32(out, kNone);
    AppendZeros(out, 1);
    AppendU32(out, step.id);
    if (step.name.empty())
      AppendU16(out, 5);  // the number of a text elsewhere
    else
      AppendName(step.name);
    AppendU16(out, 0);
    AppendU32(out, kNone);
  }

  Version version_;
  uint32_t last_step_ = 0;
};

const Step kPlate{24, "plate-1"}, kBolt{25, "bolt-2"}, kUnit{26, "unit-1"};

AffectedComponent Affected(const std::vector<Step>& steps, bool can_change) {
  AffectedComponent result{.path = {}, .can_change = can_change};
  for (const auto& step : steps)
    result.path.push_back({FeatureId{step.id}, step.name});
  return result;
}

using Affecteds = std::optional<std::vector<AffectedComponent>>;

struct ReadResult {
  std::vector<std::optional<AffectedComponents>> scopes;
  std::vector<Affecteds> features;
  std::size_t unreadable = 0;
};
ReadResult Read(const AssemblyWriter& in) {
  const auto stream = internal::ReadFeatureStream(in.out);
  ReadResult result;
  EXPECT_TRUE(stream);
  if (!stream) return result;
  result.unreadable = stream->unreadable_affected_components;
  for (const auto& feature : stream->features) {
    result.scopes.push_back(feature.affected_components);
    result.features.push_back(
        feature.affected_components
            ? Affecteds(feature.affected_components->components)
            : std::nullopt);
  }
  return result;
}

class AffectedComponentTest : public testing::TestWithParam<Version> {};

TEST_P(AffectedComponentTest, ReadsPathsAndNumbers) {
  AssemblyWriter in(GetParam());
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moCut_c", 40, "Cut1");
  in.BeginList(3);
  const uint32_t plate = in.Chain({kPlate});
  in.Chain({kUnit, {31, "part-1"}});
  // The name of a component in a subassembly can be stored elsewhere.
  in.Chain({kUnit, {32, ""}});
  in.EndList({1, 0, 1});
  in.Feature("moCut_c", 41, "Cut2");
  in.BeginList(2);
  in.ChainNumber(plate);
  const uint32_t bolt = in.Chain({kBolt});
  in.EndList({0, 1});
  in.Feature("moCut_c", 42, "Cut3");
  in.BeginList(1);
  in.ChainNumber(bolt);
  in.EndList({1});
  const auto result = Read(in);
  EXPECT_EQ(result.unreadable, 0);
  ASSERT_EQ(result.features.size(), 4);
  EXPECT_FALSE(result.features[0]);
  EXPECT_EQ(result.features[1],
            (std::vector{Affected({kPlate}, true),
                         Affected({kUnit, {31, "part-1"}}, false),
                         Affected({kUnit, {32, ""}}, true)}));
  EXPECT_EQ(result.features[2],
            (std::vector{Affected({kPlate}, false), Affected({kBolt}, true)}));
  EXPECT_EQ(result.features[3], (std::vector{Affected({kBolt}, true)}));
}

TEST_P(AffectedComponentTest, FindsStepsOfEarlierPaths) {
  AssemblyWriter in(GetParam());
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moCut_c", 40, "Cut1");
  in.BeginList(2);
  in.Chain({kUnit, {31, "part-1"}});
  const uint32_t step = in.last_step();
  in.Chain({kUnit, {0, "", step}});
  in.EndList({1, 1});
  const auto result = Read(in);
  EXPECT_EQ(result.unreadable, 0);
  const auto part = Affected({kUnit, {31, "part-1"}}, true);
  EXPECT_EQ(result.features[1], (std::vector{part, part}));
}
INSTANTIATE_TEST_SUITE_P(Versions, AffectedComponentTest,
                         testing::Values(Version::kOld, Version::kNew));

// The list of a hole is behind the sketches and threads that it contains.
TEST(AffectedComponentStreamTest, BelongsToTheHole) {
  AssemblyWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moHoleWzd_c", 40, "Hole");
  in.Feature("moProfileFeature_c", 41, "Sketch1");
  in.Feature("moCosmeticThread_c", 42, "Thread");
  in.BeginList(1);
  in.Chain({kPlate});
  in.EndList({1});
  const auto result = Read(in);
  ASSERT_EQ(result.features.size(), 4);
  EXPECT_EQ(result.features[1], (std::vector{Affected({kPlate}, true)}));
  EXPECT_FALSE(result.features[2]);
  EXPECT_FALSE(result.features[3]);
  EXPECT_EQ(result.unreadable, 0);
}

// The objects around both chains are not certain, so the number fits both.
TEST(AffectedComponentStreamTest, DoesNotGuessTheComponent) {
  for (const bool is_same : {false, true}) {
    AssemblyWriter in;
    in.Feature("moSensorFolder_c", 22, "Sensors");
    in.Feature("moCut_c", 40, "Cut1");
    in.BeginList(1);
    in.Chain({kUnit});
    in.EndList({1});
    in.BytesLikeObjects(30, 15);
    in.Chain({kPlate});
    const uint32_t number = in.Chain({is_same ? kPlate : kBolt});
    in.BytesLikeObjects(30, 15);
    in.Feature("moCut_c", 41, "Cut2");
    in.BeginList(1);
    in.ChainNumber(number);
    in.EndList({1});
    const auto result = Read(in);
    ASSERT_EQ(result.features.size(), 3);
    EXPECT_TRUE(result.features[1]);
    EXPECT_EQ(result.features[2].has_value(), is_same);
    EXPECT_EQ(result.unreadable, is_same ? 0 : 1);
  }
}

TEST(AffectedComponentStreamTest, ReportsWhatCannotBeRead) {
  const auto write = [](const std::vector<uint32_t>& changed,
                        const Step& component) {
    AssemblyWriter in;
    in.Feature("moSensorFolder_c", 22, "Sensors");
    in.Feature("moCut_c", 40, "Cut1");
    in.BeginList(1);
    in.Chain({component});
    in.EndList(changed);
    return Read(in);
  };
  EXPECT_EQ(write({1}, kPlate).unreadable, 0);
  EXPECT_EQ(write({2}, kPlate).unreadable, 1);
  EXPECT_EQ(write({1, 1}, kPlate).unreadable, 1);
  EXPECT_EQ(write({1}, {0, "", 5000}).unreadable, 1);  // unknown number
  EXPECT_FALSE(write({1}, {0, "", 5000}).features[1]);
}

// The list keeps the number of a component that was removed.
TEST(AffectedComponentStreamTest, KeepsRemovedComponents) {
  AssemblyWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moCut_c", 40, "Cut1");
  in.BeginList(1);
  in.Chain({{24, ""}, {31, "part-1"}});
  in.EndList({1});
  const auto result = Read(in);
  EXPECT_EQ(result.unreadable, 0);
  EXPECT_EQ(result.features[1],
            (std::vector{Affected({{24, ""}, {31, "part-1"}}, true)}));
}

TEST(AffectedComponentStreamTest, ReadsTheOptions) {
  for (const uint32_t is_limited : {0, 1, 2})
    for (const uint32_t propagates : {0, 1, 2}) {
      AssemblyWriter in;
      in.Feature("moSensorFolder_c", 22, "Sensors");
      in.Feature("moCut_c", 40, "Cut1");
      in.BeginList(1);
      in.Chain({kPlate});
      in.EndList({1}, is_limited, propagates);
      const auto scope = Read(in).scopes[1];
      ASSERT_EQ(scope.has_value(), is_limited < 2 && propagates < 2);
      if (!scope) continue;
      EXPECT_EQ(scope->includes_all, is_limited == 0);
      EXPECT_EQ(scope->propagates_to_parts, propagates == 1);
    }
}

// The user can select no component. A pattern with an empty list does what the
// feature does that it repeats.
TEST(AffectedComponentStreamTest, ReadsEmptyLists) {
  for (const bool is_first : {true, false}) {
    AssemblyWriter in;
    in.Feature("moSensorFolder_c", 22, "Sensors");
    if (!is_first) {
      in.Feature("moCut_c", 39, "Cut0");
      in.BeginList(1);
      in.Chain({kPlate});
      in.EndList({1});
    }
    in.Feature("moCut_c", 40, "Cut1");
    in.BeginList(0);
    in.EndList({});
    in.Feature("moLPattern_c", 41, "Pattern");
    in.BeginList(0);
    in.EndList({}, 0);
    const auto result = Read(in);
    EXPECT_EQ(result.unreadable, 0);
    EXPECT_EQ(result.scopes[result.scopes.size() - 2], AffectedComponents{});
    EXPECT_FALSE(result.scopes.back());
  }
}

// In a pattern, zero does not mean that the component stays as it is.
TEST(AffectedComponentStreamTest, DoesNotKnowWhatPatternsLeave) {
  AssemblyWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moSketchPattern_c", 40, "Pattern");
  in.BeginList(1);
  in.Chain({kPlate});
  in.EndList({0});
  EXPECT_EQ(Read(in).features[1], (std::vector{Affected({kPlate}, true)}));
}

TEST(AffectedComponentStreamTest, PartsHaveNone) {
  AssemblyWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moCut_c", 40, "Cut1");
  const auto result = Read(in);
  EXPECT_FALSE(result.features[1]);
  EXPECT_EQ(result.unreadable, 0);
}

TEST(AffectedComponentStreamTest, DamagedStreams) {
  AssemblyWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moCut_c", 40, "Cut1");
  const std::size_t begin = in.out.size();
  in.BeginList(2);
  const uint32_t plate = in.Chain({kPlate});
  in.ChainNumber(plate);
  in.EndList({1, 1});
  const Bytes whole = in.out;
  EXPECT_TRUE(Read(in).features[1]);
  for (std::size_t size = begin; size + 20 < whole.size(); ++size) {
    in.out.assign(whole.begin(),
                  whole.begin() + static_cast<std::ptrdiff_t>(size));
    EXPECT_FALSE(Read(in).features[1]) << size;
  }
}

}  // namespace
}  // namespace openswfeat
