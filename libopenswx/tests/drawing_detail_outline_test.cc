// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_detail_outline.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <initializer_list>
#include <string_view>
#include <variant>
#include <vector>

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
/// names of the classes. Up to version 4400, no zero follows an entity.
void AppendOutline(Bytes& data, bool first, int entities, Vec2 center,
                   Vec2 border, bool old = false) {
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
    Append(data, {entity, 0, 0xFF, 0xFF, 0xFF, 0xFF});
    if (!old) Append(data, {0, 0, 0, 0});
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
  // The center of the circle, with a rounding error.
  AppendNumbers(data, {1.000000001, 2});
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

TEST(DrawingDetailOutlineTest, ReadsOldCircleAndRectangle) {
  Bytes data;
  AppendNumbers(data, {1, 2});
  AppendOutline(data, true, 1, {1, 2}, {1.5, 2}, true);
  AppendNumbers(data, {2.75, 3.125, 3.25, 2.875});
  AppendOutline(data, false, 4, {3, 3}, {3.25, 3}, true);
  const auto outlines = ReadDetailOutlines(data);
  ASSERT_EQ(outlines.size(), 2u);
  EXPECT_TRUE(outlines[0].round);
  EXPECT_EQ(outlines[0].half_width, 0.5);
  EXPECT_FALSE(outlines[1].round);
  EXPECT_EQ(outlines[1].half_height, 0.125);
}

TEST(DrawingDetailOutlineTest, ReadsWhetherTheOutlineIsWhole) {
  const auto read = [](int style, int whole) {
    Bytes data;
    AppendNumbers(data, {1, 2});
    AppendOutline(data, true, 1, {1, 2}, {1.5, 2});
    Append(data, {1, 0, 0, 0, style, 0, 0, 0, whole, 0, 0, 0});
    const auto outlines = ReadDetailOutlines(data);
    return outlines.size() == 1u && outlines[0].whole;
  };
  EXPECT_TRUE(read(4, 1));
  EXPECT_FALSE(read(0, 0));
  EXPECT_FALSE(read(4, 2));
  EXPECT_FALSE(read(7, 1));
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
  AppendNumbers(data, {1, 2});
  AppendOutline(data, false, 1, {1, 2}, {1, 2});
  // A spline: the sketch does not contain its center.
  AppendOutline(data, false, 1, {5, 6}, {5.5, 6});
  EXPECT_TRUE(ReadDetailOutlines(data).empty());
  EXPECT_TRUE(ReadDetailOutlines({}).empty());
}

TEST(DrawingDetailOutlineTest, ReadsWhetherTheOutlineIsHidden) {
  // The intensity of the jagged outline and the option. Older versions have
  // other data there.
  const auto read = [](double intensity, int no_outline) {
    Bytes data;
    AppendNumbers(data, {1, 2});
    AppendOutline(data, true, 1, {1, 2}, {1.5, 2});
    data.resize(data.size() + 41u, 0u);
    AppendNumbers(data, {intensity});
    Append(data, {no_outline, 0, 0, 0});
    const auto outlines = ReadDetailOutlines(data);
    return outlines.size() == 1u && outlines[0].hidden;
  };
  EXPECT_TRUE(read(0.5, 1));
  EXPECT_FALSE(read(0.5, 0));
  EXPECT_FALSE(read(0.0, 1));
  EXPECT_FALSE(read(7.0, 1));
}

TEST(DrawingDetailOutlineTest, AcceptsCutOffData) {
  Bytes data;
  AppendNumbers(data, {1, 2});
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

TEST(DrawingDetailOutlineTest, AcceptsLargerMarginOnOppositeSides) {
  const std::vector<DetailOutline> outlines = {{true, {1, 0}, 0.5, 0.5}};
  // 1.4 times as high as the circle, while the model ends on the left.
  auto view = Placement({{0.57, 0.18}, {0.65, 0.32}});
  EXPECT_TRUE(ClipToOutline(outlines, view));
  EXPECT_NEAR(view.clip_bounds.min.y, 0.20, 1e-12);
  // The margins differ, or are too large.
  view = Placement({{0.57, 0.18}, {0.65, 0.315}});
  EXPECT_FALSE(ClipToOutline(outlines, view));
  view = Placement({{0.57, 0.17}, {0.65, 0.33}});
  EXPECT_FALSE(ClipToOutline(outlines, view));
}

TEST(DrawingDetailOutlineTest, ClipsCroppedViewToTheOutlineItContains) {
  Bytes data;
  AppendNumbers(data, {1, 2});
  AppendOutline(data, true, 1, {1, 2}, {1.5, 2});
  Append(data, {2, 0, 0, 0});
  AppendOutline(data, false, 1, {1, 2}, {1.5, 2});
  Append(data, {1, 0, 0, 0});
  auto outlines = ReadDetailOutlines(data);
  ASSERT_EQ(outlines.size(), 2u);
  EXPECT_TRUE(outlines[0].cropped);
  EXPECT_FALSE(outlines[1].cropped);
  EXPECT_LT(outlines[0].offset, outlines[1].offset);

  // Three views with the same rectangle. The second one contains the outline.
  std::vector<DrawingViewPlacement> views(3,
                                          Placement({{0.5, 0.3}, {0.7, 0.6}}));
  views[0].name_offset = 10;
  views[1].name_offset = 100;
  views[2].name_offset = 1000;
  outlines[0].offset = 500;
  auto found = ClipCroppedViews(outlines, views);
  ASSERT_EQ(found.size(), 3u);
  EXPECT_FALSE(found[0]);
  EXPECT_TRUE(found[1]);
  EXPECT_FALSE(found[2]);
  EXPECT_TRUE(views[1].round_clip);
  EXPECT_NEAR(views[1].clip_bounds.min.x, 0.55, 1e-12);
  EXPECT_NEAR(views[1].clip_bounds.max.y, 0.50, 1e-12);
  EXPECT_EQ(views[2].clip_bounds.max.y, 0.6);

  // The outline is not within the rectangle.
  views[1] = Placement({{0.5, 0.3}, {0.58, 0.6}});
  views[1].name_offset = 100;
  EXPECT_FALSE(ClipCroppedViews(outlines, views)[1]);
  // Two outlines contradict each other.
  views[1] = Placement({{0.5, 0.3}, {0.7, 0.6}});
  views[1].name_offset = 100;
  outlines[1] = outlines[0];
  EXPECT_FALSE(ClipCroppedViews(outlines, views)[1]);
}

TEST(DrawingDetailOutlineTest, CropsToFreeOutlineAroundTheWholeView) {
  DetailOutline outline;
  outline.center = {1, 2};
  outline.half_width = outline.half_height = 0.5;
  outline.cropped = true;
  outline.offset = 500;
  outline.corners = {{-0.5, 0}, {0, -0.5}, {0.5, 0}, {0, 0.5}};
  // A small part of what is within 0.05 around (0.6, 0.45) on the sheet.
  std::vector<DrawingViewPlacement> views = {
      Placement({{0.59, 0.43}, {0.60, 0.47}})};
  views[0].name_offset = 100;
  EXPECT_TRUE(ClipCroppedViews(std::span(&outline, 1u), views)[0]);
  EXPECT_NEAR(views[0].clip_bounds.min.x, 0.55, 1e-12);
  EXPECT_NEAR(views[0].clip_bounds.max.y, 0.50, 1e-12);
  // A rectangle would be much larger than the view.
  outline.corners.clear();
  views[0].clip_bounds = {{0.59, 0.43}, {0.60, 0.47}};
  EXPECT_FALSE(ClipCroppedViews(std::span(&outline, 1u), views)[0]);
}

TEST(DrawingDetailOutlineTest, CropsToTheOnlyOutlineAroundTheHatch) {
  DetailOutline outline;
  outline.round = true;
  outline.center = {1, 2};
  outline.half_width = outline.half_height = 0.5;
  outline.cropped = true;
  outline.offset = 500;
  std::vector<DetailOutline> outlines = {outline};
  // The rectangle of the view does not contain the outline, which is a circle
  // around (0.6, 0.45) with a radius of 0.05 on the sheet.
  std::vector<DrawingViewPlacement> views(2,
                                          Placement({{0.5, 0.3}, {0.58, 0.6}}));
  views[0].name = "View1";
  views[0].name_offset = 100;
  views[1].name = "View2";
  views[1].name_offset = 1000;
  const auto clip = [&](const std::vector<Vec2>& hatch, std::size_t view = 0u) {
    DrawingViewPlacement cropped = views[view];
    const auto found =
        ClipToOutlineAroundHatch(outlines, views, hatch, cropped);
    EXPECT_NEAR(cropped.clip_bounds.max.x, found ? 0.65 : 0.58, 1e-12);
    return found.has_value();
  };
  const std::vector<Vec2> within = {{0.56, 0.44}, {0.64, 0.46}};
  EXPECT_TRUE(clip(within));
  EXPECT_FALSE(clip({}));
  EXPECT_FALSE(clip({{0.56, 0.44}, {0.66, 0.46}}));
  // The other view does not contain the outline.
  EXPECT_FALSE(clip(within, 1u));
  outlines[0].in_broken_view = true;
  EXPECT_FALSE(clip(within));
  outlines[0] = outline;
  outlines[0].cropped = false;
  EXPECT_FALSE(clip(within));
  outlines = {outline, outline};
  EXPECT_FALSE(clip(within));
}

TEST(DrawingDetailOutlineTest, CropsRectangleBeyondTheModel) {
  DetailOutline outline{false, {1, 0}, 0.5, 0.5};
  outline.cropped = true;
  outline.offset = 500;
  // The model ends within the rectangle on the left and at the bottom.
  std::vector<DrawingViewPlacement> views = {
      Placement({{0.58, 0.22}, {0.7, 0.4}})};
  views[0].name_offset = 100;
  EXPECT_TRUE(ClipCroppedViews(std::span(&outline, 1u), views)[0]);
  EXPECT_NEAR(views[0].clip_bounds.min.x, 0.58, 1e-12);
  EXPECT_NEAR(views[0].clip_bounds.min.y, 0.22, 1e-12);
  EXPECT_NEAR(views[0].clip_bounds.max.x, 0.65, 1e-12);
  EXPECT_NEAR(views[0].clip_bounds.max.y, 0.30, 1e-12);
  // The rectangle is somewhere else.
  views[0].clip_bounds = {{0.7, 0.22}, {0.8, 0.4}};
  EXPECT_FALSE(ClipCroppedViews(std::span(&outline, 1u), views)[0]);
}

TEST(DrawingDetailOutlineTest, CropsToRectangleAroundEstimatedSize) {
  DetailOutline outline{false, {1, 0}, 0.5, 0.5};
  outline.cropped = true;
  outline.offset = 500;
  std::vector<DrawingViewPlacement> views = {
      Placement({{0.56, 0.21}, {0.64, 0.29}})};
  views[0].name_offset = 100;
  EXPECT_TRUE(ClipCroppedViews(std::span(&outline, 1u), views)[0]);
  EXPECT_NEAR(views[0].clip_bounds.min.x, 0.55, 1e-12);
  EXPECT_NEAR(views[0].clip_bounds.min.y, 0.20, 1e-12);
  EXPECT_NEAR(views[0].clip_bounds.max.x, 0.65, 1e-12);
  EXPECT_NEAR(views[0].clip_bounds.max.y, 0.30, 1e-12);
  // The view is much smaller than the rectangle.
  views[0].clip_bounds = {{0.58, 0.21}, {0.62, 0.29}};
  EXPECT_FALSE(ClipCroppedViews(std::span(&outline, 1u), views)[0]);
  EXPECT_NEAR(views[0].clip_bounds.min.x, 0.58, 1e-12);
}

TEST(DrawingDetailOutlineTest, FindsOutlineAroundWholeModel) {
  std::vector<DetailOutline> outlines = {{true, {3, 0}, 0.5, 0.5}};
  outlines[0].offset = 500;
  std::vector<DrawingViewPlacement> views(
      2, Placement({{0.76, 0.21}, {0.83, 0.28}}));
  views[0].name = "Parent";
  views[0].name_offset = 100;
  views[1].name = "Detail";
  views[1].name_offset = 1000;
  // The clip rectangle is within the circle, so it does not tell it.
  auto detail = views[1];
  EXPECT_FALSE(ClipToOutline(outlines, detail));
  EXPECT_TRUE(ClipToOutlineAroundModel(outlines, views, detail));
  EXPECT_TRUE(detail.round_clip);
  EXPECT_NEAR(detail.clip_bounds.min.x, 0.75, 1e-12);
  EXPECT_NEAR(detail.clip_bounds.max.y, 0.30, 1e-12);

  // The outline does not contain the rectangle.
  detail = views[1];
  detail.clip_bounds.min.x = 0.74;
  EXPECT_FALSE(ClipToOutlineAroundModel(outlines, views, detail));
  // The view has its own center, so it is no detail.
  detail = views[1];
  outlines[0].center.x = 0;
  detail.clip_bounds = {{0.46, 0.21}, {0.53, 0.28}};
  EXPECT_FALSE(ClipToOutlineAroundModel(outlines, views, detail));
  // The parent has another direction.
  outlines[0].center.x = 3;
  detail = views[1];
  detail.model_to_view[0] = -1.0;
  EXPECT_FALSE(ClipToOutlineAroundModel(outlines, views, detail));
  // Two outlines are possible.
  outlines.push_back(outlines[0]);
  outlines[1].half_width = outlines[1].half_height = 0.6;
  detail = views[1];
  EXPECT_FALSE(ClipToOutlineAroundModel(outlines, views, detail));
  EXPECT_EQ(detail.clip_bounds.max.x, 0.83);
}

/// Adds the rotation of the sketch, which precedes the class of an outline.
void AppendRotation(Bytes& data, std::initializer_list<double> rotation,
                    bool old = false) {
  const std::size_t bytes_behind = old ? 59u : 63u;
  Append(data, {1});
  AppendNumbers(data, rotation);
  data.resize(data.size() + bytes_behind, 0u);
}

TEST(DrawingDetailOutlineTest, ReadsRotationOfSketch) {
  const std::array<double, 9> turn = {0, 1, 0, -1, 0, 0, 0, 0, 1};
  Bytes data;
  for (const bool first : {true, false}) {
    AppendNumbers(data, {2.75, 3.125, 3.25, 2.875});
    AppendRotation(data, {0, 1, 0, -1, 0, 0, 0, 0, 1});
    AppendOutline(data, first, 4, {3, 3}, {3.25, 3});
  }
  // Not a rotation, and none at all.
  AppendNumbers(data, {2.75, 3.125, 3.25, 2.875});
  AppendRotation(data, {0, 2, 0, -1, 0, 0, 0, 0, 1});
  AppendOutline(data, false, 4, {3, 3}, {3.25, 3});
  AppendNumbers(data, {2.75, 3.125, 3.25, 2.875});
  AppendOutline(data, false, 4, {3, 3}, {3.25, 3});
  // Old versions store it closer to the outline.
  AppendNumbers(data, {2.75, 3.125, 3.25, 2.875});
  AppendRotation(data, {0, 1, 0, -1, 0, 0, 0, 0, 1}, true);
  AppendOutline(data, false, 4, {3, 3}, {3.25, 3}, true);
  const auto outlines = ReadDetailOutlines(data);
  ASSERT_EQ(outlines.size(), 5u);
  EXPECT_EQ(outlines[0].rotation, turn);
  EXPECT_EQ(outlines[1].rotation, turn);
  EXPECT_EQ(outlines[2].rotation, std::nullopt);
  EXPECT_EQ(outlines[3].rotation, std::nullopt);
  EXPECT_EQ(outlines[4].rotation, turn);
}

TEST(DrawingDetailOutlineTest, TurnsOutlineOfRotatedSketch) {
  DetailOutline outline;
  outline.center = {-1, 0.5};
  outline.half_width = 0.5;
  outline.half_height = 0.25;
  outline.cropped = true;
  outline.offset = 100;
  const auto crop = [&](std::array<double, 9> model_to_view,
                        std::array<double, 9> rotation,
                        Rect2 clip = {{0.3, 0.1}, {0.8, 0.6}}) {
    std::vector<DrawingViewPlacement> views = {Placement(clip)};
    views[0].name_offset = 50;
    std::copy(model_to_view.begin(), model_to_view.end(),
              views[0].model_to_view.begin());
    outline.rotation = rotation;
    const auto found = ClipCroppedViews(std::vector{outline}, views);
    EXPECT_TRUE(found[0]);
    return views[0].clip_bounds;
  };
  const auto expect = [](const Rect2& bounds, Rect2 expected) {
    EXPECT_NEAR(bounds.min.x, expected.min.x, 1e-12);
    EXPECT_NEAR(bounds.min.y, expected.min.y, 1e-12);
    EXPECT_NEAR(bounds.max.x, expected.max.x, 1e-12);
    EXPECT_NEAR(bounds.max.y, expected.max.y, 1e-12);
  };
  const std::array<double, 9> side = {0, 0, 1, 1, 0, 0, 0, 1, 0};
  const Rect2 turned{{0.525, 0.3}, {0.575, 0.4}};
  const Rect2 kept{{0.35, 0.275}, {0.45, 0.325}};
  // A quarter turn against the view, and one against the model.
  expect(crop(side, {0, 1, 0, -1, 0, 0, 0, 0, 1}), turned);
  expect(crop(side, {0, 0, 1, 0, 1, 0, -1, 0, 0}), turned);
  // Another angle. The view ends around the turned rectangle.
  expect(crop(side, {0.6, 0.8, 0, -0.8, 0.6, 0, 0, 0, 1},
              {{0.42, 0.3}, {0.54, 0.42}}),
         {{0.43, 0.305}, {0.53, 0.415}});
  // The sketch has the rotation of the view, and one into another plane.
  expect(crop(side, side), kept);
  expect(crop(side, {1, 0, 0, 0, 0.6, 0.8, 0, -0.8, 0.6}), kept);
}

TEST(DrawingDetailOutlineTest, FindsOutlineByTheNumberOfTheView) {
  Bytes data;
  constexpr uint8_t kNumber = 70;
  AppendNumbers(data, {1, 2});
  AppendOutline(data, true, 1, {1, 2}, {1.5, 2});
  // The number is behind the name of the outline.
  constexpr std::array<uint8_t, 6> kName = {0xFF, 0xFE, 0xFF, 1, 'D', 0};
  const auto name =
      std::search(data.begin(), data.end(), kName.begin(), kName.end());
  ASSERT_NE(name, data.end());
  *(name + kName.size() + 8) = kNumber;
  auto outlines = ReadDetailOutlines(data);
  ASSERT_EQ(outlines.size(), 1u);
  EXPECT_EQ(outlines[0].id, kNumber);

  EXPECT_EQ(FindOutlineOfView(outlines, kNumber + 1u), &outlines[0]);
  EXPECT_EQ(FindOutlineOfView(outlines, kNumber + 3u), &outlines[0]);
  for (const uint32_t view :
       {kNumber - 1u, kNumber + 0u, kNumber + 2u, kNumber + 4u})
    EXPECT_EQ(FindOutlineOfView(outlines, view), nullptr) << view;
  // Two outlines are possible.
  outlines.push_back(outlines[0]);
  outlines[1].id = kNumber + 2u;
  EXPECT_EQ(FindOutlineOfView(outlines, kNumber + 3u), nullptr);
  // The outline of a cropped view belongs to the view that contains it.
  outlines[1].cropped = true;
  EXPECT_EQ(FindOutlineOfView(outlines, kNumber + 3u), &outlines[0]);
}

TEST(DrawingDetailOutlineTest, ClipsDetailToItsOwnOutline) {
  DetailOutline outline{true, {1, 0}, 0.5, 0.5};
  // The model ends before the outline on the left and beyond it on the right.
  auto view = Placement({{0.58, 0.22}, {0.69, 0.33}});
  ASSERT_TRUE(ClipToOwnOutline(outline, view));
  EXPECT_TRUE(view.round_clip);
  EXPECT_NEAR(view.clip_bounds.min.x, 0.55, 1e-12);
  EXPECT_NEAR(view.clip_bounds.max.x, 0.65, 1e-12);
  EXPECT_NEAR(view.clip_bounds.max.y, 0.30, 1e-12);

  // The view is elsewhere.
  view = Placement({{0.1, 0.22}, {0.2, 0.33}});
  EXPECT_FALSE(ClipToOwnOutline(outline, view));
  EXPECT_EQ(view.clip_bounds.min.x, 0.1);
  // The place in a broken view is not that of the model.
  view = Placement({{0.58, 0.22}, {0.69, 0.33}});
  outline.in_broken_view = true;
  EXPECT_FALSE(ClipToOwnOutline(outline, view));
  EXPECT_FALSE(view.round_clip);

  // The corners of a turned rectangle limit the view.
  outline = {false, {1, 0}, 0.5, 0.25};
  outline.rotation = {0.6, 0.8, 0, -0.8, 0.6, 0, 0, 0, 1};
  view = Placement({{0.5, 0.1}, {0.6, 0.2}});
  view.model_to_view = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  ASSERT_TRUE(ClipToOwnOutline(outline, view));
  EXPECT_EQ(view.clip_polygon.size(), 4u);
  EXPECT_NEAR(view.clip_bounds.min.x, 0.51, 1e-12);
  EXPECT_NEAR(view.clip_bounds.max.y, 0.225, 1e-12);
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

TEST(DrawingDetailOutlineTest, MovesOutlineOfBrokenView) {
  std::vector<DetailOutline> outlines = {{true, {1, 0}, 0.5, 0.5}};
  outlines[0].offset = 500;
  std::vector<DrawingViewPlacement> views(2, Placement({{0, 0}, {1, 1}}));
  views[0].name = "Broken";
  views[0].name_offset = 100;
  views[1].name = "Other";
  views[1].name_offset = 1000;
  // The rectangle has the size and the height of the circle.
  const Rect2 moved{{0.14, 0.19}, {0.26, 0.31}};
  auto view = Placement(moved);
  MarkOutlinesInBrokenViews(outlines, views, {"Other"});
  EXPECT_FALSE(ClipToOutline(outlines, view));

  MarkOutlinesInBrokenViews(outlines, views, {"Broken"});
  const auto found = ClipToOutline(outlines, view);
  ASSERT_TRUE(found);
  EXPECT_TRUE(view.round_clip);
  EXPECT_NEAR(view.clip_bounds.min.x, 0.15, 1e-12);
  EXPECT_NEAR(view.clip_bounds.max.y, 0.30, 1e-12);
  ASSERT_TRUE(found->broken_center);
  EXPECT_EQ(found->broken_center->x, 1.0);

  // Another size, or moved along both axes.
  view = Placement({{0.14, 0.19}, {0.27, 0.31}});
  EXPECT_FALSE(ClipToOutline(outlines, view));
  view = Placement({{0.14, 0.18}, {0.26, 0.30}});
  EXPECT_FALSE(ClipToOutline(outlines, view));
  // Two outlines of the same size.
  outlines.push_back(outlines[0]);
  outlines[1].center.x = 2.0;
  view = Placement(moved);
  EXPECT_FALSE(ClipToOutline(outlines, view));
}

TEST(DrawingDetailOutlineTest, DoesNotGuessBetweenCircleAndSquare) {
  const std::vector<DetailOutline> outlines = {{true, {1, 0}, 0.5, 0.5},
                                               {false, {1, 0}, 0.5, 0.5}};
  auto view = Placement({{0.54, 0.19}, {0.66, 0.31}});
  ClipToOutline(outlines, view);
  EXPECT_FALSE(view.round_clip);
  EXPECT_EQ(view.clip_bounds.max.x, 0.66);
}

/// A face in the plane z = 0 of a model.
FaceTessellation Rectangle(double left, double bottom, double right,
                           double top) {
  FaceTessellation face;
  face.vertices = {
      {left, bottom, 0}, {right, bottom, 0}, {right, top, 0}, {left, top, 0}};
  face.triangles = {{0, 1, 2}, {0, 2, 3}};
  return face;
}

/// A view from the front in the scale 2:1 with the model origin at (0.5, 0.25).
DrawingViewPlacement DetailView(bool round, Rect2 bounds) {
  DrawingViewPlacement view;
  view.name = "Detail";
  view.model_to_view = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  view.scale = 2.0;
  view.translation = {0.5, 0.25, 0};
  view.clip_bounds = bounds;
  view.round_clip = round;
  return view;
}

TEST(DrawingDetailOutlineTest, DrawsWholeOutlineAboveModel) {
  LineStyle style;
  style.pattern = LinePattern::kPhantom;
  // Two faces that meet within the outline.
  const std::vector<FaceTessellation> faces = {Rectangle(-1, -1, 0.01, 1),
                                               Rectangle(0.01, -1, 1, 1)};
  auto pieces =
      DrawOutline(DetailView(false, {{0.4, 0.2}, {0.6, 0.3}}), faces, style);
  ASSERT_EQ(pieces.size(), 4u);
  double length = 0.0;
  for (const DrawingEntity& piece : pieces) {
    const auto* line = std::get_if<Line2D>(&piece);
    ASSERT_NE(line, nullptr);
    EXPECT_EQ(line->style.pattern, LinePattern::kPhantom);
    length +=
        std::hypot(line->end.x - line->start.x, line->end.y - line->start.y);
  }
  EXPECT_NEAR(length, 0.6, 1e-9);

  pieces =
      DrawOutline(DetailView(true, {{0.4, 0.15}, {0.6, 0.35}}), faces, style);
  ASSERT_EQ(pieces.size(), 1u);
  const auto* arc = std::get_if<Arc2D>(&pieces[0]);
  ASSERT_NE(arc, nullptr);
  EXPECT_EQ(arc->start.x, arc->end.x);
  EXPECT_EQ(arc->start.y, arc->end.y);
  EXPECT_NEAR(arc->center.x, 0.5, 1e-12);
  EXPECT_NEAR(arc->center.y, 0.25, 1e-12);
}

TEST(DrawingDetailOutlineTest, DrawsOutlineOnlyAboveModel) {
  // The model covers the right half, across the start of the circle.
  const std::vector<FaceTessellation> faces = {Rectangle(0, -1, 1, 1)};
  auto pieces =
      DrawOutline(DetailView(true, {{0.4, 0.15}, {0.6, 0.35}}), faces, {});
  ASSERT_EQ(pieces.size(), 1u);
  const auto* arc = std::get_if<Arc2D>(&pieces[0]);
  ASSERT_NE(arc, nullptr);
  EXPECT_NEAR(arc->start.x, 0.5, 1e-9);
  EXPECT_NEAR(arc->start.y, 0.15, 1e-9);
  EXPECT_NEAR(arc->end.x, 0.5, 1e-9);
  EXPECT_NEAR(arc->end.y, 0.35, 1e-9);
  EXPECT_GT(arc->normal_z, 0.0);

  pieces = DrawOutline(DetailView(false, {{0.4, 0.2}, {0.6, 0.3}}), faces, {});
  ASSERT_EQ(pieces.size(), 3u);
  for (const DrawingEntity& piece : pieces) {
    const auto* line = std::get_if<Line2D>(&piece);
    ASSERT_NE(line, nullptr);
    EXPECT_GE(std::min(line->start.x, line->end.x), 0.5 - 1e-9);
  }

  // No model, and damaged vertex numbers.
  EXPECT_TRUE(DrawOutline(DetailView(true, {{0.4, 0.15}, {0.6, 0.35}}), {}, {})
                  .empty());
  FaceTessellation damaged = Rectangle(-1, -1, 1, 1);
  damaged.vertices.resize(1);
  EXPECT_TRUE(DrawOutline(DetailView(true, {{0.4, 0.15}, {0.6, 0.35}}),
                          std::vector{damaged}, {})
                  .empty());
}

TEST(DrawingDetailOutlineTest, DrawsWholeOutlineWithoutModel) {
  auto pieces =
      DrawOutline(DetailView(false, {{0.4, 0.2}, {0.6, 0.3}}), {}, {}, true);
  EXPECT_EQ(pieces.size(), 4u);
  pieces =
      DrawOutline(DetailView(true, {{0.4, 0.15}, {0.6, 0.35}}), {}, {}, true);
  ASSERT_EQ(pieces.size(), 1u);
  const auto* arc = std::get_if<Arc2D>(&pieces[0]);
  ASSERT_NE(arc, nullptr);
  EXPECT_EQ(arc->start.x, arc->end.x);
  EXPECT_EQ(arc->start.y, arc->end.y);
}

TEST(DrawingDetailOutlineTest, FindsStyleInParentView) {
  DrawingViewPlacement parent = DetailView(false, {});
  parent.scale = 1.0;
  parent.translation = {0.2, 0.1, 0};
  LineStyle style;
  style.pattern = LinePattern::kPhantom;
  // The outline has half the size of the one in the detail view.
  const auto round = DetailView(true, {{0.4, 0.15}, {0.6, 0.35}});
  std::vector<DrawingEntity> drawn = {
      Arc2D{{0.25, 0.1}, {0.15, 0.1}, {0.2, 0.1}, 1.0, style, {}}};
  auto found = FindOutlineStyle(drawn, round, {}, parent);
  ASSERT_TRUE(found.has_value());
  EXPECT_EQ(found->pattern, LinePattern::kPhantom);
  // A broken view shows it elsewhere.
  DetailOutline moved{true, {}, 0.05, 0.05};
  moved.broken_center = Vec2{0.02, 0.0};
  EXPECT_FALSE(FindOutlineStyle(drawn, round, moved, parent).has_value());
  parent.center = {0.18, 0.1};
  EXPECT_TRUE(FindOutlineStyle(drawn, round, moved, parent).has_value());
  // Another radius.
  drawn = {Arc2D{{0.26, 0.1}, {0.14, 0.1}, {0.2, 0.1}, 1.0, style, {}}};
  EXPECT_FALSE(FindOutlineStyle(drawn, round, {}, parent).has_value());

  const auto rectangle = DetailView(false, {{0.4, 0.2}, {0.6, 0.3}});
  drawn = {Line2D{{0.15, 0.075}, {0.25, 0.075}, style, {}}};
  EXPECT_TRUE(FindOutlineStyle(drawn, rectangle, {}, parent).has_value());
  EXPECT_FALSE(FindOutlineStyle(drawn, round, {}, parent).has_value());
  // A diagonal is not a side.
  drawn = {Line2D{{0.15, 0.075}, {0.25, 0.125}, style, {}}};
  EXPECT_FALSE(FindOutlineStyle(drawn, rectangle, {}, parent).has_value());
}

}  // namespace
}  // namespace openswx::internal
