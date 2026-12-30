// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_REFERENCE_GEOMETRY_STREAM_H_
#define OPENSWFEAT_SRC_REFERENCE_GEOMETRY_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "class_numbers.h"
#include "openswfeat/reference_geometry.h"

namespace openswfeat::internal {

/// Finds reference geometry between two positions, which are those of the text
/// with the name of the feature and of the next feature. All functions return
/// nothing unless exactly one place has fields that fit together.
class ReferenceGeometryReader {
 public:
  /// Refers to both parameters.
  ReferenceGeometryReader(std::span<const uint8_t> data,
                          const StreamClasses& classes)
      : data_(data), classes_(classes) {}

  [[nodiscard]] std::optional<ReferencePlane> FindPlane(std::size_t begin,
                                                        std::size_t end) const;
  [[nodiscard]] std::optional<ReferenceAxis> FindAxis(std::size_t begin,
                                                      std::size_t end) const;
  [[nodiscard]] std::optional<ReferencePoint> FindPoint(std::size_t begin,
                                                        std::size_t end) const;
  [[nodiscard]] std::optional<CoordinateSystem> FindCoordinateSystem(
      std::size_t begin, std::size_t end) const;

 private:
  std::span<const uint8_t> data_;
  const StreamClasses& classes_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_REFERENCE_GEOMETRY_STREAM_H_
