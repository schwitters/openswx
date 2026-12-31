// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_FACE_NUMBERS_H_
#define OPENSWFEAT_SRC_FACE_NUMBERS_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

#include "class_numbers.h"

namespace openswfeat::internal {

/// The objects that begin in a part of a stream, in their order. A class takes
/// a number of its own where it is declared.
struct StoredObjects {
  struct Class {
    std::size_t begin = 0;
    int64_t offset = 0;  // from the first number of the part
  };

  int64_t count = 0;
  std::vector<Class> classes;
};

/// A list of faces as it is stored.
struct FaceList {
  struct Step {
    int64_t offset = 0;
    /// Where the face begins. Nothing for a step inside another one.
    std::optional<std::size_t> face;
  };

  std::size_t begin = 0;  // behind the mark
  /// Behind the last entry that could be read.
  std::size_t end = 0;
  bool is_complete = false;
  StoredObjects objects;
  std::vector<Step> steps;
  /// The numbers of faces that are stored already.
  std::vector<uint32_t> references;
  /// Class numbers of the second objects of the steps, which are a moFR_c.
  std::set<uint32_t> feature_classes;
};

/// The numbers that the first object of a block of lists can have.
struct BlockNumbers {
  int64_t low = 0;
  int64_t high = 0;
  /// Nothing if they were not examined one by one.
  std::optional<std::vector<int64_t>> possible;
};

/// Where the object is that has a list.
struct ListPlace {
  std::size_t block = 0;  // in KnownNumbers::blocks
  int64_t offset = 0;     // from the first object of the block
};

/// What has a number that is certain, with its position.
struct KnownNumbers {
  std::map<uint32_t, std::size_t> faces;
  /// By FaceList::begin. Here, the numbers do not need to be certain.
  std::map<std::size_t, ListPlace> lists;
  std::vector<BlockNumbers> blocks;
  /// Classes that are declared in the lists.
  std::map<uint32_t, std::size_t> classes;
};

/// Finds the faces that a number stands for.
///
/// @param ranges The numbers that each declaration can have.
/// @param lists All lists of the stream in their order.
[[nodiscard]] KnownNumbers FindFaceNumbers(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const std::vector<ClassNumberRange>& ranges,
    const std::vector<FaceList>& lists);

/// Finds the numbers of the objects that have the lists of the same block.
///
/// @param lists FaceList::begin of each, in ascending order.
/// @param used Numbers that some of these objects have, among them the last.
/// @return Nothing if they contradict each other.
[[nodiscard]] std::optional<std::vector<uint32_t>> FindListNumbers(
    const KnownNumbers& known, std::span<const std::size_t> lists,
    std::span<const uint32_t> used);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_FACE_NUMBERS_H_
