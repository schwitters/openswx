// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_FILLET_STREAM_H_
#define OPENSWFEAT_SRC_FILLET_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "dimension_stream.h"
#include "face_reader.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/fillet.h"
#include "parent_stream.h"
#include "reference_stream.h"

namespace openswfeat::internal {

/// Where a fillet or chamfer is stored.
struct FilletPlace {
  /// Where the text with its name is.
  std::size_t begin = 0;
  /// Where the next feature begins.
  std::size_t end = 0;
  /// Positions of kFacesMark of the edges in Feature::replaced_edges.
  std::vector<std::size_t> edge_marks;
};

/// Reads the types and sizes of fillets and chamfers.
class FilletReader {
 public:
  /// The parameters have to outlive the reader.
  ///
  /// @param parameters In the order of the stream.
  FilletReader(std::span<const uint8_t> data, const StreamClasses& classes,
               const FaceReader& faces,
               const std::vector<Parameter>& parameters);

  /// @param features The feature itself is the last one. Has its dimensions and
  /// edges.
  /// @return Nothing if the type is not certain.
  [[nodiscard]] std::optional<Fillet> ReadFillet(
      std::span<const Feature> features, const FilletPlace& place) const;

  /// @param features As above.
  /// @return Nothing if the distances are not certain.
  [[nodiscard]] std::optional<Chamfer> ReadChamfer(
      std::span<const Feature> features, const FilletPlace& place) const;

 private:
  /// A dimension of the feature with the references behind it.
  struct Size {
    std::size_t begin = 0;
    std::size_t value_end = 0;
    DimensionValue value;
    std::vector<StoredReference> references;
  };
  /// Dimensions that belong together. Only the first one has references.
  using Group = std::span<const Size>;

  /// What is known about the feature that is read.
  struct Context {
    /// The feature itself is the last one.
    std::span<const Feature> features;
    const FilletPlace& place;
    /// The numbers of the objects that are the replaced edges. Empty if they
    /// are not certain.
    std::vector<uint32_t> edge_numbers;
  };

  /// @param references_end No references behind it are taken.
  /// @return Nothing if a dimension cannot be read for certain.
  [[nodiscard]] std::optional<std::vector<Size>> ReadSizes(
      const Feature& feature, const FilletPlace& place,
      std::size_t references_end) const;
  [[nodiscard]] Fillet ReadVariableFillet(const Context& context) const;
  [[nodiscard]] bool ReadVariableSize(const Context& context, Group group,
                                      std::size_t end, Fillet& fillet) const;
  [[nodiscard]] std::vector<std::vector<ParentReference>> ReadFaceSets(
      std::span<const Feature> features, std::size_t begin,
      std::size_t end) const;
  [[nodiscard]] EdgeSelection ReadSelection(
      const Context& context, const StoredReference& stored) const;
  [[nodiscard]] std::vector<uint32_t> FindEdgeNumbers(
      const FilletPlace& place) const;
  [[nodiscard]] std::optional<std::size_t> FindEdge(
      const Context& context, const StoredReference& stored) const;
  /// Where the objects of a reference begin.
  [[nodiscard]] std::optional<std::size_t> FindBegin(
      const StoredReference& stored) const;

  std::span<const uint8_t> data_;
  const FaceReader& faces_;
  const std::vector<Parameter>& parameters_;
  ParentReader parents_;
  TagFinder tags_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_FILLET_STREAM_H_
