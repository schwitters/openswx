// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_section_edges.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "../../libopenswstep/tests/fixtures.h"

namespace openswx::internal {
namespace {

void AppendU32(std::vector<uint8_t>& data, std::size_t value) {
  for (int shift = 0; shift < 32; shift += 8)
    data.push_back(static_cast<uint8_t>(value >> shift));
}

/// A stream whose bodies have only the marker and `content` more bytes.
std::vector<uint8_t> Stream(std::size_t count, std::size_t bodies,
                            std::size_t content = 16) {
  constexpr std::array<uint8_t, 16> kMarker = {
      0x23, 0x1D, 0xD5, 0x71, 0xDA, 0x81, 0x48, 0xA2,
      0xA8, 0x58, 0x98, 0xB2, 0x1B, 0x89, 0xEF, 0x99};
  std::vector<uint8_t> data;
  AppendU32(data, 1);
  AppendU32(data, count);
  for (std::size_t body = 0; body < bodies; ++body) {
    data.push_back(1);
    AppendU32(data, kMarker.size() + content + 5);
    data.push_back(0);
    AppendU32(data, kMarker.size() + content);
    data.insert(data.end(), kMarker.begin(), kMarker.end());
    data.resize(data.size() + content);
  }
  return data;
}

std::optional<std::vector<SectionEdge>> Evaluate(
    const openswstep::test::ModelFixture& fixture) {
  const auto model = openparasolid::ModelBuilder::Build(fixture.report);
  EXPECT_TRUE(model.ok());
  if (!model.ok()) return std::nullopt;
  return EvaluateSectionEdges(model.value());
}

std::size_t CountTangent(const std::vector<SectionEdge>& edges) {
  return static_cast<std::size_t>(
      std::count_if(edges.begin(), edges.end(),
                    [](const SectionEdge& edge) { return edge.tangent; }));
}

TEST(DrawingSectionEdgesTest, RecognizesHatches) {
  const std::vector<Line3D> hatch = {{{0, 1, 0}, {1, 1, 1}},
                                     {{3, 1, 1}, {2, 1, 0}}};
  EXPECT_TRUE(IsHatchOnly(hatch, {0, 1, 0}));
  EXPECT_FALSE(IsHatchOnly(hatch, {0, 0, 1}));
  EXPECT_FALSE(IsHatchOnly(std::span(hatch).first(1), {0, 1, 0}));
  EXPECT_FALSE(IsHatchOnly({}, {0, 1, 0}));
  auto turned = hatch;
  turned.push_back({{0, 1, 0}, {1, 1, 0}});
  EXPECT_FALSE(IsHatchOnly(turned, {0, 1, 0}));
  auto deeper = hatch;
  deeper.push_back({{0, 2, 0}, {1, 2, 1}});
  EXPECT_FALSE(IsHatchOnly(deeper, {0, 1, 0}));
}

TEST(DrawingSectionEdgesTest, EvaluatesEveryEdgeOnce) {
  const auto tetrahedron = Evaluate(openswstep::test::Tetrahedron());
  ASSERT_TRUE(tetrahedron);
  EXPECT_EQ(tetrahedron->size(), 6);
  EXPECT_EQ(CountTangent(*tetrahedron), 0);
  for (const SectionEdge& edge : *tetrahedron) EXPECT_EQ(edge.points.size(), 2);
}

TEST(DrawingSectionEdgesTest, MarksTangentEdges) {
  // A square of two triangles.
  const auto edges = Evaluate(openswstep::test::Polyhedron(
      {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, {{0, 1, 2}, {0, 2, 3}}));
  ASSERT_TRUE(edges);
  EXPECT_EQ(edges->size(), 5);
  ASSERT_EQ(CountTangent(*edges), 1);
  const auto diagonal =
      std::find_if(edges->begin(), edges->end(),
                   [](const SectionEdge& edge) { return edge.tangent; });
  const Vec3 start = diagonal->points.front();
  const Vec3 end = diagonal->points.back();
  EXPECT_NEAR(std::hypot(end.x - start.x, end.y - start.y), std::sqrt(2.0),
              1e-12);
}

TEST(DrawingSectionEdgesTest, EvaluatesCurves) {
  const auto edges = Evaluate(openswstep::test::Cylinder());
  ASSERT_TRUE(edges);
  EXPECT_EQ(CountTangent(*edges), 0);
  std::size_t circles = 0;
  for (const SectionEdge& edge : *edges) {
    if (edge.points.size() == 2) continue;
    ++circles;
    for (const Vec3 point : edge.points)
      EXPECT_NEAR(std::hypot(point.x, point.y), 3, 1e-9);
    EXPECT_NEAR(edge.points.front().x, edge.points.back().x, 1e-9);
    EXPECT_NEAR(edge.points.front().y, edge.points.back().y, 1e-9);
  }
  EXPECT_EQ(circles, 2);
}

TEST(DrawingSectionEdgesTest, FindsBodiesOnlyInCompleteStreams) {
  for (const std::size_t count : {std::size_t{1}, std::size_t{3}}) {
    const auto data = Stream(count, count);
    const auto bodies = FindSectionBodies(data);
    ASSERT_TRUE(bodies);
    ASSERT_EQ(bodies->size(), count);
    EXPECT_EQ(bodies->back().size(), 32);
    // The bodies are not valid ones.
    EXPECT_FALSE(ReadSectionEdges(data));
    for (std::size_t size = 0; size < data.size(); ++size)
      EXPECT_FALSE(FindSectionBodies(std::span(data).first(size)));
  }
  EXPECT_FALSE(FindSectionBodies(Stream(0, 0)));
  EXPECT_FALSE(FindSectionBodies(Stream(2, 1)));
  EXPECT_FALSE(FindSectionBodies(Stream(1, 2)));
  auto damaged = Stream(1, 1);
  ++damaged[9];
  EXPECT_FALSE(FindSectionBodies(damaged));
}

TEST(DrawingSectionEdgesTest, MatchesHatchByItsEnds) {
  const std::vector<SectionEdge> edges = {
      {{{0, 0, 0}, {0.01, 0, 0}, {0.01, 0.01, 0}}, false},
      {{{0.01, 0.01, 0}, {0, 0.01, 0}, {0, 0, 0}}, false}};
  std::vector<Line3D> hatch = {{{0, 0.004, 0}, {0.006, 0.01, 0}},
                               {{0.004, 0, 0}, {0.01, 0.006, 0}}};
  EXPECT_TRUE(BoundsHatch(edges, hatch));
  EXPECT_FALSE(BoundsHatch({}, hatch));
  EXPECT_FALSE(BoundsHatch(edges, {}));
  hatch.push_back({{0, 0, 0}, {0.009, 0.009, 0}});
  EXPECT_FALSE(BoundsHatch(edges, hatch));
}

}  // namespace
}  // namespace openswx::internal
