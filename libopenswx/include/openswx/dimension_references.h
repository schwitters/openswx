// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWX_DIMENSION_REFERENCES_H_
#define OPENSWX_DIMENSION_REFERENCES_H_

/// @file
/// @brief Reads the model geometry that the dimensions of a drawing refer to.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "openswx/container.h"
#include "openswx/drawing_geometry.h"
#include "openswx/types.h"

namespace openswx {

/// One step in the history of a face.
struct FaceIdentityStep {
  /// Class name used by SolidWorks, such as "moFromSktEntSurfIdRep_c". Empty if
  /// the file does not show it unambiguously.
  std::string class_name;
  /// Object number of the feature that made the face.
  uint32_t feature = 0;
  /// Time of that feature in seconds since 1970.
  uint32_t time_stamp = 0;
  /// Tell the faces of the feature apart. Their meaning depends on the class.
  std::vector<uint32_t> numbers;
};

/// How SolidWorks finds a face again after the model has changed.
struct FaceIdentity {
  /// The feature that made the face. If this is a pattern, a mirror or the
  /// like, the face that it repeats follows.
  std::vector<FaceIdentityStep> steps;
  /// Object number of the document within the drawing. The same number is the
  /// same document. Absent if it is not known.
  std::optional<uint32_t> document_number;
  /// Name of the document without its extension. Empty if it is not stored with
  /// the references, as usual for the model of the drawing.
  std::string document;
  /// Empty if it is not known.
  std::string configuration;
  /// The face is the cut of a section view and does not exist in the model.
  bool is_section_cut = false;
};

/// An edge, described by the faces around it.
struct EdgeReference {
  /// The edge lies between these faces.
  std::array<FaceIdentity, 2> faces;
  /// The faces at the ends of the edge, as far as there are any.
  std::vector<FaceIdentity> end_faces;
};

/// A vertex, described by the faces that meet there.
struct VertexReference {
  std::vector<FaceIdentity> faces;
};

/// The outline of a curved face, which is no edge of the model.
struct SilhouetteReference {
  /// The curved face.
  FaceIdentity face;
  /// The faces at the ends of the outline, as far as there are any.
  std::vector<FaceIdentity> end_faces;
};

/// A face, described by itself and the faces around it.
struct FaceReference {
  FaceIdentity face;
  /// For each loop of the face, the faces on the other side of its edges in
  /// their order. They tell the pieces of a split face apart.
  std::vector<std::vector<FaceIdentity>> loops;
};

/// The geometry of the model that something in a drawing is attached to.
struct ModelReferences {
  std::vector<FaceReference> faces;
  std::vector<EdgeReference> edges;
  std::vector<VertexReference> vertices;
  std::vector<SilhouetteReference> silhouettes;
  /// False if there are references that could not be read.
  bool complete = true;
};

/// The geometry that a dimension refers to.
struct DimensionReferences : ModelReferences {
  /// Name of the dimension without the view, such as "RD1".
  std::string name;
  /// Original name of the drawing view, which can differ from the title that
  /// the user sees, for example in section views. Empty if it is not known.
  std::string view;
  /// Distance in metres or angle in radians.
  double value = 0;
  /// Position in Contents/Definition.
  uint64_t source_offset = 0;
  /// Names of points and curves in sketches of the model, such as
  /// "Line1@Sketch1". They are as of the last time that SolidWorks updated the
  /// dimension. Only set by openswfeat::ReadSketchDimensionReferences().
  std::vector<std::string> sketch_geometry;
  /// Position in Contents/Definition of the sketch that the dimension belongs
  /// to. Only set by openswfeat::ReadSketchDimensionReferences().
  std::optional<uint64_t> sketch;
  /// Number of the points and curves that the dimension is attached to and that
  /// only exist in this sketch.
  std::size_t drawn_ends = 0;
};

/// Reads the references of all dimensions that are attached to faces, edges,
/// vertices or silhouettes of the model. Dimensions that are attached to
/// sketches, such as ordinate dimensions, are not listed. For these, see
/// openswfeat::ReadSketchDimensionReferences().
///
/// @param inspection Complete result of InspectContainer().
/// @param document The same drawing.
/// @return The dimensions in the order of the file. Files before model version
/// 10000 are an error.
[[nodiscard]] Result<std::vector<DimensionReferences>> ReadDimensionReferences(
    const ContainerInspection& inspection, const Document& document);

/// Reads the decoded stream `Contents/Definition`.
///
/// @param version Document::version.
/// @param view_names Names of all drawing views, see SheetView::name. Without
/// them, DimensionReferences::view remains empty.
[[nodiscard]] Result<std::vector<DimensionReferences>> ParseDimensionReferences(
    std::span<const uint8_t> definition, int version,
    std::span<const std::string> view_names = {});

/// Whether a face of a part has this identity.
///
/// @param face_id One list of openparasolid::ModelNode::face_ids. Merged faces
/// have several lists, and each of them identifies the face. The pieces of a
/// split face have the same list.
[[nodiscard]] bool IsSameFace(const FaceIdentity& identity,
                              std::span<const uint32_t> face_id) noexcept;

}  // namespace openswx
#endif  // OPENSWX_DIMENSION_REFERENCES_H_
