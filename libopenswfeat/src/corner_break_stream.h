// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_CORNER_BREAK_STREAM_H_
#define OPENSWFEAT_SRC_CORNER_BREAK_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "class_numbers.h"
#include "face_reader.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/sheet_metal.h"
#include "parent_stream.h"

namespace openswfeat::internal {

/// Reads the broken or trimmed corners of a sheet.
///
/// @param known The features in front of this one.
/// @param begin Where the text with the name of the feature is.
/// @param end Where the next feature begins.
/// @return Nothing if the size or the lists of edges are not certain.
[[nodiscard]] std::optional<CornerBreak> ReadCornerBreak(
    std::span<const uint8_t> data, const TagFinder& tags,
    const ParentReader& parents, const FaceReader& faces,
    std::span<const Feature> known, std::size_t begin, std::size_t end);

/// Reads a cross break.
///
/// @param known, begin As above.
/// @param end Where the next feature begins that is not a sketch of this one.
/// @return Nothing if the settings are not there exactly once.
[[nodiscard]] std::optional<CrossBreak> ReadCrossBreak(
    std::span<const uint8_t> data, const ParentReader& parents,
    const FaceReader& faces, std::span<const Feature> known, std::size_t begin,
    std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_CORNER_BREAK_STREAM_H_
