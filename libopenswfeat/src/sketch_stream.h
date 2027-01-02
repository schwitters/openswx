// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SKETCH_STREAM_H_
#define OPENSWFEAT_SRC_SKETCH_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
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

/// A part of the stream.
struct StreamRange {
  std::size_t begin = 0;
  std::size_t end = 0;
};

/// What other parts of the sketch can refer to by a position in a list.
struct SketchLayout {
  struct List {
    /// Absent if it is not certain.
    std::optional<EntryKind> kind;
    std::vector<SketchReference> entries;
    /// Where each entry is stored.
    std::vector<StreamRange> places;
  };
  std::vector<SketchReference> points;
  /// Where each point is stored.
  std::vector<StreamRange> point_places;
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

/// A further use of a sketch. SolidWorks shows a sketch that several features
/// use once for each of them, as "Sketch1<2>". Only the original has the
/// geometry.
struct StoredUse {
  /// Where the number of the original is stored.
  std::size_t begin = 0;
  std::size_t end = 0;
  /// By which objects refer to the feature of the original, see FeatureNumbers.
  uint32_t original = 0;
};

/// @param name_text Position of the text with the name of the sketch.
/// @return Nothing if it has its own geometry, or if this is not certain.
[[nodiscard]] std::optional<StoredUse> FindUse(std::span<const uint8_t> data,
                                               std::size_t name_text);

/// Whether a sketch has no points, and thus no curves either. SolidWorks keeps
/// such sketches for bends, and for a flat pattern that was never shown.
///
/// @param name_text Where the text with its name is.
/// @return False if this is not certain.
[[nodiscard]] bool IsEmptySketch(std::span<const uint8_t> data,
                                 std::size_t name_text);

struct FoundPlacement {
  SketchPlacement placement;
  /// Of its fields. Absent if it is not known what follows.
  std::optional<std::size_t> end;
};

/// Finds the placement of the plane sketch that is stored from `begin` to
/// `end`. It is there even if the geometry is stored elsewhere. Another feature
/// can be stored inside of the sketch. The placement is then behind `end`, and
/// only found if the plane of the sketch is in front.
[[nodiscard]] std::optional<FoundPlacement> FindPlacement(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end);

/// Reads the name of what an entry of a sketch is a copy of. It depends on the
/// language of SolidWorks and is mostly only the kind, such as "Edge". Curves
/// of sketches have their own name, such as "Line1@Sketch1".
///
/// @return Empty if there is none.
[[nodiscard]] std::string ReadExternalName(std::span<const uint8_t> data,
                                           StreamRange entry);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SKETCH_STREAM_H_
