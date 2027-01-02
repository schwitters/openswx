// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_FEATURE_STREAM_H_
#define OPENSWFEAT_SRC_FEATURE_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "dimension_stream.h"
#include "openswfeat/feature_tree.h"

namespace openswfeat::internal {

struct FeatureStream {
  std::vector<Feature> features;
  /// Number of the features in the stream of the configuration of which the
  /// place is not certain. They are not in `features`.
  std::size_t features_without_place = 0;
  /// Number of the dimensions of which the feature is unknown.
  std::size_t dimensions_without_feature = 0;
  /// Number of the extrusions without a feature, and of the extruded features
  /// without an extrusion.
  std::size_t unreadable_extrusions = 0;
  /// The same for revolutions.
  std::size_t unreadable_revolutions = 0;
  /// Number of the fillets and chamfers of which edges cannot be read.
  std::size_t unreadable_edges = 0;
  /// Number of the fillets and chamfers whose type or sizes are not certain.
  std::size_t incomplete_fillets = 0;
  /// Number of the patterns and mirrors of which features cannot be read.
  std::size_t unreadable_patterns = 0;
  /// Number of the linear and circular patterns and mirrors of which other
  /// values are not certain.
  std::size_t incomplete_patterns = 0;
  /// Number of the patterns and mirrors of components of which some values are
  /// not certain.
  std::size_t incomplete_component_patterns = 0;
  /// Number of the features of sheet metal of which some values are not
  /// certain.
  std::size_t incomplete_sheet_metal = 0;
  /// Number of the shells of which some values are not certain.
  std::size_t incomplete_shells = 0;
  std::size_t incomplete_scales = 0;
  std::size_t incomplete_helices = 0;
  std::size_t unreadable_point_curves = 0;
  std::size_t incomplete_wraps = 0;
  std::size_t incomplete_form_tools = 0;
  /// The same for sweeps and lofts.
  std::size_t incomplete_sweeps = 0;
  /// Number of the simple holes of which some values are not certain.
  std::size_t incomplete_simple_holes = 0;
  /// Number of the features that combine, move, copy or delete bodies and of
  /// which some values are not certain.
  std::size_t incomplete_body_operations = 0;
  /// Number of the reference planes, axes, points and coordinate systems that
  /// cannot be read.
  std::size_t unreadable_reference_geometry = 0;
  /// Number of these features with a parent that cannot be read.
  std::size_t unreadable_parents = 0;
  /// Whether features can change components.
  bool is_assembly = false;
  /// Number of the features of which the bodies are not certain. An assembly
  /// has no such lists.
  std::size_t unreadable_bodies = 0;
  /// Number of the features of an assembly of which the components that they
  /// change are not certain.
  std::size_t unreadable_affected_components = 0;
  /// Number of the features of which the sketches are not certain.
  std::size_t unreadable_sketch_uses = 0;
  /// Number of the holes of the hole wizard that cannot be read.
  std::size_t unreadable_holes = 0;
  /// Number of the other ones whose type, dimensions or start is not certain.
  std::size_t incomplete_holes = 0;
  /// Number of the cosmetic threads that cannot be read.
  std::size_t unreadable_threads = 0;
  /// Number of the plane sketches that cannot be read.
  std::size_t unreadable_sketches = 0;
  /// Number of the plane sketches of which the constraints cannot be read.
  std::size_t unreadable_constraints = 0;
  /// Number of the plane sketches that are stored without their geometry.
  std::size_t sketches_without_geometry = 0;
};

enum class StreamKind {
  /// `Contents/Config-N-ResolvedFeatures`
  kFeatures,
  /// `Contents/Config-N` of a part. It has the features that its equations
  /// need.
  kConfiguration,
};

/// Reads the features of a stream.
///
/// @param configuration_data The stream `Contents/Config-N`. It declares
/// classes that `data` uses. Without it, some dimensions cannot be read.
/// @param known Features that get the same index in the result. Those of the
/// stream replace the ones with the same number and name.
/// @return Nothing if there are no features.
[[nodiscard]] std::optional<FeatureStream> ReadFeatureStream(
    std::span<const uint8_t> data,
    std::span<const uint8_t> configuration_data = {},
    StreamKind kind = StreamKind::kFeatures, std::vector<Feature> known = {});

/// The objects of a stream that have a name.
struct NamedStream {
  std::vector<ClassDeclaration> declarations;
  ResolvedClasses classes;
  std::vector<KnownObject> features;
  std::vector<Parameter> parameters;
};

/// Reads a stream that starts with its first object and declares all of its
/// classes itself, such as `Contents/Definition` of a drawing without the
/// fields in front.
///
/// @return Nothing if there are no named objects. They refer to `data`.
[[nodiscard]] std::optional<NamedStream> ReadNamedStream(
    std::span<const uint8_t> data);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_FEATURE_STREAM_H_
