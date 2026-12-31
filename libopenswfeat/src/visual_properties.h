// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_VISUAL_PROPERTIES_H_
#define OPENSWFEAT_SRC_VISUAL_PROPERTIES_H_

// Reads objects of the class moVisualProperties_c, which describe how something
// looks. Texts are as in Cursor::Text():
//
//   colour, u32, colour, 2 texts, 6 f64, u32 has_light,
//   with light: 104 bytes, text, 42 or 46 bytes; else 20 bytes
//   text, u32, u32 has_appearance,
//   with appearance: 8 bytes, text, 81 bytes, text, 12 bytes, text, 76 bytes,
//     newer files: text, 4 bytes
//     still newer files: 3 texts, 92 bytes
//   text, 4 or 8 bytes, text, 8 bytes, text, 20 bytes, newer files: u32 zero
//
// A colour is a u32 0x00bbggrr. The second one is that of the edges.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "object_stream.h"
#include "openswfeat/colour.h"
#include "openswfeat/feature_id.h"

namespace openswfeat::internal {

/// The object does not say which layout it has. It is the same for all objects
/// of a stream.
struct VisualLayout {
  bool has_long_light = false;
  bool has_first_addition = false;
  bool has_second_addition = false;
  bool has_second_number = false;
  bool has_end = false;
};

inline constexpr std::size_t kVisualLayoutCount = 32;
[[nodiscard]] std::array<VisualLayout, kVisualLayoutCount> VisualLayouts();

/// Reads the fields behind the tag. The cursor fails if they do not fit.
Colour ReadVisualProperties(Cursor& in, const VisualLayout& layout);

struct FeatureColour {
  FeatureId id;
  Colour colour;
  bool operator==(const FeatureColour&) const = default;
};
/// Reads the colours of the features from the stream `Contents/Config-N`.
///
/// They follow an object with the size of the part:
///
///   moTransRefPlaneData_c, 6 u32, u8 has_size, 10 f64 if it is 1, u32,
///   u32 count, for each: u32 feature, object moVisualProperties_c
///
/// Two u32 that are zero or one, and 8 zeros are behind the last one.
///
/// @return Nothing if they cannot be read for certain.
[[nodiscard]] std::optional<std::vector<FeatureColour>> ReadFeatureColours(
    std::span<const uint8_t> configuration_data);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_VISUAL_PROPERTIES_H_
