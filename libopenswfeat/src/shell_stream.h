// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SHELL_STREAM_H_
#define OPENSWFEAT_SRC_SHELL_STREAM_H_

// Reads shells. Behind the name follow
//
//   list of the removed faces, dimension of the thickness, u8 direction,
//   list of the faces with a thickness of their own, list of their dimensions
//
// A list is the tag of its class, the same for all of them, and a u16 count.
// The last one can be a u16 zero instead if it is empty.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "dimension_stream.h"
#include "face_reader.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/shell.h"
#include "parent_stream.h"
#include "reference_stream.h"

namespace openswfeat::internal {

/// Where a shell is stored.
struct ShellPlace {
  /// Where the text with its name is.
  std::size_t begin = 0;
  /// Where the next feature begins.
  std::size_t end = 0;
};

class ShellReader {
 public:
  /// The parameters have to outlive the reader.
  ///
  /// @param parameters In the order of the stream.
  ShellReader(std::span<const uint8_t> data, const StreamClasses& classes,
              const FaceReader& faces,
              const std::vector<Parameter>& parameters);

  /// @param features The feature itself is the last one. Has its dimensions.
  [[nodiscard]] Shell Read(std::span<const Feature> features,
                           const ShellPlace& place) const;

 private:
  struct List {
    std::size_t begin = 0;
    uint32_t tag = 0;
    std::size_t count = 0;
    /// Where its first entry begins.
    std::size_t end = 0;
  };

  [[nodiscard]] std::vector<const Parameter*> FindOwn(
      const ShellPlace& place) const;
  /// @return Nothing if there is no list at `at`.
  [[nodiscard]] std::optional<List> ReadList(std::size_t at,
                                             std::size_t end) const;
  /// @param end Where the first dimension begins.
  [[nodiscard]] std::optional<List> FindRemovedFaces(std::size_t begin,
                                                     std::size_t end) const;
  /// Finds the list of the faces with a thickness of their own.
  ///
  /// @param tag Of the other lists.
  /// @param begin Where the value of the first dimension ends.
  /// @param end Where the next dimension or feature begins.
  [[nodiscard]] std::optional<List> FindOtherFaces(uint32_t tag,
                                                   std::size_t begin,
                                                   std::size_t end) const;
  /// @param known The features in front of the shell.
  /// @param end Where the faces of the list have ended.
  [[nodiscard]] std::optional<std::vector<ParentReference>> ReadFaces(
      std::span<const Feature> known, const List& list, std::size_t end) const;

  std::span<const uint8_t> data_;
  const FaceReader& faces_;
  const std::vector<Parameter>& parameters_;
  ParentReader parents_;
  TagFinder tags_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SHELL_STREAM_H_
