// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWX_DRAWING_ANNOTATIONS_H_
#define OPENSWX_DRAWING_ANNOTATIONS_H_

// drawing_annotations.h — The meaning of the annotations of a drawing.
//
// Newer drawings have a database with what their dimensions, geometric
// tolerances, datums and surface finish symbols say, independent of how they
// are drawn. The geometry that they are attached to is stored elsewhere, see
// LinkDimensionReferences() and LinkSymbols().

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "openswx/container.h"
#include "openswx/dimension_references.h"
#include "openswx/types.h"

namespace openswx {

enum class AnnotationToleranceType {
  kBasic,
  kBilateral,
  kLimit,
  kSymmetric,
  kMin,
  kMax,
  kFit,
  kFitWithTolerance,
  kFitToleranceOnly,
  kBlock,
  kGeneral,
  /// Has another number than these.
  kUnknown
};

struct AnnotationTolerance {
  AnnotationToleranceType type = AnnotationToleranceType::kUnknown;
  /// Metres or radians. They are zero if the type has none.
  double lower_deviation = 0;
  double upper_deviation = 0;
  std::string hole_fit;
  std::string shaft_fit;
  friend bool operator==(const AnnotationTolerance&,
                         const AnnotationTolerance&) = default;
};

/// What a value measures.
enum class AnnotationQuantity {
  kLinear,
  kOrdinate,
  kAngle,
  kRadius,
  kDiameter,
  kChamferSize,
  kChamferAngle,
  /// Something else, such as a value of a hole callout.
  kOther
};

struct AnnotationValue {
  AnnotationQuantity quantity = AnnotationQuantity::kOther;
  /// The name in the file, such as "Linear".
  std::string quantity_name;
  /// Metres or radians. Nothing if it is not a finite number.
  std::optional<double> value;
  bool is_inspection = false;
  bool is_reference = false;
  /// Absent if the dimension shows none.
  std::optional<AnnotationTolerance> tolerance;
  friend bool operator==(const AnnotationValue&,
                         const AnnotationValue&) = default;
};

struct DimensionAnnotation {
  /// Name of the dimension, such as "RD1".
  std::string name;
  /// Name of the sketch or view behind the "@", if there is one. A sketch is
  /// one of the drawing, not of the model.
  std::string owner;
  /// Chamfers have a size and an angle, hole callouts several values.
  std::vector<AnnotationValue> values;
  std::string prefix;
  std::string suffix;
  std::string text_above;
  std::string text_below;
  uint32_t instance_count = 1;
  friend bool operator==(const DimensionAnnotation&,
                         const DimensionAnnotation&) = default;
};

enum class GeometricCharacteristic {
  kSymmetry,
  kFlatness,
  kLineProfile,
  kSurfaceProfile,
  kPerpendicularity,
  kParallelism,
  kCircularRunout,
  kTotalRunout,
  /// Its number is known, but not what it means.
  kUnknown
};

struct GeometricToleranceAnnotation {
  GeometricCharacteristic characteristic = GeometricCharacteristic::kUnknown;
  /// The number of the symbol in the file.
  uint32_t symbol = 0;
  /// As written, in the unit and with the decimal separator of the drawing.
  std::vector<std::string> tolerances;
  /// In the order of their precedence.
  std::vector<std::string> datums;
  std::string prefix;
  std::string text_below;
  /// There is a further frame, which is not read.
  bool is_composite = false;
  bool is_all_around = false;
  friend bool operator==(const GeometricToleranceAnnotation&,
                         const GeometricToleranceAnnotation&) = default;
};

struct DatumAnnotation {
  std::string label;
  friend bool operator==(const DatumAnnotation&,
                         const DatumAnnotation&) = default;
};

/// The texts at a surface finish symbol, named by the fields of SolidWorks.
/// Many drawings have the roughness in another field than expected, for example
/// in `sampling_length`.
struct SurfaceFinishAnnotation {
  /// The number of the symbol in the file. Its meaning is not known.
  uint32_t symbol = 0;
  std::array<std::string, 3> roughness_values;
  std::string maximum_roughness;
  std::string minimum_roughness;
  std::string other_roughness;
  std::string production_method;
  std::string sampling_length;
  std::string machining_allowance;
  std::string roughness_spacing;
  bool is_all_around = false;
  friend bool operator==(const SurfaceFinishAnnotation&,
                         const SurfaceFinishAnnotation&) = default;
};

/// Whether it is known what an annotation is attached to.
enum class AnnotationLink {
  /// Neither LinkDimensionReferences() nor LinkSymbols() was called for it.
  kNotRead,
  kLinked,
  /// The annotation has no number, so it cannot be found in the drawing.
  kNoNumber,
  /// The drawing has no annotation with this number.
  kNotFound,
  /// The drawing has several annotations with this number, or several sketches
  /// that the dimension could belong to.
  kAmbiguous,
  /// The annotation was found, but no references of it can be read.
  kNoReferences,
  /// The symbol stands free on the sheet, such as one for the whole part. Not
  /// used for dimensions.
  kNotAttached
};

struct DrawingAnnotation {
  /// Number of the annotation within the drawing. Absent for some dimensions.
  std::optional<uint32_t> number;
  /// What SolidWorks shows, with symbols such as "<MOD-DIAM>". Often empty.
  std::string text;
  bool is_suppressed = false;
  std::variant<DimensionAnnotation, GeometricToleranceAnnotation,
               DatumAnnotation, SurfaceFinishAnnotation>
      content;
  AnnotationLink link = AnnotationLink::kNotRead;
  /// Index of a dimension in the references given to LinkDimensionReferences()
  /// and LinkSymbols(). It is the same dimension, or the one that a symbol is
  /// attached to. Present for dimensions if `link` is `kLinked`.
  std::optional<std::size_t> reference;
  /// What a symbol is attached to. An edge does not tell which of its two faces
  /// is meant. Linked symbols have either this or `reference`.
  std::optional<ModelReferences> attached_to;
};

struct DrawingAnnotations {
  /// False for drawings without the database. They can have annotations
  /// nevertheless.
  bool is_stored = false;
  std::vector<DrawingAnnotation> annotations;
  /// Number of records that are not understood.
  std::size_t unreadable = 0;
};

/// Reads the stream "Contents/PMISemanticDataDB". Fails if it is damaged.
[[nodiscard]] Result<DrawingAnnotations> ReadDrawingAnnotations(
    const ContainerInspection& inspection);

/// Reads the contents of that stream.
[[nodiscard]] Result<DrawingAnnotations> ParseDrawingAnnotations(
    std::span<const uint8_t> database);

/// Sets `link` and `reference` of the dimensions. Most of them are found by
/// their number. Of the others, a dimension is linked if only one reference is
/// left that has its name and its value, and no other annotation has them.
///
/// @param definition The stream "Contents/Definition" of the drawing.
/// @param references What ReadDimensionReferences() returns for the drawing. If
/// what openswfeat::ReadSketchDimensionReferences() returns is appended, the
/// dimensions in sketches are linked, too.
void LinkDimensionReferences(std::span<const uint8_t> definition,
                             std::span<const DimensionReferences> references,
                             std::span<DrawingAnnotation> annotations);

/// Sets `link`, `reference` and `attached_to` of the geometric tolerances,
/// datums and surface finish symbols.
///
/// @param definition The stream "Contents/Definition" of the drawing.
/// @param version Document::version. Before 10000, it is an error.
/// @param references What ReadDimensionReferences() returns for the drawing,
/// for the symbols at dimensions.
/// @return The number of annotations that are linked.
[[nodiscard]] Result<std::size_t> LinkSymbols(
    std::span<const uint8_t> definition, int version,
    std::span<const DimensionReferences> references,
    std::span<DrawingAnnotation> annotations);

[[nodiscard]] std::string_view ToString(AnnotationToleranceType type) noexcept;
[[nodiscard]] std::string_view ToString(AnnotationQuantity quantity) noexcept;
[[nodiscard]] std::string_view ToString(AnnotationLink link) noexcept;
[[nodiscard]] std::string_view ToString(
    GeometricCharacteristic characteristic) noexcept;

}  // namespace openswx
#endif  // OPENSWX_DRAWING_ANNOTATIONS_H_
