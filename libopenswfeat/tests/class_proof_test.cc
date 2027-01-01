// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "class_proof.h"

#include <gtest/gtest.h>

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

const std::string kSketch = "moProfileFeature_c";
const std::string kThread = "moCosmeticThread_c";
const std::string kRevolution = "moRevolution_c";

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
  Declare(in, kRevolution, kThread, kRevolution);
  in.Feature(kRevolution, 40, "Last");
  EXPECT_EQ(ReadLast(in.out), (Found{"", {kRevolution, kThread}}));
}

TEST(ClassProofTest, RevolutionsHaveTheirOwnEnds) {
  RevolutionWriter in;
  Declare(in, kRevolution, kThread, kRevolution);
  in.Revolution({});
  in.Feature(kRevolution, 40, "Last");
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
  in.Thread({});
  EXPECT_EQ(ReadLast(in.out), (Found{kThread, {}}));
}

// A thread can be stored in front of the ends of its revolution.
TEST(ClassProofTest, EndsCanBelongToTheFeatureInFront) {
  RevolutionWriter in;
  Declare(in, kRevolution, kThread, kThread);
  in.Revolution({});
  in.Feature("moRevCut_c", 39, "Cut");
  in.Feature(kThread, 40, "Last");
  in.Revolution({});
  EXPECT_EQ(ReadLast(in.out), (Found{"", {kRevolution, kThread}}));
}

TEST(ClassProofTest, ExtrusionsHaveTheirOwnEnds) {
  ExtrusionWriter in;
  Declare(in, "moCut_c", kThread, "moCut_c");
  in.Extrusion({});
  in.Feature("moCut_c", 40, "Last");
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
      in.Feature("moRefPlane_c", 40, "Last");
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
    return internal::ProveClasses(in.out, {declarations, numbers, earlier},
                                  {{0, 0, {"moSensorFolder_c"}},
                                   {first, first_number, names},
                                   {second, second_number, names}});
  };
  EXPECT_EQ(prove(5, 6),
            (internal::AllowedClasses{{5, {"moCut_c"}}, {6, {kRevolution}}}));
  EXPECT_TRUE(prove(5, 5).empty());
}

}  // namespace
}  // namespace openswfeat
