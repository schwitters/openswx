// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_detail_outline.h"

#include <gtest/gtest.h>

#include <bit>
#include <initializer_list>
#include <string_view>

namespace openswx::internal {
namespace {

using Bytes = std::vector<uint8_t>;

void Append(Bytes& data, std::initializer_list<int> bytes) {
  for (const int byte : bytes) data.push_back(static_cast<uint8_t>(byte));
}

void AppendNumbers(Bytes& data, std::initializer_list<double> values) {
  for (const double value : values) {
    const auto bits = std::bit_cast<uint64_t>(value);
    for (unsigned shift = 0; shift < 64u; shift += 8u)
      data.push_back(static_cast<uint8_t>(bits >> shift));
  }
}

void AppendClass(Bytes& data, std::string_view name) {
  Append(data, {0xFF, 0xFF, 1, 0, static_cast<int>(name.size()), 0});
  data.insert(data.end(), name.begin(), name.end());
}

/// An outline of `entities` lines or arcs. The first one of a file contains the
/// names of the classes.
void AppendOutline(Bytes& data, bool first, int entities, Vec2 center,
                   Vec2 border) {
  if (first)
    AppendClass(data, "moDetailCircle_c");
  else
    Append(data, {0x22, 0xA9});
  Append(data, {0x12, 0x82, 0xFF, 0xFE, 0xFF, 1, 'D', 0});
  data.resize(data.size() + 280u, 0u);
  Append(data, {entities, 0});
  for (int entity = 0; entity < entities; ++entity) {
    if (first && entity == 0)
      AppendClass(data, "sgLineHandle");
    else
      Append(data, {0x73, 0x82});
    Append(data, {entity, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0});
  }
  AppendNumbers(data, {center.x, center.y, 0, border.x, border.y, 0});
}

/// A view in the scale 1:10 whose center is at (0.5, 0.25) on the sheet.
DrawingViewPlacement Placement(Rect2 clip_bounds) {
  DrawingViewPlacement placement;
  placement.scale = 0.1;
  placement.center = {0.5, 0.25};
  placement.clip_bounds = clip_bounds;
  return placement;
}

TEST(DrawingDetailOutlineTest, ReadsCircleAndRectangles) {
  Bytes data;
  AppendOutline(data, true, 1, {1, 2}, {1.5, 2});
  // Opposite corners of a rectangle of 0.5 x 0.25.
  AppendNumbers(data, {2.75, 3.125, 3.25, 2.875});
  AppendOutline(data, false, 4, {3, 3}, {3.25, 3});
  // The border point can be above the center as well.
  AppendNumbers(data, {4.875, 5.5, 5.125, 4.5});
  AppendOutline(data, false, 4, {5, 5}, {5, 5.5});
  const auto outlines = ReadDetailOutlines(data);
  ASSERT_EQ(outlines.size(), 3u);
  EXPECT_TRUE(outlines[0].round);
  EXPECT_EQ(outlines[0].half_width, 0.5);
  EXPECT_EQ(outlines[0].center.x, 1.0);
  EXPECT_EQ(outlines[0].center.y, 2.0);
  EXPECT_FALSE(outlines[1].round);
  EXPECT_EQ(outlines[1].half_width, 0.25);
  EXPECT_EQ(outlines[1].half_height, 0.125);
  EXPECT_FALSE(outlines[2].round);
  EXPECT_EQ(outlines[2].half_width, 0.125);
  EXPECT_EQ(outlines[2].half_height, 0.5);
}

TEST(DrawingDetailOutlineTest, LeavesOutUnknownShapes) {
  Bytes data;
  // The sketch has no corners, only one, or two different pairs of them.
  AppendOutline(data, true, 4, {3, 3}, {3.25, 3});
  AppendNumbers(data, {7.25, 7.125});
  AppendOutline(data, false, 4, {7, 7}, {7.25, 7});
  AppendNumbers(data, {8.75, 9.125, 9.25, 8.875, 8.75, 9.5, 9.25, 8.5});
  AppendOutline(data, false, 4, {9, 9}, {9.25, 9});
  // Neither a circle nor a rectangle, and a circle without a radius.
  AppendOutline(data, false, 3, {1, 2}, {1.5, 2});
  AppendOutline(data, false, 1, {1, 2}, {1, 2});
  EXPECT_TRUE(ReadDetailOutlines(data).empty());
  EXPECT_TRUE(ReadDetailOutlines({}).empty());
}

TEST(DrawingDetailOutlineTest, AcceptsCutOffData) {
  Bytes data;
  AppendOutline(data, true, 1, {1, 2}, {1.5, 2});
  ASSERT_EQ(ReadDetailOutlines(data).size(), 1u);
  for (std::size_t size = 0; size < data.size(); ++size) {
    const Bytes part(data.begin(),
                     data.begin() + static_cast<std::ptrdiff_t>(size));
    EXPECT_TRUE(ReadDetailOutlines(part).empty()) << size;
  }
}

TEST(DrawingDetailOutlineTest, ClipsViewToItsOutline) {
  const std::vector<DetailOutline> outlines = {{true, {1, 0}, 0.5, 0.5},
                                               {false, {-1, 0}, 0.25, 0.125}};
  auto view = Placement({{0.54, 0.19}, {0.66, 0.31}});
  ClipToOutline(outlines, view);
  EXPECT_TRUE(view.round_clip);
  EXPECT_NEAR(view.clip_bounds.min.x, 0.55, 1e-12);
  EXPECT_NEAR(view.clip_bounds.max.y, 0.30, 1e-12);

  view = Placement({{0.37, 0.235}, {0.43, 0.265}});
  ClipToOutline(outlines, view);
  EXPECT_FALSE(view.round_clip);
  EXPECT_NEAR(view.clip_bounds.max.x, 0.425, 1e-12);
  EXPECT_NEAR(view.clip_bounds.max.y, 0.2625, 1e-12);

  // The model ends within the margin at the top.
  view = Placement({{0.54, 0.19}, {0.66, 0.305}});
  ClipToOutline(outlines, view);
  EXPECT_TRUE(view.round_clip);
  EXPECT_NEAR(view.clip_bounds.min.y, 0.20, 1e-12);
  EXPECT_NEAR(view.clip_bounds.max.y, 0.30, 1e-12);
}

TEST(DrawingDetailOutlineTest, KeepsViewWithoutOutlineOfItsOwn) {
  const std::vector<DetailOutline> outlines = {{true, {1, 0}, 0.5, 0.5}};
  // It contains the circle of a detail.
  auto view = Placement({{0.4, 0.1}, {0.7, 0.4}});
  ClipToOutline(outlines, view);
  EXPECT_FALSE(view.round_clip);
  EXPECT_EQ(view.clip_bounds.max.x, 0.7);
  // It has the size of one that is elsewhere.
  view = Placement({{0.14, 0.19}, {0.26, 0.31}});
  ClipToOutline(outlines, view);
  EXPECT_FALSE(view.round_clip);
  EXPECT_EQ(view.clip_bounds.max.x, 0.26);
}

TEST(DrawingDetailOutlineTest, DoesNotGuessBetweenCircleAndSquare) {
  const std::vector<DetailOutline> outlines = {{true, {1, 0}, 0.5, 0.5},
                                               {false, {1, 0}, 0.5, 0.5}};
  auto view = Placement({{0.54, 0.19}, {0.66, 0.31}});
  ClipToOutline(outlines, view);
  EXPECT_FALSE(view.round_clip);
  EXPECT_EQ(view.clip_bounds.max.x, 0.66);
}

}  // namespace
}  // namespace openswx::internal
