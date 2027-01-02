// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_WRAP_STREAM_H_
#define OPENSWFEAT_SRC_WRAP_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "class_numbers.h"
#include "face_reader.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/wrap.h"
#include "parent_stream.h"

namespace openswfeat::internal {

struct StoredWrap {
  Wrap wrap;
  /// Finds the sketch with FeatureNumbers.
  uint32_t sketch_number = 0;
  /// Where this number is.
  std::size_t at = 0;
};

/// @param known The features in front of this one.
/// @param begin Where the text with the name of the feature is.
/// @param end Where the next feature begins that is not a sketch of this one.
/// @return Nothing if its settings are not there exactly once.
[[nodiscard]] std::optional<StoredWrap> ReadWrap(
    std::span<const uint8_t> data, const TagFinder& tags,
    const ParentReader& parents, const FaceReader& faces,
    std::span<const Feature> known, std::size_t begin, std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_WRAP_STREAM_H_
