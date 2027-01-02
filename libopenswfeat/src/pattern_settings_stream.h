// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_PATTERN_SETTINGS_STREAM_H_
#define OPENSWFEAT_SRC_PATTERN_SETTINGS_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "dimension_stream.h"
#include "face_reader.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/pattern.h"
#include "parent_stream.h"
#include "pattern_parts.h"
#include "reference_stream.h"

namespace openswfeat::internal {

struct StoredSketchPattern {
  SketchPattern pattern;
  /// The sketch with the points.
  uint32_t sketch = 0;
};

/// Reads where patterns and mirrors repeat features.
class PatternReader {
 public:
  /// The parameters have to outlive the reader.
  ///
  /// @param parameters In the order of the stream.
  PatternReader(std::span<const uint8_t> data, const StreamClasses& classes,
                const FaceReader& faces,
                const std::vector<Parameter>& parameters);

  /// @param features The feature itself is the last one. Has its dimensions.
  /// @return Nothing if the pattern has no dimensions.
  [[nodiscard]] std::optional<LinearPattern> ReadLinear(
      std::span<const Feature> features, const PatternPlace& place) const;

  /// @param features As above.
  /// @return Nothing if the axis is not certain.
  [[nodiscard]] std::optional<CircularPattern> ReadCircular(
      std::span<const Feature> features, const PatternPlace& place) const;

  /// @return Nothing if the sketch or the point is not certain.
  [[nodiscard]] std::optional<StoredSketchPattern> ReadSketch(
      const PatternPlace& place) const;

  /// @param features As above.
  /// @return Nothing if the area that it fills is not certain.
  [[nodiscard]] std::optional<FillPattern> ReadFill(
      std::span<const Feature> features, const PatternPlace& place) const;

  /// @param features As above. Only the last one can have
  /// Feature::repeated_features.
  /// @return Nothing if the plane is not certain.
  [[nodiscard]] std::optional<Mirror> ReadMirror(
      std::span<const Feature> features, const PatternPlace& place) const;

 private:
  /// What is in front of the first direction of a linear pattern.
  struct LinearHead {
    bool first_is_reversed = false;
    bool second_is_reversed = false;
    /// How many of the four dimensions are missing in front of the others.
    /// Absent if this is not certain.
    std::optional<std::size_t> missing_in_front;
  };

  /// What a fill pattern fills.
  struct FillArea {
    FillLayout layout = FillLayout::kPerforation;
    /// Position and number of the boundaries among the references.
    std::size_t first = 0;
    std::size_t count = 0;
    /// Where the dimensions behind them begin.
    std::size_t sizes_begin = 0;
  };

  [[nodiscard]] std::optional<FillArea> FindFillArea(
      std::span<const uint8_t> data,
      std::span<const StoredReference> references) const;
  /// @return Null if it is not certain.
  [[nodiscard]] const StoredReference* FindFillDirection(
      std::span<const uint8_t> data,
      std::span<const StoredReference> references, std::size_t begin) const;
  [[nodiscard]] bool BeginsAt(const StoredReference& stored,
                              std::size_t at) const;
  [[nodiscard]] std::optional<LinearHead> ReadLinearHead(
      const StoredReference& reference,
      std::span<const PatternSize> spacings) const;
  [[nodiscard]] std::optional<CircularPattern> ReadCircularTail(
      std::size_t at, std::size_t end, std::span<const PatternSize> first,
      std::span<const PatternSize> last) const;
  [[nodiscard]] std::optional<Mirror> ReadBodyMirror(
      std::span<const Feature> known, const PatternPlace& place) const;

  std::span<const uint8_t> data_;
  const FaceReader& faces_;
  const std::vector<Parameter>& parameters_;
  ParentReader parents_;
  TagFinder tags_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_PATTERN_SETTINGS_STREAM_H_
