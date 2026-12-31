// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_view_order.h"

#include <algorithm>
#include <utility>

namespace openswx::internal {
namespace {

// A view with its alternate positions and the views without an ID behind it.
struct ViewGroup {
  uint32_t id = 0;
  std::vector<std::size_t> views;
};

bool IsAtSamePlace(const DrawingViewPlacement& a,
                   const DrawingViewPlacement& b) {
  const auto is_same = [](const auto& first, const auto& second) {
    return first.x == second.x && first.y == second.y;
  };
  return a.model_to_view == b.model_to_view && a.scale == b.scale &&
         is_same(a.translation, b.translation) &&
         is_same(a.clip_bounds.min, b.clip_bounds.min) &&
         is_same(a.clip_bounds.max, b.clip_bounds.max);
}

}  // namespace

std::optional<std::vector<std::size_t>> SortViews(
    std::span<const DrawingViewPlacement> placements,
    std::span<const std::optional<uint32_t>> ids, ViewOrder order) {
  std::vector<ViewGroup> groups;
  // Definition has the alternate positions in front of their view.
  std::vector<std::size_t> alternates;
  for (std::size_t view = 0; view < placements.size(); ++view) {
    if (placements[view].alternate_position) {
      alternates.push_back(view);
      continue;
    }
    if (ids[view] || groups.empty())
      groups.push_back({ids[view].value_or(0), {}});
    std::vector<std::size_t>& views = groups.back().views;
    views.push_back(view);
    views.insert(views.end(), alternates.begin(), alternates.end());
    alternates.clear();
  }
  if (!alternates.empty()) return std::nullopt;
  if (order == ViewOrder::kId)
    std::ranges::stable_sort(groups, {}, &ViewGroup::id);
  std::vector<std::size_t> sorted;
  for (const ViewGroup& group : groups)
    sorted.insert(sorted.end(), group.views.begin(), group.views.end());
  return sorted;
}

void MoveAlternatePositions(std::span<const std::optional<uint32_t>> ids,
                            std::vector<DrawingViewPlacement>& placements) {
  // The alternate positions of each view that are not in front of it.
  std::vector<std::vector<std::size_t>> moved(placements.size());
  std::vector<bool> is_moved(placements.size(), false);
  for (std::size_t view = 0; view < placements.size(); ++view) {
    if (placements[view].alternate_position || !ids[view]) continue;
    for (std::size_t other = view + 1u; other < placements.size(); ++other) {
      if (placements[other].alternate_position || !ids[other] ||
          *ids[other] >= *ids[view] ||
          !IsAtSamePlace(placements[view], placements[other]))
        continue;
      moved[other].push_back(view);
      is_moved[view] = true;
      break;
    }
  }
  std::vector<DrawingViewPlacement> sorted;
  sorted.reserve(placements.size());
  for (std::size_t view = 0; view < placements.size(); ++view) {
    if (is_moved[view]) continue;
    for (const std::size_t alternate : moved[view]) {
      sorted.push_back(std::move(placements[alternate]));
      sorted.back().alternate_position = true;
    }
    sorted.push_back(std::move(placements[view]));
  }
  placements = std::move(sorted);
}

}  // namespace openswx::internal
