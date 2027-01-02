// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "class_proof.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

const std::string kSketch = "moProfileFeature_c";
const std::string kThread = "moCosmeticThread_c";
const std::string kRevolution = "moRevolution_c";
// A sketch that is stored elsewhere.
const Bytes kOneInput{1, 0, 5, 0};

void AddFeature(FeatureWriter& in, const std::string& class_name, uint32_t id,
                std::string_view name, const Bytes& inputs) {
  in.Feature(class_name, id, name, false, 0, inputs);
}

struct Found {
  std::string class_name;
  std::vector<std::string> possible_classes;
  bool operator==(const Found&) const = default;
};

Found ReadLast(const Bytes& data, const Bytes& configuration = {}) {
  const auto stream = internal::ReadFeatureStream(data, configuration);
  if (!stream) return {"unreadable", {}};
  const auto& feature = stream->features.back();
  return {feature.class_name, feature.possible_classes};
}

// Declares two classes. The number of one of them fits to both.
void Declare(FeatureWriter& in, const std::string& first,
             const std::string& second, const std::string& open) {
  constexpr uint32_t kBytes = 5, kDistance = 3;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.BytesLikeObjects(kBytes, open == first ? kDistance : 0);
  in.Feature(first, 30, "First");
  in.Feature(second, 31, "Second");
}

TEST(ClassProofTest, OpenWithoutContents) {
  RevolutionWriter in;
  Declare(in, kRevolution, "moCut_c", kRevolution);
  AddFeature(in, kRevolution, 40, "Last", kOneInput);
  EXPECT_EQ(ReadLast(in.out), (Found{"", {kRevolution, "moCut_c"}}));
}

TEST(ClassProofTest, RevolutionsHaveTheirOwnEnds) {
  RevolutionWriter in;
  Declare(in, kRevolution, "moCut_c", kRevolution);
  in.Revolution({});
  AddFeature(in, kRevolution, 40, "Last", kOneInput);
  in.Revolution({});
  EXPECT_EQ(ReadLast(in.out), (Found{kRevolution, {}}));
}

TEST(ClassProofTest, OnlySketchesHaveGeometry) {
  SketchWriter in;
  Declare(in, kSketch, kThread, kSketch);
  in.Feature(kSketch, 40, "Last");
  in.Count(2);
  in.Point(1, 1);
  in.Point(3, 1);
  in.Count(1);
  in.Line(0, 1);
  EXPECT_EQ(ReadLast(in.out), (Found{kSketch, {}}));
}

// Of the groups, only those behind an empty sketch have geometry.
TEST(ClassProofTest, GroupsNeedAnEmptySketchForGeometry) {
  const std::string kGroup = "moAlignGroup_c";
  const auto append_line = [](SketchWriter& in) {
    in.Count(2);
    in.Point(1, 1);
    in.Point(3, 1);
    in.Count(1);
    in.Line(0, 1);
  };
  for (const std::string front : {"moExtrusion_c", "moProfileFeature_c"}) {
    SketchWriter in;
    Declare(in, kSketch, kGroup, kSketch);
    in.Feature(front, 39, "Front");
    in.Feature(kSketch, 40, "Last");
    append_line(in);
    const bool is_certain = front == "moExtrusion_c";
    EXPECT_EQ(ReadLast(in.out), is_certain ? (Found{kSketch, {}})
                                           : (Found{"", {kSketch, kGroup}}));
  }
}

// The data of a thread are directly in its feature.
TEST(ClassProofTest, OnlyThreadsHaveTheirData) {
  ThreadWriter in;
  Declare(in, "moExtrusion_c", kThread, kThread);
  in.Feature(kThread, 40, "Last");
  // The flag 0x100 that all threads have.
  constexpr std::size_t kFlagsBeforeEnd = 10;
  in.out[in.out.size() - kFlagsBeforeEnd + 1] = 1;
  in.Thread({});
  EXPECT_EQ(ReadLast(in.out), (Found{kThread, {}}));
}

