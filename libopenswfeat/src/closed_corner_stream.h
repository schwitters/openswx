// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_CLOSED_CORNER_STREAM_H_
#define OPENSWFEAT_SRC_CLOSED_CORNER_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "face_reader.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/sheet_metal.h"
#include "parent_stream.h"
#include "reference_stream.h"

namespace openswfeat::internal {

/// Reads the closed corners of sheet metal.
class ClosedCornerReader {
 public:
  /// The parameters have to outlive the reader.
  ClosedCornerReader(std::span<const uint8_t> data,
                     const StreamClasses& classes, const FaceReader& faces);

  /// @param known The features in front of this one.
  /// @param begin Where the text with the name of the feature is.
  /// @param end Where the next feature begins.
  /// @return Nothing if the settings or the lists of faces are not certain.
  [[nodiscard]] std::optional<ClosedCorner> Read(std::span<const Feature> known,
                                                 std::size_t begin,
                                                 std::size_t end) const;

 private:
  struct Settings {
    ClosedCorner corner;  // without faces
    /// Number of planes behind the settings, one for each extended face.
    std::size_t planes = 0;
  };

  [[nodiscard]] std::optional<Settings> ReadSettings(std::size_t at,
                                                     std::size_t end) const;
  /// @return Nothing if there is more than one place that fits.
  [[nodiscard]] std::optional<Settings> FindSettings(std::size_t begin,
                                                     std::size_t end) const;
  /// The number in front of a reference, which is that of the faces if it is
  /// the first one in a list.
  [[nodiscard]] std::optional<std::size_t> ReadCount(
      const StoredReference& first) const;
  /// Finds the first of the faces to extend.
  ///
  /// @param count Their number.
  /// @return An index in `references`.
  [[nodiscard]] std::optional<std::size_t> FindFirst(
      std::span<const StoredReference> references, std::size_t count) const;

  std::span<const uint8_t> data_;
  const FaceReader& faces_;
  ParentReader parents_;
  TagFinder tags_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_CLOSED_CORNER_STREAM_H_
