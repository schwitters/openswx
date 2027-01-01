// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_free_outline.h"

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <numbers>
#include <span>
#include <string_view>
#include <vector>

#include "drawing_detail_outline.h"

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

void AppendPoint(Bytes& data, Vec2 point) {
  Append(data, {0, 0, 0, 0, 0x1E, 0});
  AppendNumbers(data, {point.x, point.y});
  data.resize(data.size() + 20u, 0xCCu);
}

void AppendLine(Bytes& data, int start, int end) {
  Append(data, {start, 0, end, 0, 0, 0, 0, 0});
  AppendNumbers(data, {-1.0});
  data.resize(data.size() + 20u, 0xCCu);
}

/// A step: its lines are not in the order of the outline, and one of them runs
/// backwards.
constexpr std::array<Vec2, 6> kStep = {
    Vec2{1, 1}, Vec2{5, 1}, Vec2{5, 2}, Vec2{3, 2}, Vec2{3, 4}, Vec2{1, 4}};
constexpr std::array<uint16_t, 6> kStepLines = {2, 0, 1, 3, 4, 5};
constexpr Vec2 kStepCenter = {3, 2.5};

Bytes StepSketch() {
  Bytes data;
  for (const Vec2 point : kStep) AppendPoint(data, point);
  AppendLine(data, 1, 2);
  AppendLine(data, 3, 2);
  AppendLine(data, 0, 1);
  AppendLine(data, 3, 4);
  AppendLine(data, 4, 5);
  AppendLine(data, 5, 0);
  return data;
}

void ExpectStep(const std::vector<Vec2>& corners) {
  ASSERT_EQ(corners.size(), kStep.size());
  for (std::size_t index = 0; index < kStep.size(); ++index) {
    EXPECT_EQ(corners[index].x, kStep[index].x) << index;
    EXPECT_EQ(corners[index].y, kStep[index].y) << index;
  }
}

/// A periodic spline with `count` poles on a circle, which it follows roughly.
Bytes RoundSpline(Vec2 center, double radius, int count = 12) {
  Bytes data;
  const int poles = count + 3;
  Append(data, {poles + 4, 0, 0, 0});
  for (int knot = -3; knot <= count + 3; ++knot)
    AppendNumbers(data, {static_cast<double>(knot) / count});
  Append(data, {poles, 0, 0, 0});
  for (int pole = 0; pole < poles; ++pole) {
    const double angle = 2.0 * std::numbers::pi * pole / count;
    AppendNumbers(data, {center.x + radius * std::cos(angle),
                         center.y + radius * std::sin(angle), 0});
  }
  return data;
}

TEST(DrawingFreeOutlineTest, FollowsLinesInTheirOrder) {
  const Bytes sketch = StepSketch();
  // The second point is the middle of the right or of the upper side.
  ExpectStep(FindLineLoop(sketch, kStepLines, kStepCenter, {5, 2.5}));
  ExpectStep(FindLineLoop(sketch, kStepLines, kStepCenter, {3, 4}));
}

TEST(DrawingFreeOutlineTest, KeepsSlantedSideOfQuadrilateral) {
  // Two of the corners are opposite ones of a rectangle with the same center.
  const auto read = [](Vec2 upper_right) {
    Bytes data;
    for (const Vec2 point : {Vec2{1, 1}, Vec2{5, 1}, upper_right, Vec2{1, 3}})
      AppendPoint(data, point);
    for (int line = 0; line < 4; ++line) AppendLine(data, line, (line + 1) % 4);
    constexpr std::string_view kClass = "moDetailCircle_c";
    Append(data, {0xFF, 0xFF, 1, 0, static_cast<int>(kClass.size()), 0});
    data.insert(data.end(), kClass.begin(), kClass.end());
    Append(data, {0x12, 0x82, 0xFF, 0xFE, 0xFF, 1, 'D', 0});
    data.resize(data.size() + 280u, 0u);
    Append(data, {4, 0});
    for (int line = 0; line < 4; ++line)
      Append(data, {0x73, 0x82, line, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0});
    AppendNumbers(data, {3, 2, 0, 5, 2, 0});
    return ReadDetailOutlines(data);
  };
  const auto rectangle = read({5, 3});
  ASSERT_EQ(rectangle.size(), 1u);
  EXPECT_TRUE(rectangle[0].corners.empty());
  EXPECT_EQ(rectangle[0].half_height, 1.0);
  const auto slanted = read({4, 3});
  ASSERT_EQ(slanted.size(), 1u);
  ASSERT_EQ(slanted[0].corners.size(), 4u);
  EXPECT_EQ(slanted[0].corners[2].x, 1.0);
}

