// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/edge.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using StoredFace = std::vector<StoredStep>;

const std::string kEnd = "moEndFace3IntSurfIdRep_c";
const std::string kSide = "moFromSktEnt3IntSurfIdRep_c";
const std::string kFilletFace = "moFilletSurfIdRep_c";
constexpr uint32_t kNoNumber = 0xffffffff;

const StoredFace kTop{{kEnd, 32, {1, 0, 0}}};
const StoredFace kLeft{{kSide, 32, {5, kNoNumber, 0}}};
const StoredFace kRight{{kSide, 32, {6, kNoNumber, 0}}};
const StoredFace kRound{{kFilletFace, 40, {1}}};

EdgeWriter Start() {
  EdgeWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moICE_c", 32, "Block");
  in.Extrusion({.start = 0});
  return in;
}

struct Stored {
  std::string class_name = "Fillet_c";
  std::vector<StoredEdge> edges;
  std::optional<std::size_t> count = std::nullopt;  // other than the right one
};

// The number of edges in front of the first selected one.
std::size_t CountEdges(const std::vector<StoredEdge>& edges) {
  return static_cast<std::size_t>(
      std::ranges::find(edges, true, &StoredEdge::is_selected) - edges.begin());
}

std::optional<internal::FeatureStream> Read(const std::vector<Stored>& all) {
  auto in = Start();
  uint32_t id = 40;
  for (const auto& stored : all) {
    in.Feature(stored.class_name, id, "Edges" + std::to_string(id));
    in.EdgeCount(stored.count.value_or(CountEdges(stored.edges)));
    for (const auto& edge : stored.edges) in.Edge(edge);
    ++id;
  }
  return internal::ReadFeatureStream(in.out);
}

// Feature, position of the feature, kind and first number of a face.
using Side = std::tuple<uint32_t, std::size_t, uint32_t, uint32_t>;

Side ToSide(const std::vector<FaceStep>& face) {
  const auto& step = face.front();
  return {step.feature_id.value, step.feature_index.value_or(99), step.kind,
          step.numbers.front()};
}

std::vector<std::pair<Side, Side>> Sides(const ReplacedEdges& replaced) {
  std::vector<std::pair<Side, Side>> result;
  for (const auto& edge : replaced.edges)
    result.emplace_back(ToSide(edge.first_face), ToSide(edge.second_face));
  return result;
}

constexpr Side kTopSide{32, 1, 81, 1}, kLeftSide{32, 1, 83, 5},
    kRightSide{32, 1, 83, 6};

TEST(ReplacedEdgesTest, AreBetweenTheFirstTwoFaces) {
  for (const std::string name : {"Fillet_c", "Chamfer_c", "VarFillet_c"}) {
    const auto stream =
        Read({{name,
               {{.faces = {kTop, kLeft, kRight, kRight}},
                {.faces = {kRight, kTop, kLeft, kLeft}},
                {.faces = {kTop, kLeft, kRight}, .is_selected = true}}}});
    ASSERT_TRUE(stream) << name;
    EXPECT_EQ(stream->unreadable_edges, 0);
    ASSERT_EQ(stream->features.size(), 3);
    EXPECT_FALSE(stream->features[1].replaced_edges);
    const auto& replaced = stream->features[2].replaced_edges;
    ASSERT_TRUE(replaced) << name;
    EXPECT_EQ(replaced->unreadable, 0);
    EXPECT_EQ(Sides(*replaced),
              (std::vector<std::pair<Side, Side>>{{kTopSide, kLeftSide},
                                                  {kRightSide, kTopSide}}));
  }
}

TEST(ReplacedEdgesTest, CanBeAtTheFacesOfAnotherFillet) {
  const auto stream =
      Read({{"Fillet_c", {{.faces = {kTop, kLeft}}}},
            {"Fillet_c", {{.faces = {kRound, kTop, kRight, kRight}}}}});
  ASSERT_TRUE(stream && stream->features.size() == 4);
  const auto& replaced = stream->features[3].replaced_edges;
  ASSERT_TRUE(replaced);
  EXPECT_EQ(
      Sides(*replaced),
      (std::vector<std::pair<Side, Side>>{{Side{40, 2, 72, 1}, kTopSide}}));
}

