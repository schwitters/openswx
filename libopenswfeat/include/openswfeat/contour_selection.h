// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_CONTOUR_SELECTION_H_
#define OPENSWFEAT_CONTOUR_SELECTION_H_

/// @file
/// @brief The contours of a sketch that a feature uses.
#include <cstddef>
#include <vector>

namespace openswfeat {

enum class ContourSelectionType {
  /// Not read for certain.
  kUnknown,
  kWholeSketch,
  /// Only those of ContourSelection::contours.
  kContours,
};

/// A closed or open outline, or an area with its holes.
struct SelectedContour {
  /// For each edge the position of its curve in Sketch::curves, in their order
  /// along the contour. If curves cross each other, an edge can be a part of
  /// its curve, and a curve can have several edges.
  std::vector<std::size_t> curves;

  bool operator==(const SelectedContour&) const = default;
};

struct ContourSelection {
  ContourSelectionType type = ContourSelectionType::kUnknown;
  /// Only with kContours.
  std::vector<SelectedContour> contours;

  bool operator==(const ContourSelection&) const = default;
};

[[nodiscard]] const char* ToString(ContourSelectionType type) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_CONTOUR_SELECTION_H_