TEST(DrawingFreeOutlineTest, FindsPointsBehindThoseOfAnotherSketch) {
  Bytes sketch;
  AppendPoint(sketch, {7, 8});
  AppendPoint(sketch, {-3, 2});
  const Bytes step = StepSketch();
  sketch.insert(sketch.end(), step.begin(), step.end());
  // A later sketch has no such chain.
  AppendPoint(sketch, {1, 2});
  AppendPoint(sketch, {2, 2});
  AppendLine(sketch, 0, 1);
  ExpectStep(FindLineLoop(sketch, kStepLines, kStepCenter, {5, 2.5}));
}

TEST(DrawingFreeOutlineTest, LeavesOutUncertainLines) {
  const Bytes sketch = StepSketch();
  // Another rectangle, a wrong order, a missing line and too few lines.
  EXPECT_TRUE(
      FindLineLoop(sketch, kStepLines, kStepCenter, {5.1, 2.5}).empty());
  EXPECT_TRUE(FindLineLoop(sketch, kStepLines, {3, 2.6}, {5, 2.6}).empty());
  EXPECT_TRUE(FindLineLoop(sketch, std::array<uint16_t, 6>{0, 2, 1, 3, 4, 5},
                           kStepCenter, {5, 2.5})
                  .empty());
  EXPECT_TRUE(FindLineLoop(sketch, std::array<uint16_t, 6>{2, 0, 1, 3, 4, 9},
                           kStepCenter, {5, 2.5})
                  .empty());
  EXPECT_TRUE(FindLineLoop(sketch, std::array<uint16_t, 5>{2, 0, 1, 3, 4},
                           kStepCenter, {5, 2.5})
                  .empty());
  EXPECT_TRUE(FindLineLoop(sketch, std::array<uint16_t, 2>{2, 0}, kStepCenter,
                           {5, 2.5})
                  .empty());
  EXPECT_TRUE(FindLineLoop({}, kStepLines, kStepCenter, {5, 2.5}).empty());
}

TEST(DrawingFreeOutlineTest, LeavesOutLinesThatCross) {
  Bytes sketch;
  for (const Vec2 point : {Vec2{0, 0}, Vec2{2, 2}, Vec2{2, 0}, Vec2{0, 2}})
    AppendPoint(sketch, point);
  for (int line = 0; line < 4; ++line) AppendLine(sketch, line, (line + 1) % 4);
  EXPECT_TRUE(FindLineLoop(sketch, std::array<uint16_t, 4>{0, 1, 2, 3}, {1, 1},
                           {2, 1})
                  .empty());
}

TEST(DrawingFreeOutlineTest, LeavesOutTwoDifferentLoops) {
  // Both the first and the last four points have the rectangle.
  Bytes sketch;
  for (const Vec2 point : {Vec2{0, 1}, Vec2{1, 0}, Vec2{2, 1}, Vec2{1, 2},
                           Vec2{0, 1.5}})
    AppendPoint(sketch, point);
  for (int line = 0; line < 4; ++line) AppendLine(sketch, line, (line + 1) % 4);
  EXPECT_TRUE(FindLineLoop(sketch, std::array<uint16_t, 4>{0, 1, 2, 3}, {1, 1},
                           {2, 1})
                  .empty());
}

