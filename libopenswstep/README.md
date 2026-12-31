# libopenswstep

An MIT-licensed C++20 static library that creates ISO 10303-21 STEP documents
from selected SolidWorks/Parasolid bodies, as AP214 (`AUTOMOTIVE_DESIGN`) or
optionally AP242.
It uses `libopenswx` for container inspection and extraction, `libopenswfeat`
for cosmetic threads, and `libopenparasolid` for sequential decoding, the model
graph and complete body geometry binding. It has no CAD-kernel dependency. The core builds with
`-fno-exceptions` under GCC/Clang and returns `openparasolid::Result<T>`.

## Supported geometry

| Source geometry | STEP representation |
| --- | --- |
| LINE, CIRCLE and ELLIPSE wire edges, including supported source trim wrappers | `EDGE_BASED_WIREFRAME_SHAPE_REPRESENTATION`, with shared `VERTEX_POINT` and `EDGE_CURVE` instances |
| Open polynomial/rational B_CURVE wire edges, including unclamped source axes and certified partial intervals | Exact `B_SPLINE_CURVE_WITH_KNOTS` and, for positive homogeneous weights, `RATIONAL_B_SPLINE_CURVE` |
| Vertex-free full circle/ellipse wire rings | One exact conic with a synthetic seam vertex shared by both edge ends |
| Point-only acorn bodies | `GEOMETRICALLY_BOUNDED_WIREFRAME_SHAPE_REPRESENTATION` containing a `GEOMETRIC_CURVE_SET` |
| Planar polygon faces bounded by LINE edges, with polygonal and/or full circular holes | `ADVANCED_FACE`, one `FACE_OUTER_BOUND`, interior `FACE_BOUND` instances, `EDGE_LOOP` and source-oriented edges |
| Single convex planar contour containing LINE/CIRCLE/ELLIPSE edges | Exact source `EDGE_CURVE` instances, including rounded profiles, circular/elliptic sectors, two-edge segments/lenses and split conics |
| Single convex planar contour additionally containing polynomial quadratic/cubic B_CURVE edges, including smooth multi-span bounds | Exact `B_SPLINE_CURVE_WITH_KNOTS` edge bounds, analytic polynomial area and whole-curve plane/curvature checks |
| Certified simple, possibly concave planar LINE/CIRCLE/ELLIPSE and quadratic/cubic polynomial B_CURVE contours with unnested holes | Exact source edges; bounded control-hull certificates and analytic area preserve topology |
| Rectangular SWEPT_SURF patches with matching open clamped polynomial B_CURVE profiles and straight generators | Exact degree-(p,1) B-spline surfaces, original profile knots, signed sweep parameters and analytic surface flux |
| Open limited PLANE/CONE and PLANE/ring-TORUS intersection edges | Tolerance-bounded cubic B-splines, support-equation trace checks and unchanged source topology |
| Transversal intersections of two PLANE/CYLINDER/CONE/SPHERE/ring-TORUS supports, open or as complete rings | Cubic B-splines within half the tolerance of the exact curve, certified by an interval Newton test |
| Other open intersections, for example of a SPUN_SURF with a B_SURF or of a SWEPT_SURF with several spans | Cubic B-splines through solved points, whose distance is sampled; the proofs of the adjacent faces must show that they stay on both surfaces |
| SWEPT_SURF faces with a spline or an ellipse as section and any other boundary than four matching edges | Exact B-spline surface with the proofs of B_SURF faces |
| CYLINDER/CONE/SPHERE/ring-TORUS faces with holes, and bands between two loops around a cylinder, cone or sphere | Analytic supports; interval checks of every loop, of the distances between loops and of their nesting, bounded surface flux |
| Single contractible CYLINDER/CONE/ring-TORUS loops with conic or degree-one-to-three spline bounds | Analytic supports, interval UV simplicity/periodicity checks and bounded surface flux |
| Certified single-span polynomial/rational SWEPT_SURF graph strips and direct transverse plane intersections | Exact intersection curves and tensor supports, rational UV bounds, whole-region gap checks and bounded flux |
| Rectangular rational quadratic/cubic SWEPT_SURF patches with identical profile weights and convex planar caps | Exact rational tensor surfaces with bounded area/flux verification; general rational B_SURF trims remain unsupported |
| Single hole-free concave planar LINE/CIRCLE contour with certified minor arcs | Exact source curves and analytic area; chord, departure-cone and sagitta checks certify simplicity |
| Convex planar LINE/CIRCLE contours with polygonal and/or full circular holes | Exact curved outer bound, source hole loops, analytic containment and net area |
| Polygonal or complete circular outer bounds with convex multi-edge LINE/CIRCLE/ELLIPSE and polynomial quadratic/cubic B_CURVE holes | Exact source hole curves and analytic net area; conservative analytic envelopes certify containment |
| Planar annular sectors with two concentric circular arcs and two radial lines | Exact single-loop `ADVANCED_FACE`, including nonconvex major sectors and analytic source-curve area |
| Single-edge full CIRCLE/ELLIPSE planar disks | Exact conic `EDGE_CURVE` and one `FACE_OUTER_BOUND`; source seam vertex reused or one synthetic seam added |
| Circular planar faces with polygonal and/or circular holes | Exact circular outer bound, source polygon edges and circular inner bounds, including annuli and mixed holes |
| Sheet bodies | `SHELL_BASED_SURFACE_MODEL` with one open/closed shell per shared-edge-connected component |
| Complete CYLINDER bands between two full coaxial circles | Exact `CYLINDRICAL_SURFACE` with two circular `FACE_BOUND` loops |
| Complete CYLINDER bands between separated monotone CIRCLE/ELLIPSE profiles with isolated axial steps | Exact source bounds, oblique cuts and stepped rims; analytic variable-height volume |
| Partial CYLINDER patches with two circular arcs and two axial generators | Exact `CYLINDRICAL_SURFACE` with one four-edge outer bound, including major arcs and parameter-seam crossings |
| Complete CONE bands between two full coaxial circles with positive radii | Exact `CONICAL_SURFACE`, including expanding/narrowing frustums and conical tubes |
| CONE faces with one corner at the apex | Exact `CONICAL_SURFACE` with the unchanged edges up to the apex; the check replaces the last micrometres by an arc around the axis |
| Plane faces with a loop through a vertex twice | One `FACE_BOUND` for each part of the loop; the curves of the parts must not touch |
| Cylinder, cone and torus faces with loops that touch in a vertex, also along the tangent of a circle around the axis | One `FACE_BOUND` for each loop |
| Complete CONE caps with one circular loop and one isolated apex | Exact `CONICAL_SURFACE` with one circular `FACE_OUTER_BOUND`; the certified apex remains an implicit surface singularity |
| TORUS caps up to a pole, where the tube crosses the axis, with one loop and one isolated vertex | The torus with only the loop, as in SolidWorks; the pole remains an implicit surface singularity |
| Partial CONE patches with two circular arcs and two straight cone generators | Exact `CONICAL_SURFACE` with one four-edge outer bound, including expanding/narrowing sectors |
| SPHERE caps with one full latitude circle or bands with two coaxial circles | Exact `SPHERICAL_SURFACE`, source circular bounds and analytic volume contributions |
| Complete regular ring TORUS faces without trimming loops | Exact boundary-free analytic face; no source seams or vertices are invented |
| Complete SPHERE faces without trimming loops | Exact `SPHERICAL_SURFACE`; STEP requires a bound, so one `VERTEX_LOOP` at a pole is written |
| Regular positive-sheet TORUS bands between two full coaxial circles, including spindle/horn trims and split circular cuts | Exact `TOROIDAL_SURFACE` with source-oriented circular bounds and analytic volume contributions |
| SPUN_SURF with an unbounded circular generator in an axial meridian plane of a regular ring torus | Equivalent analytic `TOROIDAL_SURFACE`, preserving source normal orientation and boundary edges |
| SPUN_SURF with a centered circular pole-to-pole half-meridian | Equivalent analytic `SPHERICAL_SURFACE`; complete circular cuts may be oblique to the source spin axis |
| SPUN_SURF with an elliptic generator parallel to the spin axis, also beside it | Exact `SURFACE_OF_REVOLUTION` of the ellipse; the same interval checks as for ring tori |
| Other SPUN_SURF faces with a B_CURVE profile or a bounded part of an ELLIPSE, also from pole to pole | Exact rational B-spline surface of the part around the face, then checked like a B_SURF face |
| Edges with splines above the third degree, and rational ones around planes | Cubic B-splines within a small part of the tolerance, only if the body cannot be exported otherwise |
| B_SURF patches whose four edges run along parameter lines, or three edges and an apex | Exact B-spline surface restricted to the patch, rational or not; certified edges, regularity, simplicity and volume |
| B_SURF faces inside other loops, with or without holes, whose edges are lines, circles, ellipses or splines up to degree three | Exact B-spline surface; every edge is proven to follow it within the tolerance, the loops to be simple and separate in the parameter plane, the surface to be regular and free of self-intersections around them. Where the edges leave the surface across a side, it is continued in straight lines, as in Parasolid. On closed surfaces, also bands between two loops around the surface, with windows as long as a parameter line passes all of them |
| BLENDED_EDGE faces: rolling balls with a constant radius, also on other blends, along straight, circular or elliptic cliff edges and ending in a point | Rational B-spline surface fitted to the blend, then checked like a B_SURF face; the distance from the blend is only sampled between the fitted sections |
| OFFSET_SURF faces of B_SURF surfaces | Bicubic B-spline surface fitted to the offset, then checked like a B_SURF face; the distance from the offset is only sampled between the knots |
| Tolerant edges between planes, cylinders and B-surfaces, as in lofts | One of the stored curves, exact in space; all others, including helices and curves up to the third degree on cylinders, are proven to follow it within the tolerance |
| Intersections and helices between a cylinder and a B-surface along a knot line of the B-surface | This knot line, exact on the B-surface and proven to run beside the cylinder within the tolerance |
| Certified paired planar/rotational and cylinder/rational-carrier tolerant circular edges | Shared exact circular 3D master with `SURFACE_CURVE`, both source `PCURVE` representations and declared edge uncertainty |
| Solid bodies with one material region and one connected closed supported shell | `MANIFOLD_SOLID_BREP` inside `ADVANCED_BREP_SHAPE_REPRESENTATION` |