// A sketch can be stored in front of the ends of its revolution.
TEST(ClassProofTest, EndsCanBelongToTheFeatureInFront) {
  RevolutionWriter in;
  Declare(in, kRevolution, kSketch, kSketch);
  in.Revolution({});
  in.Feature("moRevCut_c", 39, "Cut");
  AddFeature(in, kSketch, 40, "Last", kOneInput);
  in.Revolution({});
  EXPECT_EQ(ReadLast(in.out), (Found{"", {kRevolution, kSketch}}));
}

TEST(ClassProofTest, ExtrusionsHaveTheirOwnEnds) {
  ExtrusionWriter in;
  Declare(in, "moCut_c", kRevolution, "moCut_c");
  in.Extrusion({});
  AddFeature(in, "moCut_c", 40, "Last", kOneInput);
  in.Extrusion({});
  EXPECT_EQ(ReadLast(in.out), (Found{"moCut_c", {}}));
}

TEST(ClassProofTest, OnlyFormToolsRepeatFolders) {
  for (const std::string folder :
       {"moMaterialFolder_c", "moTemplateFlatPattern_c",
        "moTemplateSheetMetal_c"}) {
    for (const bool has_form_tool : {false, true}) {
      FeatureWriter in;
      if (has_form_tool) in.Feature("moFormToolInstance_c", 21, "Tool");
      Declare(in, folder, "moRefPlane_c", "moRefPlane_c");
      // Only this folder always has inputs.
      AddFeature(in, "moRefPlane_c", 40, "Last",
                 folder == "moTemplateFlatPattern_c" ? kOneInput : Bytes{0, 0});
      EXPECT_EQ(ReadLast(in.out), has_form_tool
                                      ? (Found{"", {folder, "moRefPlane_c"}})
                                      : (Found{"moRefPlane_c", {}}));
    }
  }
}

// What is proved for one feature holds for all with the same number, and the
// numbers of other classes follow from it.
TEST(ClassProofTest, HelpsToFindOtherClasses) {
  RevolutionWriter in;
  Declare(in, kRevolution, kThread, kRevolution);
  in.Revolution({});
  in.Feature(kThread, 39, "Thread");
  in.Feature(kRevolution, 40, "Boss");
  in.Revolution({});
  in.Feature(kRevolution, 41, "Last");
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 6);
  EXPECT_EQ(stream->features[3].class_name, kThread);
  EXPECT_EQ(stream->features[4].class_name, kRevolution);
  EXPECT_EQ(stream->features[5].class_name, kRevolution);
}

// The stream of the configuration declares the class of the sketch.
TEST(ClassProofTest, ClassesOfTheConfiguration) {
  ObjectWriter configuration(2);
  configuration.Object("moPart_c");
  AppendZeros(configuration.out, 8);
  const uint32_t number = configuration.next();
  configuration.Object(kSketch);
  AppendZeros(configuration.out, 8);

  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Tag(number);
  in.Tag(kNameTag);
  AppendText(in.out, "Sketch");
  AppendU32(in.out, 0);
  AppendU32(in.out, 0);
  AppendU32(in.out, 50);
  AppendZeros(in.out, 40);
  EXPECT_EQ(ReadLast(in.out, configuration.out), (Found{kSketch, {}}));
  EXPECT_EQ(ReadLast(in.out), Found{});
}

TEST(TakenNumbersTest, CountsBetweenPositions) {
  const internal::TakenNumbers taken{.certain = {10, 20, 20, 30},
                                     .possible = {10, 15, 20, 20, 30}};
  const auto count = [&](std::size_t begin, std::size_t end) {
    const auto range = taken.CountBetween(begin, end);
    return std::pair{range.low, range.high};
  };
  using Range = std::pair<int64_t, int64_t>;
  EXPECT_EQ(count(10, 30), Range(3, 4));
  EXPECT_EQ(count(11, 31), Range(3, 4));
  EXPECT_EQ(count(20, 20), Range(0, 0));
  EXPECT_EQ(count(31, 90), Range(0, 0));
}

