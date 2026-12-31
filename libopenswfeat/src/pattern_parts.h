// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_PATTERN_PARTS_H_
#define OPENSWFEAT_SRC_PATTERN_PARTS_H_

// What patterns of features and patterns of components have in common.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "class_numbers.h"
#include "dimension_stream.h"
#include "openswfeat/dimension.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/sketch.h"
#include "reference_stream.h"
#include "vector.h"

namespace openswfeat::internal {

/// Where a pattern or mirror is stored.
struct PatternPlace {
  /// Where the text with its name is.
  std::size_t begin = 0;
  /// Where the next feature begins.
  std::size_t end = 0;
};

/// An axis, or a plane with its normal.
struct Line {
  Vector origin{};
  Vector direction{};
  /// Behind the direction.
  std::size_t end = 0;
};

/// @return Nothing if it has no useful values.
[[nodiscard]] std::optional<Line> ReadAxis(std::span<const uint8_t> data,
                                           const StoredReference& stored);
[[nodiscard]] std::optional<Line> ReadPlane(std::span<const uint8_t> data,
                                            const StoredReference& stored);

[[nodiscard]] Direction ToPatternDirection(const Vector& vector,
                                           bool is_reversed);

/// @return Nothing if it is neither zero nor one.
[[nodiscard]] std::optional<bool> ToFlag(uint32_t value);

/// A dimension of a pattern. The value is absent if it is not certain.
struct PatternSize {
  std::size_t value_end = 0;
  std::optional<DimensionValue> value;
};

/// @param parameters In the order of the stream.
/// @param feature Has its dimensions.
[[nodiscard]] std::vector<PatternSize> ReadSizes(
    const std::vector<Parameter>& parameters, const Feature& feature,
    const PatternPlace& place);

template <typename Value>
[[nodiscard]] const Value* As(const std::optional<DimensionValue>& value) {
  return value ? std::get_if<Value>(&*value) : nullptr;
}

/// @return In metres. Nothing if it is not a length.
[[nodiscard]] std::optional<double> ToLength(
    const std::optional<DimensionValue>& value);

/// Where the first of the three tags of a reference begins.
///
/// @param fields Where the fields behind these tags begin.
[[nodiscard]] std::optional<std::size_t> FindPatternReferenceBegin(
    const TagFinder& tags, std::size_t fields);

/// Finds the tag of the next object that shows a dimension.
[[nodiscard]] std::optional<std::size_t> FindShownDimension(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_PATTERN_PARTS_H_
