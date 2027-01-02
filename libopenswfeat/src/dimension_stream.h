// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_DIMENSION_STREAM_H_
#define OPENSWFEAT_SRC_DIMENSION_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "class_numbers.h"
#include "openswfeat/dimension.h"
#include "openswfeat/feature_tree.h"

namespace openswfeat::internal {

/// A stored value with a name.
struct Parameter {
  KnownObject object;
  std::string name;
  std::size_t value_at = 0;
  /// The object in front of it if it is a dimension of a feature. Sketches
  /// store their parameters without.
  std::optional<KnownObject> dimension;
};

/// Whether objects of the class are dimensions of features.
[[nodiscard]] bool IsDimensionClass(std::string_view name);

/// @param name_at Position of the object with the name.
/// @return Nothing if the object is not a parameter.
[[nodiscard]] std::optional<Parameter> ReadParameter(
    std::span<const uint8_t> data, const TagFinder& tags, std::size_t name_at);

/// Reads a parameter that has no object with a name. SolidWorks keeps such
/// dimensions in sketches.
///
/// @param at Position behind the object of the parameter.
[[nodiscard]] std::optional<Parameter> ReadUnnamedParameter(
    std::span<const uint8_t> data, const TagFinder& tags, std::size_t at);

struct ParameterEnd {
  std::optional<Tolerance> tolerance;
  std::size_t end = 0;
};

/// Reads the fields behind the value of a parameter.
///
/// @return Nothing if the value does not end at `value_end`.
[[nodiscard]] std::optional<ParameterEnd> ReadParameterEnd(
    std::span<const uint8_t> data, std::size_t value_end);

/// A feature that can have dimensions.
struct DimensionOwner {
  std::size_t begin = 0;
  FeatureId id;
  /// Index of the feature in the result. A feature can be stored several times.
  std::size_t feature_index = 0;
  bool is_folder = false;
  bool is_sketch = false;
  bool is_shell = false;
  bool is_revolution = false;
  /// A mitered flange has lengths and factors with the same names.
  bool is_mitered_flange = false;
  /// A cosmetic thread only has a length and a diameter. It can be stored
  /// inside the feature in front of it.
  bool is_thread = false;
  /// A pattern of components gets its number before its dimensions. Nothing is
  /// stored inside it.
  bool is_component_pattern = false;
  /// Whether its ends are in front of the next feature. Nothing is then stored
  /// inside it.
  bool has_ends = false;
  /// Whether features of its class have no dimensions.
  bool has_no_dimensions = false;
  /// Only for a sketch inside of another feature, such as a simple hole: Index
  /// of that feature in the result. Its dimensions follow the sketch.
  std::optional<std::size_t> outer = std::nullopt;
  /// Dimensions of other features can follow. Only those with a number shortly
  /// before that of the feature are its own.
  bool needs_close_number = false;
};

struct OwnedDimensions {
  std::vector<Dimension> dimensions;
  /// Names of the dimensions that cannot be read.
  std::vector<std::string> unreadable;
};

struct DimensionStream {
  /// For each feature.
  std::vector<OwnedDimensions> features;
  /// Number of the dimensions of which the feature is unknown.
  std::size_t without_feature = 0;
};

/// A dimension that features share.
struct SharedParameter {
  Dimension dimension;
  /// The last class that the list declares up to it. Empty if there is none.
  std::string class_name;
  /// Difference between its object number and the number of that class.
  uint32_t number_behind_class = 0;
  /// Such as D1. Only known to be used by sketches.
  bool has_default_name = false;
};

struct SharedParameters {
  std::vector<SharedParameter> parameters;
  /// Object numbers of entries that the stream has stored in front of the list.
  /// Their names are not known.
  std::vector<uint32_t> earlier;
  /// Whether all entries with a name of their own are known.
  bool is_complete = true;
};

/// Shared dimensions by their object number in the stream of the features.
using NumberedDimensions = std::map<uint32_t, Dimension>;

/// @param parameters Those of the stream of the features.
/// @return Without the dimensions of which the number is not certain.
[[nodiscard]] NumberedDimensions NumberSharedDimensions(
    const StreamClasses& classes, const std::vector<Parameter>& parameters,
    std::span<const SharedParameter> shared);

/// Where the stream of the features uses a shared dimension.
struct SharedDimensionUse {
  uint32_t number = 0;
  bool is_angle = false;  // else a length
};

/// Finds the numbers of the dimensions by their uses, because the list does not
/// tell them if an earlier object declares the class.
///
/// @return Empty if more than one solution is possible.
[[nodiscard]] NumberedDimensions NumberSharedDimensionsByUse(
    const SharedParameters& shared, std::span<const SharedDimensionUse> uses);

/// @param classes ResolvedClasses::by_number.
/// @param earlier_classes Declarations of the stream `Contents/Config-N`.
/// @param owners In the order of the stream.
/// @param feature_count Greater than the index of each feature.
/// @param shared The features that use them get them, too.
[[nodiscard]] DimensionStream ReadDimensions(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes,
    const std::vector<ClassDeclaration>& earlier_classes,
    const std::vector<Parameter>& parameters,
    const std::vector<DimensionOwner>& owners, std::size_t feature_count,
    std::span<const SharedParameter> shared = {});

/// Reads the dimensions that features share from the stream
/// `Contents/Config-N`.
///
/// @return Nothing if they cannot be read for certain.
[[nodiscard]] std::optional<SharedParameters> ReadSharedDimensions(
    std::span<const uint8_t> configuration_data);

/// A dimension of a feature in the stream `Contents/Config-N`.
struct PlacedDimension {
  /// Position of the object with its name.
  std::size_t name_at = 0;
  Dimension dimension;
};

/// Reads the dimensions of features that are stored in a part of the stream
/// `Contents/Config-N`, because an equation uses them.
///
/// @return In the order of the stream. What is not certain is left out.
[[nodiscard]] std::vector<PlacedDimension> ReadPlacedDimensions(
    std::span<const uint8_t> configuration_data, std::size_t begin,
    std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_DIMENSION_STREAM_H_