TEST(ClassProofTest, ContradictionsProveNothing) {
  using internal::FeatureClasses;
  RevolutionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  const std::size_t first = in.out.size();
  in.Feature("moFirst_c", 30, "First");
  in.Extrusion({});
  const std::size_t second = in.out.size();
  in.Feature("moSecond_c", 31, "Second");
  in.Revolution({});
  const auto declarations = internal::FindDeclarations(in.out);
  const internal::ResolvedClasses numbers;
  const std::vector<internal::ClassDeclaration> earlier;
  const std::vector<std::string_view> names{"moCut_c", kRevolution};
  const auto prove = [&](uint32_t first_number, uint32_t second_number) {
    FeatureClasses folder, cut, revolution;
    folder.names = {"moSensorFolder_c"};
    cut = {.begin = first,
           .class_number = first_number,
           .names = names,
           .name_text = {}};
    revolution = {.begin = second,
                  .class_number = second_number,
                  .names = names,
                  .name_text = {}};
    return internal::ProveClasses(in.out, {declarations, numbers, earlier}, {},
                                  {folder, cut, revolution});
  };
  EXPECT_EQ(prove(5, 6),
            (internal::AllowedClasses{{5, {"moCut_c"}}, {6, {kRevolution}}}));
  EXPECT_TRUE(prove(5, 5).empty());
}

// A single feature with the fields that tell its class.
struct StoredHeader {
  /// The objects that are its inputs. Nothing for one that is stored inside.
  std::vector<std::optional<uint16_t>> inputs;
  uint32_t operation = 300;
  uint32_t flags = 0;
  /// Those directly behind the name.
  uint32_t state_flags = 0;
  std::string name = "Any";
  bool is_folder_end = false;
  /// The classes of its dimensions.
  std::vector<std::string> dimensions;
  /// The names of the dimensions of a hole.
  std::vector<std::string> hole_names;
};

using Names = std::set<std::string_view>;

// @return The classes that are left. All of them if nothing is proved.
Names Prove(const StoredHeader& header,
            const std::vector<std::string_view>& names) {
  constexpr uint32_t kNumber = 5;
  HoleWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  internal::FeatureClasses feature{.begin = in.out.size(),
                                   .class_number = kNumber,
                                   .names = names,
                                   .name_text = {},
                                   .is_folder_end = header.is_folder_end};
  in.Tag(kOtherTag);
  in.Tag(kNameTag);
  feature.name_text = in.out.size();
  AppendText(in.out, header.name);
  AppendZeros(in.out, 4);
  AppendU32(in.out, header.state_flags);
  AppendZeros(in.out, 8);
  AppendText(in.out, "");
  AppendZeros(in.out, 6);
  AppendU16(in.out, static_cast<uint16_t>(header.inputs.size()));
  bool is_complete = true;
  for (const auto& input : header.inputs) {
    AppendU16(in.out, input.value_or(0x8005));
    is_complete = input.has_value();
    if (!is_complete) break;
  }
  if (is_complete) {
    AppendZeros(in.out, 12);
    AppendU32(in.out, header.operation);
    AppendU32(in.out, header.flags);
  }
  std::vector<std::size_t> dimensions;
  for (const auto& name : header.dimensions) {
    dimensions.push_back(in.out.size());
    in.Object(name);
  }
  if (!header.hole_names.empty()) in.Hole({.names = header.hole_names});
  AppendZeros(in.out, 8);
  const auto declarations = internal::FindDeclarations(in.out);
  std::vector<internal::KnownObject> objects;
  for (const std::size_t begin : dimensions) {
    const auto found = std::ranges::find(declarations, begin,
                                         &internal::ClassDeclaration::begin);
    internal::KnownObject object;
    object.kind = internal::ObjectKind::kDimension;
    object.begin = begin;
    object.declaration = static_cast<std::size_t>(found - declarations.begin());
    objects.push_back(object);
  }
  const auto proved = internal::ProveClasses(in.out, {declarations, {}, {}},
                                             objects, {feature});
  const auto found = proved.find(kNumber);
  return found == proved.end() ? Names(names.begin(), names.end())
                               : found->second;
}

