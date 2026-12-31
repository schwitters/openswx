// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_PARENT_REFERENCE_H_
#define OPENSWFEAT_PARENT_REFERENCE_H_

/// @file
/// @brief What the user selected to make a feature.
#include <optional>
#include <vector>

#include "openswfeat/component_reference.h"
#include "openswfeat/edge.h"
#include "openswfeat/extrusion.h"
#include "openswfeat/face_step.h"
#include "openswfeat/feature_id.h"

namespace openswfeat {

enum class ParentType {
  /// Not certain, or something else.
  kUnknown,
  /// A whole feature, such as a plane or an axis.
  kFeature,
  /// A point or a curve of a sketch. Which one is not read.
  kSketchGeometry,
  /// These three belong to a body.
  kFace,
  kEdge,
  kVertex,
};

struct ParentReference {
  ParentType type = ParentType::kUnknown;
  /// The feature itself, the sketch, or the feature that made the face. Absent
  /// for edges and vertices, and if it cannot be read for certain.
  std::optional<FeatureId> feature_id;
  /// Only for a face, see LimitReference::face.
  std::vector<FaceStep> face;
  /// Only for an edge. Absent if one of its faces cannot be read for certain.
  std::optional<Edge> edge;
  /// Only for a vertex. Absent if it cannot be read for certain.
  std::optional<Point> point;
  /// In an assembly, the path to the component that this is on, as in
  /// AffectedComponent::path. Empty if this is not on a component.
  std::vector<ComponentReference> component = {};
  /// The features are those of the document of the component, and
  /// FaceStep::feature_index is absent. False if a feature of the assembly has
  /// made the face of the component, such as a cut.
  bool is_feature_in_component = false;

  bool operator==(const ParentReference&) const = default;
};

/// @return Whether the type and what it needs are known.
[[nodiscard]] bool IsComplete(const ParentReference& parent);

[[nodiscard]] const char* ToString(ParentType type) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_PARENT_REFERENCE_H_