TEST(DrawingFreeOutlineTest, FindsClosedSpline) {
  Bytes sketch(40u, 0u);
  const Bytes spline = RoundSpline({2, 3}, 0.5);
  sketch.insert(sketch.end(), spline.begin(), spline.end());
  sketch.resize(sketch.size() + 40u, 0u);
  // The curve is within its poles, by less than the tolerance.
  const auto points = FindClosedSpline(sketch, {2, 3}, {2.5, 3});
  ASSERT_GT(points.size(), 100u);
  for (const Vec2 point : points)
    EXPECT_NEAR(std::hypot(point.x - 2, point.y - 3), 0.48, 0.005);
  // The rectangle can also be exactly that of the poles, if these are far from
  // the curve.
  EXPECT_FALSE(
      FindClosedSpline(RoundSpline({2, 3}, 0.5, 4), {2, 3}, {2, 3.5}).empty());
  EXPECT_TRUE(
      FindClosedSpline(RoundSpline({2, 3}, 0.5, 4), {2, 3}, {2, 3.49}).empty());
}

TEST(DrawingFreeOutlineTest, LeavesOutUncertainSplines) {
  const Bytes spline = RoundSpline({2, 3}, 0.5);
  EXPECT_TRUE(FindClosedSpline(spline, {2.1, 3}, {2.6, 3}).empty());
  EXPECT_TRUE(FindClosedSpline(spline, {2, 3}, {2.6, 3}).empty());
  EXPECT_TRUE(FindClosedSpline({}, {2, 3}, {2.5, 3}).empty());
  // An open spline: another first pole.
  Bytes open = spline;
  open[4u + 19u * 8u + 4u + 6u] ^= 0x10u;
  EXPECT_TRUE(FindClosedSpline(open, {2, 3}, {2.5, 3}).empty());
  for (std::size_t size = 0; size < spline.size(); ++size) {
    EXPECT_TRUE(FindClosedSpline(std::span(spline).first(size), {2, 3},
                                 {2.5, 3})
                    .empty())
        << size;
  }
}

TEST(DrawingFreeOutlineTest, TellsPointsWithinPolygon) {
  EXPECT_TRUE(IsInPolygon(kStep, {2, 3}));
  EXPECT_TRUE(IsInPolygon(kStep, {4, 1.5}));
  EXPECT_FALSE(IsInPolygon(kStep, {4, 3}));
  EXPECT_FALSE(IsInPolygon(kStep, {0, 2}));
}

TEST(DrawingFreeOutlineTest, ClipsLineToPolygon) {
  constexpr std::array<Vec2, 8> kU = {Vec2{0, 0}, Vec2{5, 0}, Vec2{5, 3},
                                      Vec2{4, 3}, Vec2{4, 1}, Vec2{1, 1},
                                      Vec2{1, 3}, Vec2{0, 3}};
  const auto pieces = ClipLineToPolygon(kU, {-1, 2}, {6, 2});
  ASSERT_EQ(pieces.size(), 2u);
  EXPECT_NEAR(pieces[0].first.x, 0, 1e-12);
  EXPECT_NEAR(pieces[0].second.x, 1, 1e-12);
  EXPECT_NEAR(pieces[1].first.x, 4, 1e-12);
  EXPECT_NEAR(pieces[1].second.x, 5, 1e-12);
  // Lines within the polygon and on its border stay as they are.
  for (const double y : {0.5, 0.0}) {
    const auto whole = ClipLineToPolygon(kU, {0.5, y}, {4.5, y});
    ASSERT_EQ(whole.size(), 1u);
    EXPECT_EQ(whole[0].first.x, 0.5);
    EXPECT_EQ(whole[0].second.x, 4.5);
  }
  EXPECT_TRUE(ClipLineToPolygon(kU, {1.5, 2}, {3.5, 2}).empty());
}

/// The sketch of the step and an outline of kind `kind` in it.
Bytes StepDefinition(int kind) {
  Bytes data = StepSketch();
  Append(data, {0xFF, 0xFF, 1, 0, 16, 0});
  for (const char letter : std::string_view("moDetailCircle_c"))
    data.push_back(static_cast<uint8_t>(letter));
  Append(data, {0x12, 0x82, 0xFF, 0xFE, 0xFF, 1, 'D', 0});
  data.resize(data.size() + 280u, 0u);
  Append(data, {static_cast<int>(kStepLines.size()), 0});
  for (const uint16_t line : kStepLines)
    Append(data, {0x73, 0x82, line, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0});
  AppendNumbers(data, {kStepCenter.x, kStepCenter.y, 0, 5, 2.5, 0});
  Append(data, {kind, 0, 0, 0});
  data.resize(data.size() + 64u, 0u);
  return data;
}