TEST(ClassProofTest, OnlyFeaturesOfSketchesHaveInputs) {
  EXPECT_EQ(Prove({.state_flags = 1}, {"moCut_c", "Chamfer_c"}),
            (Names{"Chamfer_c"}));
  EXPECT_EQ(Prove({.inputs = {7}}, {"moCut_c", "moUiBend_c"}),
            (Names{"moCut_c"}));
  EXPECT_EQ(Prove({.inputs = {7, std::nullopt}}, {"moHoleWzd_c", "Fillet_c"}),
            (Names{"moHoleWzd_c"}));
  // Both can have them.
  EXPECT_EQ(Prove({.inputs = {7}}, {"moCut_c", "moPLine_c"}),
            (Names{"moPLine_c", "moCut_c"}));
}

TEST(ClassProofTest, FlagsTellChamfersFromFillets) {
  const std::vector<std::string_view> edges{"Chamfer_c", "Fillet_c"};
  EXPECT_EQ(Prove({.state_flags = 0xc0000001}, edges), (Names{"Chamfer_c"}));
  EXPECT_EQ(Prove({.state_flags = 0xc0000000}, edges), (Names{"Fillet_c"}));
}

TEST(ClassProofTest, FlagsTellBossesFromCuts) {
  const auto prove = [](uint32_t flags,
                        const std::vector<std::string_view>& names) {
    return Prove({.inputs = {7}, .state_flags = flags}, names);
  };
  const std::vector<std::string_view> both{"moBoss_c", "moCut_c"};
  for (const uint32_t flags : {0x4U, 0xaU, 0x8aU, 0xcaU, 0x1caU, 0x201caU})
    EXPECT_EQ(prove(flags, both), (Names{"moCut_c"})) << flags;
  for (const uint32_t flags : {0x40U, 0x140U})
    EXPECT_EQ(prove(flags, both), (Names{"moBoss_c"})) << flags;
  EXPECT_EQ(prove(0, both), Names(both.begin(), both.end()));

  // This class can be a boss or a cut.
  const std::vector<std::string_view> newer{"moCut_c", "moICE_c"};
  EXPECT_EQ(prove(0x140, newer), (Names{"moICE_c"}));
  EXPECT_EQ(prove(0xca, newer), (Names{"moCut_c"}));
  EXPECT_EQ(prove(0x201ca, newer), Names(newer.begin(), newer.end()));
}

TEST(ClassProofTest, FlagsTellImportedSurfacesAndThreads) {
  const std::vector<std::string_view> bodies{"moBaseBody_c", "moRefSurface_c"};
  EXPECT_EQ(Prove({.state_flags = 0xc0000000}, bodies),
            (Names{"moRefSurface_c"}));
  EXPECT_EQ(Prove({.state_flags = 0x40000000}, bodies),
            Names(bodies.begin(), bodies.end()));
  const std::vector<std::string_view> names{"moBaseBody_c",
                                            "moCosmeticThread_c"};
  EXPECT_EQ(Prove({}, names), (Names{"moBaseBody_c"}));
  EXPECT_EQ(Prove({.flags = 0x100}, names), Names(names.begin(), names.end()));
}

TEST(ClassProofTest, CutsWithSeveralInputsHaveEnds) {
  const std::vector<std::string_view> names{"moLibraryFeature_c", "moRevCut_c"};
  EXPECT_EQ(Prove({.inputs = {7, 8}}, names), (Names{"moLibraryFeature_c"}));
  for (const auto& header :
       {StoredHeader{.inputs = {7}}, StoredHeader{.inputs = {7, {}}}})
    EXPECT_EQ(Prove(header, names), Names(names.begin(), names.end()));
}

TEST(ClassProofTest, HolesHaveSeveralInputs) {
  const std::vector<std::string_view> names{"moCut_c", "moHoleWzd_c"};
  EXPECT_EQ(Prove({.inputs = {7}}, names), (Names{"moCut_c"}));
  EXPECT_EQ(Prove({.inputs = {7, std::nullopt}}, names),
            Names(names.begin(), names.end()));
}

