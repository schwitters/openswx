// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_PARENT_STREAM_H_
#define OPENSWFEAT_SRC_PARENT_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "class_numbers.h"
#include "face_reader.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/parent_reference.h"
#include "reference_stream.h"

namespace openswfeat::internal {

/// Whether features of this class are reference geometry with parents.
[[nodiscard]] bool HasParents(std::string_view class_name);

/// Reads what reference geometry refers to.
class ParentReader {
 public:
  /// The parameters have to outlive the reader.
  ///
  /// @param chains Of an assembly, or null.
  ParentReader(std::span<const uint8_t> data, const StreamClasses& classes,
               const FaceReader& faces,
               const ComponentChains* chains = nullptr);

  /// @param known The features in front of this one. It cannot refer to others.
  /// @param begin Where the text with the name of the feature is.
  /// @param end Where the next feature begins.
  /// @return The references in the order of the stream.
  [[nodiscard]] std::vector<ParentReference> Read(
      std::span<const Feature> known, std::size_t begin, std::size_t end) const;

  /// Reads the face or plane that a plane sketch is on. In an assembly, it can
  /// be in a component.
  ///
  /// @param known, begin, end As above.
  /// @return Nothing if it cannot be read for certain. ParentReference::face is
  /// empty if only the feature of the face is known.
  [[nodiscard]] std::optional<ParentReference> ReadSketchPlane(
      std::span<const Feature> known, std::size_t begin, std::size_t end) const;

  /// What a reference to a part of a body refers to, as far as it is certain.
  [[nodiscard]] ParentType FindType(const StoredReference& stored) const;

  /// @param known As above.
  /// @param stored Is known to be a reference to a face.
  [[nodiscard]] static ParentReference ToFace(std::span<const Feature> known,
                                              const StoredReference& stored);

  /// @param known As above.
  /// @param end Where the next feature begins.
  [[nodiscard]] ParentReference ToParent(std::span<const Feature> known,
                                         StoredReference stored,
                                         std::size_t end) const;

 private:
  [[nodiscard]] std::optional<ParentReference> ToPlaneOfComponent(
      std::span<const Feature> known, StoredReference stored,
      bool is_face) const;

  std::span<const uint8_t> data_;
  const StreamClasses& classes_;
  const FaceReader& faces_;
  const ComponentChains* chains_;
  TagFinder tags_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_PARENT_STREAM_H_
