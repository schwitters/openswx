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
/// @return Nothing if the lists are not complete.
[[nodiscard]] std::optional<SketchConstraints> ReadSketchConstraints(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes, const std::vector<Parameter>& parameters,
    const SketchLayout& layout);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SKETCH_RELATION_STREAM_H_
