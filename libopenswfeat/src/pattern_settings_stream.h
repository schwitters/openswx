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
#include "reference_stream.h"

namespace openswfeat::internal {

/// Where a pattern or mirror is stored.
struct PatternPlace {
  /// Where the text with its name is.
  std::size_t begin = 0;
  /// Where the next feature begins.
  std::size_t end = 0;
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

  /// @param features As above. Only the last one can have
  /// Feature::repeated_features.
  /// @return Nothing if the plane is not certain.
  [[nodiscard]] std::optional<Mirror> ReadMirror(
      std::span<const Feature> features, const PatternPlace& place) const;

 private:
  /// A dimension of the feature. The value is absent if it is not certain.
  struct Size {
    std::size_t value_end = 0;
    std::optional<DimensionValue> value;
  };

  /// What is in front of the first direction of a linear pattern.
  struct LinearHead {
    bool first_is_reversed = false;
    bool second_is_reversed = false;
    /// How many of the four dimensions are missing in front of the others.
    std::size_t missing_in_front = 0;
  };

  [[nodiscard]] std::vector<Size> ReadSizes(const Feature& feature,
                                            const PatternPlace& place) const;
  /// Where the first of the three tags of a reference begins.
  [[nodiscard]] std::optional<std::size_t> FindBegin(
      const StoredReference& stored) const;
  [[nodiscard]] bool BeginsAt(const StoredReference& stored,
                              std::size_t at) const;
  [[nodiscard]] std::optional<LinearHead> ReadLinearHead(
      const StoredReference& reference, std::span<const Size> spacings) const;
  [[nodiscard]] std::optional<CircularPattern> ReadCircularTail(
      std::size_t at, std::size_t end, std::span<const Size> first,
      std::span<const Size> last) const;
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
