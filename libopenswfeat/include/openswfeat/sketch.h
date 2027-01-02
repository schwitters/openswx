// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SKETCH_H_
#define OPENSWFEAT_SKETCH_H_

/// @file
/// @brief Geometry of sketches.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "openswfeat/contour_selection.h"
#include "openswfeat/dimension.h"
#include "openswfeat/extrusion.h"
#include "openswfeat/feature_id.h"

namespace openswfeat {

/// A direction with the length one.
struct Direction {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;

  bool operator==(const Direction&) const = default;
};

/// In metres, in the coordinates of the sketch.
struct SketchPoint {
  double x = 0.0;
  double y = 0.0;
  /// Always zero in a plane sketch.
  double z = 0.0;

  bool operator==(const SketchPoint&) const = default;
};

struct SketchLine {
  SketchPoint start;
  SketchPoint end;

  bool operator==(const SketchLine&) const = default;
};

struct SketchCircle {
  SketchPoint center;
  double radius = 0.0;
  /// Always this one in a plane sketch.
  Direction normal{0.0, 0.0, 1.0};

  bool operator==(const SketchCircle&) const = default;
};

struct SketchArc {
  SketchPoint center;
  SketchPoint start;
  SketchPoint end;
  /// From the start to the end, seen from the side to which the normal points.
  bool is_clockwise = false;
  /// Always this one in a plane sketch.
  Direction normal{0.0, 0.0, 1.0};

  bool operator==(const SketchArc&) const = default;
};

struct SketchEllipse {
  SketchPoint center;
  /// Ends of the two semi-axes. Either of them can be the longer one.
  SketchPoint first_axis_end;
  SketchPoint second_axis_end;
  /// Only for a part of an ellipse.
  std::optional<SketchArc> arc;

  bool operator==(const SketchEllipse&) const = default;
};

struct SketchParabola {
  SketchPoint focus;
  SketchPoint apex;
  SketchPoint start;
  SketchPoint end;

  bool operator==(const SketchParabola&) const = default;
};

/// A part of an ellipse, parabola or hyperbola.
struct SketchConic {
  SketchPoint start;
  SketchPoint end;
  /// Where the tangents at the ends meet.
  SketchPoint vertex;
  /// Between 0 and 1. The curve crosses the line from the middle of the ends to
  /// the vertex at this part of its length. 0.5 is a parabola.
  double rho = 0.0;

  bool operator==(const SketchConic&) const = default;
};

struct SplinePole {
  SketchPoint position;
  double weight = 1.0;

  bool operator==(const SplinePole&) const = default;
};

/// A B-spline.
struct SketchSpline {
  uint32_t degree = 0;
  /// As many as poles, plus the degree, plus one. The curve lies between the
  /// knots with the indices `degree` and `poles.size()`. Those of a closed
  /// curve can continue on both sides.
  std::vector<double> knots;
  std::vector<SplinePole> poles;
  /// Those that the user has placed. The curve starts at the first and ends at
  /// the last one.
  std::vector<SketchPoint> points;

  bool operator==(const SketchSpline&) const = default;
};

/// Size of a font in points of 1/72 inch.
struct FontPoints {
  uint32_t value = 0;

  bool operator==(const FontPoints&) const = default;
};

struct SketchTextFormat {
  std::string font;
  /// A length is the height of a capital letter.
  std::variant<Length, FontPoints> height;
  /// One for characters and gaps as they are in the font.
  double width_factor = 1.0;
  double spacing_factor = 1.0;

  bool operator==(const SketchTextFormat&) const = default;
};

struct SketchText {
  /// UTF-8.
  std::string text;
  /// Zero for a text along a curve.
  SketchPoint position;
  /// Absent if the text uses the format of the document.
  std::optional<SketchTextFormat> format;

  bool operator==(const SketchText&) const = default;
};

/// A curve that exists, but is not read.
enum class UnreadCurve {
  /// A curve that is not known.
  kOther,
  kSpline,
};

struct SketchCurve {
  std::variant<UnreadCurve, SketchLine, SketchCircle, SketchArc, SketchEllipse,
               SketchParabola, SketchConic, SketchSpline, SketchText>
      geometry;
  /// Does not belong to the profile, such as a centre line.
  bool is_construction = false;

  bool operator==(const SketchCurve&) const = default;
};

/// Where the sketch lies in the part. The normal is the cross product of the
/// axes, which are directions in the part.
struct SketchPlacement {
  Point origin;
  Direction x_axis;
  Direction y_axis;

