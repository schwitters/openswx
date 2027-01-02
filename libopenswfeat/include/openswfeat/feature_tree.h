// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_FEATURE_TREE_H_
#define OPENSWFEAT_FEATURE_TREE_H_

/// @file
/// @brief Reads the feature tree of a SolidWorks part.
///
/// Everything here comes from the binary object streams. The XML summary that
/// SolidWorks stores as well is not used, because it can be outdated.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "openswfeat/affected_component.h"
#include "openswfeat/body_operation.h"
#include "openswfeat/changed_bodies.h"
#include "openswfeat/colour.h"
#include "openswfeat/component_pattern.h"
#include "openswfeat/dimension.h"
#include "openswfeat/edge.h"
#include "openswfeat/equation.h"
#include "openswfeat/extrusion.h"
#include "openswfeat/feature_bodies.h"
#include "openswfeat/feature_id.h"
#include "openswfeat/fillet.h"
#include "openswfeat/form_tool.h"
#include "openswfeat/helix.h"
#include "openswfeat/hole.h"
#include "openswfeat/loft.h"
#include "openswfeat/parent_reference.h"
#include "openswfeat/pattern.h"
#include "openswfeat/point_curve.h"
#include "openswfeat/reference_geometry.h"
#include "openswfeat/revolution.h"
#include "openswfeat/scale.h"
#include "openswfeat/sheet_metal.h"
#include "openswfeat/shell.h"
#include "openswfeat/simple_hole.h"
#include "openswfeat/sketch.h"
#include "openswfeat/sweep.h"
#include "openswfeat/thread.h"
#include "openswfeat/used_sketch.h"
#include "openswfeat/wrap.h"
#include "openswx/container.h"
#include "openswx/document.h"

