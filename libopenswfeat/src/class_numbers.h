// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_CLASS_NUMBERS_H_
#define OPENSWFEAT_SRC_CLASS_NUMBERS_H_

// Finds the classes of objects.
//
// Only the first object of a class shows the name of the class. The others
// have its number, but the number is not stored with the name. It is found by
// counting. The stream starts with the number of its first class, and every
// class and every object takes the next one. What can be recognised for certain
// gives a lower bound for the number of a class. An upper bound also counts
// everything that could be the start of an object by chance. A class is only
// certain if these bounds leave exactly one.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <vector>

namespace openswfeat::internal {

inline constexpr std::size_t kTagSize = 2;
inline constexpr std::size_t kLongTagSize = 6;

/// In the stream `Contents/Config-N`.
inline constexpr uint32_t kFirstNumberOfPart = 2;

/// The caller has to check the size.
[[nodiscard]] uint32_t U16At(std::span<const uint8_t> data, std::size_t at);
[[nodiscard]] uint32_t U32At(std::span<const uint8_t> data, std::size_t at);

/// Objects are only compared with classes of their own kind.
enum class ObjectKind {
  kOther,
  kFeature,
  kParameter,
  kDimension,
};

struct ClassDeclaration {
  std::size_t begin = 0;
  std::size_t end = 0;
  std::string_view name;
  ObjectKind kind = ObjectKind::kOther;
};

/// An object of which the start is known.
struct KnownObject {
  ObjectKind kind = ObjectKind::kOther;
  std::size_t begin = 0;
  std::size_t end = 0;  // of the fields that are known
  /// Position of the object with its name, if it has one.
  std::optional<std::size_t> name_object;
  /// Zero if the class is declared here.
  uint32_t class_number = 0;
  std::size_t declaration = 0;  // only if the class is declared here
};

/// Finds the declarations in a stream. Their names point into `data`.
[[nodiscard]] std::vector<ClassDeclaration> FindDeclarations(
    std::span<const uint8_t> data);

/// Finds the tag of an object that ends at `end`.
class TagFinder {
 public:
  TagFinder(std::span<const uint8_t> data,
            const std::vector<ClassDeclaration>& declarations);
  /// @return The object with `begin`, `class_number` and `declaration`.
  [[nodiscard]] std::optional<KnownObject> EndingAt(std::size_t end) const;

 private:
  std::span<const uint8_t> data_;
  const std::vector<ClassDeclaration>& declarations_;
  std::map<std::size_t, std::size_t> by_end_;
};

/// Both limits are included.
struct ClassNumberRange {
  int64_t low = 0;
  int64_t high = 0;
};

/// Counts the numbers that classes and objects take in a part of the stream.
struct TakenNumbers {
  /// Where they are taken, in ascending order. A class and its first object
  /// have the same position.
  std::vector<std::size_t> certain;
  /// Includes everything that could be the start of an object by chance.
  std::vector<std::size_t> possible;

  /// @return How many are taken from `begin` up to `end`, which is not
  /// included.
  [[nodiscard]] ClassNumberRange CountBetween(std::size_t begin,
                                              std::size_t end) const;
};

struct ResolvedClasses {
  /// For each class number the declarations that it can belong to. Numbers of
  /// classes from other streams are missing.
  std::map<uint32_t, std::vector<std::size_t>> by_number;
  /// The numbers that each declaration can have. Empty if they are not known.
  std::vector<ClassNumberRange> ranges;
  /// Empty if the ranges are.
  TakenNumbers taken;

  /// @return The greatest number that the first class can have, or zero if
  /// nothing is known. Classes and objects of other streams have smaller ones.
  [[nodiscard]] uint32_t FirstNumber() const {
    return ranges.empty() ? 0 : static_cast<uint32_t>(ranges.front().high);
  }
  /// @return Whether the number belongs to another stream for certain.
  [[nodiscard]] bool IsOfOtherStream(uint32_t number) const {
    return !ranges.empty() && number < ranges.front().low;
  }
};

/// The only names that the classes with some numbers can have.
using AllowedClasses = std::map<uint32_t, std::set<std::string_view>>;

/// @param allowed What is known apart from the numbers. It helps to find the
/// other classes, too.
[[nodiscard]] ResolvedClasses ResolveClassNumbers(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const std::vector<KnownObject>& objects,
    const AllowedClasses& allowed = {});

/// The same for the stream `Contents/Config-N`, which starts with its first
/// class.
///
/// @param first_number That of the first class. For a part, it does not depend
/// on the file.
/// @return Nothing if the stream does not start with a class.
[[nodiscard]] ResolvedClasses ResolveConfigurationClasses(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const std::vector<KnownObject>& objects,
    uint32_t first_number = kFirstNumberOfPart,
    const AllowedClasses& allowed = {});

/// The classes that a stream uses. Refers to objects of the caller.
struct StreamClasses {
  const std::vector<ClassDeclaration>& declarations;
  const ResolvedClasses& numbers;
  /// Of the stream of the configuration. Its classes have smaller numbers than
  /// the first class of this stream.
  const std::vector<ClassDeclaration>& earlier_declarations;
};

/// @return All classes that the object can have by its number, or the one that
/// it declares. Empty if the numbers are not known.
[[nodiscard]] std::set<std::string_view> PossibleClasses(
    const StreamClasses& classes, const KnownObject& object);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_CLASS_NUMBERS_H_
