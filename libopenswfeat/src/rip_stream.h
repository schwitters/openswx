// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_RIP_STREAM_H_
#define OPENSWFEAT_SRC_RIP_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "class_numbers.h"
#include "face_reader.h"
#include "openswfeat/sheet_metal.h"

namespace openswfeat::internal {

/// Reads a rip of sheet metal.
///
/// @param begin Where the text with the name of the feature is.
/// @param end Where the next feature begins.
/// @return The edges without FaceStep::feature_index. Nothing if the gap, the
/// number of edges or their directions are not certain.
[[nodiscard]] std::optional<Rip> ReadRip(std::span<const uint8_t> data,
                                         const TagFinder& tags,
                                         const FaceReader& faces,
                                         std::size_t begin, std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_RIP_STREAM_H_
