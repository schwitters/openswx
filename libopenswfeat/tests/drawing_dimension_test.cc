// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/drawing_dimension.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "drawing_writer.h"
#include "modern_file_builder.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using References = std::vector<openswx::DimensionReferences>;

constexpr uint32_t kDistance = 1;
constexpr const char* kLine = "sgLineHandle";
constexpr const char* kArc = "sgArcHandle";
constexpr const char* kPoint = "sgPointHandle";

References Read(const DrawingWriter& in, int version = kDrawingVersion) {
  auto result = ParseSketchDimensionReferences(in.out, version);
  EXPECT_TRUE(result.ok()) << (result.ok() ? "" : result.error());
  return result.ok() ? std::move(result).value() : References{};
}

// The features of both faces, or zero if there is none.
std::vector<uint32_t> FeaturesOf(const openswx::EdgeReference& edge) {
  std::vector<uint32_t> result;
  for (const auto& face : edge.faces)
    result.push_back(face.steps.empty() ? 0 : face.steps.front().feature);
  return result;
}

TEST(DrawingDimensionTest, ReadsEndsOfDimensions) {
  DrawingWriter in;
  in.Lines(41);
  in.Dimension(3, "D1", 0.5, {kDistance, {{kLine, 0}, {kLine, 1}}});
  in.Dimension(0, "D2", 0.25, {kDistance, {{kLine, 1}, {kLine, 2}}});
  in.Dimension(0, "D3", 1, {kDistance, {{kPoint, 0}, {kPoint, 1}}});
  const auto dimensions = Read(in);
  ASSERT_EQ(dimensions.size(), 3);

  const auto& first = dimensions[0];
  EXPECT_EQ(first.name, "D1");
  EXPECT_EQ(first.value, 0.5);
  EXPECT_TRUE(first.complete);
  EXPECT_EQ(first.drawn_ends, 1);
  ASSERT_EQ(first.edges.size(), 1);
  EXPECT_EQ(FeaturesOf(first.edges[0]), (std::vector<uint32_t>{41, 41}));
  EXPECT_TRUE(first.sketch_geometry.empty());
  // The text with the name.
  Bytes name;
  AppendText(name, "D1");
  ASSERT_LT(first.source_offset + name.size(), in.out.size());
  EXPECT_TRUE(std::equal(
      name.begin(), name.end(),
      in.out.begin() + static_cast<std::ptrdiff_t>(first.source_offset)));

  const auto& second = dimensions[1];
  EXPECT_TRUE(second.complete);
  EXPECT_EQ(second.drawn_ends, 0);
  EXPECT_EQ(second.edges.size(), 1);
  EXPECT_EQ(second.sketch_geometry, std::vector<std::string>{"Line4@Sketch2"});
  EXPECT_EQ(second.sketch, first.sketch);

  EXPECT_TRUE(dimensions[2].complete);
  EXPECT_EQ(dimensions[2].drawn_ends, 2);
  EXPECT_TRUE(dimensions[2].edges.empty());
}

TEST(DrawingDimensionTest, ReadsSketchesWithoutName) {
  DrawingWriter in;
  for (const uint32_t feature : {41, 42}) {
    in.Lines(feature);
    in.Dimension(1, "D1", 0.5, {kDistance, {{kLine, 0}, {kLine, 1}}});
  }
  const auto dimensions = Read(in);
  ASSERT_EQ(dimensions.size(), 2);
  EXPECT_LT(dimensions[0].sketch, dimensions[1].sketch);
  ASSERT_EQ(dimensions[1].edges.size(), 1);
  EXPECT_EQ(FeaturesOf(dimensions[1].edges[0]),
            (std::vector<uint32_t>{42, 42}));
}

TEST(DrawingDimensionTest, ReadsSketchWithModelInside) {
  DrawingWriter in;
  in.Count(2);
  in.Point(0, 0);
  in.Point(1, 0);
  in.Count(2);
  in.Line(
      0, 1,
      {.is_external = true, .external_name = "Edge", .append_object = [&in] {
         in.Feature("moReferenceInternal_c", 31, "Part");
         in.Edge(41);
       }});
  in.Line(0, 1);
  in.Dimension(1, "D1", 0.5, {kDistance, {{kLine, 0}, {kLine, 1}}});
  const auto dimensions = Read(in);
  ASSERT_EQ(dimensions.size(), 1);
  EXPECT_TRUE(dimensions[0].complete);
  EXPECT_EQ(dimensions[0].edges.size(), 1);
  EXPECT_EQ(dimensions[0].drawn_ends, 1);
}