namespace openswfeat {

enum class Suppression {
  kUnknown,
  kActive,
  kSuppressed,
};

/// Where the suppression was read.
enum class SuppressionSource {
  kNone,
  /// The list of the document. It is up to date for every configuration.
  kDocument,
  /// The features of the configuration as they were last computed. This can be
  /// outdated if the configuration was changed while another one was active.
  kConfiguration,
};

/// One entry of the tree. This includes folders, planes and sketches.
struct Feature {
  FeatureId id;
  /// Name that the user sees.
  std::string name;
  /// Class name used by SolidWorks, such as "moExtrusion_c". Empty if the file
  /// does not show it unambiguously.
  std::string class_name;
  /// The classes that are possible if `class_name` is empty. Can be empty too.
  std::vector<std::string> possible_classes;
  /// This entry only marks the end of a folder. SolidWorks stores it right
  /// after the folder, so it does not tell what the folder contains.
  bool is_folder_end = false;
  /// The entry is below the rollback bar.
  bool rolled_back = false;
  Suppression suppression = Suppression::kUnknown;
  SuppressionSource suppression_source = SuppressionSource::kNone;
  /// The colour that the user has given to the feature. Its faces show it,
  /// unless they have their own. Absent for most features. If the colours of a
  /// configuration cannot be read for certain, this is reported as
  /// LimitationCode::kUnreadableColours.
  std::optional<Colour> colour;
  /// The components that a cut, a hole or another feature of an assembly can
  /// change, in the order of the stream. Absent in a part, for features without
  /// such a list, and if one of the components is not certain. The latter is
  /// reported as LimitationCode::kUnreadableAffectedComponents.
  std::optional<AffectedComponents> affected_components;
  /// The components of its scope whose bodies the feature has changed in this
  /// configuration. Empty if it reaches none. Absent for the same features as
  /// `affected_components`, and if the feature propagates to the parts, because
  /// their files have the changes then. What cannot be read is absent, too, and
  /// reported as LimitationCode::kUnreadableChangedComponents.
  std::optional<std::vector<ChangedComponent>> changed_components;
  /// How far an extruded boss or cut reaches. Absent for other features, and
  /// for an extrusion if it cannot be read for certain. The latter is reported
  /// as LimitationCode::kUnreadableExtrusions.
  std::optional<Extrusion> extrusion;
  /// The type, end and place of a hole of the hole wizard. Absent for other
  /// features, and for a hole if it cannot be read for certain. The latter is
  /// reported as LimitationCode::kUnreadableHoles.
  std::optional<Hole> hole;
  /// The thread, if the feature is a cosmetic thread. Absent for other
  /// features, and for a thread if it cannot be read for certain. The latter is
  /// reported as LimitationCode::kUnreadableThreads.
  std::optional<Thread> thread;
  /// How far a revolved boss or cut reaches. Absent for other features, and for
  /// a revolution if it cannot be read for certain. The latter is reported as
  /// LimitationCode::kUnreadableRevolutions.
  std::optional<Revolution> revolution;
  /// What a fillet or chamfer replaces. Absent for other features, and for a
  /// fillet or chamfer if it cannot be read for certain. The latter is reported
  /// as LimitationCode::kUnreadableEdges, also if only some edges are missing.
  /// Always absent for face fillets, full round fillets and chamfers of a
  /// vertex, as they do not start from edges.
  std::optional<ReplacedEdges> replaced_edges;
  /// The type and sizes of a fillet. Absent for other features, and for a
  /// fillet if they cannot be read for certain. The latter is reported as
  /// LimitationCode::kIncompleteFillets, also if only some values are missing.
  std::optional<Fillet> fillet;
  /// The same for a chamfer.
  std::optional<Chamfer> chamfer;
  /// What a pattern or a mirror repeats. Absent for other features, and for a
  /// pattern if it cannot be read for certain. The latter is reported as
  /// LimitationCode::kUnreadablePatterns, also if only some features are
  /// missing.
  std::optional<RepeatedFeatures> repeated_features;
  /// Where a linear pattern, a circular pattern or a mirror repeats them. Each
  /// is absent for other features, and if it cannot be read for certain. The
  /// latter is reported as LimitationCode::kIncompletePatterns, also if only
  /// some values are missing.
  std::optional<LinearPattern> linear_pattern;
  std::optional<CircularPattern> circular_pattern;
  std::optional<SketchPattern> sketch_pattern;
  std::optional<FillPattern> fill_pattern;
  std::optional<Mirror> mirror;
  /// What a pattern or a mirror of an assembly repeats. Its directions, axis or
  /// plane are in the three members above, in the coordinates of the assembly.
  /// Absent for other features, and if it cannot be read for certain. The
  /// latter is reported as LimitationCode::kIncompleteComponentPatterns, also
  /// if only some of these values are missing.
  std::optional<RepeatedComponents> repeated_components;
  /// What a feature of sheet metal has. Each is absent for other features, and
  /// if it cannot be read for certain. The latter is reported as
  /// LimitationCode::kIncompleteSheetMetal, also if only some values are
  /// missing.
  std::optional<SheetMetalParameters> sheet_metal;
  std::optional<EdgeFlange> edge_flange;
  std::optional<MiteredFlange> mitered_flange;
  std::optional<Hem> hem;
  std::optional<SketchedBend> sketched_bend;
  std::optional<BendStates> bend_states;
  std::optional<FlatPattern> flat_pattern;
  std::optional<ClosedCorner> closed_corner;
  std::optional<Rip> rip;
  std::optional<CornerBreak> corner_break;
  std::optional<CrossBreak> cross_break;
  /// The walls of a shell and the faces that it removes. Absent for other
  /// features. What is not certain is reported as
  /// LimitationCode::kIncompleteShells.
  std::optional<Shell> shell;
  /// By how much a feature scales the bodies. Absent for other features. What
  /// is not certain is reported as LimitationCode::kIncompleteScales.
  std::optional<Scale> scale;
  /// A helix or a spiral. Absent for other features, and if it cannot be read
  /// for certain. The latter is reported as LimitationCode::kIncompleteHelices,
  /// also if it has a variable pitch.
  std::optional<Helix> helix;
  /// A curve through points, such as from a file. Absent for other features,
  /// and if its points or its coordinate system are not certain. The latter is
  /// reported as LimitationCode::kUnreadablePointCurves.
  std::optional<PointCurve> point_curve;
  /// A sketch that is wrapped onto faces. Absent for other features, and if it
  /// cannot be read for certain. The latter is reported as
  /// LimitationCode::kIncompleteWraps, also if only some values are missing.
  std::optional<Wrap> wrap;
  /// A form tool that is pressed into sheet metal. Absent for other features,
  /// and if the name of its file is not certain. The latter is reported as
  /// LimitationCode::kIncompleteFormTools, also if only some values are
  /// missing.
  std::optional<FormTool> form_tool;
  /// The options of a sweep or a loft. Each is absent for other features, and
  /// if it cannot be read for certain. The latter is reported as
  /// LimitationCode::kIncompleteSweeps, also if only some values are missing.
  std::optional<Sweep> sweep;
  std::optional<Loft> loft;
  /// Only for simple holes. What is not certain is reported as
  /// LimitationCode::kIncompleteSimpleHoles.
  std::optional<SimpleHole> simple_hole;
  /// What a feature does with whole bodies. Each is absent for other features.
  /// What is not certain is reported as
  /// LimitationCode::kIncompleteBodyOperations.
  std::optional<CombineBodies> combine_bodies;
  std::optional<MoveCopyBodies> move_copy_bodies;
  std::optional<DeleteBodies> delete_bodies;
  /// The sketches that an extrusion, revolution, rib, base flange, sketched
  /// bend, helix, hole, sweep or loft starts from, and the outlines of an edge
  /// flange or a hem. Also the sketch with the points of a sketch pattern.
  /// Empty for other features. What is not certain is missing and reported as
  /// LimitationCode::kUnknownFeatureSketches. A sweep has no profile if its
  /// section is a circle without a sketch, and no path if this is an edge.
  std::vector<UsedSketch> sketches;
  /// The bodies that the feature makes and changes. Absent in an assembly, see
  /// `changed_components`, and if SolidWorks has not listed them, as for
  /// suppressed features and most fillets, or if they cannot be read for
  /// certain. The latter is reported for extrusions, revolutions and hole
  /// wizard holes as LimitationCode::kUnreadableBodies, and for all features if
  /// only some of the changed bodies are missing.
  std::optional<FeatureBodies> bodies;
  /// Where reference geometry is. Each is absent for other features, and if it
  /// cannot be read for certain. The latter is reported as
  /// LimitationCode::kUnreadableReferenceGeometry.
  std::optional<ReferencePlane> reference_plane;
  std::optional<ReferenceAxis> reference_axis;
  std::optional<ReferencePoint> reference_point;
  std::optional<CoordinateSystem> coordinate_system;
  /// What the reference geometry was made from, in the order of the stream.
  /// This is not always the order in SolidWorks. Empty for other features, for
  /// the first three planes and for coordinate systems from numbers. If several
  /// points were made on a curve at once, only the first one has it. What
  /// cannot be read for certain is reported as
  /// LimitationCode::kUnreadableParents.
  std::vector<ParentReference> parents;
  /// Geometry of a plane sketch. Absent for other features, and for a sketch if
  /// it is not stored or cannot be read for certain. The latter two are
  /// reported as LimitationCode::kSketchesWithoutGeometry and
  /// kUnreadableSketches.
  std::optional<Sketch> sketch;
  /// In the order of the stream. SolidWorks also stores dimensions that it does
  /// not show, such as those of the unused second direction of a pattern. Of a
  /// sketch, only the dimensions with a name other than D1, D2 and so on are
  /// read, as the hole wizard creates them, unless the user has deleted them.
  /// Those that an equation sets or uses come last, also for sketches.
  /// SolidWorks only stores them there. Names are unique, except that a mitered
  /// flange has a length and a factor of each of the names D2 and D3.
  std::vector<Dimension> dimensions;
  /// Names of dimensions that are stored but cannot be read for certain.
  std::vector<std::string> unreadable_dimensions;
  /// Position of the name in the stream of the configuration.
  uint64_t source_offset = 0;
};

/// Suppression of an object of which only the number is known.
struct ObjectState {
  FeatureId id;
  Suppression suppression = Suppression::kUnknown;
};

struct ConfigurationFeatures {
  std::string configuration;
  /// The N of the streams "Config-N-...".
  uint32_t index = 0;
  /// In the order of the tree. Absent if SolidWorks has not stored the features
  /// of this configuration, as usual if it has never been active, or if they
  /// cannot be read.
  std::optional<std::vector<Feature>> features;
  /// The colour of the part, for everything without its own one. Also exists
  /// for configurations without `features`. Absent for assemblies, and if it
  /// is not at its known place. The colours of faces and bodies are in the
  /// Parasolid data, see openparasolid::ModelNode::colour.
  std::optional<Colour> colour;
  /// Dimensions that features share, such as the thickness of sheet metal.
  /// The features that use them have them among their dimensions, too, if this
  /// is certain. The names depend on the language of SolidWorks. Entries that
  /// have a name like D1 are left out. Only sketches are known to use them.
  /// Also exists for configurations without `features`. Some can be missing,
  /// which is reported as LimitationCode::kUnreadableSharedDimensions.
  std::vector<Dimension> shared_dimensions;
  /// Also exists for configurations without `features`. Absent if they cannot
  /// be read, which is reported as LimitationCode::kUnreadableEquations.
  std::optional<Equations> equations;
  /// The list of the document, in its order. It also exists for configurations
  /// without `features`. Absent if it cannot be read.
  std::optional<std::vector<ObjectState>> states;
};

enum class LimitationCode {
  /// The document has no suppression list.
  kNoStates,
  /// The suppression list of the document has an unknown layout.
  kUnreadableStates,
  /// The features of a configuration are stored, but cannot be read.
  kUnreadableFeatures,
  /// Some dimensions of a configuration belong to an unknown feature.
  kDimensionsWithoutFeature,
  /// Some extrusions of a configuration cannot be read, or their feature is not
  /// known.
  kUnreadableExtrusions,
  /// Some holes of a configuration cannot be read.
  kUnreadableHoles,
  /// The type, the dimensions or the start of some holes of a configuration are
  /// not certain.
  kIncompleteHoles,
  /// Some cosmetic threads of a configuration cannot be read.
  kUnreadableThreads,
  /// Some revolutions of a configuration cannot be read, or their feature is
  /// not
  /// known.
  kUnreadableRevolutions,
  /// Some edges of fillets and chamfers of a configuration cannot be read.
  kUnreadableEdges,
  /// The type or some sizes of fillets and chamfers of a configuration are not
  /// certain.
  kIncompleteFillets,
  /// What some patterns and mirrors of a configuration repeat cannot be read.
  kUnreadablePatterns,
  /// The directions, sizes or options of some patterns and mirrors of a
  /// configuration are not certain.
  kIncompletePatterns,
  /// The components, directions, sizes or options of some patterns and mirrors
  /// of an assembly are not certain.
  kIncompleteComponentPatterns,
  /// The sizes, edges, faces or bends of some features of sheet metal of a
  /// configuration are not certain.
  kIncompleteSheetMetal,
  /// The faces, thicknesses or directions of some shells of a configuration are
  /// not certain.
  kIncompleteShells,
  /// The factors or the centres of some scaled bodies of a configuration are
  /// not certain.
  kIncompleteScales,
  /// The sizes or directions of some helices of a configuration are not
  /// certain, or where their pitch changes.
  kIncompleteHelices,
  /// The points or the coordinate systems of some curves through points of a
  /// configuration are not certain.
  kUnreadablePointCurves,
  /// The sketches, faces or directions of some wrapped sketches of a
  /// configuration are not certain.
  kIncompleteWraps,
  /// The files, settings or sketches of some form tools of a configuration are
  /// not certain.
  kIncompleteFormTools,
  /// The options, the sizes or the path of some sweeps, or the options or sizes
  /// of some lofts of a configuration are not certain.
  kIncompleteSweeps,
  /// The ends, sizes or drafts of some simple holes are not certain.
  kIncompleteSimpleHoles,
  /// The bodies, transforms or operations of some features that combine, move,
  /// copy or delete bodies are not certain.
  kIncompleteBodyOperations,
  /// Some reference planes, axes, points and coordinate systems of a
  /// configuration cannot be read.
  kUnreadableReferenceGeometry,
  /// What some reference geometry of a configuration refers to is not certain.
  kUnreadableParents,
  /// Which bodies some features of a configuration change is not certain.
  kUnreadableBodies,
  /// Which sketches some features of a configuration start from is not certain.
  kUnknownFeatureSketches,
  /// The shared dimensions of a configuration are stored, but cannot be read.
  kUnreadableSharedDimensions,
  /// The equations of a configuration are stored, but cannot be read.
  kUnreadableEquations,
  /// Some plane sketches of a configuration cannot be read.
  kUnreadableSketches,
  /// The dimensions and relations of some plane sketches of a configuration
  /// cannot be read.
  kUnreadableSketchConstraints,
  /// Some plane sketches of a configuration have no geometry, and it is not
  /// certain that they are empty. Those that are stored with the equations are
  /// read.
  kSketchesWithoutGeometry,
  /// The colours of the features of a configuration cannot be read.
  kUnreadableColours,
  /// The components that some features of an assembly change are not certain.
  kUnreadableAffectedComponents,
  /// Some features of a configuration are missing, because their place in the
  /// tree is not certain. SolidWorks stores them with the equations.
  kFeaturesWithoutPlace,
  /// Which components some features of an assembly have changed is not certain.
  kUnreadableChangedComponents,
};

/// Something that could not be read.
struct Limitation {
  LimitationCode code = LimitationCode::kNoStates;
  /// ConfigurationFeatures::index. Absent if it concerns the whole document.
  std::optional<uint32_t> configuration_index;
};

struct FeatureTree {
  /// In the order in which SolidWorks stores the configurations.
  std::vector<ConfigurationFeatures> configurations;
  std::vector<Limitation> limitations;
};

/// Reads the feature tree of a part.
///
/// @param inspection Complete result of openswx::InspectContainer().
/// @return An error if the file does not list its configurations or if the
/// features of no configuration can be read.
[[nodiscard]] openswx::Result<FeatureTree> ReadFeatureTree(
    const openswx::ContainerInspection& inspection);

[[nodiscard]] const char* ToString(Suppression suppression) noexcept;
[[nodiscard]] const char* ToString(SuppressionSource source) noexcept;
[[nodiscard]] const char* ToString(LimitationCode code) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_FEATURE_TREE_H_