Coordinates remain in the source frame. **The caller must specify metres or
millimetres**; units are declared in the STEP context, without scaling source
coordinates. Binding tolerance is positive, finite, in those source length
units, and is the base STEP uncertainty. Certified tolerant edges may use a
larger explicitly transmitted `EDGE.tolerance`; the maximum actually used is
written to STEP and returned as `ExportStatistics::length_uncertainty`.
`use_source_edge_tolerances = false` requires the caller tolerance alone.
With `max_edge_tolerance`, faces that only meet within a transmitted tolerance
up to this limit are checked with their own boundary curves; STEP gets one of
them, and a volume check covers the gap. The same limit holds for a transmitted
`VERTEX.tolerance`: the edges around such a vertex may end beside it, by at most
this tolerance. Faces with such corners are checked with the widest gap at their
corners instead of the caller tolerance, and the length uncertainty records it;
all other faces keep the caller tolerance. `SolidWorksExportOptions()` sets 50
micrometres, tried only after all other attempts.
Natural conic parameters remain radians. Source vertex/edge identities are reused within the exported
body. Conic intervals longer than one turn are rejected because a single
`EDGE_CURVE` cannot preserve their turn count.

Open B-spline wire edges support complete or partial natural domains, in either
direction, including nested source trim wrappers, explicit caller intervals and
nonuniform knots. Complete-domain curves retain degree, distinct knots,
multiplicities and control order unchanged when their source axis is clamped.
Rational controls contain weighted coordinates: each pole is divided by its
positive weight, and the weights are serialized separately in the STEP complex
entity. Polynomial controls are written directly. Three spatial coordinates are
required; two-dimensional parameter curves are not treated as 3D wire curves.
The source classification bytes are not assumed to be equivalent STEP enums.

Partial intervals are restricted by homogeneous knot insertion at both selected
ends. Interior cut knots reach degree multiplicity; cropping the control net and
adding one endpoint knot clamps each new end. Unselected pieces are removed,
while the degree, source parameter values and retained interior knots stay in
the source frame. Positive rational weights are interpolated along with weighted
coordinates. This is an algebraic restriction of the same B-spline, subject to
double precision; it does not fit a replacement curve. The resulting endpoints
must still meet the named source vertices within the caller's length tolerance.
Distinct selected edges on one basis receive their own restricted curves.
The reader's trim-sense checks still apply: a descending outer trim on a
positively sensed inner trim is contradictory and remains rejected.

Unclamped open source axes use the same restriction, including complete natural
domains. For the expanded source knot vector `U`, degree `p` and control count
`N`, that domain is `[U[p], U[N]]`; it is not the span between the smallest and
largest transmitted knots. Knot insertion followed by cropping removes the
inactive exterior data and clamps the selected endpoints. Nonuniform and
asymmetric exterior layouts retain their active source polynomial pieces and
parameter values. Exterior knots never authorize extrapolation beyond the
natural domain. Axes already having endpoint multiplicity `p` can lose their
inactive end knots without inserting or changing controls.

The resulting end knots are clamped with degree-plus-one multiplicity; the source
spline must be open and nonperiodic. Every retained interior Cartesian control point must lie
strictly between the two supporting planes normal to the endpoint chord, with
clearance for source tolerance and coordinate roundoff. The positive-weight
convex hull property then excludes either endpoint everywhere inside the curve,
so the STEP edge limits retain the complete selected source interval. This
conservative certificate can reject valid curves. Curves that reach beyond the
planes are therefore divided: the parts at the ends must pass the same test at
their end, and the boxes of all other parts must keep clear of it. It does not certify global
wire simplicity. Every retained interior control consumes one shared comparison
check. Restriction of partial or unclamped domains additionally charges one check per original control
for the source copy and per output control at each knot insertion. Temporary
control storage retains the reader evaluator's one-million-scalar limit.
Closed or periodic spline wires remain unsupported. Planar faces additionally
support the polynomial boundary subset described below. No fitting,
resampling or tessellation replaces the source curve.

Body binding validates recorded incidence, directed intervals, finite curve
membership samples, loop closure and shared-edge endpoints. The exporter also
checks polygon area/orientation, bounded segment comparisons and containment,
edge valence and connected vertex links. Sheet orientations propagate across
shared edges; nonorientable components fail explicitly. For solids, the face
sides of the material shells determine outward orientation, and paired edges must
agree. The signed volume of every shell is enclosed: exactly one shell must be
positive, the outer one. All others are negative and become the voids of a
`BREP_WITH_VOIDS`; together they must be smaller than the outer shell. It is not
checked that voids lie inside the outer shell and beside each other. The void
regions of the source are not emitted as additional solids.

Each planar face has exactly one outer loop whose winding agrees with its
effective source normal. Hole loops have opposite winding and must lie strictly
inside that outer loop. Source loop order is preserved; the outer loop need not
come first. Crossings, touching or tolerance-ambiguous edges, nested holes and
disconnected islands are rejected. Through holes in closed planar solids retain
their interior walls and subtract from enclosed volume.

Polygon faces may additionally contain complete one-edge circular holes, in
any source-loop order and with named or vertex-free seams. These circles must
be oppositely wound, have centers inside the polygon material and remain more
than two source tolerances from every polygon segment and other circular hole.
Analytic point-to-segment distances test the entire disk against concave outer
boundaries and polygon holes; containment tests also exclude circles outside
the outer polygon or nested inside a polygon hole. A circle enclosing a polygon
hole is rejected. Each source circle remains an exact shared `EDGE_CURVE`.
The net area subtracts both polygonal and circular holes and contributes
analytically to the solid-volume check. Supported closed shells therefore also
include polygonal prisms with complete cylindrical through bores.

Conversely, a complete one-edge circle may bound a face with polygonal and/or
circular holes. Every polygon vertex must lie strictly inside the outer disk,
with more than two source tolerances of radial clearance. The disk's convexity
then bounds all straight segments and the enclosed polygon, even for a concave
hole profile. Polygon self/inter-loop intersections, nesting and disk-to-polygon
clearance use the same checks as the polygon-outer subset. The outward-wound
source circle determines the outer loop regardless of list order; the original
curves, vertices and loops remain unchanged. Net area is the outer disk area
minus all polygon and circular hole areas.

Planar annular sectors support one four-edge loop alternating between two
concentric `CIRCLE` arcs and two radial `LINE` edges. The outer arc winds with
the effective face normal and the inner arc against it; both select the same
azimuth span, strictly shorter than one turn. Circle support planes, center
agreement, resolved radial width, radial edge direction and separation of the
two radial boundaries are checked analytically. Straight edges must leave the
inner circle outward. Area is integrated over the original lines and arcs,
including negative inner-arc contributions; no polygonal replacement is made.
Small and major sectors, inward sheets and parameter-seam crossings are
supported. Together with partial cylinders this also permits closed annular
sector solids. Each sector consumes five shared checks. Nonconcentric or
nonradial variants and additional hole loops remain unsupported. Existing
convex profiles, including nonconcentric stadium arcs, retain their separate
validation and corner budget.

The mixed line/conic-arc subset supports one convex outer contour with at
least two edges and distinct non-null source vertices. It checks nonnegative
source-oriented arc curvature, convex corner turns and one full revolution of
the boundary tangent. Accepted negative corner noise is bounded by both an
angular limit and the source length tolerance divided across a conservative
perimeter bound and the corners. Every corner consumes one comparison-budget
check. Conic support planes are checked over the entire circle or ellipse;
straight endpoints retain plane membership checks. Area is integrated
analytically over each source line/arc.
No chords, fitted curves or triangulation replace the source boundary.

A hole-free convex planar outer contour may additionally contain polynomial
quadratic or cubic B-spline edges, including multiple Bezier pieces within one
source edge. Source intervals can be partial or start from an unclamped axis;
homogeneous knot insertion and cropping isolate the selected interval without
changing its parameter frame. For validation, each selected knot span is
restricted to a Bezier piece. Its three or four controls must lie in the face
plane within the source length tolerance. Their convex hull then certifies
that whole piece's plane membership.
This conservative hull test can reject curves whose actual excursion is within
tolerance. The serialized edge retains the wire exporter's endpoint separation
certificate and checks its rounded endpoints against the named source vertices.

The derivative of a quadratic Bezier curve interpolates its two endpoint
derivatives. For cubics, the middle derivative control must also remain ordered
inside the endpoint tangent cone. The resulting Bernstein coefficients of
`cross(C',C'')` are nonnegative, certifying whole-interval curvature without
sampling. A zero middle derivative control is allowed; the nonzero endpoint
controls still keep the derivative nonzero inside the interval. A nonzero
middle control pointing outside the cone is rejected, including hidden
inflections and reversals that endpoint turning alone would miss. This is a
sufficient certificate and can reject other valid convex cubics.
Nonnegative tangent turning shorter than pi excludes inflections
and interior derivative reversals; degenerate endpoint derivatives fail. The
projected control-polygon perimeter of each piece must exceed the source length
tolerance. Existing convex-corner and full-revolution checks apply to the contour,
including adjacent LINE/CIRCLE/ELLIPSE edges. Consecutive pieces within one
spline edge must have continuous projected tangent directions; their nonzero
parameter speeds may differ. For knots of full degree multiplicity, the per-join
angular noise allowance is `min(1e-10, tolerance/perimeter)/piece_count`, in
radians. Lower multiplicities prove C1 continuity directly from the source
basis: both rounded piece tangents are compared with its nonzero shared
derivative. Their total angular mismatch must remain within
`tolerance/perimeter/piece_count`. A signed correction removes the artificial
turn introduced by rounding restricted controls at large coordinate offsets.
No source geometry or output tolerance is changed. Genuine internal
kinks are unsupported, even when the resulting contour would be convex.
For projected controls `P,Q,R`, the exact doubled signed area contribution is
`(2*cross(P,Q) + cross(P,R) + 2*cross(Q,R))/3`, with the source traversal sign.
For cubic controls `P,Q,R,S`, the corresponding contribution is
`(6*cross(P,Q) + 3*cross(P,R) + cross(P,S) + 3*cross(Q,R) + 3*cross(Q,S) + 6*cross(R,S))/10`.
The control polygon supplies only a conservative perimeter bound; it is not
serialized as the boundary. Piece areas and tangent turning are accumulated in
source traversal order. STEP retains a single selected source B-spline per edge,
including its interior knots and multiplicities; internal validation pieces
are never emitted as additional edges. Rational spline bounds and polynomial
degrees above three are replaced by cubic splines first; additional hole loops
inside spline outer contours remain unsupported.
B-surface faces whose loops cross a seam, tolerant edges between B-surfaces and
curved surfaces other than cylinders, blends along cliff edges that are neither
straight nor circular nor elliptic, and blends with a variable radius remain
open.

