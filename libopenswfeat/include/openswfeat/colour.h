// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_COLOUR_H_
#define OPENSWFEAT_COLOUR_H_

/// @file
/// @brief Colours that SolidWorks shows.
#include <compare>
#include <cstdint>
#include <optional>
#include <span>

namespace openswfeat {

/// Each component is from 0 to 255.
struct Colour {
  uint8_t red = 0;
  uint8_t green = 0;
  uint8_t blue = 0;
  friend auto operator<=>(const Colour&, const Colour&) = default;
};

/// Reads the colour of a part from its stream `Contents/Config-N`. It applies
/// to everything without a colour of its own.
///
/// @return Nothing unless it is at its known place.
[[nodiscard]] std::optional<Colour> ReadPartColour(
    std::span<const uint8_t> configuration_data);

}  // namespace openswfeat
#endif  // OPENSWFEAT_COLOUR_H_
