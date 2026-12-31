// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_view_order.h"

#include <gtest/gtest.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openswx::internal {
namespace {

using Bytes = std::vector<uint8_t>;
using Ids = std::vector<std::optional<uint32_t>>;
using Indices = std::vector<std::size_t>;

std::vector<DrawingViewPlacement> Views(std::initializer_list<bool> alternate) {
  std::vector<DrawingViewPlacement> views;
  for (const bool is_alternate : alternate) {
    views.emplace_back();
    views.back().name =
        std::string(1u, static_cast<char>('A' + views.size() - 1u));
    views.back().scale = 0.5;
    views.back().translation = {static_cast<double>(views.size()), 0.0};
    views.back().alternate_position = is_alternate;
  }
  return views;
}

std::string Names(const std::vector<DrawingViewPlacement>& views) {
  std::string names;
  for (const DrawingViewPlacement& view : views)
    names += view.alternate_position ? "(" + view.name + ")" : view.name;
  return names;
}

/// A cache whose first class follows `empty` entries without edges.
Bytes Cache(std::size_t empty, std::string_view first_class) {
  Bytes data{9, 0, 0, 0};
  data.resize(data.size() + 2u * empty, 0u);
  data.insert(data.end(),
              {0xFF, 0xFF, 1, 0, static_cast<uint8_t>(first_class.size()), 0});
  data.insert(data.end(), first_class.begin(), first_class.end());
  return data;
}

/// The direction, two numbers and the start of the edges.
void AppendBucket(Bytes& data) {
  for (const double value : {0.0, 0.0, 1.0, 1.0, 10.0}) {
    const auto bits = std::bit_cast<uint64_t>(value);
    for (unsigned shift = 0; shift < 64u; shift += 8u)
      data.push_back(static_cast<uint8_t>(bits >> shift));
  }
  data.insert(data.end(), 60u, uint8_t{0});
}

TEST(DrawingViewOrderTest, FindsEntriesOfCache) {
  Bytes data = Cache(2u, "uiViewBucket_c");
  const uint64_t first = data.size();
  AppendBucket(data);
  data.insert(data.end(), {0x01, 0x80});
  const uint64_t second = data.size();
  AppendBucket(data);
  EXPECT_EQ(FindViewEntries(data),
            (std::vector<std::optional<uint64_t>>{std::nullopt, std::nullopt,
                                                  first, second}));
}

TEST(DrawingViewOrderTest, FindsNoEntriesWithoutClass) {
  EXPECT_TRUE(FindViewEntries({}).empty());
  EXPECT_TRUE(FindViewEntries(Bytes(100u, uint8_t{0})).empty());
}

TEST(DrawingViewOrderTest, SortsViewsById) {
  const auto views = Views({false, false, false});
  EXPECT_EQ(SortViews(views, Ids{30u, 10u, 20u}, ViewOrder::kId),
            (Indices{1u, 2u, 0u}));
  EXPECT_EQ(SortViews(views, Ids{30u, 10u, 20u}, ViewOrder::kDefinition),
            (Indices{0u, 1u, 2u}));
  EXPECT_EQ(SortViews({}, {}, ViewOrder::kId), Indices{});
}

TEST(DrawingViewOrderTest, PutsAlternatePositionsBehindTheirView) {
  const auto views = Views({true, true, false, false});
  const Ids ids{50u, 60u, 20u, 10u};
  EXPECT_EQ(SortViews(views, ids, ViewOrder::kId), (Indices{3u, 2u, 0u, 1u}));
  EXPECT_EQ(SortViews(views, ids, ViewOrder::kDefinition),
            (Indices{2u, 0u, 1u, 3u}));
}

TEST(DrawingViewOrderTest, KeepsViewsWithoutIdBehindTheOneBefore) {
  const auto views = Views({false, false, false});
  EXPECT_EQ(SortViews(views, Ids{20u, std::nullopt, 10u}, ViewOrder::kId),
            (Indices{2u, 0u, 1u}));
}

TEST(DrawingViewOrderTest, RejectsAlternatePositionWithoutView) {
  EXPECT_EQ(SortViews(Views({false, true}), Ids{1u, 2u}, ViewOrder::kId),
            std::nullopt);
}

TEST(DrawingViewOrderTest, MovesAlternatePositionToItsView) {
  auto views = Views({false, true, false, false});
  views[0].translation = views[3].translation;
  MoveAlternatePositions(Ids{40u, 30u, 10u, 20u}, views);
  EXPECT_EQ(Names(views), "(B)C(A)D");
}

TEST(DrawingViewOrderTest, KeepsOtherViewsAtTheSamePlace) {
  // Created before the other view, without an ID, or not at the same place.
  auto views = Views({false, false});
  views[0].translation = views[1].translation;
  MoveAlternatePositions(Ids{10u, 20u}, views);
  EXPECT_EQ(Names(views), "AB");
  MoveAlternatePositions(Ids{20u, std::nullopt}, views);
  EXPECT_EQ(Names(views), "AB");
  views[0].scale = 1.0;
  MoveAlternatePositions(Ids{20u, 10u}, views);
  EXPECT_EQ(Names(views), "AB");
}

}  // namespace
}  // namespace openswx::internal
