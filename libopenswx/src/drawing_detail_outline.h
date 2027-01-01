// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// drawing_detail_outline.h — outlines of detail and cropped views.
//
// The clip rectangle of such a view is larger than its outline, but ends where
// the model does. The outline is a moDetailCircle_c in Contents/Definition: a
// circle, a sketched rectangle, a closed chain of lines or a closed spline.

#include <array>
#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "openswx/drawing_geometry.h"

namespace openswx::internal {

/// An outline in the scale of the model, relative to the center of the view.
struct DetailOutline {
  bool round = false;
  Vec2 center;
  double half_width = 0.0;
  double half_height = 0.0;
  /// The detail view ends at the outline, but does not show it.
  bool hidden = false;
  /// The detail view shows all of the outline, not only the part above the
  /// model.
  bool whole = false;
  /// A view is cropped to this outline. Otherwise, a detail view enlarges it.
  bool cropped = false;
  /// The view that contains the outline is broken. The center is where that view
  /// shows it, not where the model is.
  bool in_broken_view = false;
  /// Set by ClipToOutline() for such an outline that it moved: the center in
  /// the broken view.
  std::optional<Vec2> broken_center = std::nullopt;
  /// Offset in Contents/Definition. The view that contains the outline precedes
  /// it: the one that is cropped, or the parent of the detail view.
  uint64_t offset = 0;
  /// The number of the outline among the objects of the drawing.
  uint32_t id = 0;
  /// The corners of an outline that is neither a circle nor a rectangle,
  /// relative to `center`. The rectangle around a spline is only roughly that
  /// of the other members.
  std::vector<Vec2> corners = {};
  /// The rotation of the sketch if it is not that of the view, by rows. It
  /// leads to the view or, as `DrawingViewPlacement::model_to_view` does, to
  /// the model.
  std::optional<std::array<double, 9>> rotation = std::nullopt;
};

/// Reads the outlines whose center, corners or curve are in the sketch. Leaves
/// out all others.
[[nodiscard]] std::vector<DetailOutline> ReadDetailOutlines(
    std::span<const uint8_t> definition);

/// Marks the outlines within the broken views.
void MarkOutlinesInBrokenViews(std::span<DetailOutline> outlines,
                               std::span<const DrawingViewPlacement> placements,
                               const std::set<std::string>& broken_views);

/// Limits the clip rectangles of cropped views to their outlines. Returns the
/// outline of each view that has exactly one within its rectangle.
std::vector<std::optional<DetailOutline>> ClipCroppedViews(
    std::span<const DetailOutline> outlines,
    std::span<DrawingViewPlacement> placements);

/// Limits a cropped view to the only outline that it contains, if that is
/// around all points of its hatch, which ends at the outline. The size of the
/// view can be anything, because SolidWorks only estimates it. Returns the
/// outline.
std::optional<DetailOutline> ClipToOutlineAroundHatch(
    std::span<const DetailOutline> outlines,
    std::span<const DrawingViewPlacement> placements,
    std::span<const Vec2> hatch, DrawingViewPlacement& cropped);

/// Returns the outline of the detail view with the number `view_id`, or nothing
/// if there is not exactly one. SolidWorks numbers a detail view directly after
/// its outline, or after two more objects.
[[nodiscard]] const DetailOutline* FindOutlineOfView(
    std::span<const DetailOutline> outlines, uint32_t view_id);

/// Limits the clip rectangle of a detail view to this outline of it. The
/// rectangle can end elsewhere on every side, because it surrounds the part of
/// the model. Does nothing if both are apart, or if the outline is in a broken
/// view.
std::optional<DetailOutline> ClipToOwnOutline(const DetailOutline& outline,
                                              DrawingViewPlacement& detail);

/// Limits the clip rectangle of a view to its outline. This is the one whose
/// margin contains the rectangle and nearly ends with it on at least one side.
/// Returns it, or does nothing if there is none or more than one. An outline in
/// a broken view can be moved along one axis if its size fits exactly.
std::optional<DetailOutline> ClipToOutline(
    std::span<const DetailOutline> outlines, DrawingViewPlacement& placement);

/// The same for a detail view whose model ends before the outline on all sides,
/// so that the clip rectangle does not tell the outline. Does nothing if
/// several outlines of the parent are possible.
std::optional<DetailOutline> ClipToOutlineAroundModel(
    std::span<const DetailOutline> outlines,
    std::span<const DrawingViewPlacement> placements,
    DrawingViewPlacement& detail);

/// Returns the style of the outline of `detail` in the view `parent` that it
/// enlarges, or nothing if `drawn` does not contain the outline there.
[[nodiscard]] std::optional<LineStyle> FindOutlineStyle(
    std::span<const DrawingEntity> drawn, const DrawingViewPlacement& detail,
    const DetailOutline& outline,
    const DrawingViewPlacement& parent);

/// Returns the pieces of the outline of a detail view that are above the model.
/// SolidWorks draws the outline only there, unless it is `whole`. `faces` have
/// the coordinates of the model, `placement` comes from ClipToOutline().
[[nodiscard]] std::vector<DrawingEntity> DrawOutline(
    const DrawingViewPlacement& placement,
    std::span<const FaceTessellation> faces, const LineStyle& style,
    bool whole = false);

/// Tells whether the open ends of the pieces are on the lines, as those of an
/// outline are on the edges of the model.
[[nodiscard]] bool EndOnLines(std::span<const DrawingEntity> pieces,
                              std::span<const DrawingEntity> lines);

}  // namespace openswx::internal
