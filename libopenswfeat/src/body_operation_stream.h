// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_BODY_OPERATION_STREAM_H_
#define OPENSWFEAT_SRC_BODY_OPERATION_STREAM_H_

// Reads the features that combine, move, copy and delete whole bodies.
//
// A body is a reference with the faces that it had. Behind these are zeros and
//
//   u32 number of ids, u32 ids, ffffffff or any value in older files, 2 u32
//
// The first id is that of the body. The others are those that it had before.
// See body_stream.cc for where they come from.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "body_stream.h"
#include "class_numbers.h"
#include "face_reader.h"
#include "openswfeat/body_operation.h"
#include "openswfeat/feature_tree.h"
#include "reference_stream.h"

namespace openswfeat::internal {

/// Where a feature with bodies is stored.
struct BodyOperationPlace {
  /// Where the text with its name is, or that of the last mate inside of it.
  /// The fields of the feature are behind the mates.
  std::size_t begin = 0;
  /// Where the next feature begins.
  std::size_t end = 0;
  bool has_mates = false;
  /// The feature in front that has inserted a part.
  std::optional<FeatureId> inserted_part;
};

class BodyOperationReader {
 public:
  /// The parameters have to outlive the reader.
  ///
  /// @param bodies Has the bodies of all features in front.
  BodyOperationReader(std::span<const uint8_t> data,
                      const StreamClasses& classes, const FaceReader& faces,
                      const BodyReader& bodies);

  /// @param feature Has Feature::bodies. The same for the other functions.
  [[nodiscard]] CombineBodies ReadCombine(
      const Feature& feature, const BodyOperationPlace& place) const;
  [[nodiscard]] MoveCopyBodies ReadMove(const Feature& feature,
                                        const BodyOperationPlace& place) const;
  [[nodiscard]] DeleteBodies ReadDeletion(
      const BodyOperationPlace& place) const;

 private:
  /// Reads a movement without selected bodies.
  [[nodiscard]] MoveCopyBodies ReadMoveOfPart(
      const BodyOperationPlace& place) const;
  /// The ids of a body.
  using Ids = std::vector<uint32_t>;

  [[nodiscard]] SelectedBodies Resolve(const std::vector<Ids>& ids) const;
  /// Reads the bodies of a list that is behind its u16 count.
  ///
  /// @param last The last one of `references` that can belong to it.
  /// @param end Where the entry of the last body ends.
  /// @return Nothing if they are not certain.
  [[nodiscard]] std::optional<std::vector<Ids>> ReadList(
      std::span<const StoredReference> references, std::size_t last,
      std::size_t end) const;
  /// Where the objects of a reference begin.
  [[nodiscard]] std::size_t FindBegin(const StoredReference& stored) const;

  std::span<const uint8_t> data_;
  const FaceReader& faces_;
  const BodyReader& bodies_;
  TagFinder tags_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_BODY_OPERATION_STREAM_H_
