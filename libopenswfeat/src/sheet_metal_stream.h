// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_SHEET_METAL_STREAM_H_
#define OPENSWFEAT_SRC_SHEET_METAL_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "class_numbers.h"
#include "dimension_stream.h"
#include "edge_stream.h"
#include "face_reader.h"
#include "openswfeat/feature_tree.h"
#include "openswfeat/sheet_metal.h"
#include "parent_stream.h"
#include "reference_stream.h"

namespace openswfeat::internal {

/// Where a feature of sheet metal is stored.
struct SheetMetalPlace {
  /// Where the text with its name is. Sketches and bends can be stored inside
  /// the feature, so its own fields do not need to follow.
  std::size_t begin = 0;
  /// Where the last of these sketches and bends begins. Same as `begin` if
  /// there are none.
  std::size_t last_part = 0;
  /// Where the next feature begins.
  std::size_t end = 0;
};

struct StoredSheetMetal {
  SheetMetalParameters parameters;
  /// Whether a body uses the parameters of the folder. The relief of the body
  /// itself is then outdated. Absent if it is not certain.
  std::optional<bool> follows_folder;
};

/// What an unfold or a fold has.
struct StoredBendStates {
  /// The numbers of the objects of the bends. Absent if they are not certain.
  std::optional<std::vector<uint32_t>> bends;
  ParentReference fixed_face;
};

/// Reads the features of sheet metal.
class SheetMetalReader {
 public:
  /// The parameters have to outlive the reader.
  ///
  /// @param parameters In the order of the stream.
  SheetMetalReader(std::span<const uint8_t> data, const StreamClasses& classes,
                   const FaceReader& faces,
                   const std::vector<Parameter>& parameters);

  /// @return Nothing if the feature has no dimensions.
  [[nodiscard]] std::optional<StoredSheetMetal> ReadParameters(
      std::string_view class_name, const SheetMetalPlace& place) const;

  /// @return The edges are without FaceStep::feature_index. Nothing if the
  /// settings are not certain.
  [[nodiscard]] std::optional<EdgeFlange> ReadEdgeFlange(
      const SheetMetalPlace& place) const;

  /// @return As above.
  [[nodiscard]] std::optional<MiteredFlange> ReadMiteredFlange(
      const SheetMetalPlace& place) const;

  /// @return As above.
  [[nodiscard]] std::optional<Hem> ReadHem(const SheetMetalPlace& place) const;

  /// @param known The features in front of this one.
  /// @return As above.
  [[nodiscard]] std::optional<SketchedBend> ReadSketchedBend(
      std::span<const Feature> known, const SheetMetalPlace& place) const;

  /// @param known As above.
  [[nodiscard]] StoredBendStates ReadBendStates(
      std::span<const Feature> known, const SheetMetalPlace& place) const;

  /// @param known As above.
  [[nodiscard]] FlatPattern ReadFlatPattern(std::span<const Feature> known,
                                            const SheetMetalPlace& place) const;

 private:
  /// The parameters of a feature with bends that it stores itself, by name.
  struct OwnDimensions {
    const Parameter* radius = nullptr;     // D1
    const Parameter* factor = nullptr;     // D2
    const Parameter* allowance = nullptr;  // D3
    const Parameter* fourth = nullptr;     // D6
    const Parameter* length = nullptr;     // D7
    const Parameter* gap = nullptr;        // D8
    const Parameter* last = nullptr;       // D9
  };

  struct MiteredDimensions {
    OwnDimensions bend;
    const Parameter* start = nullptr;  // the second D2
    const Parameter* end = nullptr;    // the second D3
  };

  /// What all features with bends have in common.
  struct BendFields {
    std::optional<BendAllowance> allowance;
    /// Behind the texts that follow the dimensions.
    std::size_t texts_end = 0;
    /// There are no dimensions of an allowance, as it is that of the sheet.
    bool has_only_common = false;
  };

  /// The numbers of a flange behind its offset.
  struct FlangeNumbers;

  /// The numbers of the objects of bends.
  struct BendList {
    std::size_t begin = 0;
    std::vector<uint32_t> numbers;
  };

  /// Only the last dimension with each name counts, as the bends inside the
  /// feature have the same names.
  [[nodiscard]] OwnDimensions FindOwn(const SheetMetalPlace& place) const;
  /// The same for a mitered flange, which uses two names twice.
  [[nodiscard]] MiteredDimensions FindMitered(
      const SheetMetalPlace& place) const;
  /// @param parameter Can be null.
  [[nodiscard]] std::optional<double> ReadValue(
      const Parameter* parameter) const;
  [[nodiscard]] std::optional<std::size_t> FindTextsEnd(std::size_t begin,
                                                        std::size_t end) const;
  [[nodiscard]] std::optional<BendFields> ReadBendFields(
      const OwnDimensions& own, std::size_t end) const;
  /// @param end Where the feature ends.
  [[nodiscard]] std::optional<FlangeNumbers> ReadFlangeNumbers(
      std::size_t at, std::size_t end) const;
  [[nodiscard]] std::optional<FlangeNumbers> FindFlangeNumbers(
      const OwnDimensions& own, std::size_t begin, std::size_t end) const;
  /// Finds the dimension behind the offset. Null if there is none.
  [[nodiscard]] const Parameter* FindRenamedLength(
      const Parameter& offset, const SheetMetalPlace& place) const;
  /// Whether a flange has the radius and the allowance of the sheet, and no
  /// dimensions of an allowance.
  [[nodiscard]] bool HasOnlyCommonValues(const OwnDimensions& own) const;
  /// Reads the fields of a hem. They are only found without the dimensions of
  /// an allowance if it has the allowance of the sheet.
  [[nodiscard]] std::optional<BendFields> ReadHemFields(
      const OwnDimensions& own) const;
  void ReadRelief(const OwnDimensions& own, bool is_folder, std::size_t flag_at,
                  std::size_t text_at, SheetMetalParameters& parameters) const;
  /// @param at Behind the last text of the feature.
  [[nodiscard]] std::optional<bool> ReadFollowsFolder(std::size_t at) const;
  /// Sets the relief of a hem. It is behind the last dimension.
  [[nodiscard]] bool ReadHemRelief(const OwnDimensions& own, std::size_t end,
                                   std::optional<BendRelief>& relief) const;
  [[nodiscard]] ReplacedEdges ReadEdges(std::size_t begin,
                                        std::size_t end) const;
  /// The object of a reference with the kind of what it refers to, such as
  /// moCompEdge_c.
  [[nodiscard]] std::optional<KnownObject> FindComponent(
      const StoredReference& stored) const;
  /// Reads the edges of a mitered flange.
  ///
  /// @param begin Where the last dimension is.
  [[nodiscard]] ReplacedEdges ReadChain(const SheetMetalPlace& place,
                                        std::size_t begin) const;
  /// Finds the list of numbers that ends at `end`.
  [[nodiscard]] std::optional<BendList> ReadBendList(std::size_t begin,
                                                     std::size_t end) const;
  /// Where the first of the two tags of a reference begins.
  [[nodiscard]] std::optional<std::size_t> FindBegin(
      const StoredReference& stored) const;
  /// The first reference to a face.
  [[nodiscard]] std::optional<StoredReference> FindFace(
      const SheetMetalPlace& place) const;

  std::span<const uint8_t> data_;
  StreamClasses classes_;
  const FaceReader& faces_;
  const std::vector<Parameter>& parameters_;
  ParentReader parents_;
  TagFinder tags_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_SHEET_METAL_STREAM_H_