Each Bezier piece consumes one plane check per control; each cubic additionally
consumes one derivative-cone check. These are charged alongside the existing
corner checks and final edge endpoint-hull check. Restrictions during both face
preparation and edge serialization share the same work budget. A full two-edge
parabolic segment consumes six checks; a partial segment of the same clamped
quadratic consumes 56, including both sets of knot insertions.
Multi-span validation additionally charges each piece restriction and one check
per internal tangent join. A clamped two-span full parabolic bound with a chord
consumes 29 checks for a simple interior knot or 22 for a double knot; partial
intervals with two new interior endpoints crossing that knot consume 89 or 92
checks, respectively. The extra work isolates polynomials for proof and does not
alter source topology.
For clamped cubic fixtures, a full two-edge segment consumes nine checks and its
partial interval consumes 107. Two-span full cubic bounds consume 52, 43, or 32
checks for interior multiplicities one, two, or three, respectively. Both C1
and explicitly verified tangent joins consume one shared check each.

Elliptic tangent turning is computed analytically, rather than equating the
ellipse parameter to its tangent angle. Arcs exceeding half a revolution,
split ellipses, reversed traversal and mixed circle/ellipse lenses are supported.
Arc length is bounded by the smaller/larger radius times the absolute parameter
span; the lower bound must exceed the source tolerance, while the upper bound is used
for conservative area and corner-noise checks. Extremely eccentric or tiny arcs
whose lower bound is unresolved are rejected explicitly.

Convex outer contours containing only `LINE` and `CIRCLE` edges may also
contain complete one-edge circular holes. Each hole is checked against every
supporting tangent half-plane of the outer contour. For an arc, a conservative
clearance bound is calculated over its complete directed interval using the extrema
of `A*cos(t) + B*sin(t)`, including major arcs and parameter-seam crossings.
Checking only arc endpoints would miss disks crossing the middle of a rounded
corner. The implementation uses projected source tangents and a conservative
normal-length bound, without sampling or replacing arcs by chords.

Every circular hole must wind against the effective face normal and remain
more than two source tolerances inside all support lines. Hole pairs must be
separated by more than the sum of their radii plus two tolerances; touching,
overlapping and nested holes fail explicitly. Source loop order and named or
vertex-free ring seams are preserved. Each outer corner, hole/outer-edge pair
and hole/hole pair consumes one shared check. Net area subtracts all circular
disks and contributes to the existing solid-volume integral. Closed supported
mixtures therefore include cylinder-sector solids with cylindrical through
bores.

The same curved outer subset also supports polygonal holes, including concave
hole profiles and mixtures with complete circular holes. Every polygon vertex
must remain more than two source tolerances inside all outer support lines.
Because the outer region is convex, this also contains each entire straight
edge and the polygon interior. Each vertex/outer-edge pair consumes one check.
Polygon holes must wind against the effective normal, be simple, mutually
separated and nonnested. These tests reuse the existing polygon segment and
containment checks. Mixed disk/segment distance and containment tests exclude
circle/polygon crossings, touching and nesting in either direction. Their
shared-budget accounting is the same as in the polygon/full-circle subsets.
Source loop order is retained even when polygonal or circular holes come first.
Net area subtracts both hole types. Closed supported mixtures include sector
solids with polygonal through bores and unchanged analytic outer mantles.

A polygonal or complete one-edge circular outer bound may also contain
convex multi-edge `LINE`/`CIRCLE`/`ELLIPSE` holes, optionally containing supported
polynomial quadratic/cubic B-spline edges, alongside polygonal and full-circle
holes. The curved hole must wind against the effective face normal. The
existing convexity and exact source-curve area checks validate each complete
hole contour. Analytic directed-arc extrema produce enclosing rectangles in
the face frame, expanded for source tolerance and coordinate roundoff. These
rectangles certify strict containment and separation using the established
polygon/full-circle checks. The original outer loops and other holes are
validated before testing the additional envelopes. Ellipse extrema retain the
separate major/minor radius coefficients in each projected direction; tangent
turning and area use the existing analytic ellipse checks. Rotated frames,
major elliptic segments and split ellipses preserve their original parameters
and source edges. This support requires a multi-edge contour. Complete ellipses
of a single edge, as holes or around them, use the certificate of general planar
loops instead.

Spline holes use the same whole-curve plane, curvature, smooth-join and analytic
area certificates as hole-free spline contours. Exact restriction to each
selected source interval provides a control hull; projections of all retained
controls enclose the entire spline in the face frame. These bounds join the
analytic line/conic bounds in one tolerance-expanded rectangle per hole. Source
knots, multiplicities, parameter intervals and edge identity remain intact;
validation never converts a spline into polygon edges. Multiple spline holes,
including mixtures with polygonal and full circular holes, are supported in
either face sense and any source loop order. Rational and degree-above-three
splines are replaced by cubic ones first. More general simple spline outer contours
and curved holes use the independent control-hull certificate below.

For nearly tangent contours at large world coordinates, explicit source fin
intervals avoid ambiguity from re-inferring parameters at rounded endpoints.
Planarity, area and full-loop simplicity remain required; a failed convex
certificate may instead use the independent simple-loop certificate.

Envelopes are used only for validation. They are never serialized and their
areas are never subtracted from the face: net area uses each original curved
contour's analytic integral. This preserves rounded slots, major circular
segments, split-circle holes and their source vertices/edges, including
parameter-seam crossings. Closed supported shells can therefore include
prisms with rounded through bores. Original loop order and outer-bound identity
remain intact. One shared check is charged for every curved edge's extrema,
in addition to its convex corner check. The original mixed-boundary checks
and the envelope-augmented checks both consume the same shared budget. Spline
holes additionally charge one check per retained envelope control, the existing
polynomial plane/curvature/join checks and each restriction performed for the
curve certificate, control envelope and final source-edge serialization.

The envelope test is conservative: geometrically disjoint holes may have
overlapping rectangles, or a valid curved hole's rectangle may leave its outer
boundary. Spline controls may leave that boundary even when the actual curve
fits. When this fast certificate returns unsupported-format, the exporter
tries the independent simple planar region certificate on all original loops.
Bounded Bezier hull subdivision can prove containment and separation for tight
circular/elliptic holes and polynomial spline holes whose original control
hulls cross the outer boundary. Full-circle loops participate in that proof;
original loop order, curves and analytic area are preserved. Both attempts
consume the same caller work budget. Exhausted budgets and other source errors
are propagated; unresolved containment remains explicitly unsupported. No
length tolerance is increased and no validation chords replace STEP curves.
See the Parasolid XT documentation, Chapter 5, geometric definitions of Circle,
Ellipse and B-curve, for the source curve terminology.

The separate single-edge conic-loop subset requires a complete circle or
ellipse per loop. The exporter checks the maximum plane residual over the entire analytic curve, not
just the binding samples, and validates winding against the effective face
normal. Circular outer/inner loops may appear in any source order. Every hole
must lie inside the outer circle, and holes must be mutually disjoint; each
separation must exceed two source tolerances. Single-edge elliptical holes remain
unsupported in this conic-loop subset.

Profiled complete cylindrical bands additionally support two full-azimuth
boundaries assembled from `CIRCLE`/`ELLIPSE` arcs and isolated axial `LINE`
generators. This includes oblique planar cuts and stepped or scalloped rims.
Every complete supporting conic must project onto the cylinder's radial circle;
endpoint membership alone is insufficient. Each profile must wind monotonically
once, and the two complete axial ranges must be separated by more than two
source tolerances. Overlapping ranges remain unsupported, even for some valid
parallel oblique cuts. Source arcs and axial generators remain exact STEP edges.
The analytic volume integral retains transverse origin terms for variable-height
bands; complete azimuth alone does not make these terms vanish.

Single hole-free planar `LINE`/`CIRCLE` contours can also have concave corners
and minor circular arcs when conservative certificates establish simplicity.
The endpoint chord polygon must be simple with positive winding. Arc departure
cones separate adjacent curves outside the join tolerance; sagitta envelopes
separate nonadjacent curves. Ambiguous envelopes return unsupported-format,
including some valid close contours. These chords are validation aids only:
STEP retains the original circular arcs and analytic source-curve area.
The minor-arc method remains an inexpensive analytic certificate. The general
control-hull path can additionally certify concave elliptic/spline contours,
curved outer bounds with curved holes, inflections and C0 spline joins. Exactly
one loop must have positive winding relative to the face normal. All holes
must be oppositely wound, strictly contained and unnested, regardless of source
loop order.

The general path restricts polynomial quadratic/cubic spline spans to exact
Bezier pieces and represents conic arcs by positive-weight rational quadratic
hulls. Subdivision is bounded to 24 levels and consumes the shared work budget.
A monotone control projection certifies each piece's injectivity. Separating
axes certify unrelated hulls; collinear lines also use tangential axes. Adjacent
source pieces may meet only inside their admitted endpoint tolerance balls or
where a strict separating plane proves disjoint interiors. Proofs on a parent
piece remain valid for its subdivisions. This handles tangent joins without
requiring an artificial gap at their common source vertex.