// Without own curves, only the copies tell what the lists have.
TEST(DrawingDimensionTest, TellsListsOfCopiesApart) {
  DrawingWriter in;
  in.Count(2);
  in.Point(0, 0);
  in.Point(1, 0);
  in.Count(1);
  in.Line(0, 1, in.EdgeHead(41));
  in.Count(1);
  in.Arc({.start = 1, .end = 1, .center = 0}, in.EdgeHead(42));
  in.Dimension(1, "D1", 0.5, {kDistance, {{kArc, 0}, {kLine, 0}}});
  const auto dimensions = Read(in);
  ASSERT_EQ(dimensions.size(), 1);
  EXPECT_TRUE(dimensions[0].complete);
  ASSERT_EQ(dimensions[0].edges.size(), 2);
  EXPECT_EQ(FeaturesOf(dimensions[0].edges[0]),
            (std::vector<uint32_t>{42, 42}));
  EXPECT_EQ(FeaturesOf(dimensions[0].edges[1]),
            (std::vector<uint32_t>{41, 41}));
}

TEST(DrawingDimensionTest, ReportsEndsThatItCannotRead) {
  DrawingWriter in;
  in.Count(2);
  in.Point(0, 0);
  in.Point(1, 0);
  in.Count(2);
  in.Line(0, 1);
  in.Line(0, 1, {.is_external = true, .external_name = "Detail"});
  in.Dimension(1, "D1", 0.5, {kDistance, {{kLine, 0}, {kLine, 1}}});
  in.Dimension(0, "D2", 0.5, {kDistance, {{kLine, 0}, {kLine, 9}}});
  const auto dimensions = Read(in);
  ASSERT_EQ(dimensions.size(), 2);
  for (const auto& dimension : dimensions) {
    EXPECT_FALSE(dimension.complete) << dimension.name;
    EXPECT_EQ(dimension.drawn_ends, 1) << dimension.name;
    EXPECT_TRUE(dimension.sketch_geometry.empty());
  }
}

TEST(DrawingDimensionTest, LeavesOutSketchesThatItCannotRead) {
  DrawingWriter in;
  in.Count(200);
  in.Point(0, 0);
  in.Dimension(1, "D1", 0.5, {kDistance, {{kPoint, 0}, {kPoint, 0}}});
  EXPECT_TRUE(Read(in).empty());
}

TEST(DrawingDimensionTest, ReadsDataWithoutObjects) {
  for (const Bytes& data : {Bytes{}, Bytes(300)}) {
    const auto result = ParseSketchDimensionReferences(data, kDrawingVersion);
    ASSERT_TRUE(result.ok()) << result.error();
    EXPECT_TRUE(result.value().empty());
  }
}

TEST(DrawingDimensionTest, SurvivesTruncatedData) {
  DrawingWriter in;
  in.Lines(41);
  in.Dimension(3, "D1", 0.5, {kDistance, {{kLine, 0}, {kLine, 1}}});
  for (std::size_t size = 0; size < in.out.size(); ++size)
    EXPECT_TRUE(ParseSketchDimensionReferences(std::span(in.out).first(size),
                                               kDrawingVersion)
                    .ok());
}

TEST(DrawingDimensionTest, FailsForOldVersions) {
  constexpr int kOldVersion = 9999;
  EXPECT_FALSE(
      ParseSketchDimensionReferences(DrawingWriter().out, kOldVersion).ok());
}

TEST(DrawingDimensionTest, NeedsDefinition) {
  DrawingWriter in;
  in.Lines(41);
  in.Dimension(3, "D1", 0.5, {kDistance, {{kLine, 0}, {kLine, 1}}});
  openswx::Document document;
  document.version = kDrawingVersion;
  const auto read = [&](const char* stream) {
    const auto inspection = openswx::InspectContainer(
        openswx::test::MakeModernFile({{stream, in.out}}));
    EXPECT_TRUE(inspection.ok());
    return ReadSketchDimensionReferences(inspection.value(), document);
  };
  const auto found = read("Contents/Definition");
  ASSERT_TRUE(found.ok()) << found.error();
  EXPECT_EQ(found.value().size(), 1);
  EXPECT_FALSE(read("Contents/Other").ok());
}

}  // namespace
}  // namespace openswfeat
