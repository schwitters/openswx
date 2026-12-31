// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_COMPONENT_PATTERN_STREAM_H_
#define OPENSWFEAT_SRC_COMPONENT_PATTERN_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "class_numbers.h"
#include "component_stream.h"
#include "dimension_stream.h"
#include "face_reader.h"
#include "openswfeat/component_pattern.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/pattern.h"
#include "parent_stream.h"
#include "pattern_parts.h"
#include "reference_stream.h"

namespace openswfeat::internal {

/// Whether features of the class repeat components of an assembly.
[[nodiscard]] bool RepeatsComponents(std::string_view class_name);

struct ComponentPattern {
  /// Absent if the seeds cannot be read.
  std::optional<RepeatedComponents> components;
  /// At most one of them. Absent if it is not certain, and for other patterns.
  std::optional<LinearPattern> linear;
  std::optional<CircularPattern> circular;
  std::optional<Mirror> mirror;
  /// False if LinearPattern::second_repeats_only_seed is not certain.
  bool is_only_seed_known = true;
  bool operator==(const ComponentPattern&) const = default;
};

/// Whether everything is known that a pattern of this class has.
[[nodiscard]] bool IsComplete(const ComponentPattern& pattern,
                              std::string_view class_name);

struct PlacedReference {
  StoredReference stored;
  /// Where the fields behind its tags begin.
  std::size_t begin = 0;
  /// Where the fields of the next reference or the feature end.
  std::size_t end = 0;
  /// It refers to an edge or a face of a component, for example.
  bool is_in_component = false;
};

/// Reads patterns and mirrors of components.
class ComponentPatternReader {
 public:
  /// The parameters have to outlive the reader.
  ///
  /// @param parameters In the order of the stream.
  /// @param components Those of the same configuration.
  ComponentPatternReader(std::span<const uint8_t> data,
                         const StreamClasses& classes, const FaceReader& faces,
                         const std::vector<Parameter>& parameters,
                         const std::vector<StoredComponent>& components);

  /// @param features The feature itself is the last one. Has its dimensions.
  [[nodiscard]] ComponentPattern Read(std::span<const Feature> features,
                                      const PatternPlace& place) const;

 private:
  /// The dimensions and the reference of a direction or axis.
  struct StoredDirection {
    std::optional<uint32_t> count;
    /// The distance or the angle.
    PatternSize spacing;
    Line line;
    bool is_reversed = false;
    ParentReference reference;
    /// What follows the second time that the line is stored.
    std::size_t tail = 0;
    /// Where the next direction or the next feature begins.
    std::size_t end = 0;
    std::vector<PatternSize> more_sizes;
  };

  struct StoredMirror {
    Mirror mirror;
    /// Behind the numbers of the plane.
    std::size_t end = 0;
  };

  /// @return Nothing if one of them is not certain.
  [[nodiscard]] std::optional<std::vector<StoredDirection>> ReadDirections(
      std::span<const Feature> features, const PatternPlace& place) const;
  [[nodiscard]] std::optional<StoredDirection> ReadDirection(
      std::span<const Feature> known, std::span<const PatternSize> sizes,
      std::span<const PlacedReference> references, std::size_t end) const;
  [[nodiscard]] std::optional<LinearDirection> ToLinearDirection(
      std::span<const Feature> known, const StoredDirection& stored) const;
  [[nodiscard]] std::optional<LinearPattern> ReadLinear(
      std::span<const Feature> features, const PatternPlace& place) const;
  [[nodiscard]] std::optional<CircularPattern> ReadCircular(
      std::span<const Feature> features, const PatternPlace& place) const;
  [[nodiscard]] std::optional<StoredMirror> ReadMirror(
      std::span<const Feature> known, std::size_t begin, std::size_t end) const;
  /// @return ParentType::kUnknown if it is in a component.
  [[nodiscard]] ParentReference ToParent(std::span<const Feature> known,
                                         const PlacedReference& reference,
                                         std::size_t end) const;

  std::span<const uint8_t> data_;
  const FaceReader& faces_;
  const std::vector<Parameter>& parameters_;
  const std::vector<StoredComponent>& components_;
  ParentReader parents_;
  TagFinder tags_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_COMPONENT_PATTERN_STREAM_H_