Across distinct loops, complete hulls must be separated by the source length
tolerance. Replacing each piece by its chord is then a homotopy avoiding every
other loop, so chord winding gives certified containment. Independently
computed endpoints may differ within the already certified join tolerance.
The winding polygon explicitly connects each piece's end to the next piece's
start, including the closing join. Omitting these tiny connectors can falsely
report nesting when a test ray passes through a rounding gap. Each source
chord and each connector consumes one shared budget check. Clearance between
loops keeps these certified join connectors away from other contours; this is
only a validation construction, with no snapping or source-geometry repair.
Gaps exceeding the source tolerance still fail the existing join certificate.
Exact polynomial and analytic conic integrals give net face area. Validation pieces never become
STEP edges: source knots, edge counts and topology are retained. Irreplaceable
rational/higher-degree spline bounds identify the source curve and edge.
No tolerance is enlarged, and an unproven certificate rejects the whole body.

## Polynomial sweep patches

A supported `SWEPT_SURF` has one four-edge, non-isolated loop alternating two
polynomial B_CURVE profiles and two LINE generators. Profiles must share the
source section's degree, knot basis and selected interval. Complete restricted
control arrays prove constant translations along the stored sweep; this is not
an endpoint-only recognition. The reader's transverse projection certificate
excludes folded/singular support. All four corners must identify one oriented
parameter rectangle, with height greater than the source length tolerance.
Tolerant fin pcurves and trim layouts outside the strips below and
the bounded rational rectangle subset remain unsupported.

Single-span polynomial or positive-weight rational quadratic/cubic sections
additionally admit one
variable-height graph strip. Both boundary curves retain the same section
basis/interval; whole-control residual bounds place them along the sweep.
Strictly positive height-difference coefficients keep them separated everywhere.
Two straight generators and the four directed corners certify one region.
The original source projection certificate excludes a folded support. The
finite tensor box covers the strip, with emitted-pole rounding checked; the
original boundary curves define its actual non-rectangular trim. Rational
profiles must have identical stored weights. Polynomial Bernstein products
integrate height times surface flux exactly; rational products have denominator
W³ and use bounded outward quotient integration. Both retain uncertainty in
the shell-volume certificate. Multispan variable strips and additional loops
remain unsupported.

Each face emits its own finite `B_SPLINE_SURFACE_WITH_KNOTS` of degree `(p,1)`.
Its U knots and signed V displacement bounds remain in source parameters.
Distinct trims sharing a source support do not reuse another patch's finite
domain. Original boundary curves and vertices stay shared. The exact integral
of `(C-origin) cross C'` gives signed sweep flux and participates in the closed
solid volume check. Neither the surface nor the volume uses tessellation or
numerical area quadrature (XT 5.2.2.10, p. 67; B_CURVE 5.2.1.4, p. 38;
B_SURFACE 5.2.2.9, p. 63).

Two original MIT native SolidWorks fixtures in the sibling testdata repository
verify single-span and nonuniform multi-span cubic prisms against native STEP,
including material normals and bidirectional solid differences. Synthetic
independent OCCT regressions cover concave spline notches, mixed/curved holes,
inflections, C0 joins, tangent cusps and close conic contours. Private source
models and derived comparisons remain outside the repositories.

Complete cylindrical bands use two circular cut loops at distinct axial
levels. Their radii, axis alignment, centre positions and opposite winding are
checked analytically, including whole-circle axial variation beyond the binding
samples. Cylindrical bands have two `FACE_BOUND` instances without a distinguished
outer loop. Caps and mantles share their source circular edges and seam vertices;
vertex-free edges receive one shared synthetic seam vertex per edge. Source
closed-edge endpoints remain distinct in the manifold vertex-link check even
when they refer to the same seam vertex.

Solid cylinders, tubes and other closed supported shells use the existing
material-side and manifold checks. Signed volume includes analytic divergence
integrals for planar conic regions and complete cylinder bands. Inner mantles
and cap holes subtract from volume. This introduces no tessellation. Importers
may introduce periodic seam edges on cylindrical faces and split circular
boundaries when their seams have different phases. The exported edge statistics
count source boundary edges rather than the additional importer edges.

Partial cylinder patches support one four-edge loop alternating between two
`CIRCLE` arcs and two axial `LINE` generators, with four distinct source vertices.
Both complete supporting circles must be coaxial at the cylinder radius, at
levels separated by more than two source tolerances. Opposite arc windings must
agree with the effective face normal and select equal azimuth spans strictly
shorter than one turn; the two generators must remain more than two tolerances
apart. Whole-circle displacement/tilt and straight-generator drift are bounded
analytically. The source loop becomes one `FACE_OUTER_BOUND` with its four exact
curves. Major arcs, reversed axes, inward sheets and parameter-seam crossings are
supported. Closed supported mixtures include quarter-cylinder sector solids.
Partial-cylinder flux retains transverse translation terms; these cancel only
for horizontal complete azimuth bands. Five shared checks cover each patch's four edges
and cut-pair comparison. Other cylinder trimming contours, holes in a patch and
elliptic cuts in partial patches remain unsupported.

Complete conical bands use the same coaxial cut, winding and budget checks as
cylinders, with the linear profile `r(z) = r_ref + z * sin(a) / cos(a)` used by
libopenparasolid. Both cut radii must exceed the source tolerance; linearity
keeps the band on the positive-radius branch between them. Signed volume
includes the analytic conical flux, including inward conical tube walls.
Narrowing source cones use a positive STEP semi-angle and reversed exported
axis. The reference origin may be at the apex, provided both boundary circles
are away from it.

A complete cone cap may instead have one isolated vertex loop at its true apex
and one full circular loop. The exporter validates the apex against the signed
source cone, the entire cut circle's coaxiality and profile radius, positive
axial separation, and winding relative to the face normal. Loop order and
vertex-free or named ring seams are supported. One shared boundary check is
charged. The zero-radius endpoint participates in the exact conical flux used
for solid orientation checks.

Native SolidWorks AP214 output represents this cap with the conical surface
and only the circular outer bound. The exporter uses the same representation:
after validation, the isolated loop is represented by the cone's singularity,
without an empty EDGE_LOOP, an additional VERTEX_LOOP or a fabricated edge.
No face or regular source edge is omitted. The apex is not counted as a
separately serialized STEP vertex; OCCT reconstructs it on import. A vertex
shared with another isolated cap or a regular face boundary is rejected.
Faces with only a corner at the apex are described with the general trimmed
regions. Additional loops and points away from the apex remain unsupported or
invalid. Synthetic radius-3/height-2 cones cover
both signed profile directions, source loop orders, reference origins,
translated frames, binary decoding and independent OCCT volume checks. Private
native reference files used during investigation are not stored in the project.

Partial conical patches support one four-edge loop alternating between two
coaxial `CIRCLE` arcs and two straight `LINE` generators. Both cut radii must
exceed the source tolerance and match the source linear cone profile. The
whole-circle bound includes center displacement, tilt and slope-dependent
radius variation. The lower and upper arcs must select equal azimuth spans,
strictly shorter than one turn, and have opposite winding consistent with the
effective face normal. The two generators must stay more than two tolerances
apart even at the smaller cut radius. Each straight edge is checked against the
cone ruling over its entire length; twisted connections between different
azimuths are rejected. Source edges and vertices remain exact and shared.
Major arcs, parameter-seam crossings, inward sheets, reversed axes and narrowing
cones are supported. Together with planar caps and radial walls this permits
closed conical sector solids. Signed volume uses the exact conical divergence
integral, retaining both transverse and axial origin terms. Five shared checks
cover each patch. Other conical trimming contours, elliptic
cuts and additional hole loops remain unsupported.

Spherical bands use two complete coaxial latitude circles on a positive-radius
sphere. The exporter checks circle radius, center displacement and whole-circle
tilt against `hypot(cut_radius, axial_level) = sphere_radius`. The displacement
bound includes twice the axial variation for small allowed tilts. Cut levels
must differ by more than two source tolerances and stay more than one tolerance
from either pole. The lower/upper circles must wind oppositely relative to the
effective face normal. Reversed axes, source loop order and inward sheet
orientation are supported. Both loops use `FACE_BOUND`; no seam edges are
invented by the exporter. Solid volume uses the exact spherical divergence
integral, including the sphere center's offset from the integration origin.
Closed supported shells can combine spherical bands, planar caps and cylindrical
bore walls.

For native SPHERE supports the stored polar axis is not geometrically
preferred (XT 5.2.2.4: Sphere, p. 57). The output frame can align with the first
complete circular cut. Whole-support and circle-frame error bounds, including
output normalization, are subtracted from the unchanged caller tolerance;
the existing coaxial/profile checks receive only the remaining budget. Center,
radius and source cut curves are retained. This permits oblique caps and
coaxial bands, but does not admit two noncoaxial cuts or arbitrary sphere trims.

A spherical cap has one complete latitude circle. Its winding relative to the
effective face normal selects the region above or below the cut; no shortest-cap
assumption is made. Small caps, hemispheres and caps larger than a hemisphere
are supported as sheets or with a shared planar closing disk. The selected pole
is interior to the face, without an invented source loop, edge or vertex. The
existing spherical divergence integral includes that pole as an integration
limit. Importers may introduce their own periodic seam and degenerate pole edge;
export statistics continue to count source boundaries and their shared seam
vertices. Whole-cut profile checks and pole clearance apply to the boundary
circle just as for bands. Two complementary source cap faces can also close a
complete sphere, sharing their original latitude edge. A single unbounded
sphere face, explicit pole cuts and partial azimuths remain unsupported.

Toroidal bands require positive finite major and minor radii, with minor
radius greater than the source length tolerance. Two complete
coaxial circular cuts are checked against the meridian profile, including
whole-circle tilt and displacement bounds. Their separation must exceed two
source tolerances. The opposite cut windings and the effective face normal
select one directed meridian interval; no shortest-arc or axial-order choice is
made. Complementary bands, equal-height cuts with different radii, reversed
axes and crossing the meridian parameter seam are supported. Both bounds use
`FACE_BOUND`.