TEST(ReplacedEdgesTest, CountsWhatCannotBeRead) {
  const StoredFace unknown{{"moBackDraftSurfIdRep_c", 32, {1}}};
  const StoredFace later{{kEnd, 99, {1, 0, 0}}};
  const auto stream =
      Read({{"Fillet_c",
             {{.faces = {kTop, kLeft}},
              {.faces = {kLeft, kRight}, .known_faces = {57, 60}},
              {.faces = {kLeft, kRight}, .known_faces = {0}},
              {.faces = {kTop, unknown}},
              {.faces = {kTop, later}}}}});
  ASSERT_TRUE(stream && stream->features.size() == 3);
  EXPECT_EQ(stream->unreadable_edges, 1);
  const auto& replaced = stream->features[2].replaced_edges;
  ASSERT_TRUE(replaced);
  EXPECT_EQ(replaced->edges.size(), 1);
  EXPECT_EQ(replaced->unreadable, 4);
}

TEST(ReplacedEdgesTest, AbsentIfTheyAreNotWhereTheyShouldBe) {
  const StoredEdge selected{.faces = {kTop, kLeft}, .is_selected = true};
  for (const auto& edges : {std::vector<StoredEdge>{}, {selected}}) {
    const auto stream = Read({{"Fillet_c", edges}});
    ASSERT_TRUE(stream && stream->features.size() == 3);
    EXPECT_EQ(stream->unreadable_edges, 1);
    EXPECT_FALSE(stream->features[2].replaced_edges);
  }
}

// Selected edges do not always look like references.
TEST(ReplacedEdgesTest, TheirNumberTellsWhereTheyEnd) {
  const StoredEdge edge{.faces = {kTop, kLeft}};
  const StoredEdge other{.faces = {kRight, kTop}};
  const StoredEdge selected{.faces = {kLeft, kRight}, .is_selected = true};
  const auto stream =
      Read({{"Fillet_c", {edge, other, other, selected, edge}, 2}});
  ASSERT_TRUE(stream && stream->features.size() == 3);
  EXPECT_EQ(stream->unreadable_edges, 0);
  const auto& replaced = stream->features[2].replaced_edges;
  ASSERT_TRUE(replaced);
  EXPECT_EQ(replaced->unreadable, 0);
  EXPECT_EQ(Sides(*replaced),
            (std::vector<std::pair<Side, Side>>{{kTopSide, kLeftSide},
                                                {kRightSide, kTopSide}}));
}

TEST(ReplacedEdgesTest, SelectedEdgesCanBeInFrontOfTheirNumber) {
  auto in = Start();
  in.Feature("Fillet_c", 40, "Fillet");
  in.EdgeCount(0);
  in.Edge({.faces = {kRight, kTop}});
  in.EdgeCount(1);
  in.Edge({.faces = {kTop, kLeft}});
  in.Edge({.faces = {kTop, kRight}, .is_selected = true});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& replaced = stream->features.back().replaced_edges;
  ASSERT_TRUE(replaced);
  ASSERT_EQ(replaced->edges.size(), 1);
  EXPECT_EQ(ToSide(replaced->edges[0].second_face), (Side{32, 1, 83, 5}));
}

TEST(ReplacedEdgesTest, CoresAndCavitiesDoNotHideOtherFaces) {
  const StoredFace core{{"moSimpleCoreSurfIdRep_c", 32, {1}}};
  const StoredFace cavity{{"moSimpleCavitySurfIdRep_c", 32, {2}}};
  const auto stream = Read({{.edges = {{.faces = {kTop, kLeft, core, cavity}},
                                       {.faces = {core, kLeft}},
                                       {.faces = {kTop, kRight, cavity}}}}});
  ASSERT_TRUE(stream);
  const auto& replaced = stream->features.back().replaced_edges;
  ASSERT_TRUE(replaced);
  EXPECT_EQ(replaced->edges.size(), 2);
  EXPECT_EQ(replaced->unreadable, 1);  // the kind of a core is not known
}

