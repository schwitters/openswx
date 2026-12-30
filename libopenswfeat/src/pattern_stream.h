// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_PATTERN_STREAM_H_
#define OPENSWFEAT_SRC_PATTERN_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <vector>

#include "class_numbers.h"
#include "openswfeat/feature_tree.h"

namespace openswfeat::internal {

/// Whether features of this class repeat others.
[[nodiscard]] bool RepeatsFeatures(std::string_view class_name);

/// A feature as it is stored.
struct FeaturePlace {
  std::size_t begin = 0;
  /// Where the next feature begins.
  std::size_t end = 0;
  /// Index of the feature in the result. A feature can be stored several times.
  std::size_t feature_index = 0;
  FeatureId id;
  /// False only if it is known that patterns do not repeat such features.
  bool can_be_repeated = false;
  /// Whether parts that are stored behind it are its own for certain.
  /// Sketches and threads can be stored inside the feature that they belong
  /// to. Its other parts then follow them.
  bool has_own_parts = false;
};

/// @param end Where the next feature begins.
[[nodiscard]] FeaturePlace ToFeaturePlace(const Feature& feature,
                                          std::size_t feature_index,
                                          std::size_t begin, std::size_t end);

/// Finds features by the numbers that other objects refer to them with. These
/// are not the numbers that a FeatureId has.
class FeatureNumbers {
 public:
  /// @param places In the order of the stream.
  FeatureNumbers(std::span<const uint8_t> data,
                 const std::vector<ClassDeclaration>& declarations,
                 const ResolvedClasses& classes,
                 std::vector<FeaturePlace> places);

  /// @param position Only features in front of it are found.
  /// @return Index of the feature in the result, or nothing if it is not
  /// certain.
  [[nodiscard]] std::optional<std::size_t> Find(uint32_t number,
                                                std::size_t position) const;

 private:
  /// The number of an object with a known position.
  struct Point {
    std::size_t position = 0;
    int64_t number = 0;
  };

  void CollectOwnNumbers(std::span<const uint8_t> data);

  std::vector<FeaturePlace> places_;
  /// The places that say that they have a number.
  std::map<uint32_t, std::set<std::size_t>> own_numbers_;
  /// Where the objects are that declare their class.
  std::map<uint32_t, std::size_t> declaring_objects_;
  std::vector<Point> points_;
};

/// Reads the numbers of the objects that a pattern repeats.
///
/// @param data The part of the stream with the pattern.
/// @return Nothing if the list is not where it is expected.
[[nodiscard]] std::optional<std::vector<uint32_t>> ReadRepeatedNumbers(
    std::span<const uint8_t> data);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_PATTERN_STREAM_H_
