// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_area_fill.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstring>
#include <string_view>

#include "../../libopenswstep/tests/fixtures.h"

namespace openswx::internal {
namespace {

template <typename T>
void Append(std::vector<uint8_t>& data, T value) {
  const std::size_t offset = data.size();
  data.resize(offset + sizeof(value));
  std::memcpy(data.data() + offset, &value, sizeof(value));
}

/// A hatch whose body has only the marker and `content`.
struct Hatch {
  uint32_t type = 1;
  int32_t pattern = -2;
  bool new_class = true;
  bool long_form = true;
  std::size_t content = 16;
};

std::vector<uint8_t> HatchBytes(const Hatch& hatch) {
  constexpr std::string_view kClass = "skHatchData_c";
  constexpr std::array<uint8_t, 16> kMarker = {
      0x23, 0x1D, 0xD5, 0x71, 0xDA, 0x81, 0x48, 0xA2,
      0xA8, 0x58, 0x98, 0xB2, 0x1B, 0x89, 0xEF, 0x99};
  std::vector<uint8_t> data(9);
  Append(data, 0.0);
  Append(data, 1.0);
  Append(data, uint32_t{0});
  Append(data, hatch.type);
  Append(data, hatch.pattern);
  if (hatch.long_form) {
    Append(data, int32_t{-2});
    Append(data, int32_t{-1});
    Append(data, uint32_t{0});
  }
  if (hatch.new_class) {
    Append(data, uint16_t{0xFFFF});
    Append(data, uint16_t{1});
    Append(data, static_cast<uint16_t>(kClass.size()));
    data.insert(data.end(), kClass.begin(), kClass.end());
  } else {
    Append(data, uint16_t{0x87D7});
  }
  const auto size = static_cast<uint32_t>(kMarker.size() + hatch.content);
  Append(data, uint32_t{0});
  Append(data, uint8_t{0});
  Append(data, size + 5);
  Append(data, uint8_t{0});
  Append(data, size);
  data.insert(data.end(), kMarker.begin(), kMarker.end());
  data.resize(data.size() + hatch.content);
  return data;
}

void AppendPlacement(std::vector<uint8_t>& data, double cosine, double sine,
                     double scale, Vec2 translation) {
  for (const double value :
       {cosine, sine, 0.0, -sine, cosine, 0.0, 0.0, 0.0, 1.0})
    Append(data, value);
  // The bytes after the flag are not initialized.
  data.insert(data.end(), {1, 0, 0, 0, 0x28, 0xE9, 0x60, 0x40});
  for (const double value : {translation.x, translation.y, 0.0, scale})
    Append(data, value);
}

TEST(DrawingAreaFillTest, FindsSolidHatches) {
  for (const bool new_class : {true, false}) {
    for (const bool long_form : {true, false}) {
      const auto data = HatchBytes(
          {.pattern = -1, .new_class = new_class, .long_form = long_form});
      const auto bodies = FindSolidHatchBodies(data);
      ASSERT_EQ(bodies.size(), 1);
      EXPECT_EQ(bodies[0].size(), 32);
      EXPECT_EQ(bodies[0].data() + bodies[0].size(), data.data() + data.size());
      // The body is not a valid one.
      EXPECT_TRUE(ReadAreaFills(data).empty());
    }
  }
}

TEST(DrawingAreaFillTest, LeavesOutOtherHatchesAndDamagedData) {
  EXPECT_TRUE(FindSolidHatchBodies({}).empty());
  EXPECT_TRUE(FindSolidHatchBodies(HatchBytes({.type = 0})).empty());
  EXPECT_TRUE(FindSolidHatchBodies(HatchBytes({.pattern = 55})).empty());
  const auto data = HatchBytes({});
  for (std::size_t size = 0; size < data.size(); ++size)
    EXPECT_TRUE(FindSolidHatchBodies(std::span(data).first(size)).empty());
  // A body of another object.
  EXPECT_TRUE(FindSolidHatchBodies(std::span(data).last(32 + 14)).empty());
}

TEST(DrawingAreaFillTest, EvaluatesPlanarFaces) {
  const auto evaluate = [](double z) {
    auto fixture = openswstep::test::Polyhedron(
        {{0, 0, z}, {0.02, 0, z}, {0, 0.01, z}}, {{0, 1, 2}});
    const auto model = openparasolid::ModelBuilder::Build(fixture.report);
    EXPECT_TRUE(model.ok());
    return EvaluateAreaFills(model.value());
  };
  const auto fills = evaluate(0);
  ASSERT_EQ(fills.size(), 1);
  ASSERT_EQ(fills[0].loops.size(), 1);
  ASSERT_EQ(fills[0].loops[0].size(), 3);
  EXPECT_EQ(fills[0].corners.size(), 3);
  EXPECT_TRUE(fills[0].rings.empty());
  double area = 0;
  for (std::size_t index = 0; index < 3; ++index) {
    const Vec2 a = fills[0].loops[0][index];
    const Vec2 b = fills[0].loops[0][(index + 1) % 3];
    area += (a.x * b.y - b.x * a.y) / 2;
  }
  EXPECT_NEAR(std::abs(area), 1e-4, 1e-12);

  EXPECT_TRUE(evaluate(0.001).empty());
}

TEST(DrawingAreaFillTest, ReadsBlockPlacements) {
  std::vector<uint8_t> data(3);
  AppendPlacement(data, 1, 0, 0.5, {0.3, 0.04});
  AppendPlacement(data, 1, 0, 0.5, {0.3, 0.04});
  AppendPlacement(data, 0, 1, 2, {0.1, 0.2});
  AppendPlacement(data, 1, 1, 1, {0.1, 0.2});  // no rotation
  AppendPlacement(data, 1, 0, 0, {0.1, 0.2});  // no scale
  AppendPlacement(data, 1, 0, 1, {NAN, 0.2});

  const auto placements = ReadBlockPlacements(data);

  ASSERT_EQ(placements.size(), 2);
  EXPECT_EQ(placements[0].scale, 0.5);
  EXPECT_EQ(placements[0].translation.x, 0.3);
  EXPECT_EQ(placements[0].translation.y, 0.04);
  EXPECT_EQ(placements[1].sine, 1);
  EXPECT_TRUE(ReadBlockPlacements(std::span(data).first(100)).empty());
}

TEST(DrawingAreaFillTest, PlacesFillsOnlyOnVisibleOutlines) {
  AreaFill triangle;
  triangle.loops = {{{0, 0}, {0.02, 0}, {0, 0.01}}};
  triangle.corners = triangle.loops[0];
  AreaFill disc;
  disc.loops = {{{0.01, 0}, {0, 0.01}, {-0.01, 0}, {0, -0.01}}};
  disc.rings = {{{0, 0}, 0.01}};
  AreaFill unknown = triangle;
  unknown.corners.clear();
  const std::vector fills = {triangle, disc, unknown};
  const std::vector<BlockPlacement> placements = {
      {}, {0, 1, 2, {0.1, 0.1}}, {1, 0, 1, {0.2, 0.1}}};
  // The triangle turned by 90 degrees and twice as large.
  std::vector<Line2D> lines = {{{0.1, 0.1}, {0.1, 0.14}, {}, ""},
                               {{0.1, 0.14}, {0.08, 0.1}, {}, ""}};
  const std::vector<Arc2D> arcs = {
      {{0.21, 0.1}, {0.21, 0.1}, {0.2, 0.1}, 1, {}, ""},
      // An open arc and a circle of another size.
      {{0.01, 0}, {-0.01, 0}, {0, 0}, 1, {}, ""},
      {{0.11, 0.1}, {0.11, 0.1}, {0.1, 0.1}, 1, {}, ""}};

  const auto regions = PlaceAreaFills(fills, placements, lines, arcs);

  ASSERT_EQ(regions.size(), 2);
  ASSERT_EQ(regions[0].loops.size(), 1);
  EXPECT_NEAR(regions[0].loops[0][1].x, 0.1, 1e-12);
  EXPECT_NEAR(regions[0].loops[0][1].y, 0.14, 1e-12);
  EXPECT_NEAR(regions[0].loops[0][2].x, 0.08, 1e-12);
  EXPECT_NEAR(regions[1].loops[0][0].x, 0.21, 1e-12);

  // One corner is not on the sheet.
  lines.pop_back();
  EXPECT_EQ(PlaceAreaFills(fills, placements, lines, arcs).size(), 1);
}

}  // namespace
}  // namespace openswx::internal
