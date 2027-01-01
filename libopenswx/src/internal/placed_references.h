// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWX_SRC_INTERNAL_PLACED_REFERENCES_H_
#define OPENSWX_SRC_INTERNAL_PLACED_REFERENCES_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "openswx/dimension_references.h"

namespace openswx::internal {

/// One of the things between which a dimension of a sketch measures.
struct DimensionEnd {
  enum class Kind {
    kUnknown,
    /// A point or curve that only exists in the sketch.
    kDrawn,
    /// A copy of an edge, a vertex or the like, with the reference to it.
    kModel,
    /// A copy of something in a sketch of the model.
    kModelSketch
  };
  Kind kind = Kind::kUnknown;
  /// Where the point or curve is stored in the definition.
  std::size_t begin = 0;
  std::size_t end = 0;
  /// Only for `kModelSketch`.
  std::string name;
};

/// A dimension that is stored in a sketch of a drawing.
struct PlacedDimension {
  std::string name;
  double value = 0;
  uint64_t source_offset = 0;
  /// Position of the sketch in the definition.
  uint64_t sketch = 0;
  std::vector<DimensionEnd> ends;
};

/// Reads the model geometry that the dimensions refer to.
///
/// @param definition The stream `Contents/Definition`.
/// @param version Document::version.
/// @return One entry for each dimension, in the same order, without views.
[[nodiscard]] Result<std::vector<DimensionReferences>> ReadPlacedReferences(
    std::span<const uint8_t> definition, int version,
    std::span<const PlacedDimension> dimensions);

}  // namespace openswx::internal
#endif  // OPENSWX_SRC_INTERNAL_PLACED_REFERENCES_H_
