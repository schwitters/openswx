// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// drawing_sheet_lists.h — the part of Contents/DisplayLists for one sheet.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openswx::internal {

/// Returns the display lists without those of the other sheets. Drawings with
/// object IDs do not need this, because an ID tells the sheet.
///
/// `views_on_sheet` tells for each view of the drawing, in the order of
/// Contents/Definition, whether it is on the sheet. Returns nothing if there
/// are object IDs or if the lists do not match these views.
[[nodiscard]] std::optional<std::vector<uint8_t>> SelectListsOfSheet(
    std::span<const uint8_t> display_lists,
    std::span<const std::string> sheet_names, std::string_view sheet_name,
    const std::vector<bool>& views_on_sheet);

}  // namespace openswx::internal
