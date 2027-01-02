// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SHEET_METAL_H_
#define OPENSWFEAT_SHEET_METAL_H_

/// @file
/// @brief The features of sheet metal: its parameters, flanges, mitered
/// flanges, hems, sketched bends, flat patterns and closed corners. Lengths are
/// in metres and angles in radians.
#include <cstddef>
#include <optional>
#include <vector>

#include "openswfeat/edge.h"
#include "openswfeat/extrusion.h"
#include "openswfeat/feature_id.h"
#include "openswfeat/parent_reference.h"
#include "openswfeat/sketch.h"

namespace openswfeat {

/// How the length of a bend in the flat pattern is given.
enum class BendAllowanceType {
  /// By a table in another file, which is not read.
  kTable,
  /// By the position of the neutral line, from 0 to 1 of the thickness.
  kKFactor,
  /// By the length of the bend itself.
  kAllowance,
  /// By what the bend is shorter than both sides up to their virtual sharp.
  kDeduction,
};

struct BendAllowance {
  BendAllowanceType type = BendAllowanceType::kKFactor;
  /// A factor for kKFactor, and metres for the last two. Absent for a table,
  /// and if it is not certain.
  std::optional<double> value;
  bool operator==(const BendAllowance&) const = default;
};

enum class BendReliefType {
  kRectangular,
  /// The sheet is torn or extended, without any cut.
  kTear,
  kObround,
};

/// The cuts at the ends of bends.
struct BendRelief {
  BendReliefType type = BendReliefType::kRectangular;
  /// Width of the cut divided by the thickness. Absent if the sizes are given
  /// instead, for kTear, and if it is not certain.
  std::optional<double> ratio;
  /// Absent if the ratio is given instead, and for kTear. SolidWorks does not
  /// store them for the SheetMetalParameters, which are then incomplete.
  std::optional<double> width;
  std::optional<double> depth;
  /// Only for kTear: The sheet is extended instead of ripped. Absent if it is
  /// not certain, as always for the SheetMetalParameters.
  std::optional<bool> extends_sheet;
  bool operator==(const BendRelief&) const = default;
};

enum class BendReliefUse {
  kUnknown,
  kNone,
  kOwn,
  /// Only for the folder of the sheet metal: Each body has its own relief.
  kLeftToBodies,
};

/// What all bends have that do not have values of their own.
struct SheetMetalParameters {
  std::optional<double> bend_radius;
  /// Absent if this feature does not store it. It is then one of
  /// ConfigurationFeatures::shared_dimensions.
  std::optional<double> thickness;
  std::optional<BendAllowance> allowance;
  BendReliefUse relief_use = BendReliefUse::kUnknown;
  /// Only for kOwn. For a body that uses the relief of the folder, this is that
  /// of the folder.
  std::optional<BendRelief> relief;
  bool operator==(const SheetMetalParameters&) const = default;
};

/// What a feature with bends has instead of the SheetMetalParameters.
struct BendOverrides {
  /// Each is absent if the feature has the value of the sheet metal.
  std::optional<double> radius;
  std::optional<BendAllowance> allowance;
  std::optional<BendRelief> relief;
  bool operator==(const BendOverrides&) const = default;
};

/// Where a flange or a bend is, seen from the selected edge or line.
enum class BendPosition {
  /// The outside of the flange is where the edge was.
  kMaterialInside,
  /// The inside of the flange is where the edge was.
  kMaterialOutside,
  /// The bend begins at the edge.
  kBendOutside,
  /// The line is in the middle of the bend. Only for sketched bends.
  kBendCenterline,
  /// The virtual sharp of the bend is at the edge.
  kVirtualSharp,
  /// The bend touches the side of the edge.
  kTangent,
};

/// From where the length of a flange is measured.
enum class FlangeLengthStart {
  kInnerVirtualSharp,
  kOuterVirtualSharp,
  kTangent,
};

enum class FlangeEnd { kLength, kUpToVertex };

struct EdgeFlange {
  /// See ReplacedEdges. The flange starts from these.
  ReplacedEdges edges;
  FlangeEnd end = FlangeEnd::kLength;
  /// Only for kUpToVertex. Absent if the file has lost it.
  std::optional<LimitReference> end_reference;
  /// By how much the sheet is bent, between zero and pi.
  double angle = 0;
  /// Only for kLength. Absent if the flange has no such dimension. Its sketch
  /// has the outline in any case.
  std::optional<double> length;
  /// The length is measured to the other side.
  bool is_length_reversed = false;
  FlangeLengthStart length_start = FlangeLengthStart::kOuterVirtualSharp;
  BendPosition position = BendPosition::kMaterialInside;
  /// Distance from `position`. Negative if it is reversed. Absent if there is
  /// none.
  std::optional<double> position_offset;
  bool trims_side_bends = false;
  /// Between the flanges of neighbouring edges. Absent for a single edge, and
  /// if it is not certain.
  std::optional<double> gap;
  BendOverrides overrides;
  bool operator==(const EdgeFlange&) const = default;
};

/// A profile along a chain of edges. Feature::sketches has its sketch.
struct MiteredFlange {
  /// See ReplacedEdges. The flange starts from these.
  ReplacedEdges edges;
  /// One of kMaterialInside, kMaterialOutside and kBendOutside.
  BendPosition position = BendPosition::kMaterialInside;
  /// Between the flanges of neighbouring edges. SolidWorks also stores it for a
  /// single edge, where it has no effect.
  double gap = 0;
  /// Distances from the ends of the chain.
  double start_offset = 0;
  double end_offset = 0;
  bool trims_side_bends = false;
  BendOverrides overrides;
  bool operator==(const MiteredFlange&) const = default;
};

enum class HemType { kOpen, kClosed, kTearDrop, kRolled };

struct Hem {
  HemType type = HemType::kOpen;
  /// Either kMaterialInside or kBendOutside.
  BendPosition position = BendPosition::kMaterialInside;
  /// It is bent to the other side of the sheet.
  bool is_reversed = false;
  /// See ReplacedEdges. The hem starts from these.
  ReplacedEdges edges;
  /// Only for kOpen and kClosed. Absent if it is not certain.
  std::optional<double> length;
  /// Between the hem and the sheet, only for kOpen.
  std::optional<double> gap;
  /// These two only for kTearDrop and kRolled.
  std::optional<double> angle;
  std::optional<double> radius;
  /// Between the hems of neighbouring edges. Absent for a single edge.
  std::optional<double> miter_gap;
  /// Never has a radius.
  BendOverrides overrides;
  bool operator==(const Hem&) const = default;
};

/// Bends along the lines of a sketch. Feature::sketches has the sketch.
struct SketchedBend {
  /// By how much the sheet is bent, between zero and pi.
  double angle = 0;
  /// Never kVirtualSharp and kTangent.
  BendPosition position = BendPosition::kBendCenterline;
  /// It is bent to the other side of the sheet.
  bool is_reversed = false;
  /// The face that stays where it is. ParentType::kUnknown if it is not
  /// certain.
  ParentReference fixed_face;
  /// Where the user has selected it, in the coordinates of the part.
  Point fixed_point;
  /// Never has a relief.
  BendOverrides overrides;
  bool operator==(const SketchedBend&) const = default;
};

/// A bend that another feature refers to.
struct UsedBend {
  FeatureId id;
  /// Position in ConfigurationFeatures::features. Always in front of the
  /// feature that uses it.
  std::size_t index = 0;
  bool operator==(const UsedBend&) const = default;
};

/// What an unfold or a fold does. The class of the feature tells which one it
/// is.
struct BendStates {
  /// The face that stays where it is. ParentType::kUnknown if it is not
  /// certain.
  ParentReference fixed_face;
  /// These are flat behind an unfold, and bent behind a fold.
  std::vector<UsedBend> bends;
  /// Number of further bends that are not known for certain.
  std::size_t unreadable = 0;
  bool operator==(const BendStates&) const = default;
};

struct FlatPattern {
  /// As above.
  ParentReference fixed_face;
  bool operator==(const FlatPattern&) const = default;
};

/// How two walls meet in a closed corner.
enum class ClosedCornerType {
  kButt,
  /// The extended wall lies over the other one.
  kOverlap,
  /// The extended wall lies under the other one.
  kUnderlap,
};

/// Closes the gap between walls by extending them.
struct ClosedCorner {
  ClosedCornerType type = ClosedCornerType::kButt;
  double gap = 0;
  /// How much of its thickness a wall is over or under the other one, from 0 to
  /// 1. SolidWorks also stores it for kButt, where it has no effect.
  double ratio = 0;
  /// The bends are not closed. Absent if it is not certain.
  std::optional<bool> opens_bend_region;
  /// The ends of walls that are extended. There is at least one.
  std::vector<ParentReference> extended_faces;
  /// The ends that they are extended to, if the file has them. The API does not
  /// tell them, so their meaning is not confirmed.
  std::vector<ParentReference> matched_faces;
  bool operator==(const ClosedCorner&) const = default;
};

/// To which side of an edge the walls are separated. The names are those of the
/// API, which does not tell which wall becomes shorter.
enum class RipDirection { kCurrent, kOther, kBoth };

struct RippedEdge {
  Edge edge;
  RipDirection direction = RipDirection::kBoth;
  bool operator==(const RippedEdge&) const = default;
};

/// Separates walls that meet at edges.
struct Rip {
  /// In the order of the stream.
  std::vector<RippedEdge> edges;
  /// Number of further edges that cannot be read for certain.
  std::size_t unreadable = 0;
  double gap = 0;
  bool operator==(const Rip&) const = default;
};

enum class CornerBreakType { kFillet, kChamfer };

/// What is cut out where the bends of a trimmed corner meet. The size is a
/// diameter, a side length or a radius, in this order.
enum class CornerTrimRelief { kCircular, kSquare, kBendWaist };

/// Trims the corners between bends of the flat sheet.
struct CornerTrim {
  bool only_internal = false;
  CornerTrimRelief relief = CornerTrimRelief::kCircular;
  double relief_size = 0;
  /// The edges at the corners. There is at least one.
  std::vector<ParentReference> corners;
  bool operator==(const CornerTrim&) const = default;
};

/// Rounds or chamfers the corners of a sheet.
struct CornerBreak {
  /// Absent if it is not certain.
  std::optional<CornerBreakType> type;
  /// Radius of the fillets or length of the chamfers.
  double size = 0;
  /// The selected edges and faces. A face stands for all of its corners. Empty
  /// if the feature trims corners.
  std::vector<ParentReference> entities;
  std::optional<CornerTrim> trim;
  bool operator==(const CornerBreak&) const = default;
};

/// Creases along the diagonals of a face that make it stiffer. They do not
/// change the body.
struct CrossBreak {
  double angle = 0;
  double radius = 0;
  bool is_reversed = false;
  ParentReference face;
  bool operator==(const CrossBreak&) const = default;
};

/// Whether everything that a feature of this kind has could be read.
[[nodiscard]] bool IsComplete(const SheetMetalParameters& parameters);
[[nodiscard]] bool IsComplete(const EdgeFlange& flange);
[[nodiscard]] bool IsComplete(const MiteredFlange& flange);
[[nodiscard]] bool IsComplete(const Hem& hem);
[[nodiscard]] bool IsComplete(const SketchedBend& bend);
[[nodiscard]] bool IsComplete(const BendStates& states);
[[nodiscard]] bool IsComplete(const FlatPattern& pattern);
[[nodiscard]] bool IsComplete(const ClosedCorner& corner);
[[nodiscard]] bool IsComplete(const Rip& rip);
[[nodiscard]] bool IsComplete(const CornerBreak& corners);
[[nodiscard]] bool IsComplete(const CrossBreak& cross);

[[nodiscard]] const char* ToString(BendAllowanceType type) noexcept;
[[nodiscard]] const char* ToString(BendReliefType type) noexcept;
[[nodiscard]] const char* ToString(BendReliefUse use) noexcept;
[[nodiscard]] const char* ToString(BendPosition position) noexcept;
[[nodiscard]] const char* ToString(FlangeEnd end) noexcept;
[[nodiscard]] const char* ToString(FlangeLengthStart start) noexcept;
[[nodiscard]] const char* ToString(HemType type) noexcept;
[[nodiscard]] const char* ToString(ClosedCornerType type) noexcept;
[[nodiscard]] const char* ToString(RipDirection direction) noexcept;
[[nodiscard]] const char* ToString(CornerBreakType type) noexcept;
[[nodiscard]] const char* ToString(CornerTrimRelief relief) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_SHEET_METAL_H_
