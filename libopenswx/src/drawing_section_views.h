// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// drawing_section_views.h — section assemblies and their views.
//
// Older versions cut a copy of the assembly for a section view, the section
// assembly "Name-SectionAssembly-2". The components of the cached edges have
// its name. The history of the drawing in Contents/Definition lists the section
// assembly, its planes and folders, and then the view that shows it.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "openswx/drawing_geometry.h"

namespace openswx::internal {

/// A view and the section assembly that it shows.
struct SectionView {
  /// Numbers can occur again, because every sheet and every rebuild counts on
  /// its own.
  uint32_t assembly_number = 0;
  uint32_t view_id = 0;
  /// The identifier of the next entry. In newer versions, a folder for the
  /// equations precedes the view. Then `view_id` is that of the folder, which
  /// no view has, and this one is that of the view.
  std::optional<uint32_t> next_id;
};

/// The ID in the object of the view, which follows its name. Returns nothing if
/// `placement.name_offset` is not that of an object.
[[nodiscard]] std::optional<uint32_t> FindViewId(
    std::span<const uint8_t> definition, const DrawingViewPlacement& placement);

/// Reads the pairs from the history of the drawing.
[[nodiscard]] std::vector<SectionView> ReadSectionViews(
    std::span<const uint8_t> definition);

/// The number in the name of a section assembly, which is the one of its model
/// and "-SectionAssembly-1". Returns nothing for another name.
[[nodiscard]] std::optional<uint32_t> SectionAssemblyNumber(
    std::string_view name);

/// The number of the section assembly that the components of the bucket name.
/// Returns nothing if they name none or several.
[[nodiscard]] std::optional<uint32_t> AssemblyNumberOf(
    const CachedDrawingView& bucket);

/// Gives each bucket that shows a section assembly the name of its view, if the
/// history, the scale and the direction leave no other choice. Buckets with a
/// name of a view keep it. A broken view has several buckets in the plane of
/// the sheet, one for each piece and one for the hatch. They become one.
void ResolveSectionBuckets(std::span<const uint8_t> definition,
                           std::span<const DrawingViewPlacement> placements,
                           std::vector<CachedDrawingView>& buckets);

}  // namespace openswx::internal