TEST(ClassProofTest, OnlyHolesHaveTheirNames) {
  const std::vector<std::string_view> names{"moCut_c", "moHoleWzd_c"};
  StoredHeader header{.inputs = {std::nullopt, std::nullopt}};
  EXPECT_EQ(Prove(header, names), Names(names.begin(), names.end()));
  header.hole_names = {"Hole Dia.", "Hole Depth"};
  EXPECT_EQ(Prove(header, names), (Names{"moHoleWzd_c"}));
}

TEST(ClassProofTest, FeaturesThatChangeBodiesHaveANumber) {
  const std::vector<std::string_view> names{"moMateCoincident",
                                            "moMoveCopyBody_c"};
  EXPECT_EQ(Prove({.operation = 101}, names), (Names{"moMateCoincident"}));
  EXPECT_EQ(Prove({.operation = 102}, names),
            Names(names.begin(), names.end()));
}

TEST(ClassProofTest, OnlyFoldedSketchesHaveTheFlag) {
  const std::vector<std::string_view> names{"moFoldUpDownSketchFolder_c",
                                            "moUiBend_c"};
  EXPECT_EQ(Prove({.operation = 101, .flags = 0x2200}, names),
            (Names{"moFoldUpDownSketchFolder_c"}));
  EXPECT_EQ(Prove({.operation = 101, .flags = 0x2000}, names),
            (Names{"moUiBend_c"}));
}

TEST(ClassProofTest, EndsOfFoldersHaveAGeneralClass) {
  const std::vector<std::string_view> names{"moFtrFolder_c",
                                            "moRefPlaneFtrFolder_c"};
  EXPECT_EQ(Prove({.is_folder_end = true}, names), (Names{"moFtrFolder_c"}));
  EXPECT_EQ(Prove({}, names), Names(names.begin(), names.end()));
}

TEST(ClassProofTest, DimensionsTellTheClass) {
  const std::string kRadius = "ThreeDRadiusDim_c";
  const std::string kLength = "ParallelPlaneDistanceDim_c";
  const std::string kCount = "moNumberDim_c";
  const std::vector<std::string_view> edges{"Chamfer_c", "Fillet_c"};
  EXPECT_EQ(Prove({.dimensions = {kRadius}}, edges), (Names{"Fillet_c"}));
  const std::vector<std::string_view> holes{"Fillet_c", "moFold_c"};
  EXPECT_EQ(Prove({.dimensions = {kLength}}, holes), (Names{"moFold_c"}));
  // It can be a radius or a diameter.
  EXPECT_EQ(Prove({.dimensions = {"ThreeDRadialOrDiameterDim_c"}}, holes),
            Names(holes.begin(), holes.end()));
  EXPECT_EQ(Prove({}, holes), Names(holes.begin(), holes.end()));
  for (const std::string_view other : {"moMirrorSolid_c", "moPLine_c"})
    EXPECT_EQ(Prove({.state_flags = 1, .dimensions = {kLength}},
                    {"Chamfer_c", other}),
              (Names{"Chamfer_c"}));
  EXPECT_EQ(Prove({.dimensions = {kCount}}, {"Chamfer_c", "moLPattern_c"}),
            (Names{"moLPattern_c"}));
  EXPECT_EQ(Prove({}, {"moSheetMetal_c", "moUiBend_c"}), (Names{"moUiBend_c"}));
}

// The dimensions can belong to the flange that the bend is a part of.
TEST(ClassProofTest, DimensionsBehindPartsProveNothing) {
  const std::vector<std::string_view> names{"moLPattern_c", "moOneBend_c"};
  EXPECT_EQ(Prove({.dimensions = {"ThreeDRadiusDim_c"}}, names),
            Names(names.begin(), names.end()));
}

TEST(ClassProofTest, DamagedHeadersProveNothing) {
  const std::vector<std::string_view> names{"moCut_c", "moUiBend_c"};
  constexpr uint16_t kTooMany = 2000;
  EXPECT_EQ(Prove({.inputs = std::vector<std::optional<uint16_t>>(kTooMany, 7)},
                  names),
            Names(names.begin(), names.end()));
}

}  // namespace
}  // namespace openswfeat
