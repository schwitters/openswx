// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// drawing_view_order.h — the views that own the entries of the edge cache.
//
// Contents/VBLists has one entry for each view, but newer versions do not name
// it. The entries have the order in which the views were created. An alternate
// position follows its view, although it is created later.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "openswx/drawing_geometry.h"

namespace openswx::internal {

/// Returns the offset of each entry, which is
/// `CachedDrawingView::source_offset` of its bucket, or nothing for the empty
/// entries before the first one. Broken views have several entries.
[[nodiscard]] std::vector<std::optional<uint64_t>> FindViewEntries(
    std::span<const uint8_t> vb_lists);

/// What tells the order of the views.
enum class ViewOrder {
  kId,
  /// Their place in Contents/Definition, which some drawings have instead.
  kDefinition,
};

/// Returns the indices of the views in the order of their entries.
///
/// @param placements The views in the order of Contents/Definition.
/// @param ids The ID of each view, see FindViewId(). Views without one follow
/// the view before them.
/// @return Nothing if an alternate position has no view.
[[nodiscard]] std::optional<std::vector<std::size_t>> SortViews(
    std::span<const DrawingViewPlacement> placements,
    std::span<const std::optional<uint32_t>> ids, ViewOrder order);

/// Marks and moves the alternate positions that Contents/Definition has apart
/// from their view. They are at the same place as the view, but were created
/// later. Afterwards they are in front of it, as the others are.
///
/// @param ids The ID of each view. The views without one stay as they are.
void MoveAlternatePositions(std::span<const std::optional<uint32_t>> ids,
                            std::vector<DrawingViewPlacement>& placements);

}  // namespace openswx::internal
