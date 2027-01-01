// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_broken_view.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <initializer_list>

namespace openswx::internal {
namespace {

using Bytes = std::vector<uint8_t>;

void AppendNumbers(Bytes& data, std::initializer_list<double> values) {
  for (const double value : values) {
    const auto bits = std::bit_cast<uint64_t>(value);
    for (unsigned shift = 0; shift < 64u; shift += 8u)
      data.push_back(static_cast<uint8_t>(bits >> shift));
  }
}

void AppendPoint(Bytes& data, bool along_y, double along, double across) {
  if (along_y)
    AppendNumbers(data, {across, along, 0});
  else
    AppendNumbers(data, {along, across, 0});
}

void AppendBreak(Bytes& data, bool along_y, double first, double second) {
  AppendPoint(data, along_y, first, 0);
  AppendPoint(data, along_y, second, 0);
  data.push_back(1u);
  for (const double along : {first, second}) {
    AppendPoint(data, along_y, along, 0.01);
    AppendPoint(data, along_y, along, -0.01);
  }
  data.insert(data.end(), 4u, uint8_t{0});
  data.insert(data.end(), 8u, uint8_t{0xFF});
}

/// Completes the object of a view with the given breaks. The gap is 0.01.
DrawingViewPlacement AppendPlacement(Bytes& data, Rect2 clip, Rect2 whole) {
  DrawingViewPlacement placement;
  placement.name_offset = 0u;
  placement.source_offset = data.size();
  placement.center = {0.5, 0.5};
  placement.clip_bounds = clip;
  data.insert(data.end(), 88u + 100u, uint8_t{0});
  AppendNumbers(data, {whole.min.x, whole.min.y, whole.max.x, whole.max.y});
  data.push_back(0u);
  AppendNumbers(data, {-1.0});
  data.insert(data.end(), 19u, uint8_t{0});
  AppendNumbers(data, {0.01, 0.003175});
  return placement;
}

/// The placement has to be complete before the data are passed on, because they
/// move.
auto ReadCompleted(Bytes& data, Rect2 clip, Rect2 whole) {
  const auto placement = AppendPlacement(data, clip, whole);
  return ReadBrokenView(data, placement);
}

TEST(DrawingBrokenViewTest, MovesPiecesTogether) {
  Bytes data(10u, uint8_t{0});
  AppendBreak(data, false, -0.1, 0.11);
  const auto placement = AppendPlacement(data, {{0.4, 0.45}, {0.6, 0.55}},
                                         {{0.3, 0.45}, {0.7, 0.55}});
  const auto view = ReadBrokenView(data, placement);
  ASSERT_TRUE(view.has_value());
  EXPECT_EQ(view->whole.min.x, 0.3);
  EXPECT_EQ(view->whole.max.x, 0.7);
  ASSERT_EQ(view->pieces.size(), 2u);
  EXPECT_NEAR(view->pieces[0].bounds.min.x, 0.4, 1e-12);
  EXPECT_NEAR(view->pieces[0].bounds.max.x, 0.5, 1e-12);
  EXPECT_NEAR(view->pieces[0].shift.x, 0.1, 1e-12);
  EXPECT_NEAR(view->pieces[1].bounds.min.x, 0.51, 1e-12);
  EXPECT_NEAR(view->pieces[1].bounds.max.x, 0.6, 1e-12);
  EXPECT_NEAR(view->pieces[1].shift.x, -0.1, 1e-12);
  for (const ViewPiece& piece : view->pieces) {
    EXPECT_EQ(piece.bounds.min.y, 0.45);
    EXPECT_EQ(piece.bounds.max.y, 0.55);
    EXPECT_EQ(piece.shift.y, 0.0);
  }
}

TEST(DrawingBrokenViewTest, ReadsViewThatNeverHadEdges) {
  // The number before the gap is 0 instead of -1, and four bytes 0xFF follow.
  const auto read = [](uint8_t last_byte) {
    Bytes data;
    AppendBreak(data, false, -0.1, 0.11);
    const auto placement = AppendPlacement(data, {{0.4, 0.45}, {0.6, 0.55}},
                                           {{0.3, 0.45}, {0.7, 0.55}});
    const std::size_t gap = data.size() - 16u;
    std::fill(data.begin() + static_cast<std::ptrdiff_t>(gap - 27u),
              data.begin() + static_cast<std::ptrdiff_t>(gap - 4u), uint8_t{0});
    std::fill(data.begin() + static_cast<std::ptrdiff_t>(gap - 4u),
              data.begin() + static_cast<std::ptrdiff_t>(gap), uint8_t{0xFF});
    data[gap - 1u] = last_byte;
    return ReadBrokenView(data, placement).has_value();
  };
  EXPECT_TRUE(read(0xFFu));
  EXPECT_FALSE(read(0u));
}

TEST(DrawingBrokenViewTest, SortsVerticalBreaks) {
  Bytes data;
  AppendBreak(data, true, 0.15, 0.09);
  AppendBreak(data, true, -0.15, -0.09);
  const auto placement = AppendPlacement(data, {{0.4, 0.35}, {0.6, 0.65}},
                                         {{0.4, 0.3}, {0.6, 0.7}});
  const auto view = ReadBrokenView(data, placement);
  ASSERT_TRUE(view.has_value());
  ASSERT_EQ(view->pieces.size(), 3u);
  EXPECT_NEAR(view->pieces[0].shift.y, 0.05, 1e-12);
  EXPECT_NEAR(view->pieces[1].shift.y, 0.0, 1e-12);
  EXPECT_NEAR(view->pieces[1].bounds.min.y, 0.41, 1e-12);
  EXPECT_NEAR(view->pieces[1].bounds.max.y, 0.59, 1e-12);
  EXPECT_NEAR(view->pieces[2].shift.y, -0.05, 1e-12);
}

TEST(DrawingBrokenViewTest, RequiresBreaksThatExplainTheSize) {
  const Rect2 clip{{0.4, 0.45}, {0.6, 0.55}};
  const Rect2 whole{{0.3, 0.45}, {0.7, 0.55}};
  Bytes none;
  EXPECT_FALSE(ReadCompleted(none, clip, whole));
  Bytes shorter;
  AppendBreak(shorter, false, -0.1, 0.1);
  EXPECT_FALSE(ReadCompleted(shorter, clip, whole));
  Bytes outside;
  AppendBreak(outside, false, -0.3, -0.09);
  EXPECT_FALSE(ReadCompleted(outside, clip, whole));
  Bytes mixed;
  AppendBreak(mixed, false, -0.1, 0.11);
  AppendBreak(mixed, true, -0.1, 0.11);
  EXPECT_FALSE(ReadCompleted(mixed, clip, whole));
  Bytes truncated;
  AppendBreak(truncated, false, -0.1, 0.11);
  const auto placement = AppendPlacement(truncated, clip, whole);
  EXPECT_TRUE(ReadBrokenView(truncated, placement));
  truncated.resize(truncated.size() - 17u);
  EXPECT_FALSE(ReadBrokenView(truncated, placement));
}

}  // namespace
}  // namespace openswx::internal
