// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_FEATURE_NUMBERS_H_
#define OPENSWFEAT_SRC_FEATURE_NUMBERS_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "openswfeat/feature_tree.h"

namespace openswfeat::internal {

/// A feature as it is stored.
struct FeaturePlace {
  std::size_t begin = 0;
  /// Where the next feature begins.
  std::size_t end = 0;
  /// Position of the text with the name.
  std::size_t name_text = 0;
  /// Index of the feature in the result. A feature can be stored several times.
  std::size_t feature_index = 0;
  FeatureId id;
  /// False only if it is known that patterns do not repeat such features.
  bool can_be_repeated = false;
  /// False only if it is known that it is no sketch that others can use.
  bool can_be_sketch = false;
  /// False only if it is known that it is no bend of sheet metal.
  bool can_be_bend = false;
  /// Whether parts that are stored behind it are its own for certain.
  /// Sketches and threads can be stored inside the feature that they belong
  /// to. Its other parts then follow them.
  bool has_own_parts = false;
};

/// @return The place without its positions and the index.
[[nodiscard]] FeaturePlace ToFeaturePlace(const Feature& feature);

/// Finds features by the numbers that other objects refer to them with. These
/// are not the numbers that a FeatureId has.
///
/// Also works for other objects if each of them has a place.
class FeatureNumbers {
 public:
  /// @param places In the order of the stream.
  FeatureNumbers(std::span<const uint8_t> data,
                 const std::vector<ClassDeclaration>& declarations,
                 const ResolvedClasses& classes,
                 std::vector<FeaturePlace> places);

  /// @param position Only features in front of it are found.
  /// @param can_be One of the members of FeaturePlace with such a name. Others
  /// are not found.
  /// @param likely The place to choose if the number fits to several ones.
  /// @return Index of the feature in the result, or nothing if it is not
  /// certain. What is found helps to find others.
  [[nodiscard]] std::optional<std::size_t> Find(
      uint32_t number, std::size_t position, bool FeaturePlace::* can_be,
      std::optional<std::size_t> likely = std::nullopt);

 private:
  /// The number of a class or an object with a known position.
  struct Point {
    std::size_t position = 0;
    int64_t number = 0;
    /// It is a feature that Find has found.
    bool is_found = false;
    bool is_class = false;
  };

  void CollectOwnNumbers(std::span<const uint8_t> data);
  void RemoveContradictions();
  /// @return The first number that is taken at the position of a point. A class
  /// has it if one is declared there.
  [[nodiscard]] int64_t FirstNumberAt(const Point& point) const;
  /// @return Whether what is stored in between does not allow both numbers.
  [[nodiscard]] bool Contradict(const Point& a, const Point& b) const;
  /// @return The numbers that a feature can have by the known ones around it.
  [[nodiscard]] ClassNumberRange NumbersOf(const FeaturePlace& place) const;

  std::vector<FeaturePlace> places_;
  /// Of the first class. Objects of other streams have smaller numbers.
  uint32_t first_number_ = 0;
  /// The places that say that they have a number.
  std::map<uint32_t, std::set<std::size_t>> own_numbers_;
  /// Where the objects are that declare their class.
  std::map<uint32_t, std::size_t> declaring_objects_;
  std::vector<Point> points_;
  std::set<std::size_t> declarations_;  // where classes are declared
  TakenNumbers taken_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_FEATURE_NUMBERS_H_
