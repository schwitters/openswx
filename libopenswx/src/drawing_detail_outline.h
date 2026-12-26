// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// drawing_detail_outline.h — outlines of detail and cropped views.
//
// The clip rectangle of such a view is larger than its outline. The outline is
// a moDetailCircle_c in Contents/Definition: a circle or a sketched rectangle.

#include <cstdint>
#include <span>
#include <vector>

#include "openswx/drawing_geometry.h"

namespace openswx::internal {

/// Size of an outline in the scale of the model.
struct DetailOutline {
  bool round = false;
  double half_width = 0.0;
  double half_height = 0.0;
};

/// Reads the circles and those rectangles whose corners are in the sketch.
/// Leaves out all others.
[[nodiscard]] std::vector<DetailOutline> ReadDetailOutlines(
    std::span<const uint8_t> definition);

/// Limits the clip rectangle of a view to its outline. Does nothing unless the
/// size of the rectangle fits outlines of one kind only.
void ClipToOutline(std::span<const DetailOutline> outlines,
                   DrawingViewPlacement& placement);

}  // namespace openswx::internal
