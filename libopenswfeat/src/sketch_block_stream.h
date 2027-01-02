// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SKETCH_BLOCK_STREAM_H_
#define OPENSWFEAT_SRC_SKETCH_BLOCK_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <span>

#include "class_numbers.h"
#include "openswfeat/feature_id.h"
#include "sketch_stream.h"

namespace openswfeat::internal {

/// A sketch with a block.
struct StoredSketchBlock {
  /// Of the feature that inserts the block.
  FeatureId instance;
  /// From the definition of the block to the end of the sketch.
  StreamRange range;
};

/// Reads the geometry of the sketch and then that of the block, both in the
/// coordinates of the sketch. Sketches with a block that is rotated or scaled,
/// or with several ones, are unreadable. The layout is without the block.
[[nodiscard]] StoredSketch ReadSketchOfBlock(
    std::span<const uint8_t> data,
    std::span<const ClassDeclaration> declarations,
    const StoredSketchBlock& block);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SKETCH_BLOCK_STREAM_H_
