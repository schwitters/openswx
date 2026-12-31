// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
// References of an assembly to something in its components.
#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "assembly_writer.h"
#include "feature_stream.h"
#include "openswfeat/hole.h"
#include "openswfeat/parent_reference.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kCut = 33, kPartFeature = 32, kUnknownChain = 4000;
constexpr std::size_t kCutIndex = 1, kHoleIndex = 2;
const PathStep kPlate{24, "plate-1"}, kBolt{25, "bolt-2"};
const std::vector<ComponentReference> kOnPlate{{FeatureId{24}, "plate-1"}},
    kOnBolt{{FeatureId{25}, "bolt-2"}};

// A cut that can change the plate, but not the bolt, and a hole.
class StartWriter : public AssemblyWriter {
 public:
  explicit StartWriter(bool has_scope = true) {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moCut_c", kCut, "Cut");
    if (has_scope) {
      BeginList(1);
      plate_ = Chain({kPlate});
      EndList({1});
    }
    FeatureWithParts("moHoleWzd_c", 40, "Hole", 2);
    Feature("moProfileFeature_c", 41, "Position");
    bolt_ = Chain({kBolt});
    if (!has_scope) plate_ = Chain({kPlate});
  }

  [[nodiscard]] uint32_t plate() const { return plate_; }
  [[nodiscard]] uint32_t bolt() const { return bolt_; }

  /// @param chain Nothing for the assembly itself.
  void Mark(std::optional<uint32_t> chain) {
    Reference(chain, {.feature = kNoNumber, .is_on_body = false});
  }
  void Face(uint32_t chain, uint32_t feature) {
    Reference(chain, {.face = {{"moEndFaceSurfIdRep_c", feature, {1, 0}}},
                      .list_class = "moFaceRef_c",
                      .list_number = 1});
  }
  void Reference(std::optional<uint32_t> chain, StoredReferenceFields fields) {
    Object("moSomeRef_w");
    Object(fields.is_on_body ? "moCompFace_c" : "moCompRefPlane_c");
    if (chain)
      ChainNumber(*chain);
    else
      AppendU16(out, 0x8105);
    fields.is_in_component = chain.has_value();
    ReferenceFields(fields);
    AppendZeros(out, 20);
  }

  std::optional<ParentReference> ReadStart() {
    Feature("moProfileFeature_c", 42, "Profile");
    BeginList(1);
    ChainNumber(plate_);
    EndList({1});
    Hole({.end = 1});
    const auto stream = internal::ReadFeatureStream(out);
    EXPECT_TRUE(stream);
    if (!stream) return std::nullopt;
    const auto& hole = stream->features.at(kHoleIndex).hole;
    EXPECT_TRUE(hole);
    return hole ? hole->start : std::nullopt;
  }

 private:
  uint32_t plate_ = 0;
  uint32_t bolt_ = 0;
};

TEST(ComponentReferenceTest, FaceOfAFeatureOfThePart) {
  StartWriter in;
  in.Mark(in.plate());
  in.Face(in.plate(), kPartFeature);
  const auto start = in.ReadStart();
  ASSERT_TRUE(start);
  EXPECT_EQ(start->type, ParentType::kFace);
  EXPECT_EQ(start->component, kOnPlate);
  EXPECT_TRUE(start->is_feature_in_component);
  EXPECT_EQ(start->feature_id, FeatureId{kPartFeature});
  ASSERT_EQ(start->face.size(), 1);
  EXPECT_FALSE(start->face[0].feature_index);
  EXPECT_TRUE(IsComplete(*start));
}

TEST(ComponentReferenceTest, FaceOfACutOfTheAssembly) {
  StartWriter in;
  in.Mark(in.plate());
  in.Face(in.plate(), kCut);
  const auto start = in.ReadStart();
  ASSERT_TRUE(start);
  EXPECT_EQ(start->component, kOnPlate);
  EXPECT_FALSE(start->is_feature_in_component);
  EXPECT_EQ(start->feature_id, FeatureId{kCut});
  ASSERT_EQ(start->face.size(), 1);
  EXPECT_EQ(start->face[0].feature_index, kCutIndex);
}

// The bolt has a feature with the number of the cut.
TEST(ComponentReferenceTest, ACutOnlyMakesFacesOfItsScope) {
  StartWriter in;
  in.Mark(in.bolt());
  in.Face(in.bolt(), kCut);
  const auto start = in.ReadStart();
  ASSERT_TRUE(start);
  EXPECT_EQ(start->component, kOnBolt);
  EXPECT_TRUE(start->is_feature_in_component);
}

TEST(ComponentReferenceTest, AbsentIfTwoFeaturesHaveTheNumber) {
  StartWriter in;
  in.Reference(in.plate(), {.face = {{.class_name = "moEndFaceSurfIdRep_c",
                                      .feature = kCut,
                                      .numbers = {1, 0},
                                      .time = 0x5f000000}},
                            .list_class = "moFaceRef_c",
                            .list_number = 1});
  in.Mark(in.plate());
  in.Face(in.plate(), kCut);
  EXPECT_FALSE(in.ReadStart());
}

TEST(ComponentReferenceTest, AbsentIfTheScopeIsNotKnown) {
  StartWriter in(/*has_scope=*/false);
  in.Mark(in.plate());
  in.Face(in.plate(), kCut);
  EXPECT_FALSE(in.ReadStart());
}

TEST(ComponentReferenceTest, TheMarkCanBeForTheAssembly) {
  StartWriter in;
  in.Mark(std::nullopt);
  in.Face(in.plate(), kPartFeature);
  const auto start = in.ReadStart();
  ASSERT_TRUE(start);
  EXPECT_EQ(start->component, kOnPlate);
}

TEST(ComponentReferenceTest, AbsentIfTheMarkIsForAnotherComponent) {
  StartWriter in;
  in.Mark(in.bolt());
  in.Face(in.plate(), kPartFeature);
  EXPECT_FALSE(in.ReadStart());
}

TEST(ComponentReferenceTest, AbsentIfTheComponentIsNotCertain) {
  StartWriter in;
  in.Mark(std::nullopt);
  in.Face(kUnknownChain, kPartFeature);
  EXPECT_FALSE(in.ReadStart());
}

TEST(ComponentReferenceTest, AbsentIfTheFaceIsNotCertain) {
  StartWriter in;
  in.Mark(in.plate());
  in.Reference(in.plate(), {.face = {{"moOtherSurfIdRep_c", 32, {1, 0}}},
                            .list_class = "moFaceRef_c",
                            .list_number = 1});
  EXPECT_FALSE(in.ReadStart());
}

TEST(ComponentReferenceTest, PlaneOfAComponent) {
  StartWriter in;
  in.Reference(in.plate(), {.feature = 4, .is_on_body = false});
  const auto start = in.ReadStart();
  ASSERT_TRUE(start);
  EXPECT_EQ(start->type, ParentType::kFeature);
  EXPECT_EQ(start->component, kOnPlate);
  EXPECT_TRUE(start->is_feature_in_component);
  EXPECT_EQ(start->feature_id, FeatureId{4});
}

}  // namespace
}  // namespace openswfeat
