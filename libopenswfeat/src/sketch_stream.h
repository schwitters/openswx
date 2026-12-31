// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SKETCH_STREAM_H_
#define OPENSWFEAT_SRC_SKETCH_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "openswfeat/sketch.h"

namespace openswfeat::internal {

enum class EntryKind {
  kPoint,
  kLine,
  kArc,
  kEllipse,
  kParabola,
  kConic,
  kSpline,
  kText
};

/// What other parts of the sketch can refer to by a position in a list.
struct SketchLayout {
  struct List {
    /// Absent if it is not certain.
    std::optional<EntryKind> kind;
    std::vector<SketchReference> entries;
  };
  std::vector<SketchReference> points;
  std::vector<List> curves;
  /// The number of each curve of the sketch, zero for some construction
  /// curves.
  std::vector<uint32_t> curve_numbers;
  /// Where the fields behind the placement begin, if it was found.
  std::optional<std::size_t> placement_end;
  /// Such as slots.
  bool has_other_entries = false;
  /// Behind the start of the last curve or point.
  std::size_t curves_end = 0;
  /// Of all that belongs to the sketch.
  std::size_t end = 0;
};

struct StoredSketch {
  /// SolidWorks does not store the geometry of each sketch.
  bool has_geometry = false;
  /// Absent if there is none, or if its lists are not consistent.
  /// Without the constraints and the selection.
  std::optional<Sketch> sketch;
  SketchLayout layout;
};

/// Reads the sketch that is stored from `begin` to `end`.
[[nodiscard]] StoredSketch ReadSketch(std::span<const uint8_t> data,
                                      std::size_t begin, std::size_t end,
                                      SketchKind sketch);

struct FoundPlacement {
  SketchPlacement placement;
  /// Of its fields.
  std::size_t end = 0;
};

/// Finds the placement of the plane sketch that is stored from `begin` to
/// `end`. It is there even if the geometry is stored elsewhere.
[[nodiscard]] std::optional<FoundPlacement> FindPlacement(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SKETCH_STREAM_H_
