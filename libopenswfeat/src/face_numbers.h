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

/// What has a number that is certain, with its position.
struct KnownNumbers {
  std::map<uint32_t, std::size_t> faces;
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

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_FACE_NUMBERS_H_
