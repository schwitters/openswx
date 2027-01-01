// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswx/dimension_references.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "modern_file_builder.h"
#include "reference_writer.h"

namespace openswx {
namespace {
using test::AppendAll;
using test::AppendEdge;
using test::AppendF64;
using test::AppendFaces;
using test::AppendSilhouette;
using test::AppendText;
using test::AppendU16;
using test::AppendU32;
using test::AppendVertex;
using test::AppendZeros;
using test::Bytes;
using test::Class;
using test::Edge;
using test::InPlace;
using test::kTime;
using test::Step;

constexpr uint32_t kSectionTime = 0x37480902;

void AppendObject(Bytes& out, std::string_view name, double value) {
  AppendText(out, name);
  AppendAll(out,
            {0, 0, 0, 0, 0, 0, 0, 0x40, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0});
  AppendText(out, "");
  AppendU16(out, 0);
  AppendF64(out, value);
  AppendZeros(out, 100);
}
Bytes Dimension(std::string_view name, double value,
                const std::vector<Edge>& edges, int version = 18000) {
  Bytes out;
  AppendObject(out, name, value);
  for (const auto& edge : edges) AppendEdge(out, edge, version);
  AppendZeros(out, 32);
  return out;
}

const Class kSketch{"moFromSktEntSurfIdRep_c"}, kEnd{"moEndFaceSurfIdRep_c"};
Step Side(uint32_t feature, uint32_t number) {
  return {.type = kSketch, .feature = feature, .numbers = {number}};
}

std::vector<DimensionReferences> Read(const Bytes& data, int version = 18000) {
  auto result = ParseDimensionReferences(data, version);
  EXPECT_TRUE(result.ok()) << (result.ok() ? "" : result.error());
  return result.ok() ? std::move(result).value()
                     : std::vector<DimensionReferences>{};
}

TEST(DimensionReferences, ReadsFacesOfEdges) {
  for (const int version : {10000, 13000, 16000, 18000}) {
    const Step end{.type = kEnd, .feature = 31, .numbers = {2, 0}};
    const auto dimensions = Read(
        Dimension("RD1", 0.025,
                  {{.faces = {Side(31, 1), end, std::nullopt, Side(31, 3)}},
                   {.faces = {Side(31, 4), end}}},
                  version),
        version);
    ASSERT_EQ(dimensions.size(), 1u) << version;
    const auto& dimension = dimensions[0];
    EXPECT_EQ(dimension.name, "RD1");
    EXPECT_EQ(dimension.value, 0.025);
    EXPECT_EQ(dimension.source_offset, 0u);
    EXPECT_TRUE(dimension.view.empty());
    EXPECT_TRUE(dimension.complete);
    ASSERT_EQ(dimension.edges.size(), 2u);
    const auto& edge = dimension.edges[0];
    ASSERT_EQ(edge.faces[0].steps.size(), 1u);
    EXPECT_EQ(edge.faces[0].steps[0].class_name, "moFromSktEntSurfIdRep_c");
    EXPECT_EQ(edge.faces[0].steps[0].feature, 31u);
    EXPECT_EQ(edge.faces[0].steps[0].time_stamp, kTime + 31);
    EXPECT_EQ(edge.faces[0].steps[0].numbers, (std::vector<uint32_t>{1}));
    EXPECT_EQ(edge.faces[0].document_number, 700u);
    EXPECT_FALSE(edge.faces[0].is_section_cut);
    EXPECT_EQ(edge.faces[1].steps[0].numbers, (std::vector<uint32_t>{2, 0}));
    ASSERT_EQ(edge.end_faces.size(), 1u);
    EXPECT_EQ(edge.end_faces[0].steps[0].numbers, (std::vector<uint32_t>{3}));
    EXPECT_TRUE(dimension.edges[1].end_faces.empty());
  }
}

TEST(DimensionReferences, ReadsRepeatedFaces) {
  const Step pattern{.type = {"moLPatternSurfIdRep_c"},
                     .feature = 50,
                     .numbers = {3, 0},
                     .inner = {Side(31, 1)}};
  const auto dimensions =
      Read(Dimension("RD12", 1, {{.faces = {pattern, Side(31, 2)}}}));
  ASSERT_EQ(dimensions.size(), 1u);
  ASSERT_EQ(dimensions[0].edges.size(), 1u);
  const auto& steps = dimensions[0].edges[0].faces[0].steps;
  ASSERT_EQ(steps.size(), 2u);
  EXPECT_EQ(steps[0].feature, 50u);
  EXPECT_EQ(steps[0].numbers, (std::vector<uint32_t>{3, 0}));
  EXPECT_EQ(steps[1].feature, 31u);
  EXPECT_EQ(steps[1].numbers, (std::vector<uint32_t>{1}));
}

TEST(DimensionReferences, FindsShapeOfClassFromItsNumber) {
  // Only the first reference has the names. The others have numbers.
  auto data = Dimension(
      "RD1", 1,
      {{.faces = {Side(31, 1),
                  Step{.type = kEnd, .feature = 31, .numbers = {2, 0}}}}});
  const Step side{.type = {"", 900}, .feature = 32, .numbers = {7}};
  const Step end{.type = {"", 902}, .feature = 32, .numbers = {5, 6}};
  AppendAll(data, Dimension("RD2", 2, {{.faces = {side, end, end, side}}}));
  const auto dimensions = Read(data);
  ASSERT_EQ(dimensions.size(), 2u);
  EXPECT_TRUE(dimensions[1].complete);
  ASSERT_EQ(dimensions[1].edges.size(), 1u);
  const auto& faces = dimensions[1].edges[0].faces;
  EXPECT_EQ(faces[0].steps[0].numbers, (std::vector<uint32_t>{7}));
  EXPECT_EQ(faces[1].steps[0].numbers, (std::vector<uint32_t>{5, 6}));
  // The only class of its shape.
  EXPECT_EQ(faces[0].steps[0].class_name, "moFromSktEntSurfIdRep_c");
  EXPECT_EQ(faces[1].steps[0].class_name, "moEndFaceSurfIdRep_c");
}

TEST(DimensionReferences, ReadsDocumentOfFace) {
  // The first face takes 800 for its step, 801 for the feature, 802 for the
  // document and 803 for the name.
  for (const int version : {13000, 18000}) {
    Step first{.type = {"", 790}, .feature = 31, .numbers = {1}};
    first.in_place = InPlace{"block", "Default"};
    Step second{.type = {"", 790}, .feature = 31, .numbers = {2}};
    second.document = 802;
    auto data =
        Dimension("RD1", 1, {{.faces = {Side(30, 1), Side(30, 2)}}}, version);
    AppendAll(data, Dimension("RD2", 1, {{.faces = {first, second}}}, version));
    const auto dimensions = Read(data, version);
    ASSERT_EQ(dimensions.size(), 2u);
    ASSERT_EQ(dimensions[1].edges.size(), 1u);
    for (const auto& face : dimensions[1].edges[0].faces) {
      EXPECT_EQ(face.document, "block");
      EXPECT_EQ(face.configuration, "Default");
      EXPECT_EQ(face.document_number, 802u);
      EXPECT_FALSE(face.is_section_cut);
    }
    EXPECT_TRUE(dimensions[0].edges[0].faces[0].document.empty());
  }
}

TEST(DimensionReferences, RecognisesCutOfSectionView) {
  Step cut{.type = kSketch, .feature = 60, .numbers = {1}};
  cut.in_place = InPlace{"block-SectionPart-1", "", kSectionTime};
  auto later = Side(60, 1);
  later.document = 950;
  auto other = Side(61, 1);  // another cut of the same document
  other.document = 950;
  auto data = Dimension("RD1", 1, {{.faces = {Side(31, 1), cut}}});
  AppendAll(data, Dimension("RD2", 1,
                            {{.faces = {later, Side(31, 1)}},
                             {.faces = {Side(31, 2), other}}}));
  const auto dimensions = Read(data);
  ASSERT_EQ(dimensions.size(), 2u);
  ASSERT_EQ(dimensions[1].edges.size(), 2u);
  EXPECT_FALSE(dimensions[0].edges[0].faces[0].is_section_cut);
  EXPECT_TRUE(dimensions[0].edges[0].faces[1].is_section_cut);
  EXPECT_TRUE(dimensions[1].edges[0].faces[0].is_section_cut);
  EXPECT_FALSE(dimensions[1].edges[0].faces[1].is_section_cut);
  EXPECT_TRUE(dimensions[1].edges[1].faces[1].is_section_cut);
}

TEST(DimensionReferences, LeavesOutPiecesOfEdge) {
  const Edge piece{.faces = {Side(31, 8), Side(31, 9)}};
  auto dimensions =
      Read(Dimension("RD1", 1,
                     {{.faces = {Side(31, 1), Side(31, 2)}, .children = 2},
                      piece,
                      piece,
                      {.faces = {Side(31, 3), Side(31, 4)}}}));
  ASSERT_EQ(dimensions.size(), 1u);
  EXPECT_TRUE(dimensions[0].complete);
  ASSERT_EQ(dimensions[0].edges.size(), 2u);
  EXPECT_EQ(dimensions[0].edges[1].faces[0].steps[0].numbers,
            (std::vector<uint32_t>{3}));

  dimensions = Read(Dimension(
      "RD1", 1, {{.faces = {Side(31, 1), Side(31, 2)}, .children = 2}, piece}));
  ASSERT_EQ(dimensions.size(), 1u);
  EXPECT_FALSE(dimensions[0].complete);
}

// The numbers of the faces in each loop.
std::vector<std::vector<uint32_t>> LoopNumbers(const FaceReference& face) {
  std::vector<std::vector<uint32_t>> result;
  for (const auto& loop : face.loops) {
    auto& numbers = result.emplace_back();
    for (const auto& neighbour : loop)
      numbers.push_back(neighbour.steps.at(0).numbers.at(0));
  }
  return result;
}

TEST(DimensionReferences, ReadsFacesWithLoops) {
  using Loops = std::vector<std::vector<uint32_t>>;
  const auto side = [](uint32_t number) { return Side(31, number); };
  const std::optional<Step> none;
  const auto read = [](const std::vector<std::optional<Step>>& faces,
                       int version = 18000) {
    Bytes data;
    AppendObject(data, "RD1", 1);
    AppendFaces(data, 1, 0, static_cast<uint32_t>(faces.size()), faces,
                version);
    AppendZeros(data, 100);
    AppendEdge(data, {.faces = {Side(31, 8), Side(31, 9)}}, version);
    return Read(data, version);
  };
  const auto expect = [](const std::vector<DimensionReferences>& dimensions,
                         const Loops& loops) {
    ASSERT_EQ(dimensions.size(), 1u);
    EXPECT_TRUE(dimensions[0].complete);
    EXPECT_EQ(dimensions[0].edges.size(), 1u);
    ASSERT_EQ(dimensions[0].faces.size(), 1u);
    EXPECT_EQ(dimensions[0].faces[0].face.steps.at(0).numbers.at(0), 1u);
    EXPECT_EQ(LoopNumbers(dimensions[0].faces[0]), loops);
  };
  for (const int version : {10000, 18000})
    expect(read({side(1), side(2), side(3), side(4), side(5), none}, version),
           {{2, 3, 4, 5}});
  expect(read({side(1), side(2), none}), {{2}});
  expect(read({side(1), side(2), none, side(3), none}), {{2}, {3}});
  // The number of faces is that of an edge.
  expect(read({side(1), side(2), side(3), none}), {{2, 3}});

  for (const auto& damaged :
       {std::vector{none, std::optional(side(2)), std::optional(side(3)), none,
                    std::optional(side(4)), none},
        std::vector{std::optional(side(1)), std::optional(side(2)), none, none,
                    std::optional(side(3)), none},
        std::vector{std::optional(side(1)), std::optional(side(2)),
                    std::optional(side(3)), std::optional(side(4)),
                    std::optional(side(5))}}) {
    const auto dimensions = read(damaged);
    ASSERT_EQ(dimensions.size(), 1u);
    EXPECT_FALSE(dimensions[0].complete);
    EXPECT_TRUE(dimensions[0].faces.empty());
  }
}

TEST(DimensionReferences, KeepsClassesIfAFaceIsNotReadable) {
  const Step side{.type = {"", 900}, .feature = 32, .numbers = {7}};
  const Step end{.type = {"", 902}, .feature = 32, .numbers = {5, 6}};
  Step broken = side;
  broken.feature = 0;
  auto data = Dimension(
      "RD1", 1,
      {{.faces = {Side(31, 1),
                  Step{.type = kEnd, .feature = 31, .numbers = {2, 0}}}}});
  AppendAll(data, Dimension("RD2", 2, {{.faces = {side, end, end, side}}}));
  AppendObject(data, "RD3", 1);
  AppendFaces(data, 1, 0, 5, {side, side, broken, side}, 18000);
  AppendZeros(data, 100);
  const auto dimensions = Read(data);
  ASSERT_EQ(dimensions.size(), 3u);
  EXPECT_TRUE(dimensions[1].complete);
  EXPECT_FALSE(dimensions[2].complete);
}

TEST(DimensionReferences, MarksUnreadableEdges) {
  const Step unknown{
      .type = {"moNewSurfIdRep_c"}, .feature = 31, .numbers = {1}};
  auto dimensions = Read(Dimension("RD1", 1,
                                   {{.faces = {Side(31, 1), Side(31, 2)}},
                                    {.faces = {unknown, Side(31, 2)}}}));
  ASSERT_EQ(dimensions.size(), 1u);
  EXPECT_FALSE(dimensions[0].complete);
  EXPECT_EQ(dimensions[0].edges.size(), 1u);

  // An edge without its second face.
  dimensions = Read(Dimension("RD1", 1, {{.faces = {Side(31, 1)}}}));
  ASSERT_EQ(dimensions.size(), 1u);
  EXPECT_FALSE(dimensions[0].complete);
  EXPECT_TRUE(dimensions[0].edges.empty());
}

TEST(DimensionReferences, ReadsVertices) {
  for (const int version : {10000, 13000, 16000, 18000}) {
    Bytes data;
    AppendObject(data, "RD1", 0.5);
    AppendVertex(data, {Side(31, 1), Side(31, 2), Side(31, 3)}, version);
    AppendEdge(data, {.faces = {Side(31, 4), Side(31, 5)}}, version);
    AppendVertex(data, {Side(31, 6), Side(31, 7), Side(31, 8), Side(31, 9)},
                 version);
    const auto dimensions = Read(data, version);
    ASSERT_EQ(dimensions.size(), 1u) << version;
    const auto& dimension = dimensions[0];
    EXPECT_TRUE(dimension.complete) << version;
    EXPECT_EQ(dimension.edges.size(), 1u);
    EXPECT_TRUE(dimension.silhouettes.empty());
    ASSERT_EQ(dimension.vertices.size(), 2u);
    const auto& faces = dimension.vertices[0].faces;
    ASSERT_EQ(faces.size(), 3u);
    EXPECT_EQ(faces[2].steps[0].numbers, (std::vector<uint32_t>{3}));
    EXPECT_EQ(dimension.vertices[1].faces.size(), 4u);
  }
}

TEST(DimensionReferences, MarksVertexWithoutAllFaces) {
  Bytes data;
  AppendObject(data, "RD1", 0.5);
  AppendVertex(data, {Side(31, 1), std::nullopt, Side(31, 3)});
  const auto dimensions = Read(data);
  ASSERT_EQ(dimensions.size(), 1u);
  EXPECT_FALSE(dimensions[0].complete);
  EXPECT_TRUE(dimensions[0].vertices.empty());
}

const Class kSilhouetteEdge{"moSilhEdgeRef_c"},
    kSilhouetteVertex{"moSilhVertexRef_c"};

TEST(DimensionReferences, ReadsSilhouettesWithoutTheirInnerEdges) {
  for (const int version : {13000, 18000}) {
    Bytes data;
    AppendObject(data, "RD1", 0.5);
    AppendSilhouette(data, kSilhouetteEdge,
                     {Side(31, 1), Side(31, 2), Side(31, 3)}, version);
    AppendSilhouette(data, {"", 650}, {Side(31, 4), Side(31, 5), std::nullopt},
                     version);
    AppendEdge(data, {.faces = {Side(31, 6), Side(31, 7)}}, version);
    const auto dimensions = Read(data, version);
    ASSERT_EQ(dimensions.size(), 1u) << version;
    const auto& dimension = dimensions[0];
    EXPECT_TRUE(dimension.complete) << version;
    EXPECT_TRUE(dimension.vertices.empty());
    ASSERT_EQ(dimension.edges.size(), 1u);
    EXPECT_EQ(dimension.edges[0].faces[0].steps[0].numbers,
              (std::vector<uint32_t>{6}));
    ASSERT_EQ(dimension.silhouettes.size(), 2u);
    const auto& silhouette = dimension.silhouettes[0];
    EXPECT_EQ(silhouette.face.steps[0].numbers, (std::vector<uint32_t>{1}));
    ASSERT_EQ(silhouette.end_faces.size(), 2u);
    EXPECT_EQ(silhouette.end_faces[1].steps[0].numbers,
              (std::vector<uint32_t>{3}));
    EXPECT_EQ(dimension.silhouettes[1].end_faces.size(), 1u);
  }
}

TEST(DimensionReferences, DoesNotGuessWhatASilhouetteIs) {
  const std::vector<std::optional<Step>> faces = {Side(31, 1), Side(31, 2),
                                                  Side(31, 3)};
  // The end of an outline.
  Bytes data;
  AppendObject(data, "RD1", 0.5);
  AppendSilhouette(data, kSilhouetteVertex, faces);
  auto dimensions = Read(data);
  ASSERT_EQ(dimensions.size(), 1u);
  EXPECT_FALSE(dimensions[0].complete);
  EXPECT_TRUE(dimensions[0].silhouettes.empty());
  // Now the class of the second one is not certain.
  AppendObject(data, "RD2", 0.5);
  AppendSilhouette(data, kSilhouetteEdge, faces);
  AppendSilhouette(data, {"", 650}, faces);
  dimensions = Read(data);
  ASSERT_EQ(dimensions.size(), 2u);
  EXPECT_FALSE(dimensions[1].complete);
  EXPECT_EQ(dimensions[1].silhouettes.size(), 1u);
  // An inner edge is missing.
  data.clear();
  AppendObject(data, "RD1", 0.5);
  AppendSilhouette(data, kSilhouetteEdge, faces, 18000, 2);
  dimensions = Read(data);
  ASSERT_EQ(dimensions.size(), 1u);
  EXPECT_FALSE(dimensions[0].complete);
  EXPECT_TRUE(dimensions[0].silhouettes.empty());
}

TEST(DimensionReferences, TellsSilhouettesApartByTheirClassNumbers) {
  const std::vector<std::optional<Step>> faces = {Side(31, 1), Side(31, 2),
                                                  Side(31, 3)};
  const auto count = [&](const std::vector<Class>& classes) {
    Bytes data;
    for (const auto& type : classes) {
      AppendObject(data, "RD1", 0.5);
      AppendSilhouette(data, type, faces);
    }
    std::vector<std::size_t> result;
    for (const auto& dimension : Read(data)) {
      EXPECT_EQ(dimension.complete, dimension.silhouettes.size() == 1);
      result.push_back(dimension.silhouettes.size());
    }
    return result;
  };
  using Counts = std::vector<std::size_t>;
  // The class declared first has the lower number.
  EXPECT_EQ(count({kSilhouetteEdge, kSilhouetteVertex, {"", 650}, {"", 660}}),
            (Counts{1, 0, 1, 0}));
  EXPECT_EQ(count({kSilhouetteVertex, kSilhouetteEdge, {"", 650}, {"", 660}}),
            (Counts{0, 1, 0, 1}));
  // The number was already used before the other class.
  EXPECT_EQ(count({kSilhouetteEdge, {"", 650}, kSilhouetteVertex, {"", 650}}),
            (Counts{1, 1, 0, 1}));
  EXPECT_EQ(count({kSilhouetteEdge, kSilhouetteVertex, {"", 750}}),
            (Counts{1, 0, 0}));
}

TEST(DimensionReferences, ReportsUnknownKindsOfReferences) {
  Bytes data;
  AppendObject(data, "RD1", 1);
  AppendFaces(data, 6, 2, 4, {Side(31, 1), Side(31, 2)}, 18000);
  AppendZeros(data, 100);
  auto dimensions = Read(data);
  ASSERT_EQ(dimensions.size(), 1u);
  EXPECT_FALSE(dimensions[0].complete);
  EXPECT_TRUE(dimensions[0].edges.empty());

  data.clear();
  AppendObject(data, "RD1", 1);
  AppendEdge(data, {.faces = {Side(31, 1), Side(31, 2)}});
  AppendFaces(data, 1, 0, 5, {Side(31, 1), Side(31, 2)}, 18000);
  AppendZeros(data, 100);
  dimensions = Read(data);
  ASSERT_EQ(dimensions.size(), 1u);
  EXPECT_FALSE(dimensions[0].complete);
  EXPECT_EQ(dimensions[0].edges.size(), 1u);
}

TEST(DimensionReferences, IgnoresOtherObjects) {
  const Edge edge{.faces = {Side(31, 1), Side(31, 2)}};
  // Edges of the next object do not belong to the dimension before it.
  Bytes data;
  AppendObject(data, "RD1", 1);
  AppendAll(data, Dimension("Note1", 1, {edge}));
  EXPECT_TRUE(Read(data).empty());
  // A dimension of a feature is none of the drawing.
  EXPECT_TRUE(Read(Dimension("D4", 0, {edge})).empty());
  // References that are far away do not belong to it either.
  data.clear();
  AppendObject(data, "RD1", 1);
  AppendZeros(data, 5000);
  AppendEdge(data, edge, 18000);
  EXPECT_TRUE(Read(data).empty());
  EXPECT_TRUE(Read({}).empty());
}

TEST(DimensionReferences, SurvivesDamagedData) {
  Step first = Side(31, 1);
  first.in_place = InPlace{"block", "Default"};
  auto data = Dimension(
      "RD1", 1, {{.faces = {first, Side(31, 2)}}, {.faces = {first, first}}});
  AppendObject(data, "RD2", 1);
  AppendVertex(data, {first, Side(31, 2), Side(31, 3)});
  AppendSilhouette(data, kSilhouetteEdge, {first, Side(31, 2), Side(31, 3)});
  for (std::size_t size = 0; size < data.size(); ++size)
    Read(Bytes(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(size)));
  for (std::size_t i = 0; i < data.size(); ++i) {
    auto damaged = data;
    damaged[i] = 0xff;
    Read(damaged);
  }
}

TEST(DimensionReferences, RejectsOldVersions) {
  EXPECT_FALSE(ParseDimensionReferences({}, 9000).ok());
  EXPECT_FALSE(ReadDimensionReferences({}, {}).ok());
}

TEST(DimensionReferences, ComparesFaces) {
  FaceIdentity face;
  EXPECT_FALSE(IsSameFace(face, std::vector<uint32_t>{}));
  face.steps = {{"", 50, 100, {3, 0}}, {"", 31, 90, {1}}};
  const std::vector<uint32_t> list{57, 50, 100, 0, 3, 0, 74, 31, 90, 0, 1};
  EXPECT_TRUE(IsSameFace(face, list));
  for (std::size_t i = 0; i < list.size(); ++i) {
    auto other = list;
    ++other[i];
    // The class has another number in the part.
    EXPECT_EQ(IsSameFace(face, other), i == 0 || i == 6) << i;
  }
  auto longer = list;
  longer.push_back(0);
  EXPECT_FALSE(IsSameFace(face, longer));
  EXPECT_FALSE(IsSameFace(face, std::span(list).first(6)));
}
}  // namespace
}  // namespace openswx
