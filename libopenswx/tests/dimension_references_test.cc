// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswx/dimension_references.h"

#include <gtest/gtest.h>

#include <bit>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "modern_file_builder.h"

namespace openswx {
namespace {
using test::AppendAll;
using test::AppendU16;
using test::AppendU32;
using test::Bytes;

constexpr uint32_t kTime = 1700000000;
constexpr uint32_t kSectionTime = 0x37480902;

void AppendZeros(Bytes& out, std::size_t count) {
  out.insert(out.end(), count, uint8_t{0});
}
void AppendF64(Bytes& out, double value) {
  const auto bits = std::bit_cast<uint64_t>(value);
  AppendU32(out, static_cast<uint32_t>(bits));
  AppendU32(out, static_cast<uint32_t>(bits >> 32));
}
void AppendText(Bytes& out, std::string_view text) {
  AppendAll(out, {0xff, 0xfe, 0xff, static_cast<uint8_t>(text.size())});
  for (const char ch : text) AppendU16(out, static_cast<uint8_t>(ch));
}

struct Class {
  std::string declared;  // or else
  uint32_t number = 0;
};
void AppendClass(Bytes& out, const Class& value) {
  if (value.declared.empty()) {
    AppendU16(out, 0x8000 | value.number);
    return;
  }
  AppendU32(out, 0x0001ffff);
  AppendU16(out, value.declared.size());
  out.insert(out.end(), value.declared.begin(), value.declared.end());
}

struct InPlace {
  std::string name;
  std::string configuration;
  uint32_t time = 5;
};
struct Step {
  Class type;
  uint32_t feature = 0;
  std::vector<uint32_t> numbers;
  uint32_t document = 700;  // or else
  std::optional<InPlace> in_place;
  std::vector<Step> inner;
};
struct Edge {
  std::vector<std::optional<Step>> faces;
  uint32_t children = 0;
};

const Class kFeatureClass{"", 501}, kDocumentClass{"", 502},
    kTextClass{"", 503};

void AppendStep(Bytes& out, const Step& step, int version) {
  AppendClass(out, step.type);
  AppendU16(out, 0);
  AppendClass(out, kFeatureClass);
  if (step.in_place) {
    AppendClass(out, kDocumentClass);
    AppendU16(out, 600);  // the path, stored before
    AppendClass(out, kTextClass);
    AppendText(out, step.in_place->name);
    AppendAll(out, {2, 0, 0});
    AppendU32(out, step.in_place->time);
    AppendText(out, "");
    AppendText(out, "");
    AppendZeros(out, 17);
    AppendText(out, step.in_place->configuration);
    AppendZeros(out, version >= 17000 ? 16 : 12);
  } else {
    AppendU16(out, step.document);
  }
  AppendU32(out, step.feature);
  AppendU32(out, kTime + step.feature);
  for (const auto& inner : step.inner) AppendStep(out, inner, version);
  for (const auto number : step.numbers) AppendU32(out, number);
}
void AppendEdge(Bytes& out, const Edge& edge, int version) {
  AppendU32(out, 1);
  AppendU32(out, 0);
  AppendU32(out, 4);
  AppendU32(out, 0);
  AppendU32(out, 77);
  for (int i = 0; i < 2; ++i)
    AppendAll(out, {0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49, 0xb2, 0x54});
  AppendU16(out, 0);
  for (std::size_t i = 0; i < 4; ++i)
    if (i < edge.faces.size() && edge.faces[i])
      AppendStep(out, *edge.faces[i], version);
    else
      AppendU16(out, 0);
  AppendZeros(out, 8);
  if (version >= 14000) {
    AppendU32(out, static_cast<uint32_t>(version));
    AppendU32(out, 0);
  }
  AppendU16(out, 0);
  AppendU32(out, edge.children > 0 ? 23 : 16);
  AppendZeros(out, 48);
  AppendU32(out, 0);
  AppendU32(out, edge.children);
  AppendZeros(out, 60);
}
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
                  {{.faces = {Side(31, 1), end, Side(31, 3), std::nullopt}},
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
      Read(Dimension("D12", 1, {{.faces = {pattern, Side(31, 2)}}}));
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

TEST(DimensionReferences, IgnoresOtherObjects) {
  const Edge edge{.faces = {Side(31, 1), Side(31, 2)}};
  // Edges of the next object do not belong to the dimension before it.
  Bytes data;
  AppendObject(data, "RD1", 1);
  AppendAll(data, Dimension("Note1", 1, {edge}));
  EXPECT_TRUE(Read(data).empty());
  // Neither do those that are far away.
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
  const auto data = Dimension(
      "RD1", 1, {{.faces = {first, Side(31, 2)}}, {.faces = {first, first}}});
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