  bool operator==(const SketchPlacement&) const = default;
};

/// The values are those of swConstraintType_e of SolidWorks.
enum class SketchRelationType : uint8_t {
  kUnknown = 0,
  kDistance = 1,
  kAngle = 2,
  kRadius = 3,
  kHorizontal = 4,
  kVertical = 5,
  kTangent = 6,
  kParallel = 7,
  kPerpendicular = 8,
  kCoincident = 9,
  kConcentric = 10,
  kSymmetric = 11,
  kAtMiddle = 12,
  kAtIntersection = 13,
  kSameLength = 14,
  kDiameter = 15,
  kOffsetEdge = 16,
  kFixed = 17,
  kArcAngle90 = 18,
  kArcAngle180 = 19,
  kArcAngle270 = 20,
  kArcAngleTop = 21,
  kArcAngleBottom = 22,
  kArcAngleLeft = 23,
  kArcAngleRight = 24,
  kHorizontalPoints = 25,
  kVerticalPoints = 26,
  kCollinear = 27,
  kCoradial = 28,
  kSnapGrid = 29,
  kSnapLength = 30,
  kSnapAngle = 31,
  kUseEdge = 32,
  kEllipseAngle90 = 33,
  kEllipseAngle180 = 34,
  kEllipseAngle270 = 35,
  kEllipseAngleTop = 36,
  kEllipseAngleBottom = 37,
  kEllipseAngleLeft = 38,
  kEllipseAngleRight = 39,
  kAtPierce = 40,
  kDoubleDistance = 41,
  kMergePoints = 42,
  kAngleOfThreePoints = 43,
  kArcLength = 44,
  kNormal = 45,
  kNormalPoints = 46,
  kSketchOffset = 47,
  kAlongX = 48,
  kAlongY = 49,
  kAlongZ = 50,
  kAlongXPoints = 51,
  kAlongYPoints = 52,
  kAlongZPoints = 53,
  kParallelYz = 54,
  kParallelZx = 55,
  kIntersection = 56,
  kPatterned = 57,
  kIsoByPoint = 58,
  kSameIsoParameter = 59,
  kFitSpline = 60,
  kEqualCurvature = 61,
  kEqualTangent = 62,
  kTangentFace = 63,
  kAlongX3d = 64,
  kAlongY3d = 65,
  kAlongXPoints3d = 66,
  kAlongYPoints3d = 67,
  kTraction = 68,
  kBeltTraction = 69,
  kBlockFixedLock = 70,
  kBlockNormalLock = 71,
  kBlockRotateLock = 72,
  kFakeSlotConstraint = 73,
  kFixedSlot = 74,
  kSameSlots = 75,
  kLinearPatternCount = 76,
  kCircularPatternCount = 77,
  kRadialOffset = 78,
  kPlanarOffset = 79,
  kEqualCurvature3dAlign = 80,
  kFlangeFaceDistance = 81,
  kConicRho = 82,
  kC3Touch = 83,
  kDoubleAngle = 84,
  kSameCurveLength = 85,
};

/// Something that is not in the sketch, such as an edge of the body.
struct ExternalReference {
  bool operator==(const ExternalReference&) const = default;
};

/// Not read for certain.
struct UnknownReference {
  bool operator==(const UnknownReference&) const = default;
};

struct CurveReference {
  /// In Sketch::curves.
  std::size_t index = 0;

  bool operator==(const CurveReference&) const = default;
};

/// A point can also be the end or the centre of a curve.
using SketchReference = std::variant<UnknownReference, ExternalReference,
                                     SketchPoint, CurveReference>;

/// Whether SolidWorks could solve a relation or dimension together with the
/// others.
enum class SketchConstraintState {
  kSolved,
  kOverDefining,  ///< Contradicts others, or is not needed beside them.
  kUnsolved,
};

struct SketchRelation {
  SketchRelationType type = SketchRelationType::kUnknown;
  std::vector<SketchReference> references;
  SketchConstraintState state = SketchConstraintState::kSolved;

  bool operator==(const SketchRelation&) const = default;
};

struct SketchDimension {
  Dimension dimension;
  /// Such as kDistance or kAngle.
  SketchRelationType type = SketchRelationType::kUnknown;
  /// The dimension only measures and does not change the sketch.
  bool is_driven = false;
  std::vector<SketchReference> references;
  SketchConstraintState state = SketchConstraintState::kSolved;

  bool operator==(const SketchDimension&) const = default;
};

/// What holds the curves of a sketch in place.
struct SketchConstraints {
  std::vector<SketchDimension> dimensions;
  /// Without those that belong to a dimension.
  std::vector<SketchRelation> relations;
  /// Names of the dimensions that cannot be read. The name is empty for one or
  /// more whose name is not known either.
  std::vector<std::string> unreadable_dimensions;

  bool operator==(const SketchConstraints&) const = default;
};

enum class SketchKind {
  kPlane,
  /// A 3D sketch. It has the coordinates of the part.
  kSpatial,
};

/// What the user has drawn. Geometry of a body or of another sketch that this
/// sketch only refers to is left out. That of a block is at the end of the
/// lists, without the constraints within the block.
struct Sketch {
  SketchKind kind = SketchKind::kPlane;
  std::vector<SketchCurve> curves;
  /// Points that the user has placed as such, not the ends and centres of
  /// curves.
  std::vector<SketchPoint> points;
  /// Absent if it cannot be read for certain.
  std::optional<SketchPlacement> placement;
  /// Absent if they cannot be read for certain.
  std::optional<SketchConstraints> constraints;
  /// What the feature uses that the sketch belongs to.
  ContourSelection selection;
  /// The sketch that this one is a further use of. SolidWorks then shows it
  /// as "Sketch1<2>". Both have the same geometry and constraints, but each has
  /// its own selection. Absent for other sketches.
  std::optional<FeatureId> original = {};

  bool operator==(const Sketch&) const = default;
};

/// @return A point in the coordinates of the part.
[[nodiscard]] Point ToPart(const SketchPlacement& placement,
                           SketchPoint point) noexcept;
[[nodiscard]] const char* ToString(UnreadCurve curve) noexcept;
[[nodiscard]] const char* ToString(SketchRelationType type) noexcept;
[[nodiscard]] const char* ToString(SketchConstraintState state) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_SKETCH_H_
