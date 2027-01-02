// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_CONTOUR_STREAM_H_
#define OPENSWFEAT_SRC_CONTOUR_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "face_reader.h"
#include "openswfeat/contour_selection.h"
#include "openswfeat/feature_id.h"
#include "sketch_stream.h"

namespace openswfeat::internal {

/// Reads which contours of a sketch the feature uses that the sketch belongs
/// to.
///
/// @param data The stream up to the end of the sketch.
[[nodiscard]] ContourSelection ReadContourSelection(
    std::span<const uint8_t> data, const StreamClasses& classes,
    const FaceReader& faces, const SketchLayout& layout, FeatureId sketch);

/// Reads the same for a further use of a sketch. See StoredUse.
///
/// @param begin Behind the number of the original.
/// @param curve_numbers Of the original, see SketchLayout.
/// @param sketch The further use, not the original.
[[nodiscard]] ContourSelection ReadContourSelectionOfUse(
    std::span<const uint8_t> data, std::size_t begin,
    const StreamClasses& classes, const FaceReader& faces,
    const std::vector<uint32_t>& curve_numbers, FeatureId sketch);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_CONTOUR_STREAM_H_
