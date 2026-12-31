// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/changed_bodies.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "../../libopenswx/tests/modern_file_builder.h"
#include "assembly_writer.h"
#include "changed_body_table.h"
#include "openswfeat/feature_tree.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using Path = std::vector<ComponentReference>;

class ChangedBodiesTest : public testing::TestWithParam<TableVersion> {};
INSTANTIATE_TEST_SUITE_P(Versions, ChangedBodiesTest,
                         testing::Values(TableVersion::kOld,
                                         TableVersion::kMiddle,
                                         TableVersion::kNew));

TEST_P(ChangedBodiesTest, ReadsTheCompleteStreamOnly) {
  ChangedBodyTable table(3, GetParam());
  table.Entry({"a-1"}, "first");
  table.Entry({"b-1", "a-1"}, "");
  table.Entry({"b-1", "c-1"}, "second", {40, 41});
  const auto bodies = ReadChangedBodies(table.bytes);
  ASSERT_TRUE(bodies);
  ASSERT_EQ(bodies->size(), 2u);
  EXPECT_EQ((*bodies)[0].component, (Path{{FeatureId{24}, "a-1"}}));
  EXPECT_EQ((*bodies)[0].features, (std::vector{FeatureId{40}}));
  EXPECT_EQ((*bodies)[0].stream, "first");
  EXPECT_EQ((*bodies)[1].component,
            (Path{{FeatureId{25}, "b-1"}, {FeatureId{26}, "c-1"}}));
  EXPECT_EQ((*bodies)[1].features, (std::vector{FeatureId{40}, FeatureId{41}}));
  EXPECT_EQ((*bodies)[1].stream, "second");
  for (std::size_t size = 0; size < table.bytes.size(); ++size)
    EXPECT_FALSE(ReadChangedBodies(std::span(table.bytes).first(size)));
  auto longer = table.bytes;
  longer.push_back(0);
  EXPECT_FALSE(ReadChangedBodies(longer));
  // Damaged data must neither crash nor read outside of the stream.
  for (std::size_t i = 0; i < table.bytes.size(); ++i)
    for (const uint8_t value : {0x00, 0x01, 0x7f, 0x80, 0xff}) {
      auto damaged = table.bytes;
      damaged[i] = value;
      (void)ReadChangedBodies(damaged);
    }
}
TEST(ChangedBodiesErrorTest, NothingIfAFeatureIsMissing) {
  ChangedBodyTable without_feature(1);
  without_feature.Entry({"a-1"}, "first", {});
  EXPECT_FALSE(ReadChangedBodies(without_feature.bytes));
  ChangedBodyTable without_number(1);
  without_number.Entry({"a-1"}, "first", {0xffffffff});
  EXPECT_FALSE(ReadChangedBodies(without_number.bytes));
}

// Two cuts with the plate in their scope.
Bytes TwoCuts(bool propagates = false) {
  AssemblyWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moCut_c", 40, "Cut1");
  in.BeginList(1);
  const uint32_t plate = in.Chain({{24, "plate-1"}});
  in.EndList({1}, 1, propagates ? 1 : 0);
  in.Feature("moCut_c", 41, "Cut2");
  in.BeginList(1);
  in.ChainNumber(plate);
  in.EndList({1}, 1, propagates ? 1 : 0);
  return in.out;
}

struct ReadChanges {
  std::vector<std::optional<std::vector<ChangedComponent>>> cuts;
  bool is_reported = false;
};
ReadChanges Read(const Bytes& features, const std::optional<Bytes>& table) {
  openswx::test::Streams streams{
      {"_MO_VERSION_18000/History", {0}},
      {"Contents/CMgrHdr2", ConfigurationList({{"A", 0}})},
      {"Contents/Config-0-ResolvedFeatures", features}};
  if (table) streams.push_back({"Contents/Config-0-Attachment", *table});
  const auto inspection =
      openswx::InspectContainer(openswx::test::MakeModernFile(streams));
  ReadChanges result;
  EXPECT_TRUE(inspection.ok());
  if (!inspection.ok()) return result;
  const auto tree = ReadFeatureTree(inspection.value());
  EXPECT_TRUE(tree.ok());
  if (!tree.ok()) return result;
  for (const auto& feature : *tree.value().configurations.at(0).features)
    if (feature.class_name == "moCut_c")
      result.cuts.push_back(feature.changed_components);
  result.is_reported = std::ranges::any_of(
      tree.value().limitations, [](const Limitation& limitation) {
        return limitation.code == LimitationCode::kUnreadableChangedComponents;
      });
  return result;
}

TEST(ChangedComponentsTest, CountsTheBodiesOfEachFeature) {
  ChangedBodyTable table(3);
  table.Entry({"plate-1"}, "first", {40});
  table.Entry({"plate-1"}, "second", {40});
  table.Entry({"bolt-1"}, "");
  const auto result = Read(TwoCuts(), table.bytes);
  EXPECT_FALSE(result.is_reported);
  ASSERT_EQ(result.cuts.size(), 2);
  EXPECT_EQ(result.cuts[0],
            (std::vector<ChangedComponent>{{{{FeatureId{24}, "plate-1"}}, 2}}));
  // The second cut does not reach it.
  EXPECT_EQ(result.cuts[1], std::vector<ChangedComponent>{});
}

TEST(ChangedComponentsTest, AbsentIfThePartsHaveTheFeature) {
  ChangedBodyTable table(1);
  table.Entry({"plate-1"}, "");
  const auto result = Read(TwoCuts(/*propagates=*/true), table.bytes);
  EXPECT_FALSE(result.is_reported);
  ASSERT_EQ(result.cuts.size(), 2);
  EXPECT_FALSE(result.cuts[0]);
  EXPECT_FALSE(result.cuts[1]);
}

TEST(ChangedComponentsTest, EmptyScopeNeedsNoTable) {
  AssemblyWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moCut_c", 40, "Cut1");
  in.BeginList(1);
  in.Chain({{24, "plate-1"}});
  in.EndList({0}, 1, 0);
  const auto result = Read(in.out, std::nullopt);
  EXPECT_FALSE(result.is_reported);
  ASSERT_EQ(result.cuts.size(), 1);
  EXPECT_EQ(result.cuts[0], std::vector<ChangedComponent>{});
}

TEST(ChangedComponentsTest, ReportedWithoutAUsableTable) {
  ChangedBodyTable table(1);
  table.Entry({"plate-1"}, "first", {40});
  table.bytes.pop_back();
  for (const auto& bytes :
       {std::optional<Bytes>{}, std::optional<Bytes>{table.bytes}}) {
    const auto result = Read(TwoCuts(), bytes);
    EXPECT_TRUE(result.is_reported);
    ASSERT_EQ(result.cuts.size(), 2);
    EXPECT_FALSE(result.cuts[0]);
  }
}

}  // namespace
}  // namespace openswfeat