Regular ring-torus sectors also support two complete meridian circles whose
planes contain the torus axis. Their centers must lie on the major-radius
circle, their radii must match the minor radius, and whole-plane/profile/frame
bounds must fit the source tolerance. Opposite source windings select the
azimuth interval, including sectors larger than a half turn. A single shared
comparison checks separation on the inner ring. The exact divergence integral
retains transverse origin terms. Source circles and topology remain intact;
there is no synthesized seam. This route requires `r > tolerance` and
`R-r > tolerance`; it does not accept full meridians on spindle/horn supports,
negative major radii, partial meridians or general torus trimming contours.
Original MIT SolidWorks quarter/three-quarter revolutions and an oblique sphere
reference are captured in `openswx-testdata/verification/analytic-cuts-001`.

Regular trims of spindle and horn supports are also accepted: the complete
winding-selected interval must have `R+r*cos(v)` strictly greater than the
source length tolerance. The minimum is evaluated at both interval endpoints
and any enclosed cosine minimum. Valid cut circles alone are insufficient:
their complementary interval can cross a singular axis or the inner sheet.
Those intervals remain unsupported. No shortest-arc choice, radius alteration,
normal flip or relaxed tolerance is used. The same analytic signed volume
integral applies on the certified positive sheet (XT 5.2.2.5: Torus, p. 58).

A source TORUS face with no boundary loops denotes the complete supporting
surface. This compact face is supported only for a regular ring torus with
finite radii, `r > tolerance` and `R-r > tolerance`. One shared comparison
check certifies this full interval; the exact band flux integral over a full
meridian turn gives its signed volume contribution. Material shell sides and
the existing connected-shell/positive-volume checks still apply. Boundary-free
planes, cylinders, cones and non-ring tori remain unsupported.
The STEP `ADVANCED_FACE` retains an empty bound set: no source loops, seams,
edges or vertices are invented. OCCT may introduce two periodic seam edges
and one vertex when importing that single analytic face. Independent tests
cover solid and surface bodies, inward surface orientation and rotated frames,
and reject spindle/horn supports, unresolved radial clearance and inward
material normals.

Synthetic solid/sheet regressions cover spindle/horn quadrants, small major
radii, oblique frames, named seams and overhanging regular intervals. Axis-
crossing complements with regular endpoint circles are rejected. Independent
OCCT round trips verify complete topology, analytic volumes and areas.

OCCT 7 misreads caps up to a pole of the torus, also from files that SolidWorks
wrote: its volume for them is wrong. Their volume is therefore only tested
against its integral.

The solid volume check includes the exact divergence integral over the selected
toroidal band. Closed supported mixtures of planar caps, cylindrical/conical
mantles and toroidal bands retain shared source boundaries. As with the other
surface types, the checks do not certify intersections between separate faces.

Circular `SPUN_SURF` generators in an axial meridian plane of a regular ring
torus export as an equivalent analytic `TOROIDAL_SURFACE`. The center is the
generator-center projection onto the rotation axis; its radial distance and the
generator radius are the major and minor torus radii. The whole circle plane
must agree with the axial meridian plane within frame and displacement bounds.
The `du x dv` orientation is compared with the canonical outward torus normal;
reversed generator normals and rotation axes can invert it. Source surface and
face senses are then applied separately. Generator sense metadata does not
reverse its evaluated parameterization. Auxiliary source `x_axis`, endpoint and
internal `scale` metadata are not evaluation transforms, matching the reader.
Explicit generator parameter bounds remain unsupported to avoid enlarging the
source surface domain. Skew/tilted circle planes, generators other than
circles, ellipses and splines, and
horn/apple/lemon surfaces also remain unsupported.

Each of a torus band's two circular cuts can comprise multiple monotone
`CIRCLE` arcs on one supporting circle. Binding establishes endpoint incidence
and closure; analytic center/radius/plane comparisons certify their common
support, and signed spans must make exactly one revolution without reversals.
Only the validation cut is combined: STEP keeps every source edge and vertex.
Each arc consumes one shared comparison in addition to the band's cut-pair
check. The paired tolerant circular subset below provides one such explicit mapping.

Paired tolerant edges with no recorded 3D edge curve support one planar
`SP_CURVE` and one constant-profile `SP_CURVE` on a recognized circular spun
torus. Vertex-bounded arcs span their full clamped, nonperiodic polynomial
spline domains. Complete rings can instead be vertex-free or retain one source
seam vertex. The rotational pcurve is linear with a
constant generator parameter: its exact 3D image is a circle. The planar
pcurve comprises quadratic Bezier spans. Bernstein bounds on each complete
span's squared radius certify agreement with that circle within the edge
allowance, with axial/frame/coordinate roundoff reserved. Derivative bounds and
angular half-planes certify monotone winding and the same directed arc or
single complete turn. Endpoint samples alone cannot certify these edges. Adaptive subdivision
consumes the shared comparison budget and has an explicit depth limit.

The exact rotational circle supplies one shared 3D master curve.
`SURFACE_CURVE` retains both `PCURVE` geometries: original planar spline controls,
with exact knot-domain restriction where needed, and the exact affine change
from spun generator/azimuth parameters
to torus azimuth/meridian parameters. No circle is fitted to the approximate
planar spline. Source topology, pcurves and declared edge tolerances are
retained. The optional source allowance is applied only after this geometric
certificate; strict mode rejects source discrepancies exceeding caller tolerance.
The serialized STEP uncertainty reports any larger source allowance actually
used. These are tolerant B-reps: associated pcurves need not coincide exactly
with their 3D master. General tolerant edges, rational pcurves, arbitrary
periodic layouts, partial spline domains and other surface pairings remain
unsupported.

Vertex-bounded minor arcs also support a CYLINDER/rational B_SURF pair with
full-domain affine polynomial pcurves. The constant-height cylinder supplies
the exact circle. Outward homogeneous tensor bounds certify the whole rational
trace (open piecewise-Bezier axes of degree one to three, positive weights).
An existing explicitly trimmed master must be a matching circle or a certified
plane intersection on the same B_SURF. Plane recovery isolates a graph U(V),
including the active chart continuation, and requires a trim inside one chart
chord plus explicit intersection solver options. Both source pcurves are
retained unchanged. Source edge tolerances remain explicitly opt-in and are
reported in output uncertainty. Closed/periodic carriers, multiple active
chart chords and other master branches remain unsupported. This edge mapping
does not enable arbitrary B_SURF face trimming or whole-spring export.
See `openswx-testdata/verification/tolerant-cylinder-001` for the original
native carrier and independent recovered-curve verification.

Single-fin closed tolerant loops with stored `TRIMMED_CURVE` intervals can be
resolved by the exporter after ordinary binding reports an unsupported case.
Stored endpoint samples and closure are checked first; the entire paired circle
certificate must pass before supplying any missing interval. Caller overrides
are retained. Complete face winding, manifold and solid-volume checks still
apply after rebinding. The generic reader continues to reject ambiguous closed
fin intervals. Both the preflight and final certificates consume the same
comparison budget; invalid input and resource failures do not trigger retries.

Quadratic periodic ring pcurves can have one inactive exterior knot at each
side of the natural domain and multiplicity two at its endpoints. On that
specific layout the exterior knots are replaced by endpoint clamps without
changing any control point or polynomial piece inside the selected domain.
This is exact restriction, not spline fitting or automatic parameter wrapping.
Other periodic layouts and incomplete-domain intervals remain unsupported.
The exact circle master retains the recorded seam's spatial phase with a zero
master parameter; both pcurves retain their own source phases.

These checks do not certify all geometric intersections, disjointness of
separate components, or full CAD-kernel validity. No triangulation or geometry
approximation is written.

NURBS curves outside the supported open-wire/planar-polynomial subsets,
arbitrary NURBS source surfaces, uncertified nonconvex planar boundaries and
curved-hole envelopes, nested/touching holes, spherical pole cuts/unbounded
sphere faces, other cylinder/cone trims, torus azimuth trims outside the
two-full-meridian subset,
torus intervals reaching the axis or inner sheet, uncertified apex loops,
explicit seam fins, other non-planar surfaces, other tolerant fin-specific
curves/pcurves, isolated face loops, compounds/assemblies, general
mixed-dimensional bodies and multiple material regions are not supported. Unsupported selected geometry fails the entire export. No partial document is returned and no part of the selected body is
silently discarded. Unrelated source geometry is not exported.

Ghost payloads and unapplied delta streams are rejected by the source adapters.
An explicitly materialized ordinary logical snapshot can be supplied through
`ExportBody`. Assembly component placement and active configuration/payload
selection are not inferred.

The cross-library [open issues and work list](../libopenparasolid/OPEN_ISSUES.md)
distinguishes reader coverage from the narrower STEP export subset.

## API

Link the CMake target `openswstep`; both source libraries are public dependencies.
Public headers are in `include/openswstep` and use Doxygen contracts.

```cpp
#include <cstddef>
#include <cstdint>
#include <filesystem>

#include <openswstep/assembly.h>  // SolidWorksExportOptions()
#include <openswstep/export.h>

// The caller explicitly selects this file-local payload and BODY. This
// function does not establish that they belong to the final saved state.
openparasolid::Result<uint64_t> ExportSelectedBody(
    const std::filesystem::path& input_path, std::size_t payload_index,
    uint32_t body_id, const std::filesystem::path& output_path) {
  // Settings for SolidWorks files. If the body needs a finer or, because of
  // its own edges, a coarser tolerance, the function tries that by itself.
  auto options = openswstep::SolidWorksExportOptions();
  options.product_name = "Selected SolidWorks body";

  // payload_index indexes ExtractParasolidStreams(inspection).payloads;
  // body_id is a decoded BODY identifier local to that payload.
  auto step = openswstep::ExportSolidWorksFile(
      input_path, payload_index, openparasolid::NodeId{body_id}, options);
  if (!step.ok()) {
    return openparasolid::Result<uint64_t>::Err(step.error());
  }
  return openswstep::WriteStepFile(step.value(), output_path);
}
```

### Complete parts and assemblies

`ExportModel` from `<openswstep/assembly.h>` exports one configuration of a part
or an assembly. It selects the bodies with `ResolveSavedGeometry` and uses the
settings of the example above.

```cpp
#include <openswstep/assembly.h>

const auto document = openswstep::ExportModel("machine.sldasm");
if (document.ok() && document.value().complete())
  openswstep::WriteStepFile(document.value(), "machine.step");
```

