// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_OBJECT_SEARCH_H_
#define OPENSWFEAT_SRC_OBJECT_SEARCH_H_

// Finds objects without a name. Once their class is declared, they are only
// recognised by the number of the class.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "class_numbers.h"

namespace openswfeat::internal {

/// A feature that the objects can follow.
struct ObjectOwner {
  std::size_t begin = 0;
  /// Index of the feature in the result. A feature can be stored several times.
  std::size_t feature_index = 0;
  /// False only if the class is known to be one without such objects.
  bool can_own = false;
  /// Stored inside the feature in front of it, whose objects can follow. This
  /// can be a thread or a sketch.
  bool is_inside = false;
};

/// The start of an object.
struct Tag {
  uint32_t number = 0;
  std::size_t begin = 0;
  std::size_t end = 0;
};

/// @return Nothing if the class is not declared.
[[nodiscard]] std::optional<std::size_t> FindDeclaration(
    const std::vector<ClassDeclaration>& declarations, std::string_view name);

/// Finds what looks like the start of an object with a number in the range.
[[nodiscard]] std::vector<Tag> FindTags(std::span<const uint8_t> data,
                                        std::size_t begin, std::size_t end,
                                        const ClassNumberRange& range);

/// Finds the last feature before a position that is not inside another one.
///
/// @param owners In the order of the stream.
/// @return Nothing if there is none that can own the object.
[[nodiscard]] const ObjectOwner* FindOwner(
    const std::vector<ObjectOwner>& owners, std::size_t at);

/// Where the next feature begins that is not inside another one, or the end of
/// the stream.
[[nodiscard]] std::size_t FindNextFeature(
    std::span<const uint8_t> data, const std::vector<ObjectOwner>& owners,
    std::size_t at);

/// Finds the tag of the last object in a part of the stream that shows a
/// dimension. It is in front of the dimension itself.
[[nodiscard]] std::optional<std::size_t> FindShownDimension(
    std::span<const uint8_t> data, const TagFinder& tags, std::size_t begin,
    std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_OBJECT_SEARCH_H_