/// A view in the scale 1:10 whose center is at (0.1, 0.1) on the sheet.
DrawingViewPlacement Placement(Rect2 clip_bounds) {
  DrawingViewPlacement placement;
  placement.scale = 0.1;
  placement.center = {0.1, 0.1};
  placement.clip_bounds = clip_bounds;
  return placement;
}

TEST(DrawingFreeOutlineTest, ClipsCroppedViewToPolygon) {
  const auto outlines = ReadDetailOutlines(StepDefinition(2));
  ASSERT_EQ(outlines.size(), 1u);
  EXPECT_TRUE(outlines[0].cropped);
  EXPECT_FALSE(outlines[0].round);
  EXPECT_EQ(outlines[0].half_width, 2);
  EXPECT_EQ(outlines[0].half_height, 1.5);

  // The stored size is a little too small on the left.
  std::array views = {Placement({{0.21, 0.19}, {0.61, 0.51}})};
  const auto found = ClipCroppedViews(outlines, views);
  ASSERT_TRUE(found[0]);
  EXPECT_FALSE(views[0].round_clip);
  EXPECT_NEAR(views[0].clip_bounds.min.x, 0.2, 1e-12);
  EXPECT_NEAR(views[0].clip_bounds.max.y, 0.5, 1e-12);
  ASSERT_EQ(views[0].clip_polygon.size(), kStep.size());
  for (std::size_t index = 0; index < kStep.size(); ++index) {
    EXPECT_NEAR(views[0].clip_polygon[index].x, 0.1 + 0.1 * kStep[index].x,
                1e-12);
    EXPECT_NEAR(views[0].clip_polygon[index].y, 0.1 + 0.1 * kStep[index].y,
                1e-12);
  }

  // The outline of a much larger view is not known.
  views = {Placement({{0.21, 0.19}, {0.9, 0.51}})};
  EXPECT_FALSE(ClipCroppedViews(outlines, views)[0]);
  EXPECT_TRUE(views[0].clip_polygon.empty());
  EXPECT_EQ(views[0].clip_bounds.max.x, 0.9);
}

TEST(DrawingFreeOutlineTest, ClipsOnlyDetailsToPolygonsOfOtherViews) {
  // The margin is 1.2 times the outline.
  const Rect2 clip{{0.16, 0.17}, {0.64, 0.53}};
  auto detail = Placement(clip);
  EXPECT_TRUE(ClipToOutline(ReadDetailOutlines(StepDefinition(0)), detail));
  EXPECT_EQ(detail.clip_polygon.size(), kStep.size());

  auto other = Placement(clip);
  EXPECT_FALSE(ClipToOutline(ReadDetailOutlines(StepDefinition(2)), other));
  EXPECT_TRUE(other.clip_polygon.empty());
}

TEST(DrawingFreeOutlineTest, DrawsPolygon) {
  auto view = Placement({{0.2, 0.2}, {0.6, 0.5}});
  for (const Vec2 point : kStep)
    view.clip_polygon.push_back({0.1 + 0.1 * point.x, 0.1 + 0.1 * point.y});
  const auto pieces = DrawOutline(view, {}, {}, true);
  ASSERT_EQ(pieces.size(), kStep.size());
  // All ends meet.
  EXPECT_TRUE(EndOnLines(pieces, {}));
}

TEST(DrawingFreeOutlineTest, TellsWhetherTheOutlineEndsAtEdges) {
  const auto line = [](Vec2 start, Vec2 end) {
    return DrawingEntity(Line2D{start, end, {}, ""});
  };
  const std::vector<DrawingEntity> pieces = {line({0, 0}, {0.1, 0.02}),
                                             line({0.1, 0.02}, {0.2, 0})};
  const std::vector<DrawingEntity> edges = {line({0, -0.1}, {0, 0.1}),
                                            line({0.2, -0.1}, {0.2, 0.1})};
  EXPECT_TRUE(EndOnLines(pieces, edges));
  EXPECT_FALSE(EndOnLines(pieces, std::span(edges).first(1)));
  EXPECT_FALSE(EndOnLines(pieces, {}));
  EXPECT_TRUE(EndOnLines({}, {}));
}

}  // namespace
}  // namespace openswx::internal