TEST(ReplacedEdgesTest, CanBeAtFacesThatAreStoredAlready) {
  auto in = Start();
  in.Feature("Fillet_c", 40, "Fillet");
  in.EdgeCount(2);
  // The edge comes first and then the class of the first face.
  const auto top = static_cast<uint16_t>(in.next() + 2);
  in.Edge({.faces = {kTop, kLeft}});
  in.Edge({.faces = {kRight}, .known_faces = {top}});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  const auto& replaced = stream->features.back().replaced_edges;
  ASSERT_TRUE(replaced);
  EXPECT_EQ(replaced->unreadable, 0);
  EXPECT_EQ(Sides(*replaced),
            (std::vector<std::pair<Side, Side>>{{kTopSide, kLeftSide},
                                                {kTopSide, kRightSide}}));
}

TEST(ReplacedEdgesTest, CanBeAtFacesOfTheConfiguration) {
  constexpr uint32_t kFirst = 20;
  EdgeWriter configuration(kFirst);
  configuration.out.clear();
  configuration.Edge({.faces = {kTop, kLeft}});
  auto in = Start();
  in.Feature("Fillet_c", 40, "Fillet");
  in.EdgeCount(1);
  // The edge takes the first number, and the class of the top the second one.
  constexpr uint32_t kEndClass = kFirst + 1, kTopFace = kEndClass + 1;
  in.Edge({.faces = {{{kEndClass, 32, {1, 0, 0}}}}, .known_faces = {kTopFace}});
  const auto stream = internal::ReadFeatureStream(in.out, configuration.out);
  ASSERT_TRUE(stream);
  const auto& replaced = stream->features.back().replaced_edges;
  ASSERT_TRUE(replaced);
  EXPECT_EQ(Sides(*replaced),
            (std::vector<std::pair<Side, Side>>{{kTopSide, kTopSide}}));
}

TEST(ReplacedEdgesTest, AbsentWithoutTheirNumber) {
  const std::vector<StoredEdge> edges{{.faces = {kTop, kLeft}},
                                      {.faces = {kRight, kTop}}};
  for (const std::size_t count : {0, 3, 0x8106}) {
    const auto stream = Read({{"Fillet_c", edges, count}});
    ASSERT_TRUE(stream && stream->features.size() == 3);
    EXPECT_EQ(stream->unreadable_edges, 1) << count;
    EXPECT_FALSE(stream->features[2].replaced_edges) << count;
  }
}

// The two classes have the same number of numbers. Only the other faces with
// the same class show which one it is.
TEST(ReplacedEdgesTest, AllFacesTellTheirClassesTogether) {
  constexpr uint32_t kFirst = 20, kSecond = 23;
  ObjectWriter configuration(1);
  for (const auto& name : {kSide, kEnd}) {
    configuration.Object(name);
    AppendZeros(configuration.out, 8);
  }
  const auto face = [](uint32_t class_number, uint32_t second_number) {
    return StoredFace{{class_number, 32, {1, second_number, 0}}};
  };
  const auto read = [&](const std::vector<StoredEdge>& edges) {
    auto in = Start();
    in.Feature("Fillet_c", 40, "Fillet");
    in.EdgeCount(edges.size());
    for (const auto& edge : edges) in.Edge(edge);
    const auto stream = internal::ReadFeatureStream(in.out, configuration.out);
    return stream ? stream->features.back().replaced_edges : std::nullopt;
  };
  const StoredEdge unclear{
      .faces = {face(kFirst, kNoNumber), face(kFirst, kNoNumber)}};
  auto replaced = read({unclear});
  ASSERT_TRUE(replaced);
  EXPECT_EQ(replaced->unreadable, 1);
  // This can only be an end, and the class before it is then the side.
  replaced = read({unclear, {.faces = {face(kSecond, 0), face(kSecond, 0)}}});
  ASSERT_TRUE(replaced);
  EXPECT_EQ(replaced->unreadable, 0);
  ASSERT_EQ(replaced->edges.size(), 2);
  EXPECT_EQ(replaced->edges[0].first_face.front().kind, 83);
  EXPECT_EQ(replaced->edges[1].second_face.front().kind, 81);
  // Here the order of the classes contradicts the faces. Each edge then has to
  // tell its classes on its own.
  replaced = read({unclear,
                   {.faces = {face(kFirst, 0), face(kFirst, 0)}},
                   {.faces = {face(kSecond, 0), face(kSecond, 0)}}});
  ASSERT_TRUE(replaced);
  EXPECT_EQ(replaced->edges.size(), 2);
  EXPECT_EQ(replaced->unreadable, 1);
}

