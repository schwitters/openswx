// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_CLASS_PROOF_H_
#define OPENSWFEAT_SRC_CLASS_PROOF_H_

// Proves the classes of features by their contents. The numbers of the classes
// can leave several open, but not all of them store the same things, and some
// are only there once.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "class_numbers.h"

namespace openswfeat::internal {

/// A feature as it is stored.
struct FeatureClasses {
  std::size_t begin = 0;
  /// Zero if the feature declares its class.
  uint32_t class_number = 0;
  /// All that the number leaves open. Empty if nothing is known.
  std::vector<std::string_view> names;
  /// Where the text with its name is. Nothing if it is not known.
  std::optional<std::size_t> name_text;
  /// Whether it only marks the end of a folder.
  bool is_folder_end = false;
};

/// @param objects The known ones in the stream. Only dimensions matter.
/// @param features In the order of the stream.
/// @return The classes that are left for the numbers of which the contents
/// exclude some. Contents that contradict each other prove nothing.
[[nodiscard]] AllowedClasses ProveClasses(
    std::span<const uint8_t> data, const StreamClasses& stream_classes,
    const std::vector<KnownObject>& objects,
    const std::vector<FeatureClasses>& features);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_CLASS_PROOF_H_
