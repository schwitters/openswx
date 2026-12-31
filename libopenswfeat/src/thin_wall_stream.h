// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_THIN_WALL_STREAM_H_
#define OPENSWFEAT_SRC_THIN_WALL_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "class_numbers.h"
#include "openswfeat/dimension.h"
#include "openswfeat/thin_wall.h"

namespace openswfeat::internal {

/// @return Nothing if the value is not known.
[[nodiscard]] std::optional<WallType> ToWallType(uint32_t value);

/// Whether an object that shows a dimension begins here.
[[nodiscard]] bool StartsDimension(std::span<const uint8_t> data,
                                   std::size_t at);

/// Reads the wall of the feature that is stored from `begin` to `end`, without
/// its thicknesses. They are dimensions.
///
/// @return WallType::kNone if the feature has no object for a wall.
[[nodiscard]] ThinWall ReadThinWall(std::span<const uint8_t> data,
                                    const StreamClasses& stream_classes,
                                    std::size_t begin, std::size_t end);

/// Sets the thicknesses from the dimensions with these names.
void SetThicknesses(const std::vector<Dimension>& dimensions,
                    std::string_view first, std::string_view second,
                    ThinWall& wall);

/// The only dimension with this name, if its value has the type `T`.
template <typename T>
[[nodiscard]] std::optional<T> FindValue(
    const std::vector<Dimension>& dimensions, std::string_view name) {
  std::optional<T> result;
  for (const auto& dimension : dimensions) {
    if (dimension.name != name) continue;
    const T* value = std::get_if<T>(&dimension.value);
    if (value == nullptr || result) return std::nullopt;
    result = *value;
  }
  return result;
}

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_THIN_WALL_STREAM_H_