TEST(ReplacedEdgesTest, AStepCanHaveItsDocumentInside) {
  for (const auto document :
       {StoredDocument::kNew, StoredDocument::kNewWithKnownPath,
        StoredDocument::kNewWithoutMark, StoredDocument::kOlder,
        StoredDocument::kOldest}) {
    auto first = kTop;
    first.front().document = document;
    const auto stream = Read(
        {{"Fillet_c",
          {{.faces = {first, kLeft, kRight}}, {.faces = {kRight, first}}}}});
    ASSERT_TRUE(stream && stream->features.size() == 3);
    const auto& replaced = stream->features[2].replaced_edges;
    ASSERT_TRUE(replaced);
    EXPECT_EQ(Sides(*replaced),
              (std::vector<std::pair<Side, Side>>{{kTopSide, kLeftSide},
                                                  {kRightSide, kTopSide}}));
  }
}

TEST(ReplacedEdgesTest, AStepCanReferToAnObject) {
  auto first = kTop;
  first.front().object = 0x113;
  const auto stream = Read({{"Fillet_c", {{.faces = {first, kLeft}}}}});
  ASSERT_TRUE(stream && stream->features.size() == 3);
  const auto& replaced = stream->features[2].replaced_edges;
  ASSERT_TRUE(replaced);
  EXPECT_EQ(Sides(*replaced),
            (std::vector<std::pair<Side, Side>>{{kTopSide, kLeftSide}}));
}

// The faces of the body do not have the additional number.
TEST(ReplacedEdgesTest, CopiedFacesHaveOneMoreNumber) {
  for (const uint32_t number : {0, 1}) {
    auto copied = kTop;
    copied.insert(copied.begin(), {"moDerivedSurfIdRep_c", 32, {number}});
    const auto stream =
        Read({{"Fillet_c", {{.faces = {copied, kLeft, copied, kRight}}}}});
    ASSERT_TRUE(stream && stream->features.size() == 3);
    const auto& replaced = stream->features[2].replaced_edges;
    ASSERT_TRUE(replaced);
    ASSERT_EQ(replaced->edges.size(), number == 0 ? 1 : 0);
    if (number != 0) continue;
    const auto& face = replaced->edges[0].first_face;
    ASSERT_EQ(face.size(), 2);
    EXPECT_EQ(face[0].kind, 55);
    EXPECT_TRUE(face[0].numbers.empty());
    EXPECT_EQ(face[1].numbers, (std::vector<uint32_t>{1, 0, 0}));
  }
}

// Such entries do not prevent that the other faces are read.
TEST(ReplacedEdgesTest, EntriesOfOtherKindsAreNoFaces) {
  const StoredFace edge_entry{{"moSegmLeftTrimEdgeIdRep_c", 32, {1, 0}}};
  auto unknown = kTop;
  unknown.insert(unknown.begin(), {"moSurfaceIdRep_c", 32, {}});
  for (const auto& other : {edge_entry, unknown}) {
    const auto stream = Read({{"Fillet_c",
                               {{.faces = {kTop, kLeft, other, kRight}},
                                {.faces = {other, kLeft}}}}});
    ASSERT_TRUE(stream && stream->features.size() == 3);
    const auto& replaced = stream->features[2].replaced_edges;
    ASSERT_TRUE(replaced);
    EXPECT_EQ(Sides(*replaced),
              (std::vector<std::pair<Side, Side>>{{kTopSide, kLeftSide}}));
    EXPECT_EQ(replaced->unreadable, 1);
  }
}

TEST(ReplacedEdgesTest, SurvivesTruncation) {
  auto in = Start();
  in.Feature("Fillet_c", 40, "Fillet");
  const std::size_t begin = in.out.size();
  in.EdgeCount(1);
  auto first = kTop;
  first.front().document = StoredDocument::kNew;
  in.Edge({.faces = {first, kLeft}});
  for (std::size_t size = begin; size < in.out.size() - 12; ++size) {
    const auto stream =
        internal::ReadFeatureStream(std::span(in.out).first(size));
    ASSERT_TRUE(stream);
    const auto& replaced = stream->features.back().replaced_edges;
    EXPECT_TRUE(!replaced || replaced->edges.empty()) << size;
  }
}

}  // namespace
}  // namespace openswfeat