```sh
swx2step [--configuration NAME] [--search-dir DIRECTORY]... [--no-hidden] \
         [--hidden-bodies] [--incomplete-parts] [--threads] \
         [--schema ap214|ap242] INPUT OUTPUT.step
```

- **Schema:** AP214 by default. `--schema ap242`, or `ExportOptions::schema`,
  declares the first edition of AP242 instead. Both files have the same
  geometry, colours and structure. Dimensions and tolerances are not written.
- **Cosmetic threads:** only with `--threads` or
  `ModelExportOptions::include_threads`. See [below](#cosmetic-threads).
- **Structure:** each part is written once for each used configuration, and each
  subassembly remains a product with placed components. Names can contain any
  Unicode character.
- **Configuration:** without a name, the one that was active when the file was
  saved (`openswx::Document::active_configuration`).
- **Component files:** they are searched beside the assembly, beside the exported
  file and in the additional folders, also in subfolders of the stored path.
  Upper and lower case are ignored. `ModelExportOptions::resolver` replaces this
  search. Virtual components are read from the assembly file.
- **Assembly features:** SolidWorks stores a part that such a feature has
  changed, for example a hole through several parts, in the assembly. The export
  uses these bodies. The part becomes a product of its own for this component,
  and so do the subassemblies that contain it. The assignment can be read in
  files of SolidWorks 2025. In files of 2005 and 2006 it has another layout; other
  versions are untested. If it cannot be read, the parts are exported unchanged
  and `unsupported_assembly_feature` is reported.
- **Colours:** the body gets its own colour or otherwise that of the part in the
  exported configuration; faces with another colour get their own. SolidWorks
  stores the colours of faces and features, and in newer files of bodies, as
  Parasolid attributes. Without a stored colour nothing is written. Faces of an
  inserted part can store a colour that SolidWorks does not show: for the active
  configuration, the colour of a displayed face is ignored if no appearance in
  `Contents/DisplayLists` has it. `ExportSolidWorksFile` applies the same rules
  to a single body if the metadata tells its configuration. Colours that
  an assembly assigns to a component are not exported; native STEP files do not
  keep them for each component either. Transparency and textures are missing as
  well. A body of an imported feature gets the colour of the part if only the
  body has a colour of its own, because that colour is stored elsewhere.
- **Visibility:** suppressed components are left out. Hidden ones are exported,
  except with `include_hidden = false` or `--no-hidden`. Hidden bodies of a part
  are left out, as SolidWorks does, and reported as `hidden_bodies`;
  `include_hidden_bodies` or `--hidden-bodies` exports them. A body counts as
  hidden if the file stores no display mesh for any of its faces, but complete
  meshes for the other bodies. This also leaves out outdated bodies that the
  file still contains but SolidWorks no longer shows. The file stores the meshes
  only for the configuration that was active when it was saved. In other
  configurations all bodies are exported.

`ModelDocument::issues` lists every component that is missing or doubtful with
its path in the assembly, file, configuration, reason and number of uses. A part
with a body that cannot be exported is left out completely unless
`allow_incomplete_parts` is set. `complete()` returns whether nothing is missing;
like the body selection below, it does not certify that the stored bodies are up
to date. `swx2step` prints the same list and returns 0 for a complete document,
1 for an error, 2 for wrong arguments and 3 if something is missing.

Not supported are mirrored or scaled placements (none in 91 sample assemblies),
wire bodies and mates.

### Cosmetic threads

With `include_threads`, the cylindrical faces of cosmetic threads get a name:

```
THREAD:M8;D=8;CORE=6.8;PITCH=1.25;DEPTH=16;SIDE=INTERNAL
```

| Part | Contents |
| --- | --- |
| `THREAD` | Designation. Empty if the file only has a free text |
| `D`, `CORE` | Major and minor diameter |
| `PITCH` | Pitch. Often absent, because the file does not have it |
| `DEPTH` | Length of the thread from its start |
| `SIDE` | `INTERNAL` or `EXTERNAL` |

All lengths are in millimetres, whatever the unit of the document is. The same data
is stored for other readers as a `SHAPE_ASPECT` with the description `thread`:

| Entity | Contents |
| --- | --- |
| `GEOMETRIC_ITEM_SPECIFIC_USAGE` | Connects the aspect with the `ADVANCED_FACE` |
| `PROPERTY_DEFINITION` and its `REPRESENTATION` | The data of the thread |
| `DESCRIPTIVE_REPRESENTATION_ITEM` | `designation`, `side`, `standard` and `callout`. The last two only if the file has them |
| `MEASURE_REPRESENTATION_ITEM` | `major diameter`, `minor diameter`, `depth` and `pitch` in the unit of the document |

A thread on several faces, for example the halves of a cylinder, has one aspect
for each face, because AP242 allows no more. A face with threads that differ has
an aspect for each of them, but no name.

A face belongs to a thread if its axis, diameter and side of the material agree
and it lies within the length of the thread. The geometry is not changed: a
tapped hole keeps the diameter of its core. The export reports `missing_threads`
if a thread cannot be read or has no such face, for example because the hole was
changed later. The document still counts as complete. Threads of sheet bodies
and of features of an assembly are not exported.

### Explicit intersection settings

The example is a recommended starting profile for metre-based inputs, not an
automatic library default or a guarantee for every file. In particular,
`ExportOptions{}.binding.intersection` is empty: an encountered INTERSECTION
curve requires explicit settings and can otherwise report
`Intersection interval requires explicit solver settings`.

| Setting | Example (metres) | Meaning |
| --- | --- | --- |
| `options.tolerance` | `1e-6` (1 micrometre) | Absolute binding tolerance and base STEP length uncertainty; transmitted edge tolerances can raise output uncertainty when enabled. |
| `intersection.chart_tolerance` | `1e-7` (0.1 micrometres) | Membership allowance for stored chart points on their supports; not a polyline fitting tolerance. |
| `intersection.solve_tolerance` | `1e-9` (1 nanometre) | Residual goal for supported interior intersection solves and preferred chart-normal refinement. |

All three distances use source coordinate units. For coordinates actually
stored in millimetres, use `kMillimetre` and multiply those three example
values by 1000. Changing `length_unit` alone does not rescale coordinates.
The remaining intersection settings keep their defaults: strict chart
parameter bounds (`chart_parameter_tolerance = 0`) and the existing regularity
checks without additional caller thresholds.

Limited plane/cone and plane/ring-torus recovery additionally requires
`solve_tolerance <= options.tolerance / 16`; the example also satisfies this
with an export tolerance of `1e-7` metres. Source scale and numerical conditioning
still matter. Inspect a failure before changing tolerances or resource caps;
there is no automatic tolerance escalation. Populating these options enables
supported solves, but does not add unsupported surface types, resolve ambiguous
trims, or establish that a body is current.

### Saved configuration and body selection

Use `openswx::ResolveSavedGeometry(input_path, configuration_name)` from
`<openswx/saved_geometry.h>` to inspect the stored associations before selecting
an export candidate. Its successful `Result` means that an owned report was
produced, not that the final geometry was reconstructed. Inspect these stages
independently:

- `configuration_status` and `partition_status`: stored configuration and
  partition associations, with evidence and provenance.
- `state_evidence.history_path_status`: structural PMARK ancestry only.
  Matching base/target identifiers do not prove final-body membership.
- `state_status` and `body_membership_status`: reconstruction and final-body
  membership capability, separately from candidate decoding.
- `candidates`, `evidence` and `limitations`: file-local payload/BODY locators,
  storage roles and reasons for unresolved or unsupported results.

The current resolver does not replay the complete delta history or certify the
complete final set of bodies. `was_last_active` records manifest evidence;
`needs_rebuild == false` is not a reconstruction certificate. A downstream
final-model download must not promote a candidate solely because it is last,
largest, successfully exported, or from the preferred partition. An explicitly
labelled candidate preview can expose the uncertainty; a final-state operation
must remain unavailable when required state/membership evidence is missing.
For multibody parts, all bodies must belong to the same resolved state; taking
the union of internal feature payloads is not a substitute.

The [saved-state integration priority](../libopenparasolid/OPEN_ISSUES.md#saved-state-integration-priority-2026-12-23)
records the next verification steps and requested original test models.


### Other entry points and resource limits

`ExportPayload` takes an already selected `openswx::ParasolidPayload`.
`ExportParasolid` takes extracted binary bytes and an optional matching
`SchemaCatalog`. `ExportBody` accepts an existing model and BODY ID. All inputs
are borrowed during the call; returned STEP text and statistics own their data.
Independent inputs can be exported concurrently.

`fin_intervals` and `wire_intervals` provide partial explicit interval overrides;
unspecified entities retain the source library's automatic inference. Overrides
do not enable unsupported output geometry or bypass validation.

The shared source-boundary validation budget defaults to 200,000,000 checks,
matching the larger finite read profile. Explicit smaller budgets still fail
with `kResourceLimit`; no automatic retry or unlimited mode is used.
The default source `SchemaLimits` and `ModelOptions` both allow 100,000 nodes
and 1,000,000 fields, with the existing 1,000,000-scalar-value cap. These are
independent finite read budgets, configured through `ExportOptions.parsing`
and `ExportOptions.model`. Explicit smaller limits remain enforced; raising
only the parser budget does not bypass the model budget. These limits do not
imply that every decoded surface family is exportable.
`SolidWorksExportOptions()` raises them to 2,000,000 nodes and bodies with
200,000 faces, because imported parts can be that large. `ExportModel` reads up
to 4,096 Parasolid streams of a file; each configuration can have several.

Positive entity, output byte and polygon comparison budgets bound serialization
and polygon checks. The shared polygon budget counts nonadjacent segments within
each loop, all segment pairs between loops, and containment edge tests across
the entire selected body. Convex line/arc contours consume one check per corner.
Circular containment and hole-pair comparisons consume one check each from the
same budget. Each open B-spline wire interior control point consumes one
endpoint separation check. Partial or unclamped spline restriction also charges the original
control count and every insertion's new control count. Convex curved-hole envelopes consume one check per edge plus
one per convex corner, with an additional check per retained spline control
and restriction/certificate work; both original and envelope-augmented mixed-boundary
validation passes share this budget. Convex curved contours with circular holes consume one additional
check per circular-hole/outer-edge pair, polygon-vertex/outer-edge pair and
circular-hole pair. Mixed polygon/circle
boundaries also consume one check per
circle-to-segment distance and per containment edge. Circular outer boundaries
consume one radial containment check per polygon vertex. Each cylindrical/
conical/spherical/toroidal cut pair consumes one check, as does each spherical
cap selection. Profiled cylinder bands consume one check per edge and one per
cut pair. Concave minor-arc validation shares the chord-polygon, join-cone and
nonadjacent envelope-pair checks, including any preceding convex attempt.
Each partial cylinder/cone patch and planar annular sector consumes five checks. Parser, model and body-binding
budgets remain independently configurable in `ExportOptions`. The file adapter
checks source file size before container inspection; libopenswx's per-stream decompression/extraction bounds
also apply. Any extraction issue is reported as an error.

Serialization is deterministic: numeric output is locale-independent, reals
retain round-trip double precision, IDs follow source traversal order, names
are limited to printable ASCII with STEP escaping, and the file header uses a
fixed epoch timestamp rather than reading the wall clock. Product names are at
most 1024 bytes. The timestamp is export metadata, not a source creation date.

`WriteStepFile` replaces its destination only after serialization has succeeded.
It checks open/write/close errors. File writing is not transactional: an I/O
failure may leave a partial target. Keep the previous file separately if needed.
The command-line tool for complete files is `swx2step`, see below.

## Build and test

The repository build includes the library and tests automatically. A standalone
build brings in its two sibling libraries and their existing dependencies
(Zlib and pugixml):

```sh
cmake -S libopenswstep -B build-step -DBUILD_TESTING=ON
cmake --build build-step --target libopenswstep_tests
ctest --test-dir build-step -R 'OpenSwStep|StepFileTest' --output-on-failure
```

GoogleTest is required only with tests enabled. No additional runtime dependency
is introduced. The tests construct synthetic topology and a compressed modern
SolidWorks container, exercise the full extraction/decoding/export/file path,
and check sharing, ring seams, senses, polygon/circular holes, through bores, cylindrical
bands/patches, closed cylinder sectors, conical frustums/patches/sectors, spherical bands/caps, toroidal intervals, convex circular/elliptic arc
contours, polygonal/circular holes in LINE/CIRCLE contours, cylindrical and
polygonal through bores in curved caps, rounded through bores, convex curved
hole envelopes, invalid
topology, budget boundaries and preserved source diagnostics.

An optional independent Open CASCADE round-trip test can be enabled with a
Python interpreter providing the `OCP` 7.x bindings (`cadquery-ocp<8`). The
test harness uses the 7.x topology-container API; OCP 8 is not yet supported:

```sh
cmake -S . -B build \
  -DOPENSWSTEP_OCCT_PYTHON=/path/to/python-with-OCP
cmake --build build --target openswstep_roundtrip_fixtures
ctest --test-dir build -R openswstep_occt_roundtrip --output-on-failure
```

It imports generated synthetic STEP documents, runs `BRepCheck_Analyzer`, checks
unique vertex/edge/face/solid counts and compares volumes, areas and curve
lengths, including hole areas and analytic cylinder/frustum/tube/sphere/torus
volumes. Different seam phases exercise importer-created periodic seams and ring
splits. Oblique full-cylinder cuts expose an OCCT import limitation: rebuilt
B-spline pcurves deviate from the unchanged exact 3D ellipse. Five such synthetic
measure checks use a documented relative tolerance of 5e-6; all other cases keep
1e-9. Exact exporter flux formulas have separate analytic unit tests. Four tolerant
synthetic models additionally verify that all eight original 3D master edges
remain exact circles after import; their volume comparisons retain 1e-9
relative tolerance. Closed-ring regressions additionally cover original and
synthetic seams, shifted source phases, exact periodic-domain restriction,
reversed frames and binary source entry points. OCCT may rebuild inconsistent pcurves from the 3D master
and creates its own B-spline meridian seam.
OCCT is exclusively a test dependency and is never linked into the export library.
Synthetic files live in a temporary directory and are removed.
Private CAD files and generated private exports must stay outside the repository.

Ten additional B-spline wire round trips cover polynomial/rational Bezier and
nonuniform multi-span curves, reversed edges, full-domain trim wrappers and
translated nonplanar controls. They check OCCT validity, topology, retained
degree/poles/weights/knots and source parameter values using an independent Cox
basis recurrence. Adaptive OCCT curve-length integration checks the polynomial
parabola and exact rational quarter circle against their analytic lengths with
the existing 1e-9 relative tolerance.

Twelve partial B-spline round trips additionally check cuts inside spans and at
existing knots, reversed and nested trims, and two independent sections sharing
one source basis. Imported points are compared against the original uncut
source's Cox basis, including both selected endpoints and values around retained
knots. Polynomial and rational arc lengths keep the same analytic tolerance.

Sixteen unclamped-source round trips additionally verify nonuniform exterior
knots, inactive endpoint knots, rational/nonplanar controls, full natural domains
and partial intervals in both directions. Independent source Cox-basis checks
use the left polynomial at the natural end, even when source knots continue
beyond it. Unit tests cover degrees one through three, reflected/asymmetric
exterior axes, work-budget boundaries and rejected extrapolation.

Twelve quadratic-boundary face round trips additionally verify complete and
partial parabolic segments, reversed source curves, inward faces, unclamped
axes, translated/rotated frames and a mixed circle/parabola lens. They check
exact B-spline degree/control counts, analytic source parameter values, topology,
B-rep validity and analytic face areas with the existing 1e-9 relative tolerance.

Eighteen multi-span quadratic face round trips additionally cover simple and
double interior knots, nonuniform knot spacing, reversed and inward bounds,
partial intervals, spatial transforms and cuts excluding the original join.
The imported source B-spline remains one edge with its retained interior knot
and multiplicity. Source parameter values and analytic areas retain the same
independent checks and 1e-9 area tolerance.

Eighteen spline-hole round trips additionally cover quadratic/cubic holes,
selected partial intervals, retained multi-span knots, reverse source parameters,
inward faces, loop order, polygonal/circular outer bounds, multiple mixed holes
and large translated/rotated frames. OCCT independently checks B-rep validity,
unchanged source topology, retained spline degrees/controls/knots and source
polynomial values. Net areas subtract the analytic hole areas from the original
outer area, retaining the existing 1e-9 relative tolerance. Negative tests cover
crossings, touching/nested contours, incorrect winding, conservative envelope
rejection and exact resource-budget boundaries.

Twenty-three cubic face round trips additionally cover genuine cubics,
degree-elevated quadratics, a zero middle derivative control, interior knot multiplicities one
through three, partial and unclamped domains, reverse/inward senses and spatial
transforms, including three-span source curves with two C1 joins. Imported cubic
parameters, degrees and retained knots are checked against independent source
polynomial formulas. Analytic area comparisons keep
the existing 1e-9 relative tolerance. Large-offset C1 join regressions verify
successful certification at resolved precision and rejection when a stricter
caller tolerance cannot resolve the restriction roundoff.

The last recorded private regression queried 57 explicitly selected bodies in 39
extracted streams: 53 exported successfully, including twenty-three face-bearing
bodies with 388 faces; 30 successes contain only wire/point geometry. All 53
generated documents pass OCCT import and B-rep validity checks. Closed tolerant
ring resolution adds one complete body with 16 faces and 16 source edges,
preserving all 52 previous successes. Its closed trim intervals are recovered
only after whole-curve checks, including exact restriction of periodic planar
pcurves to their natural domains. The other four return unsupported-format
errors. Their first remaining geometry obstacles are:

| Bodies | Missing support |
| --- | --- |
| 2 | Singular/closed implicit plane sections and multiply trimmed analytic faces |
| 2 | NURBS surfaces and implicit intersections with analytic surfaces |

These private figures precede the subsequent B-spline export extensions, which
are covered by the synthetic cases above. These counts describe this private
regression selection, not general format coverage. No private source files or
generated exports are stored here.

Synthetic OCCT round trips independently check circular/elliptic convex
curved-hole and polygonal/mixed curved-hole areas, circular/polygonal cylinder-sector
through-bore volumes and rounded through bores. They also check annular and
conical sectors, major arcs, inward sheets, loop order, translated frames and
parameter-seam crossings, rotated ellipse frames and eccentric profiles.
Existing hole-free convex profiles retain their behavior and budget.
The remaining private bodies require additional geometry features before their
complete export can succeed. These are raw body selections, including archival
partition snapshots, rather than automatic active-configuration conversions.

Run `doxygen Doxyfile` from this directory to generate public API HTML at
`../build/openswstep-docs/html/index.html`; documentation warnings fail generation.

## Format references

- Siemens *Parasolid XT Format Reference*, July 2022: sections 4.3.3–4.3.10
  (body through vertex), 5.2.1.1–5.2.1.3 (line/circle/ellipse),
  5.2.1.4 (B_curve, p. 38; degree, knots and homogeneous controls),
  5.2.2.1–5.2.2.3 (plane/cylinder/cone), 5.2.2.5 (torus), 5.2.2.11 (Spun_surf, p. 68), 5.2.8 (curve/surface senses),
  5.2.1.8 (SP_curve, p. 51), 5.3.4.1 (attaching geometry to topology) and
  5.3.11 (Edge, p. 98).
  The local reading copy is in the workspace's `xt-doc`; it is not bundled here.
- [STEP toroidal-surface attributes](https://www.steptools.com/docs/stp_aim/html/t_toroidal_surface.html).
- [STEP conical-surface attributes](https://www.steptools.com/docs/stp_aim/html/t_conical_surface.html).
- [STEP advanced-face restrictions](https://www.steptools.com/docs/stp_aim/html/t_advanced_face.html).
- [STEP edge-based wireframe representation](https://www.steptools.com/docs/stp_aim/html/t_edge_based_wireframe_shape_representation.html)
  and [permitted wireframe edge curves](https://www.steptools.com/docs/stp_aim/html/t_valid_wireframe_edge_curve.html).
- [OCCT STEP translation model](https://github.com/Open-Cascade-SAS/OCCT/blob/master/dox/user_guides/step/step.md).

The implementation is original MIT code; no third-party parser/exporter
implementation is incorporated.

### Spherical SPUN supports

A circle centered on the spin axis, with a bounded pole-to-pole half-turn,
generates a spherical support. The exporter certifies its meridian plane,
profile domain, center displacement, accepted frame residuals and normal sign.
The whole-support discrepancy bound must fit the existing source length
tolerance. Canonical `SPHERICAL_SURFACE` uses the unchanged source center and
radius. Its polar frame aligns with the first circular cut; a sphere's geometry
and outward normal are independent of that frame. This permits circular cuts
oblique to the original spin axis while retaining the exact source edges.
Existing spherical cap/band, winding, shell and volume checks remain in force.

Synthetic regressions cover minor/major caps, opposite source meridians,
rotated/translated frames, binary inputs, invalid or repeated profile domains,
off-axis centers and insufficient tolerance. Independent OCCT round trips check
closed B-reps and analytic cap volumes. No proprietary CAD fixture is stored.
A private body that previously failed spherical SPUN binding now binds fully;
its later cone/intersection boundary restriction is separate and still rejects
the complete export rather than producing a partial body.

### Closed sphere/plane intersection rings

Complete accurate INTERSECTION rings on a plane and a sphere, including a
certified spherical SPUN support, can export as analytic CIRCLE edges. The
sphere/plane equation determines the circle; chart positions are not fitted.
The two paired face uses must cover the complete shared-help chart period.
Writer-local angular intervals preserve their directions while leaving the
source model and its native chart parameters unchanged. Existing spherical cut,
face winding, manifold and positive-volume checks remain in force. Recognition
shares the boundary comparison budget and does not widen STEP uncertainty.
Other intersections are covered by the sections below: general analytic
intersections, limited plane/cone/torus sections and the direct plane/swept
subset.
This does not establish which SolidWorks feature payload is current or implement
partition/delta reconstruction.

### Direct plane/swept intersections

A transverse plane on an open, single-span polynomial or rational quadratic/cubic
SWEPT_SURF defines the exact graph
`Q(u) = P(u) + d * dot(n, O-P(u)) / dot(n,d)`.
For rational sections the homogeneous map is
`HQ = HP + d * dot(n, O*W-HP) / dot(n,d)`; source weights remain unchanged.
The writer applies this linear map to the original control array. Outward
interval construction uses the actual forward plane basis; no chart point is
fitted. The source section's transverse projection proves global injectivity.
Ordered ordinary chart limits and strictly signed whole-graph derivative
projections onto every chart chord isolate its branch. The same derivative
bounds condition endpoint/membership and solver uncertainty against the
unchanged caller tolerance. Ill-conditioned cuts therefore remain explicit
failures even when isolated endpoint distances look small.

Two opposite accurate face uses must agree on the source interval and solver
goals. Explicit intersection options are required. Derived writer-local
B_CURVEs and section parameters leave source geometry and native chart units
unchanged. Fin-specific pcurves, trim wrappers, multispan sections,
parallel cuts and other support pairs remain unsupported here. This does not
implement NURBS surface intersections.

The original MIT native `openswx-testdata/verification/slanted-sweep-001`
regression exports the complete five-face body and matches independent recipe
integrals. Its native STEP reference approximates the upper cubic with 22
controls, while the exact derived edge has four. The native's observed volume,
area and curve residual differences are recorded separately; OCC Boolean zero
under imported tolerances is not an exact-equivalence proof and never widens
the library's geometric allowance. General saved-state membership is separate.

The original MIT `openswx-testdata/verification/rational-strip-001` regression
adds a complete weighted cubic solid cut by an oblique plane. Explicit rational
UV curves prevent importer-generated trimming approximations: the homogeneous
u*W numerator raises the 2D degree by one, while the 3D edge retains its source
degree and weights. Outward bounds lift UV rounding into the unchanged 3D
allowance. Each PCURVE shares the exact finite support of its ADVANCED_FACE.
Independent recipe integrals verify volume and area; native STEP approximation
errors remain separate observations. OCC area verification sums per-face
integrals at Eps=1e-14 because default integration accuracy affects this model.
The synthetic RationalVariableWedge also verifies the complete public export
and OCC round trip without native files. Proportional but differently stored
weight arrays, multispan strips and general NURBS intersections remain open.

## Bounded rational sweep export

Open rational quadratic/cubic SWEPT_SURF sections can export one rectangular
parameter region bounded by two translated profiles and two straight generators.
Corresponding profiles must have identical knot bases, intervals and weights.
Positive-weight control comparisons certify the whole translation; the reader's
transverse monotone certificate, for the whole profile or for each of its parts,
excludes folded or singular support. Different
weight representations, closed/periodic profiles, additional loops and general
rational B_SURF trimming remain unsupported.

The STEP surface is an exact tensor-product RATIONAL_B_SPLINE_SURFACE with
the exactly restricted profile weights repeated at both ends of its degree-one
linear axis. Exact knot insertion restricts the selected source interval;
homogeneous controls and weights are derived from that restriction, without
fitting or changing the source Model. Convex rational planar cap
arcs use the positive Bernstein variation property of their certified convex
control polygons; endpoint tangent directions and turning remain unchanged.

Area and surface-flux verification use outward-rounded interval arithmetic.
On each Bezier span, homogeneous cross-product numerator and positive squared-
weight denominator are expressed in matching Bernstein degree. Their coefficient
ratios enclose the integrand. Six levels of bounded subdivision tighten these
bounds, consuming the shared work budget. Area and flux uncertainties enter
the signed-volume check: a shell whose positive volume cannot be certified is
rejected. These integral bounds do not alter the serialized exact geometry.
Original polynomial integral paths retain their previous behavior.

The existing original MIT rational trim coupon now exports all five faces,
nine edges and six vertices. Native SolidWorks and library STEP agree in
independent OCC topology, volume, area and bidirectional solid differences;
see `openswx-testdata/verification/rational-sweep-001`. This is a rational
extrusion result, not complete spring or arbitrary NURBS export support.

### General analytic intersections and trimmed regions

INTERSECTION edges of two PLANE, CYLINDER, CONE, SPHERE or ring TORUS supports
(including recognized SPUN_SURF spheres and tori) are written as cubic
B-splines. The spline starts from points and tangents of the solved
intersection. An interval Newton (Krawczyk) test then proves for every span that
each cross-section of a square tube contains exactly one intersection point, so
the exact curve lies within half the tolerance of the spline. Spans are halved
until the test succeeds. Tangential and self-crossing intersections fail
explicitly. Vertex-free rings receive a synthetic seam vertex.

If none of the special face boundaries applies, a CYLINDER, CONE, SPHERE or ring
TORUS face is checked as a general region: either one enclosing loop with any
number of holes, or two loops around the axis with any number of holes between
them (for TORUS without holes). Every loop is enclosed in parameter boxes and proven simple and separated
from the other loops and their periodic copies. Crossing parity then proves the
nesting. The special cases and their exact areas are still tried first. For
spheres, the check may use a turned frame, so that the poles lie outside the
region; the STEP surface keeps the source frame.

Different loops of a face may come as close as an eighth of the tolerance in
places, on planes as well. Each loop must also have a point farther than the
tolerance from the other ones: a sliver that is narrower all along is rejected.

On planes, two straight edges may run out and back on the same line, into the
face or away from it. They enclose nothing, and files contain such faces. The
edges are written as they are. Everywhere else, the two edges must keep clear of
the loop, and the rest of the loop must be simple.

This accepts some boundaries that the special checks reject although they lie on
the surface, for example two parallel oblique cuts of a cylinder. Loops through a
sphere pole, or more than once through a cone apex, self-intersecting tori,
tangential loop contacts other than with circles around the axis, and gaps below
an eighth of the tolerance remain unsupported.

The original MIT parts in `openswx-testdata/verification/trimmed-regions-001` and
`cross-bore-001` cover these cases.

### Limited plane/cone and plane/torus sections

Open `L/L` INTERSECTION edges on a PLANE and a regular CONE or ring TORUS
(including recognized toroidal SPUN_SURF supports) can now be exported as
bounded cubic B-spline approximations. Explicit intersection chart and solver
settings remain required; the solve tolerance must be at most one sixteenth of
the export length tolerance. Two opposite accurate face uses must agree on
support pair, source interval, endpoints and solver settings.

The source chart selects the branch and parameter interval. Actual support
intersection positions and derivatives drive adaptive Hermite pieces; chart
polylines are not used as the exported geometry. Outward Bernstein bounds
check opposite implicit signs across each piece and a nonzero transverse
derivative over its tube. A monotone chord projection certifies regularity.
Subdivision, output size and work are bounded. The original source model,
vertices, edge identities, analytic supports and STEP uncertainty are retained.
These edges are tolerance-bounded approximations, not exact rational sections.

A single contractible cylinder/cone/ring-torus face loop may contain lines,
circles, ellipses and positive-weight degree-one-to-three B-splines. Analytic
parameter bounds check whole-curve membership, winding, joins, nonadjacent
separation and periodic copies. Boundary flux intervals participate in the
closed-shell volume sign check. No faces are skipped and no tessellation is
emitted. A successful whole-loop certificate also establishes spline endpoint
uniqueness when global endpoint supporting planes cannot do so.

Synthetic tests cover sparse cone/torus charts, partial intervals, opposite
uses, tolerance/resource failures, cylindrical and toroidal flux, and oblique
elliptical cylinder cuts. OpenCascade checks the latter's BRep, topology and
analytic area independently. Private issue models were used only for local
verification; their geometry and SolidWorks reference exports are not fixtures.
Three previously rejected bodies now export and import as valid OCCT solids.

Closed or singular branches, horn/spindle tori, multiple loops
on these general analytic patches, and other implicit support pairs remain
unsupported. This export extension does not resolve saved configuration state
or establish membership of internal feature bodies.
