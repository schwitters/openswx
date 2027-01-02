// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SKETCH_RELATION_STREAM_H_
#define OPENSWFEAT_SRC_SKETCH_RELATION_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "dimension_stream.h"
#include "openswfeat/sketch.h"
#include "sketch_stream.h"

namespace openswfeat::internal {

/// Reads the dimensions and relations of a sketch, which follow its curves.
///
/// @param parameters Those of the stream, in its order.
/// @param shared Dimensions that other sketches and features use as well.
/// @return Nothing if the lists are not complete.
[[nodiscard]] std::optional<SketchConstraints> ReadSketchConstraints(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const std::vector<Parameter>& parameters,
    const SketchLayout& layout, const NumberedDimensions& shared = {});

/// Finds where sketches use the number of a shared dimension instead of a
/// parameter.
[[nodiscard]] std::vector<SharedDimensionUse> FindSharedDimensionUses(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations);

/// Something in a list of the sketch.
struct SketchEntry {
  EntryKind kind = EntryKind::kPoint;
  StreamRange place;
  /// A copy of something outside of the sketch.
  bool is_external = false;
};

/// A dimension as it is stored in a sketch.
struct PlacedSketchDimension {
  /// Index of its parameter.
  std::size_t parameter = 0;
  SketchDimension dimension;
  /// What it refers to, in the order of `SketchDimension::references`. Nothing
  /// if it is not certain.
  std::vector<std::optional<SketchEntry>> entries;
};

/// Reads the dimensions that are stored from the curves of a sketch to the next
/// one. The sketches of a drawing can have several with the same name.
[[nodiscard]] std::vector<PlacedSketchDimension> ReadPlacedSketchDimensions(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const std::vector<Parameter>& parameters,
    const SketchLayout& layout);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SKETCH_RELATION_STREAM_H_
