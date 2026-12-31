// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <numbers>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "analytic_patch.h"
#include "annular_boundary.h"
#include "blend_edge.h"
#include "blend_surface.h"
#include "cone_patch.h"
#include "conic_boundary.h"
#include "convex_boundary.h"
#include "curved_hole.h"
#include "cylinder_band.h"
#include "cylinder_patch.h"
#include "intersection_circle.h"
#include "nurbs_patch.h"
#include "nurbs_region.h"
#include "nurbs_wire.h"
#include "offset_surface.h"
#include "planar_boundary.h"
#include "simple_boundary.h"
#include "sphere_boundary.h"
#include "spline_intersection.h"
#include "spline_sweep.h"
#include "spun_ellipse.h"
#include "spun_sphere.h"
#include "spun_torus.h"
#include "step_writer.h"
#include "strip_pcurve.h"
#include "tolerant_circle.h"
#include "tolerant_spline.h"
#include "torus_boundary.h"
#include "torus_meridian.h"

namespace openswstep::internal {
namespace {
using namespace openparasolid;
Vector3 Difference(Vector3 a, Vector3 b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}
bool IsConicHole(std::span<const PlanarCurve> curves,
                 const PlaneGeometry& plane, bool natural_sense) {
  bool conic = false;
  for (const auto& curve : curves) {
    if (std::holds_alternative<LineGeometry>(*curve.geometry)) continue;
    const auto* circle = std::get_if<CircleGeometry>(curve.geometry);
    const auto* ellipse = std::get_if<EllipseGeometry>(curve.geometry);
    if (!circle && !ellipse) return false;
    conic = true;
    const auto& a = circle ? circle->normal : ellipse->normal;
    const auto& b = plane.normal;
    const auto alignment = a.x * b.x + a.y * b.y + a.z * b.z;
    if ((curve.end - curve.start) * alignment * (natural_sense ? 1 : -1) >= 0)
      return false;
  }
  return conic;
}
// Winding selects a candidate route only. The mixed-boundary validator still
// proves the complete base region and every additional curved hole.
bool HasBasicOuter(std::span<const std::vector<Vector3>> polygons,
                   std::span<const ConicBoundary> circles,
                   const PlaneGeometry& plane, bool natural_sense) {
  const long double sign = natural_sense ? 1 : -1;
  for (const auto& circle : circles) {
    const auto& a = circle.normal;
    const auto& b = plane.normal;
    const auto alignment = static_cast<long double>(a.x) * b.x +
                           static_cast<long double>(a.y) * b.y +
                           static_cast<long double>(a.z) * b.z;
    if (sign * alignment * (circle.end - circle.start) > 0) return true;
  }
  for (const auto& polygon : polygons) {
    if (polygon.size() < 3) continue;
    const auto origin = polygon.front();
    long double area = 0;
    for (std::size_t i = 1; i + 1 < polygon.size(); ++i) {
      const std::array<long double, 3> a{
          static_cast<long double>(polygon[i].x) - origin.x,
          static_cast<long double>(polygon[i].y) - origin.y,
          static_cast<long double>(polygon[i].z) - origin.z};
      const std::array<long double, 3> b{
          static_cast<long double>(polygon[i + 1].x) - origin.x,
          static_cast<long double>(polygon[i + 1].y) - origin.y,
          static_cast<long double>(polygon[i + 1].z) - origin.z};
      area += (a[1] * b[2] - a[2] * b[1]) * plane.normal.x +
              (a[2] * b[0] - a[0] * b[2]) * plane.normal.y +
              (a[0] * b[1] - a[1] * b[0]) * plane.normal.z;
    }
    if (std::isfinite(area) && sign * area > 0) return true;
  }
  return false;
}
struct FaceData {
  const FaceTrimming* source = nullptr;
  const PlaneGeometry* plane = nullptr;
  const CylinderGeometry* cylinder = nullptr;
  const ConeGeometry* cone = nullptr;
  std::optional<TorusGeometry> torus;
  std::optional<SphereGeometry> sphere;
  std::optional<EllipticRing> ring;
  bool spherical_spun = false;
  bool complete_sphere = false;
  bool natural_sense = true;
  std::vector<std::vector<Vector3>> polygons;
  std::optional<std::size_t> outer_loop = 0;
  long double planar_area = 0;
  long double planar_area_error = 0;
  long double axial_height = 0;
  Vector3 reference_point;
  // The loops as stored, if `source` has them split at a vertex.
  const FaceTrimming* unsplit = nullptr;
  std::optional<CircularBand> cone_band;
  std::optional<TorusBand> torus_band;
  std::optional<TorusMeridianBand> torus_meridian;
  std::optional<SphereBand> sphere_band;
  std::optional<CylinderPatch> cylinder_patch;
  std::optional<CylinderBand> cylinder_band;
  std::optional<ConePatch> cone_patch;
  std::optional<SplineSweepPatch> spline_sweep;
  std::optional<AnalyticPatch> analytic_patch;
  std::optional<NurbsPatch> nurbs_patch;
};
// Whether the face is on the sheet of a spindle torus around the axis, a lemon.
bool IsInnerSpindle(const FaceData& face) {
  return face.torus && face.torus->major_radius < 0;
}
// The loops of a face, split where they visit a vertex twice. With
// `closed_edges`, a closed edge within a loop becomes a loop of its own.
struct SplitLoops {
  FaceTrimming face;
  std::vector<std::pair<std::size_t, std::size_t>> touching;
};
struct WrittenLoop {
  const FaceTrimLoop* loop;
  bool outer;
};
struct EdgeUse {
  std::size_t face;
  bool forward;
};
struct FaceComponent {
  std::vector<std::size_t> faces;
  bool closed = true;
};

// The only material region of a solid, or null if it has none.
Result<const RegionBoundary*> MaterialRegion(const BodyGeometryBinding& body) {
  using Return = Result<const RegionBoundary*>;
  const RegionBoundary* material = nullptr;
  for (const auto& region : body.topology.boundary.regions) {
    if (region.kind != RegionKind::kSolid) continue;
    if (material || region.shells.empty())
      return Return::Err(
          {ErrorCode::kUnsupportedFormat, 0,
           "STEP node " + std::to_string(region.region.value) +
               ": Solid export requires one material region with shells"});
    material = &region;
  }
  return Return::Ok(material);
}
class BodyWriter {
 public:
  BodyWriter(const Model& model, const BodyGeometryBinding& body,
             const ExportOptions& options,
             std::span<const CircularEdgeRecovery> recoveries, uint64_t checks,
             std::span<const IntersectionCurveRecovery> intersections = {},
             unsigned refinement = 1, double fine_tolerance = 0,
             ProvenSurfaces* proven = nullptr)
      : model_(model),
        body_(body),
        options_(options),
        writer_(options),
        polygon_checks_remaining_(checks),
        refinement_(refinement),
        fine_tolerance_(fine_tolerance),
        proven_(proven),
        tolerance_(options.tolerance) {
    for (const auto& recovery : intersections) {
      recovered_curves_.emplace(
          recovery.edge.value,
          GeometryObject{recovery.edge, '+', recovery.geometry});
      if (recovery.own.empty()) continue;
      for (std::size_t i = 0; i < recovery.own.size(); ++i) {
        const auto fin = recovery.uses[i].fin;
        recovered_curves_.emplace(fin.value,
                                  GeometryObject{fin, '+', recovery.own[i]});
      }
      coarse_edges_.emplace(recovery.edge.value, &recovery);
      writer_.IncludeSourceTolerance(recovery.tolerance);
    }
    for (const auto& recovery : recoveries) {
      recovered_curves_.emplace(
          recovery.curve.value,
          GeometryObject{recovery.curve, '+', recovery.circle});
      recovered_edges_.emplace(recovery.curve.value, &recovery);
      writer_.IncludeSourceTolerance(recovery.tolerance);
    }
    for (const auto& region : body_.topology.boundary.regions)
      for (const auto& shell : region.shells)
        for (const auto& face : shell.faces)
          for (const auto& loop : face.loops)
            if (loop.isolated_vertex)
              isolated_loops_.emplace(loop.loop.value,
                                      loop.isolated_vertex->vertex);
  }
  Result<BodyShape> Build();
  // Whether Build() failed only because the bounds of the volume are too wide.
  bool unresolved_volume() const { return unresolved_volume_; }

 private:
  Result<const GeometryObject*> Geometry(NodeId id) const;
  Result<const GeometryObject*> Basis(NodeId id) const;
  ParseError Error(NodeId id, ErrorCode code, const char* message) const;
  Result<Id> Curve(NodeId id);
  Id Surface(const FaceData& face);
  Id ParameterCurve(const NurbsCurveGeometry& curve, Id surface);
  Result<Id> Edge(NodeId edge, NodeId curve, NodeId start, NodeId end,
                  double first, double last);
  Id Vertex(NodeId id);
  double EndTolerance(NodeId vertex) const;
  // The widest gap at the corners of a face if an edge misses its vertex by
  // more than the tolerance of the body, otherwise that one.
  Result<double> FaceTolerance(const FaceTrimming& face) const;
  Result<bool> PrepareFaces();
  Result<bool> PrepareSplineSweepFace(FaceData& face);
  Result<bool> PrepareNurbsPatchFace(FaceData& face,
                                     const NurbsSurfaceGeometry& surface);
  Result<bool> PrepareExtendedNurbsFace(FaceData& face,
                                        const NurbsSurfaceGeometry& surface);
  Result<bool> PrepareBlendFace(FaceData& face);
  Result<bool> PrepareOffsetFace(FaceData& face);
  Result<bool> PrepareSweepAsNurbsFace(FaceData& face,
                                       const SweptSurfaceGeometry& sweep);
  Result<bool> PrepareSpunAsNurbsFace(FaceData& face,
                                      const SpunSurfaceGeometry& spun);
  Result<std::vector<std::vector<PlanarCurve>>> BoundaryCurves(
      const FaceData& face) const;
  Result<bool> PrepareConicFace(FaceData& face);
  Result<bool> PrepareConeApexFace(FaceData& face);
  Result<bool> PrepareCurvedPlanarFace(FaceData& face);
  // `replaced` has other curves for some fins.
  Result<bool> PrepareSimplePlanarFace(
      FaceData& face, const std::map<uint32_t, GeometryPayload>& replaced = {});
  Result<bool> PrepareTouchingHolesFace(FaceData& face);
  Result<bool> PrepareRuledPatchFace(FaceData& face);
  Result<bool> PrepareCylinderBandFace(FaceData& face);
  Result<bool> PrepareAnalyticPatchFace(FaceData& face);
  // The pairs of loops in `touching` have a common vertex.
  Result<bool> PrepareAnalyticRegionFace(
      FaceData& face,
      std::span<const std::pair<std::size_t, std::size_t>> touching = {});
  Result<SplitLoops> SplitPinchedLoops(const FaceTrimming& source,
                                       bool closed_edges = false) const;
  Result<bool> PreparePinchedRegionFace(FaceData& face);
  Result<bool> PreparePinchedPlanarFace(FaceData& face);
  bool WindsAroundAxis(const FaceData& face, const FaceTrimLoop& loop) const;
  std::vector<WrittenLoop> WrittenLoops(const FaceData& face) const;
  Result<bool> PrepareRotationalFace(FaceData& face);
  Result<bool> PrepareTrimmedFace(FaceData& face);
  static FaceData Untrimmed(const FaceData& face);
  void DropUses();
  Result<Vector3> IsolatedPoint(const FaceTrimLoop& loop) const;
  Result<bool> AddSingularVertex(const FaceTrimLoop& loop);
  Result<ConicBoundary> ReadConicLoop(NodeId face, const FaceTrimLoop& loop);
  Result<std::vector<ConicBoundary>> ConicLoops(const FaceData& face);
  Result<bool> CheckVertexLinks();
  Result<bool> OrientFaces();
  struct Volume {
    long double value = 0;
    long double error = 0;
  };
  Result<long double> GapVolume6(const BoundFinGeometry& fin,
                                 Vector3 origin) const;
  Result<Volume> EnclosedVolume(const FaceComponent& component);
  Result<bool> CheckSolid();
  Result<BodyShape> Wires();
  Result<BodyShape> Faces();
  Result<Id> Face(std::size_t index);
  void AddCylinder(Id id, const FaceData& face, bool is_hole);

  const Model& model_;
  const BodyGeometryBinding& body_;
  const ExportOptions& options_;
  StepWriter writer_;
  ExportStatistics statistics_;
  std::vector<std::pair<Id, std::optional<Colour>>> written_faces_;
  std::vector<std::optional<uint32_t>> written_keys_;
  std::vector<CylinderFace> written_cylinders_;
  std::map<uint32_t, Vector3> points_;
  std::map<uint32_t, Id> vertices_;
  std::set<uint32_t> singular_vertices_;
  std::map<uint32_t, NodeId> isolated_loops_;
  std::map<uint32_t, Id> edges_;
  std::map<uint32_t, Id> curves_;
  std::map<uint32_t, Id> surfaces_;
  std::map<uint32_t, Id> swept_surfaces_;
  struct StripPcurveUse {
    std::size_t face;
    NurbsCurveGeometry pcurve;
  };
  std::map<uint32_t, std::vector<StripPcurveUse>> strip_pcurves_;
  std::map<uint32_t, GeometryObject> recovered_curves_;
  // Edges whose faces have boundary curves of their own.
  std::map<uint32_t, const IntersectionCurveRecovery*> coarse_edges_;
  std::deque<PlaneGeometry> flat_sweeps_;  // keeps its elements in place
  std::deque<FaceTrimming> split_faces_;   // keeps its elements in place
  std::map<uint32_t, const CircularEdgeRecovery*> recovered_edges_;
  std::map<uint32_t, std::vector<EdgeUse>> uses_;
  std::set<uint32_t> analytic_boundary_edges_;
  std::vector<FaceData> faces_;
  std::vector<bool> reversed_;
  std::vector<FaceComponent> components_;
  std::vector<std::size_t> shell_of_;  // of each face of a solid
  uint64_t polygon_checks_remaining_;
  unsigned refinement_;    // of the volumes of curved faces, zero is coarse
  double fine_tolerance_;  // of narrow faces, or zero
  ProvenSurfaces* proven_;  // or null
  double tolerance_;       // of the face that is being prepared
  // Of the faces whose edges miss their vertices.
  std::map<uint32_t, double> face_tolerances_;
  bool unresolved_volume_ = false;
  bool solid_ = false;
  // Common origin of the volume integrals of analytic patches.
  Vector3 volume_origin_;
};
ParseError BodyWriter::Error(NodeId id, ErrorCode code,
                             const char* message) const {
  const auto* node = model_.FindNode(id);
  return {code, node ? node->source_offset : 0,
          "STEP node " + std::to_string(id.value) + ": " + message};
}
Result<const GeometryObject*> BodyWriter::Geometry(NodeId id) const {
  const auto* node = model_.FindNode(id);
  if (!node || !node->geometry || *node->geometry >= model_.geometry().size())
    return Result<const GeometryObject*>::Err(Error(
        id, ErrorCode::kUnsupportedFormat, "Typed geometry is unavailable"));
  return Result<const GeometryObject*>::Ok(&model_.geometry()[*node->geometry]);
}
Result<const GeometryObject*> BodyWriter::Basis(NodeId id) const {
  if (const auto found = recovered_curves_.find(id.value);
      found != recovered_curves_.end())
    return Result<const GeometryObject*>::Ok(&found->second);
  std::set<uint32_t> visited;
  for (unsigned depth = 0; depth <= 64; ++depth) {
    if (!visited.insert(id.value).second)
      return Result<const GeometryObject*>::Err(
          Error(id, ErrorCode::kInvalidRecord, "Cyclic trim chain"));
    auto object = Geometry(id);
    if (!object.ok()) return object;
    const auto* trim =
        std::get_if<TrimmedCurveGeometry>(&object.value()->payload);
    if (!trim) return object;
    id = trim->basis_curve;
  }
  return Result<const GeometryObject*>::Err(
      Error(id, ErrorCode::kResourceLimit, "Trim wrapper limit exceeded"));
}
Result<Id> BodyWriter::Curve(NodeId id) {
  const auto basis = Basis(id);
  if (!basis.ok()) return Result<Id>::Err(basis.error());
  const auto key = basis.value()->source.value;
  if (const auto found = curves_.find(key); found != curves_.end())
    return Result<Id>::Ok(found->second);
  const auto& geometry = basis.value()->payload;
  Id result = 0;
  if (const auto* line = std::get_if<LineGeometry>(&geometry)) {
    const auto origin = writer_.Point(line->origin);
    const auto direction = writer_.Direction(line->direction);
    const auto vector =
        writer_.Add("VECTOR(''," + Reference(direction) + ",1.)");
    result = writer_.Add("LINE(''," + Reference(origin) + ',' +
                         Reference(vector) + ')');
  } else if (const auto* circle = std::get_if<CircleGeometry>(&geometry)) {
    const auto frame =
        writer_.Placement(circle->center, circle->normal, circle->x_axis);
    result = writer_.Add("CIRCLE(''," + Reference(frame) + ',' +
                         writer_.Number(circle->radius) + ')');
  } else if (const auto* ellipse = std::get_if<EllipseGeometry>(&geometry)) {
    if (ellipse->major_radius < ellipse->minor_radius)
      return Result<Id>::Err(
          Error(id, ErrorCode::kUnsupportedFormat,
                "STEP ellipse requires ordered major/minor radii"));
    const auto frame =
        writer_.Placement(ellipse->center, ellipse->normal, ellipse->x_axis);
    result = writer_.Add("ELLIPSE(''," + Reference(frame) + ',' +
                         writer_.Number(ellipse->major_radius) + ',' +
                         writer_.Number(ellipse->minor_radius) + ')');
  } else if (const auto* spline = std::get_if<NurbsCurveGeometry>(&geometry)) {
    result = WriteNurbsCurve(writer_, *spline);
  } else {
    return Result<Id>::Err(Error(id, ErrorCode::kUnsupportedFormat,
                                 "Curve export requires LINE, CIRCLE, ELLIPSE "
                                 "or supported B_CURVE bases"));
  }
  if (const auto found = recovered_edges_.find(key);
      found != recovered_edges_.end()) {
    std::vector<Id> pcurves;
    for (const auto& use : found->second->uses) {
      const auto face =
          std::find_if(faces_.begin(), faces_.end(), [&](const auto& value) {
            return value.source->surface == use.surface;
          });
      if (face == faces_.end())
        return Result<Id>::Err(Error(use.surface, ErrorCode::kInvalidRecord,
                                     "Recovered pcurve surface is absent"));
      pcurves.push_back(ParameterCurve(use.pcurve, Surface(*face)));
    }
    result = writer_.Add("SURFACE_CURVE(''," + Reference(result) + ',' +
                         References(pcurves) + ",.CURVE_3D.)");
  }
  curves_.emplace(key, result);
  return Result<Id>::Ok(result);
}
Id BodyWriter::Vertex(NodeId id) {
  if (const auto found = vertices_.find(id.value); found != vertices_.end())
    return found->second;
  // Complete body validation/binding established every selected vertex point.
  const auto point = writer_.Point(points_.find(id.value)->second);
  const auto vertex = writer_.Add("VERTEX_POINT(''," + Reference(point) + ')');
  vertices_.emplace(id.value, vertex);
  ++statistics_.vertices;
  return vertex;
}
Result<Id> BodyWriter::Edge(NodeId edge, NodeId curve, NodeId start, NodeId end,
                            double first, double last) {
  if (const auto found = edges_.find(edge.value); found != edges_.end())
    return Result<Id>::Ok(found->second);
  const auto coarse = coarse_edges_.find(edge.value);
  if (coarse != coarse_edges_.end()) {
    curve = edge;
    first = coarse->second->interval[0];
    last = coarse->second->interval[1];
  }
  const auto basis = Basis(curve);
  if (!basis.ok()) return Result<Id>::Err(basis.error());
  const bool conic =
      std::holds_alternative<CircleGeometry>(basis.value()->payload) ||
      std::holds_alternative<EllipseGeometry>(basis.value()->payload);
  std::optional<NurbsCurveGeometry> restricted;
  if (const auto* spline =
          std::get_if<NurbsCurveGeometry>(&basis.value()->payload)) {
    auto section =
        RestrictNurbsWire(*spline, first, last, polygon_checks_remaining_);
    if (!section.ok())
      return Result<Id>::Err(
          Error(edge, section.error().code, section.error().message.c_str()));
    restricted = std::move(section).value();
    // The complete analytic face-boundary certificate already proves that
    // no interior point revisits either endpoint. Its interval chart proof
    // also covers curves without global endpoint supporting planes.
    const auto valid =
        analytic_boundary_edges_.contains(edge.value)
            ? Result<bool>::Ok(true)
            : ValidateNurbsWire(*restricted, first, last, options_.tolerance,
                                polygon_checks_remaining_);
    if (!valid.ok())
      return Result<Id>::Err(
          Error(edge, valid.error().code, valid.error().message.c_str()));
    // Knot insertion is algebraically exact, but its stored doubles must
    // still meet the actual source vertices' length tolerance after rounding.
    for (const auto& [vertex, parameter] :
         {std::pair{start, first}, std::pair{end, last}}) {
      if (!vertex.value && analytic_boundary_edges_.contains(edge.value) &&
          start == end)
        continue;  // a complete ring without source vertices
      const auto position = points_.find(vertex.value);
      if (position == points_.end())
        return Result<Id>::Err(
            Error(edge, ErrorCode::kUnsupportedFormat,
                  "Spline wire endpoints require named source vertices"));
      const auto sample = EvaluateCurve(*restricted, parameter);
      if (!sample.ok()) return Result<Id>::Err(sample.error());
      const auto& p = sample.value().position;
      const auto& q = position->second;
      if (std::hypot(static_cast<long double>(p.x) - q.x,
                     static_cast<long double>(p.y) - q.y,
                     static_cast<long double>(p.z) - q.z) >
          EndTolerance(vertex))
        return Result<Id>::Err(Error(
            edge, ErrorCode::kUnsupportedFormat,
            "Restricted spline endpoints exceed source length tolerance"));
    }
  }
  if (conic && std::abs(last - first) > 2 * std::numbers::pi)
    return Result<Id>::Err(
        Error(edge, ErrorCode::kUnsupportedFormat,
              "Multiple conic turns cannot be represented by one EDGE_CURVE"));
  // A selected spline section belongs to this source edge. Distinct intervals
  // on one basis must never reuse the other edge's restricted geometry.
  auto geometry = restricted
                      ? Result<Id>::Ok(WriteNurbsCurve(writer_, *restricted))
                      : Curve(curve);
  if (!geometry.ok()) return geometry;
  if (restricted) {
    const auto associated = strip_pcurves_.find(edge.value);
    if (associated != strip_pcurves_.end() && coarse == coarse_edges_.end()) {
      std::vector<Id> pcurves;
      for (const auto& use : associated->second)
        pcurves.push_back(
            ParameterCurve(use.pcurve, Surface(faces_[use.face])));
      geometry = Result<Id>::Ok(
          writer_.Add("SURFACE_CURVE(''," + Reference(geometry.value()) + ',' +
                      References(pcurves) + ",.CURVE_3D.)"));
    }
  }
  Id start_id = 0, end_id = 0;
  if (start.value == 0 && end.value == 0) {
    if (!restricted &&
        (!conic ||
         std::abs(std::abs(last - first) - 2 * std::numbers::pi) > 1e-12))
      return Result<Id>::Err(
          Error(edge, ErrorCode::kUnsupportedFormat,
                "Vertex-free edges require one complete conic turn"));
    const auto sample = restricted
                            ? EvaluateCurve(*restricted, first)
                            : EvaluateCurve(basis.value()->payload, first);
    if (!sample.ok()) return Result<Id>::Err(sample.error());
    const auto point = writer_.Point(sample.value().position);
    start_id = end_id =
        writer_.Add("VERTEX_POINT(''," + Reference(point) + ')');
    ++statistics_.vertices;
  } else {
    start_id = Vertex(start);
    end_id = Vertex(end);
  }
  const auto result = writer_.Add(
      "EDGE_CURVE(''," + Reference(start_id) + ',' + Reference(end_id) + ',' +
      Reference(geometry.value()) + ',' + Logical(last > first) + ')');
  edges_.emplace(edge.value, result);
  ++statistics_.edges;
  return Result<Id>::Ok(result);
}
Result<ConicBoundary> BodyWriter::ReadConicLoop(NodeId face,
                                                const FaceTrimLoop& loop) {
  using Return = Result<ConicBoundary>;
  if (loop.isolated_vertex || loop.fins.size() != 1)
    return Return::Err(Error(
        face, ErrorCode::kUnsupportedFormat,
        "Conic face loops require one complete CIRCLE or ELLIPSE edge each"));
  const auto& fin = loop.fins.front();
  if (fin.use.fin_curve.value)
    return Return::Err(
        Error(fin.use.fin, ErrorCode::kUnsupportedFormat,
              "Tolerant fin curves need an explicit STEP pcurve mapping"));
  if (fin.use.start_vertex != fin.use.end_vertex)
    return Return::Err(Error(
        fin.use.fin, ErrorCode::kInvalidRecord,
        "Complete conic loop must use one seam vertex or be vertex-free"));
  const auto curve = Basis(fin.curve);
  if (!curve.ok()) return Return::Err(curve.error());
  uses_[fin.use.edge.value].push_back(
      {faces_.size(), fin.use.sense == TopologySense::kForward});
  if (const auto* circle =
          std::get_if<CircleGeometry>(&curve.value()->payload)) {
    return Return::Ok({circle->center, circle->normal, circle->x_axis,
                       circle->radius, circle->radius, fin.start, fin.end,
                       true});
  } else if (const auto* ellipse =
                 std::get_if<EllipseGeometry>(&curve.value()->payload)) {
    return Return::Ok({ellipse->center, ellipse->normal, ellipse->x_axis,
                       ellipse->major_radius, ellipse->minor_radius, fin.start,
                       fin.end, false});
  } else {
    return Return::Err(
        Error(fin.curve, ErrorCode::kUnsupportedFormat,
              "Single-edge conic loops require CIRCLE or ELLIPSE bases"));
  }
}
Result<std::vector<ConicBoundary>> BodyWriter::ConicLoops(
    const FaceData& face) {
  using Return = Result<std::vector<ConicBoundary>>;
  std::vector<ConicBoundary> loops;
  for (const auto& loop : face.source->loops) {
    if (face.torus && !loop.isolated_vertex && loop.fins.size() > 1) {
      std::vector<ConicBoundary> arcs;
      std::set<uint32_t> vertices;
      for (const auto& fin : loop.fins) {
        if (fin.use.fin_curve.value)
          return Return::Err(Error(
              fin.use.fin, ErrorCode::kUnsupportedFormat,
              "Tolerant fin curves need an explicit STEP pcurve mapping"));
        if (!fin.use.start_vertex.value || !fin.use.end_vertex.value ||
            !vertices.insert(fin.use.start_vertex.value).second)
          return Return::Err(
              Error(fin.use.fin, ErrorCode::kUnsupportedFormat,
                    "Split torus cuts need distinct non-null vertices"));
        const auto basis = Basis(fin.curve);
        if (!basis.ok()) return Return::Err(basis.error());
        const auto* circle =
            std::get_if<CircleGeometry>(&basis.value()->payload);
        if (!circle)
          return Return::Err(Error(fin.curve, ErrorCode::kUnsupportedFormat,
                                   "Split torus cuts require CIRCLE arcs"));
        arcs.push_back({circle->center, circle->normal, circle->x_axis,
                        circle->radius, circle->radius, fin.start, fin.end,
                        true});
        uses_[fin.use.edge.value].push_back(
            {faces_.size(), fin.use.sense == TopologySense::kForward});
      }
      const auto cut =
          CombineCircularCut(arcs, tolerance_, polygon_checks_remaining_);
      if (!cut.ok())
        return Return::Err(Error(face.source->face, cut.error().code,
                                 cut.error().message.c_str()));
      loops.push_back(cut.value());
      continue;
    }
    const auto conic = ReadConicLoop(face.source->face, loop);
    if (!conic.ok()) return Return::Err(conic.error());
    loops.push_back(conic.value());
  }
  return Return::Ok(std::move(loops));
}
Result<bool> BodyWriter::PrepareConicFace(FaceData& face) {
  const auto loops = ConicLoops(face);
  if (!loops.ok()) return Result<bool>::Err(loops.error());
  if (face.sphere) {
    double cut_tolerance = tolerance_;
    if (face.spherical_spun) {
      // The spherical support is independent of its polar frame. Align the
      // canonical frame with the saved cut, even for a cut oblique to SPUN's
      // rotation axis. Source circle edges and outward normal stay unchanged.
      face.sphere->axis = loops.value().front().normal;
      face.sphere->x_axis = loops.value().front().x_axis;
    } else {
      const auto frame =
          ReframeSphereCuts(loops.value(), *face.sphere, tolerance_);
      if (!frame.ok())
        return Result<bool>::Err(Error(face.source->face, frame.error().code,
                                       frame.error().message.c_str()));
      face.sphere = frame.value().geometry;
      cut_tolerance = frame.value().remaining_tolerance;
    }
    const auto band =
        ValidateSphereLoops(loops.value(), *face.sphere, face.natural_sense,
                            cut_tolerance, polygon_checks_remaining_);
    if (!band.ok())
      return Result<bool>::Err(Error(face.source->face, band.error().code,
                                     band.error().message.c_str()));
    face.sphere_band = band.value();
    face.reference_point = loops.value().front().center;
    face.outer_loop = std::nullopt;
    return Result<bool>::Ok(true);
  }
  if (face.torus) {
    const auto& axis = face.torus->axis;
    // This threshold selects a route only; the full meridian certificate
    // below must still establish both source circles and their winding.
    const bool meridians =
        loops.value().size() == 2 &&
        std::all_of(
            loops.value().begin(), loops.value().end(),
            [&axis](const auto& loop) {
              constexpr double kMeridianRouteAlignment = .5;
              return std::abs(loop.normal.x * axis.x + loop.normal.y * axis.y +
                              loop.normal.z * axis.z) < kMeridianRouteAlignment;
            });
    if (meridians) {
      const auto band =
          ValidateTorusMeridians(loops.value(), *face.torus, face.natural_sense,
                                 tolerance_, polygon_checks_remaining_);
      if (!band.ok())
        return Result<bool>::Err(Error(face.source->face, band.error().code,
                                       band.error().message.c_str()));
      face.torus_meridian = band.value();
      face.reference_point = loops.value().front().center;
      face.outer_loop = std::nullopt;
      return Result<bool>::Ok(true);
    }
    const auto band =
        ValidateTorusLoops(loops.value(), *face.torus, face.natural_sense,
                           tolerance_, polygon_checks_remaining_);
    if (!band.ok())
      return Result<bool>::Err(Error(face.source->face, band.error().code,
                                     band.error().message.c_str()));
    face.torus_band = band.value();
    face.reference_point = loops.value().front().center;
    face.outer_loop = std::nullopt;
    return Result<bool>::Ok(true);
  }
  if (face.cone) {
    const auto band =
        ValidateConeLoops(loops.value(), *face.cone, face.natural_sense,
                          tolerance_, polygon_checks_remaining_);
    if (!band.ok())
      return Result<bool>::Err(Error(face.source->face, band.error().code,
                                     band.error().message.c_str()));
    face.cone_band = band.value();
    face.reference_point = band.value().lower_center;
    face.outer_loop = std::nullopt;
    return Result<bool>::Ok(true);
  }
  if (face.cylinder) {
    const auto height =
        ValidateCylinderLoops(loops.value(), *face.cylinder, face.natural_sense,
                              tolerance_, polygon_checks_remaining_);
    if (!height.ok())
      return Result<bool>::Err(Error(face.source->face, height.error().code,
                                     height.error().message.c_str()));
    face.axial_height = height.value();
    face.reference_point = loops.value().front().center;
    face.outer_loop = std::nullopt;
    return Result<bool>::Ok(true);
  }
  const auto boundary =
      ValidatePlanarConics(loops.value(), *face.plane, face.natural_sense,
                           tolerance_, polygon_checks_remaining_);
  // Ellipses beside other loops need the general certificate.
  if (!boundary.ok() && boundary.error().code == ErrorCode::kUnsupportedFormat)
    return PrepareSimplePlanarFace(face);
  if (!boundary.ok())
    return Result<bool>::Err(Error(face.source->face, boundary.error().code,
                                   boundary.error().message.c_str()));
  face.outer_loop = boundary.value();
  face.reference_point = loops.value()[boundary.value()].center;
  for (std::size_t i = 0; i < loops.value().size(); ++i) {
    const auto& loop = loops.value()[i];
    const auto area =
        std::numbers::pi_v<long double> * loop.major_radius * loop.minor_radius;
    face.planar_area += i == boundary.value() ? area : -area;
  }
  if (!std::isfinite(face.planar_area) || face.planar_area <= 0)
    return Result<bool>::Err(
        Error(face.source->face, ErrorCode::kInvalidRecord,
              "Conic face area is nonpositive or unrepresentable"));
  return Result<bool>::Ok(true);
}
// Files also store polynomial curves as rational ones with equal weights.
std::optional<NurbsCurveGeometry>
WithoutEqualWeights(const NurbsCurveGeometry &curve) {
  const auto &from = curve.controls.values;
  if (!curve.controls.rational || curve.controls.dimension != 4 ||
      from.size() < 4 || from.size() % 4)
    return std::nullopt;
  for (std::size_t i = 3; i < from.size(); i += 4)
    if (from[i] != 1)
      return std::nullopt;
  auto out = curve;
  out.controls.rational = false;
  out.controls.dimension = 3;
  out.controls.values.clear();
  for (std::size_t i = 0; i < from.size(); i += 4)
    out.controls.values.insert(out.controls.values.end(),
                               from.begin() + static_cast<std::ptrdiff_t>(i),
                               from.begin() + static_cast<std::ptrdiff_t>(i) +
                                   3);
  return out;
}
// Files also store planes as sweeps of a straight polyline.
std::optional<PlaneGeometry> FlatSweep(const SweptSurfaceGeometry& swept,
                                       const GeometryPayload& section,
                                       double allowance) {
  const auto* line = std::get_if<NurbsCurveGeometry>(&section);
  if (!line || line->axis.degree != 1 || line->axis.closed ||
      line->axis.periodic || line->controls.rational ||
      line->controls.dimension != 3 || line->controls.values.size() < 6 ||
      line->controls.values.size() % 3)
    return std::nullopt;
  const auto& values = line->controls.values;
  const auto point = [&](std::size_t i) {
    return Vector3{values[i], values[i + 1], values[i + 2]};
  };
  const auto minus = [](Vector3 a, Vector3 b) {
    return Vector3{a.x - b.x, a.y - b.y, a.z - b.z};
  };
  const auto dot = [](Vector3 a, Vector3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
  };
  const auto cross = [](Vector3 a, Vector3 b) {
    return Vector3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
                   a.x * b.y - a.y * b.x};
  };
  const auto unit = [&](Vector3 a) -> std::optional<Vector3> {
    const double length = std::sqrt(dot(a, a));
    if (!std::isfinite(length) || length <= 0) return std::nullopt;
    return Vector3{a.x / length, a.y / length, a.z / length};
  };
  const auto origin = point(0);
  const auto along = unit(minus(point(values.size() - 3), origin));
  if (!along) return std::nullopt;
  // A sweep nearly along the line would magnify its errors.
  const auto across = cross(*along, swept.sweep);
  if (!(dot(across, across) > .01)) return std::nullopt;
  for (std::size_t i = 3; i < values.size(); i += 3) {
    const auto away = cross(minus(point(i), origin), *along);
    if (!(dot(minus(point(i), point(i - 3)), *along) > 0) ||
        !(std::sqrt(dot(away, away)) <= allowance))
      return std::nullopt;
  }
  return PlaneGeometry{origin, *unit(across), *along};
}
// A line that is stored as a spline of the first degree, with the same
// parameters as one of the second degree.
std::optional<NurbsCurveGeometry> RaisedLine(const NurbsCurveGeometry& line) {
  if (line.axis.degree != 1 || line.axis.control_count != 2 ||
      line.axis.closed || line.axis.periodic || line.controls.rational ||
      line.controls.dimension != 3 || line.controls.values.size() != 6 ||
      line.axis.multiplicities != std::vector<uint16_t>{2, 2})
    return std::nullopt;
  auto out = line;
  out.axis.degree = 2;
  out.axis.control_count = 3;
  out.axis.multiplicities = {3, 3};
  const auto& p = line.controls.values;
  out.controls.values = {p[0],
                         p[1],
                         p[2],
                         std::midpoint(p[0], p[3]),
                         std::midpoint(p[1], p[4]),
                         std::midpoint(p[2], p[5]),
                         p[3],
                         p[4],
                         p[5]};
  return out;
}
Result<bool> BodyWriter::PrepareSimplePlanarFace(
    FaceData& face, const std::map<uint32_t, GeometryPayload>& replaced) {
  std::deque<GeometryPayload> polynomials; // keeps its elements in place
  std::vector<std::vector<PlanarCurve>> loops;
  for (const auto& source : face.source->loops) {
    if (source.isolated_vertex || source.fins.empty())
      return Result<bool>::Err(
          Error(face.source->face, ErrorCode::kUnsupportedFormat,
                "Simple planar loops require non-isolated fins"));
    std::vector<PlanarCurve> curves;
    for (const auto& fin : source.fins) {
      if (fin.use.fin_curve.value)
        return Result<bool>::Err(Error(
            fin.use.fin, ErrorCode::kUnsupportedFormat,
            "Simple planar tolerant fins need an explicit pcurve mapping"));
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      const auto *payload = &basis.value()->payload;
      if (const auto found = replaced.find(fin.use.fin.value);
          found != replaced.end())
        payload = &found->second;
      const auto *spline = std::get_if<NurbsCurveGeometry>(payload);
      if (spline)
        if (auto plain = WithoutEqualWeights(*spline)) {
          payload = &polynomials.emplace_back(std::move(*plain));
          spline = std::get_if<NurbsCurveGeometry>(payload);
        }
      if (spline)
        if (auto raised = RaisedLine(*spline)) {
          payload = &polynomials.emplace_back(std::move(*raised));
          spline = std::get_if<NurbsCurveGeometry>(payload);
        }
      if (spline && (spline->controls.rational ||
                     (spline->axis.degree != 2 && spline->axis.degree != 3))) {
        const auto message =
            std::string(
                "Planar spline bounds require polynomial quadratic or cubic "
                "B_CURVE sections; ") +
            "simple-loop fallback unavailable for source curve " +
            std::to_string(fin.curve.value) + " (nurbs_curve), edge " +
            std::to_string(fin.use.edge.value);
        return Result<bool>::Err(Error(
            face.source->face, ErrorCode::kUnsupportedFormat, message.c_str()));
      }
      curves.push_back({payload, fin.start, fin.end});
    }
    loops.push_back(std::move(curves));
  }
  auto region =
      ValidateSimplePlanarRegion(loops, *face.plane, face.natural_sense,
                                 tolerance_, polygon_checks_remaining_);
  if (!region.ok() && fine_tolerance_ > 0 &&
      region.error().code != ErrorCode::kResourceLimit) {
    // The face can be too narrow for the coarse tolerance of an edge elsewhere.
    auto fine =
        ValidateSimplePlanarRegion(loops, *face.plane, face.natural_sense,
                                   fine_tolerance_, polygon_checks_remaining_);
    if (fine.ok()) region = std::move(fine);
  }
  if (!region.ok())
    return Result<bool>::Err(Error(face.source->face, region.error().code,
                                   region.error().message.c_str()));
  face.outer_loop = region.value().outer_loop;
  face.planar_area = region.value().area;
  face.planar_area_error = 0;
  const auto first = EvaluateCurve(*loops.front().front().geometry,
                                   loops.front().front().start);
  if (!first.ok()) return Result<bool>::Err(first.error());
  face.reference_point = first.value().position;
  return Result<bool>::Ok(true);
}
// Whether a closed edge is only a part of a loop.
bool IsClosedPart(const FaceTrimLoop& loop, const BoundFinGeometry& fin) {
  return loop.fins.size() > 1 && fin.use.start_vertex.value &&
         fin.use.start_vertex == fin.use.end_vertex;
}
bool HasClosedPart(const FaceTrimming& face) {
  return std::any_of(
      face.loops.begin(), face.loops.end(), [](const auto& loop) {
        return std::any_of(
            loop.fins.begin(), loop.fins.end(),
            [&](const auto& fin) { return IsClosedPart(loop, fin); });
      });
}
// A circular hole can touch the edges around it at its vertex. Files store both
// as one loop through this vertex twice, STEP needs two.
Result<bool> BodyWriter::PrepareTouchingHolesFace(FaceData& face) {
  const auto& source = *face.source;
  const auto fail = [&](const char* message) {
    return Result<bool>::Err(
        Error(source.face, ErrorCode::kUnsupportedFormat, message));
  };
  struct Hole {
    NodeId fin, vertex;
    CircleGeometry circle;
  };
  std::vector<Hole> holes;
  FaceTrimming split{source.face, source.surface, source.face_sense, {}};
  for (const auto& loop : source.loops) {
    FaceTrimLoop rest{loop.loop, {}, loop.isolated_vertex};
    std::vector<FaceTrimLoop> parts;
    std::set<uint32_t> vertices;
    for (const auto& fin : loop.fins) {
      if (!IsClosedPart(loop, fin)) {
        if (loop.fins.size() > 1 &&
            (!fin.use.start_vertex.value ||
             !vertices.insert(fin.use.start_vertex.value).second))
          return fail(
              "Multi-edge planar loops require distinct non-null source "
              "vertices");
        rest.fins.push_back(fin);
        continue;
      }
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      const auto* circle = std::get_if<CircleGeometry>(&basis.value()->payload);
      if (!circle || fin.use.fin_curve.value)
        return fail("Closed parts of planar loops require accurate circles");
      holes.push_back({fin.use.fin, fin.use.start_vertex, *circle});
      parts.push_back({loop.loop, {fin}, {}});
    }
    if (rest.fins.empty())
      return fail("Planar loops of closed edges only are not supported");
    split.loops.push_back(std::move(rest));
    split.loops.insert(split.loops.end(), parts.begin(), parts.end());
  }
  const auto distance = [](Vector3 a, Vector3 b) {
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
  };
  // No other edge reaches into the circles, and only lines from the common
  // vertex touch them.
  std::map<uint32_t, GeometryPayload> replaced;
  long double removed = 0;
  for (const auto& hole : holes) {
    const auto center = hole.circle.center;
    const double radius = hole.circle.radius, clear = tolerance_,
                 contact = tolerance_ / 1024;
    for (const auto& loop : split.loops)
      for (const auto& fin : loop.fins) {
        if (fin.use.fin == hole.fin) continue;
        if (!polygon_checks_remaining_)
          return Result<bool>::Err(
              Error(source.face, ErrorCode::kResourceLimit,
                    "Planar boundary comparison limit exceeded"));
        --polygon_checks_remaining_;
        const auto basis = Basis(fin.curve);
        if (!basis.ok()) return Result<bool>::Err(basis.error());
        const auto& payload = basis.value()->payload;
        if (const auto* line = std::get_if<LineGeometry>(&payload)) {
          const auto& d = line->direction;
          const double foot = (center.x - line->origin.x) * d.x +
                              (center.y - line->origin.y) * d.y +
                              (center.z - line->origin.z) * d.z;
          const auto away = [&](double parameter) -> Result<double> {
            const auto at = EvaluateCurve(payload, parameter);
            if (!at.ok()) return Result<double>::Err(at.error());
            return Result<double>::Ok(distance(at.value().position, center) -
                                      radius);
          };
          const auto nearest =
              away(std::clamp(foot, std::min(fin.start, fin.end),
                              std::max(fin.start, fin.end)));
          const auto first = away(fin.start), last = away(fin.end);
          for (const auto* value : {&nearest, &first, &last})
            if (!value->ok()) return Result<bool>::Err(value->error());
          const bool starts = fin.use.start_vertex == hole.vertex,
                     ends = fin.use.end_vertex == hole.vertex;
          if (starts != ends ? nearest.value() < -contact ||
                                   (starts ? last : first).value() <= clear
                             : nearest.value() <= clear)
            return fail("Planar loop meets the circle at its vertex again");
        } else if (const auto* circle = std::get_if<CircleGeometry>(&payload)) {
          if (std::abs(distance(circle->center, center) - circle->radius) -
                  radius <=
              clear)
            return fail("Planar loop meets the circle at its vertex again");
        } else {
          return fail("Circles at a vertex require lines and circles around");
        }
      }
    // Therefore a smaller circle has the same position among the other loops.
    auto smaller = hole.circle;
    smaller.radius /= 2;
    replaced.emplace(hole.fin.value, smaller);
    removed += std::numbers::pi_v<long double> *
               (static_cast<long double>(radius) * radius -
                static_cast<long double>(smaller.radius) * smaller.radius);
  }
  face.unsplit = face.source;
  face.source = &split_faces_.emplace_back(std::move(split));
  const auto simple = PrepareSimplePlanarFace(face, replaced);
  if (!simple.ok()) return simple;
  const auto& outer = face.source->loops[face.outer_loop.value_or(0)];
  if (outer.fins.size() == 1 && replaced.contains(outer.fins[0].use.fin.value))
    return fail("Circles at a vertex must be holes");
  face.planar_area -= removed;
  if (!(face.planar_area > 0)) return fail("Planar face area is nonpositive");
  for (const auto& loop : face.source->loops)
    for (const auto& fin : loop.fins)
      uses_[fin.use.edge.value].push_back(
          {faces_.size(), fin.use.sense == TopologySense::kForward});
  return Result<bool>::Ok(true);
}
Result<bool> BodyWriter::PrepareCurvedPlanarFace(FaceData& face) {
  std::vector<std::size_t> circle_indices, polygon_indices, curved_indices;
  std::vector<std::vector<PlanarCurve>> curved_loops;
  std::vector<ConicBoundary> holes;
  std::vector<std::vector<Vector3>> polygons;
  for (std::size_t i = 0; i < face.source->loops.size(); ++i) {
    const auto& loop = face.source->loops[i];
    bool closed_spline = false;
    if (loop.fins.size() == 1) {
      const auto basis = Basis(loop.fins.front().curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      closed_spline =
          std::holds_alternative<NurbsCurveGeometry>(basis.value()->payload);
    }
    if (loop.fins.size() == 1 && !closed_spline) {
      const auto hole = ReadConicLoop(face.source->face, loop);
      if (!hole.ok()) return Result<bool>::Err(hole.error());
      holes.push_back(hole.value());
      circle_indices.push_back(i);
      continue;
    }
    if (loop.isolated_vertex || loop.fins.empty())
      return Result<bool>::Err(
          Error(face.source->face, ErrorCode::kUnsupportedFormat,
                "Curved face loops require fin boundaries"));
    std::set<uint32_t> vertices;
    std::vector<PlanarCurve> candidate;
    bool curved = false;
    for (const auto& fin : loop.fins) {
      if (fin.use.fin_curve.value)
        return Result<bool>::Err(
            Error(fin.use.fin, ErrorCode::kUnsupportedFormat,
                  "Tolerant fin curves need an explicit STEP pcurve mapping"));
      if (closed_spline)
        analytic_boundary_edges_.insert(fin.use.edge.value);
      else if (!fin.use.start_vertex.value || !fin.use.end_vertex.value ||
               !vertices.insert(fin.use.start_vertex.value).second)
        return Result<bool>::Err(Error(face.source->face,
                                       ErrorCode::kUnsupportedFormat,
                                       "Multi-edge planar loops require "
                                       "distinct non-null source vertices"));
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      candidate.push_back({&basis.value()->payload, fin.start, fin.end});
      curved = curved ||
               !std::holds_alternative<LineGeometry>(basis.value()->payload);
      uses_[fin.use.edge.value].push_back(
          {faces_.size(), fin.use.sense == TopologySense::kForward});
    }
    if (curved) {
      curved_indices.push_back(i);
      curved_loops.push_back(std::move(candidate));
    } else {
      std::vector<Vector3> polygon;
      for (const auto& fin : loop.fins) {
        const auto point = points_.find(fin.use.start_vertex.value);
        if (point == points_.end())
          return Result<bool>::Err(Error(fin.use.start_vertex,
                                         ErrorCode::kInvalidRecord,
                                         "Bound vertex point is unavailable"));
        polygon.push_back(point->second);
      }
      polygons.push_back(std::move(polygon));
      polygon_indices.push_back(i);
    }
  }
  const bool inward =
      !curved_loops.empty() &&
      std::all_of(curved_loops.begin(), curved_loops.end(),
                  [&face](const auto& loop) {
                    return IsConicHole(loop, *face.plane, face.natural_sense);
                  });
  bool spline = false;
  for (const auto& loop : curved_loops)
    for (const auto& curve : loop)
      spline =
          spline || std::holds_alternative<NurbsCurveGeometry>(*curve.geometry);
  // Reversed arcs alone do not make a hole: a concave outer loop can consist
  // of them as well. Convex holes need a polygon or circle around them.
  const bool basic_outer =
      HasBasicOuter(polygons, holes, *face.plane, face.natural_sense);
  if ((inward || spline) && basic_outer && face.source->loops.size() > 1) {
    const auto region = ValidateConvexCurvedHoles(
        curved_loops, polygons, holes, *face.plane, face.natural_sense,
        tolerance_, polygon_checks_remaining_);
    if (!region.ok()) {
      if (region.error().code == ErrorCode::kUnsupportedFormat) {
        // A rectangular envelope can escape an outer circle even when the
        // original curves are strictly contained. Certify the actual loops
        // with bounded Bezier hull subdivision before rejecting the face.
        const auto simple = PrepareSimplePlanarFace(face);
        if (simple.ok() || simple.error().code != ErrorCode::kUnsupportedFormat)
          return simple;
        auto error = Error(face.source->face, region.error().code,
                           region.error().message.c_str());
        error.message += "; actual loops: " + simple.error().message;
        return Result<bool>::Err(std::move(error));
      }
      return Result<bool>::Err(Error(face.source->face, region.error().code,
                                     region.error().message.c_str()));
    }
    face.outer_loop = region.value().circular_outer
                          ? circle_indices[region.value().outer_loop]
                          : polygon_indices[region.value().outer_loop];
    face.planar_area = region.value().area;
    face.planar_area_error = 0;
    face.reference_point =
        polygons.empty() ? holes.front().center : polygons.front().front();
    return Result<bool>::Ok(true);
  }
  if (curved_loops.size() != 1) return PrepareSimplePlanarFace(face);
  const auto outer_index = curved_indices.front();
  const auto& curves = curved_loops.front();
  if (!holes.empty() || !polygons.empty()) {
    const auto boundary = ValidateConvexPlanarHoles(
        curves, polygons, holes, *face.plane, face.natural_sense, tolerance_,
        polygon_checks_remaining_);
    if (!boundary.ok() &&
        boundary.error().code == ErrorCode::kUnsupportedFormat)
      return PrepareSimplePlanarFace(face);
    if (!boundary.ok() && basic_outer &&
        boundary.error().code == ErrorCode::kInvalidRecord) {
      // The curved loop can be a hole of any shape in another outer loop.
      const auto simple = PrepareSimplePlanarFace(face);
      if (simple.ok() || simple.error().code == ErrorCode::kResourceLimit)
        return simple;
    }
    if (!boundary.ok())
      return Result<bool>::Err(Error(face.source->face, boundary.error().code,
                                     boundary.error().message.c_str()));
    face.planar_area = boundary.value().area;
    face.planar_area_error = boundary.value().area_error;
    face.reference_point = boundary.value().reference_point;
    face.outer_loop = outer_index;
    return Result<bool>::Ok(true);
  }
  bool reverse_circle = false;
  for (const auto& curve : curves) {
    const auto* circle = std::get_if<CircleGeometry>(curve.geometry);
    if (!circle) continue;
    const auto& a = circle->normal;
    const auto& b = face.plane->normal;
    const auto alignment = a.x * b.x + a.y * b.y + a.z * b.z;
    reverse_circle = reverse_circle || (curve.end - curve.start) * alignment *
                                               (face.natural_sense ? 1 : -1) <
                                           0;
  }
  if (curves.size() == 4 && reverse_circle) {
    const auto boundary =
        ValidateAnnularSector(curves, *face.plane, face.natural_sense,
                              tolerance_, polygon_checks_remaining_);
    // Four edges with a reversed arc can have any other shape, too.
    if (!boundary.ok() &&
        (boundary.error().code == ErrorCode::kUnsupportedFormat ||
         boundary.error().message ==
             "Annular sector arc winding or spans disagree"))
      return PrepareSimplePlanarFace(face);
    if (!boundary.ok())
      return Result<bool>::Err(Error(face.source->face, boundary.error().code,
                                     boundary.error().message.c_str()));
    face.planar_area = boundary.value().area;
    face.planar_area_error = 0;
    face.reference_point = boundary.value().reference_point;
    face.outer_loop = outer_index;
    return Result<bool>::Ok(true);
  }
  auto boundary =
      ValidateConvexPlanarLoop(curves, *face.plane, face.natural_sense,
                               tolerance_, polygon_checks_remaining_);
  if (!boundary.ok() &&
      boundary.error().code == ErrorCode::kUnsupportedFormat && spline)
    return PrepareSimplePlanarFace(face);
  if (!boundary.ok() &&
      boundary.error().code == ErrorCode::kUnsupportedFormat) {
    // Keep the inexpensive minor-arc certificate for its analytic subset.
    // Other supported bases use the general control-hull certificate.
    for (std::size_t i = 0; i < curves.size(); ++i) {
      const auto& geometry = *curves[i].geometry;
      if (std::holds_alternative<LineGeometry>(geometry) ||
          std::holds_alternative<CircleGeometry>(geometry))
        continue;
      return PrepareSimplePlanarFace(face);
    }
    if (curves.size() >= 3)
      boundary =
          ValidateMinorArcPlanarLoop(curves, *face.plane, face.natural_sense,
                                     tolerance_, polygon_checks_remaining_);
  }
  if (!boundary.ok() && boundary.error().code == ErrorCode::kUnsupportedFormat)
    return PrepareSimplePlanarFace(face);
  if (!boundary.ok() && boundary.error().code == ErrorCode::kInvalidRecord) {
    // The chords of arcs can come too close to each other, unlike the arcs.
    const auto simple = PrepareSimplePlanarFace(face);
    if (simple.ok() || simple.error().code == ErrorCode::kResourceLimit)
      return simple;
  }
  if (!boundary.ok())
    return Result<bool>::Err(Error(face.source->face, boundary.error().code,
                                   boundary.error().message.c_str()));
  face.planar_area = boundary.value().area;
  face.planar_area_error = boundary.value().area_error;
  face.reference_point = boundary.value().reference_point;
  face.outer_loop = outer_index;
  return Result<bool>::Ok(true);
}
Result<bool> BodyWriter::PrepareAnalyticPatchFace(FaceData& face) {
  if (face.source->loops.size() != 1 ||
      face.source->loops.front().isolated_vertex)
    return Result<bool>::Err(
        Error(face.source->face, ErrorCode::kUnsupportedFormat,
              "Analytic patch needs one vertex-bounded loop"));
  std::vector<PlanarCurve> curves;
  for (const auto& fin : face.source->loops.front().fins) {
    if (fin.use.fin_curve.value || !fin.use.start_vertex.value ||
        !fin.use.end_vertex.value)
      return Result<bool>::Err(
          Error(fin.use.fin, ErrorCode::kUnsupportedFormat,
                "Analytic patch needs accurate vertex-bounded edges"));
    const auto basis = Basis(fin.curve);
    if (!basis.ok()) return Result<bool>::Err(basis.error());
    curves.push_back({&basis.value()->payload, fin.start, fin.end});
  }
  const GeometryPayload support = face.cone ? GeometryPayload{*face.cone}
                                  : face.cylinder
                                      ? GeometryPayload{*face.cylinder}
                                      : GeometryPayload{*face.torus};
  const auto patch = ValidateAnalyticPatch(
      curves, support, face.natural_sense, volume_origin_, tolerance_,
      polygon_checks_remaining_, std::max(refinement_, 1u));
  if (!patch.ok())
    return Result<bool>::Err(Error(face.source->face, patch.error().code,
                                   patch.error().message.c_str()));
  face.analytic_patch = patch.value();
  face.reference_point = volume_origin_;
  for (const auto& fin : face.source->loops.front().fins) {
    uses_[fin.use.edge.value].push_back(
        {faces_.size(), fin.use.sense == TopologySense::kForward});
    analytic_boundary_edges_.insert(fin.use.edge.value);
  }
  return Result<bool>::Ok(true);
}
Result<bool> BodyWriter::PrepareCylinderBandFace(FaceData& face) {
  std::vector<std::vector<PlanarCurve>> loops;
  for (const auto& source : face.source->loops) {
    if (source.isolated_vertex)
      return Result<bool>::Err(
          Error(face.source->face, ErrorCode::kUnsupportedFormat,
                "Cylinder band profiles require fin loops"));
    std::set<uint32_t> vertices;
    std::vector<PlanarCurve> curves;
    for (const auto& fin : source.fins) {
      if (fin.use.fin_curve.value)
        return Result<bool>::Err(
            Error(fin.use.fin, ErrorCode::kUnsupportedFormat,
                  "Tolerant fin curves need an explicit STEP pcurve mapping"));
      if (source.fins.size() > 1 &&
          (!fin.use.start_vertex.value || !fin.use.end_vertex.value ||
           !vertices.insert(fin.use.start_vertex.value).second))
        return Result<bool>::Err(Error(
            face.source->face, ErrorCode::kUnsupportedFormat,
            "Multi-edge cylinder profiles require distinct non-null vertices"));
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      curves.push_back({&basis.value()->payload, fin.start, fin.end});
      uses_[fin.use.edge.value].push_back(
          {faces_.size(), fin.use.sense == TopologySense::kForward});
    }
    loops.push_back(std::move(curves));
  }
  const auto band =
      ValidateCylinderBand(loops, *face.cylinder, face.natural_sense,
                           tolerance_, polygon_checks_remaining_);
  if (!band.ok())
    return Result<bool>::Err(Error(face.source->face, band.error().code,
                                   band.error().message.c_str()));
  face.cylinder_band = band.value();
  face.reference_point = band.value().reference_point;
  face.outer_loop = std::nullopt;
  return Result<bool>::Ok(true);
}
Result<bool> BodyWriter::PrepareRuledPatchFace(FaceData& face) {
  if (face.source->loops.size() != 1 ||
      face.source->loops.front().isolated_vertex)
    return Result<bool>::Err(
        Error(face.source->face, ErrorCode::kUnsupportedFormat,
              "Ruled patches require one non-isolated loop"));
  std::set<uint32_t> vertices;
  std::vector<PlanarCurve> curves;
  for (const auto& fin : face.source->loops.front().fins) {
    if (fin.use.fin_curve.value)
      return Result<bool>::Err(
          Error(fin.use.fin, ErrorCode::kUnsupportedFormat,
                "Tolerant fin curves need an explicit STEP pcurve mapping"));
    if (!fin.use.start_vertex.value || !fin.use.end_vertex.value ||
        !vertices.insert(fin.use.start_vertex.value).second)
      return Result<bool>::Err(
          Error(face.source->face, ErrorCode::kUnsupportedFormat,
                "Ruled patch corners require distinct non-null vertices"));
    const auto basis = Basis(fin.curve);
    if (!basis.ok()) return Result<bool>::Err(basis.error());
    curves.push_back({&basis.value()->payload, fin.start, fin.end});
    uses_[fin.use.edge.value].push_back(
        {faces_.size(), fin.use.sense == TopologySense::kForward});
  }
  if (face.cone) {
    const auto patch = ValidateConePatch(curves, *face.cone, face.natural_sense,
                                         tolerance_, polygon_checks_remaining_);
    if (!patch.ok())
      return Result<bool>::Err(Error(face.source->face, patch.error().code,
                                     patch.error().message.c_str()));
    face.cone_patch = patch.value();
    face.reference_point = patch.value().reference_point;
  } else {
    const auto patch =
        ValidateCylinderPatch(curves, *face.cylinder, face.natural_sense,
                              tolerance_, polygon_checks_remaining_);
    if (!patch.ok())
      return Result<bool>::Err(Error(face.source->face, patch.error().code,
                                     patch.error().message.c_str()));
    face.cylinder_patch = patch.value();
    face.reference_point = patch.value().reference_point;
  }
  face.outer_loop = 0;
  return Result<bool>::Ok(true);
}
Result<Vector3> BodyWriter::IsolatedPoint(const FaceTrimLoop& loop) const {
  const auto isolated = isolated_loops_.find(loop.loop.value);
  if (isolated == isolated_loops_.end())
    return Result<Vector3>::Err(Error(loop.loop, ErrorCode::kInvalidRecord,
                                      "Isolated vertex is unavailable"));
  const auto point = points_.find(isolated->second.value);
  if (point == points_.end())
    return Result<Vector3>::Err(Error(isolated->second,
                                      ErrorCode::kInvalidRecord,
                                      "Isolated point is unavailable"));
  return Result<Vector3>::Ok(point->second);
}
Result<bool> BodyWriter::AddSingularVertex(const FaceTrimLoop& loop) {
  const auto vertex = isolated_loops_.at(loop.loop.value);
  if (!singular_vertices_.insert(vertex.value).second)
    return Result<bool>::Err(
        Error(vertex, ErrorCode::kUnsupportedFormat,
              "Isolated vertex is shared by multiple faces"));
  return Result<bool>::Ok(true);
}
Result<bool> BodyWriter::PrepareConeApexFace(FaceData& face) {
  if (face.source->loops.size() != 2)
    return Result<bool>::Err(
        Error(face.source->face, ErrorCode::kUnsupportedFormat,
              "Cone apex face requires one point and one circle loop"));
  const std::size_t apex_index = face.source->loops[0].isolated_vertex ? 0 : 1;
  const auto& apex = face.source->loops[apex_index];
  if (!apex.isolated_vertex || !apex.fins.empty())
    return Result<bool>::Err(
        Error(face.source->face, ErrorCode::kUnsupportedFormat,
              "Cone apex face requires one isolated vertex loop"));
  const auto point = IsolatedPoint(apex);
  if (!point.ok()) return Result<bool>::Err(point.error());
  const auto circle =
      ReadConicLoop(face.source->face, face.source->loops[1 - apex_index]);
  if (!circle.ok()) return Result<bool>::Err(circle.error());
  const auto band = ValidateConeApex(circle.value(), point.value(), *face.cone,
                                     face.natural_sense, tolerance_,
                                     polygon_checks_remaining_);
  if (!band.ok())
    return Result<bool>::Err(Error(face.source->face, band.error().code,
                                   band.error().message.c_str()));
  const auto singular = AddSingularVertex(apex);
  if (!singular.ok()) return singular;
  face.outer_loop = 1 - apex_index;
  face.cone_band = band.value();
  face.reference_point = band.value().lower_center;
  return Result<bool>::Ok(true);
}
Result<bool> BodyWriter::PrepareSplineSweepFace(FaceData& face) {
  if (face.source->loops.size() != 1 ||
      face.source->loops.front().isolated_vertex)
    return Result<bool>::Err(
        Error(face.source->face, ErrorCode::kUnsupportedFormat,
              "Spline sweep patches require one non-isolated loop"));
  std::vector<PlanarCurve> curves;
  for (const auto& fin : face.source->loops.front().fins) {
    if (fin.use.fin_curve.value)
      return Result<bool>::Err(Error(
          fin.use.fin, ErrorCode::kUnsupportedFormat,
          "Spline sweep tolerant fins require an explicit pcurve mapping"));
    const auto basis = Basis(fin.curve);
    if (!basis.ok()) return Result<bool>::Err(basis.error());
    curves.push_back({&basis.value()->payload, fin.start, fin.end});
  }
  auto patch = RecognizeSplineSweepPatch(model_, face.source->surface, curves,
                                         face.natural_sense, tolerance_,
                                         polygon_checks_remaining_);
  if (!patch.ok())
    return Result<bool>::Err(Error(face.source->face, patch.error().code,
                                   patch.error().message.c_str()));
  face.spline_sweep = std::move(patch).value();
  std::vector<std::pair<uint32_t, NurbsCurveGeometry>> strips;
  if (face.spline_sweep->profile.controls.rational &&
      !face.spline_sweep->height_controls.empty()) {
    for (const auto& fin : face.source->loops.front().fins) {
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      const auto* spline =
          std::get_if<NurbsCurveGeometry>(&basis.value()->payload);
      if (!spline) continue;
      const auto pc = BuildRationalStripPcurve(
          *face.spline_sweep, *spline, tolerance_, polygon_checks_remaining_);
      if (!pc.ok()) return Result<bool>::Err(pc.error());
      strips.emplace_back(fin.use.edge.value, pc.value());
    }
  }
  const auto point = EvaluateSurface(
      model_, face.source->surface,
      face.spline_sweep->profile.axis.knots.front(), face.spline_sweep->lower);
  if (!point.ok()) return Result<bool>::Err(point.error());
  face.reference_point = point.value().position;
  for (const auto& fin : face.source->loops.front().fins)
    uses_[fin.use.edge.value].push_back(
        {faces_.size(), fin.use.sense == TopologySense::kForward});
  for (auto& [edge, curve] : strips)
    strip_pcurves_[edge].push_back({faces_.size(), std::move(curve)});
  return Result<bool>::Ok(true);
}
// Special cases of cylinder, cone, torus, sphere and round planar faces.
Result<bool> BodyWriter::PrepareRotationalFace(FaceData& face) {
  const auto& source = *face.source;
  const auto* cylinder = face.cylinder;
  const auto* cone = face.cone;
  const bool all_conic =
      std::all_of(source.loops.begin(), source.loops.end(),
                  [](const auto& loop) { return loop.fins.size() == 1; });
  bool general_analytic = false;
  if ((cylinder || cone || face.torus) && source.loops.size() == 1 &&
      !all_conic)
    for (const auto& fin : source.loops.front().fins) {
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      general_analytic =
          general_analytic ||
          std::holds_alternative<EllipseGeometry>(basis.value()->payload) ||
          std::holds_alternative<NurbsCurveGeometry>(basis.value()->payload);
    }
  if (general_analytic) {
    return PrepareAnalyticPatchFace(face);
  }
  bool profiled_cylinder = cylinder && source.loops.size() == 2 && !all_conic;
  if (cylinder && source.loops.size() == 2 && all_conic)
    for (const auto& loop : source.loops) {
      const auto basis = Basis(loop.fins.front().curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      profiled_cylinder =
          profiled_cylinder ||
          !std::holds_alternative<CircleGeometry>(basis.value()->payload);
    }
  if (profiled_cylinder) {
    return PrepareCylinderBandFace(face);
  }
  if ((cylinder || cone) && !all_conic) {
    return PrepareRuledPatchFace(face);
  }
  return PrepareConicFace(face);
}
// A few different axes of a sphere, each with a perpendicular direction. The
// first ones pass the middle of a loop, so that one pole is in a hole. The
// poles of the others are farthest from the boundary; the distances are only
// sampled.
Result<std::vector<std::pair<Vector3, Vector3>>> PolesAwayFrom(
    const std::vector<std::vector<PlanarCurve>>& loops, Vector3 center) {
  using Return = Result<std::vector<std::pair<Vector3, Vector3>>>;
  constexpr unsigned kSamples = 16, kDirections = 200;
  constexpr std::size_t kMaxAxes = 8;
  constexpr double kSameAxis = .85;  // cosine
  const auto dot = [](Vector3 a, Vector3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
  };
  std::vector<Vector3> boundary, middles;
  for (const auto& loop : loops) {
    const auto begin = boundary.size();
    for (const auto& curve : loop)
      for (unsigned i = 0; i < kSamples; ++i) {
        const auto point = EvaluateCurve(
            *curve.geometry, std::lerp(curve.start, curve.end,
                                       static_cast<double>(i) / kSamples));
        if (!point.ok()) return Return::Err(point.error());
        const auto d = Difference(point.value().position, center);
        const double length = std::hypot(d.x, d.y, d.z);
        if (length > 0)
          boundary.push_back({d.x / length, d.y / length, d.z / length});
      }
    Vector3 sum;
    for (std::size_t i = begin; i < boundary.size(); ++i)
      sum = {sum.x + boundary[i].x, sum.y + boundary[i].y,
             sum.z + boundary[i].z};
    if (std::hypot(sum.x, sum.y, sum.z) > 0) middles.push_back(sum);
  }
  // Evenly spread over a half sphere. The first value is the greatest cosine to
  // a point of the boundary.
  std::vector<std::pair<double, Vector3>> axes;
  for (unsigned i = 0; i < kDirections; ++i) {
    const double z = (i + .5) / kDirections, r = std::sqrt(1 - z * z),
                 angle = i * std::numbers::pi * (3 - std::sqrt(5.));
    const Vector3 axis{r * std::cos(angle), r * std::sin(angle), z};
    double nearest = 0;
    for (const auto& p : boundary)
      nearest = std::max(nearest, std::abs(dot(axis, p)));
    axes.emplace_back(nearest, axis);
  }
  std::stable_sort(axes.begin(), axes.end(), [](const auto& a, const auto& b) {
    return a.first < b.first;
  });
  for (const auto& [nearest, axis] : axes) middles.push_back(axis);
  std::vector<std::pair<Vector3, Vector3>> out;
  for (const auto& raw : middles) {
    if (out.size() == kMaxAxes) break;
    const double length = std::hypot(raw.x, raw.y, raw.z);
    const Vector3 n{raw.x / length, raw.y / length, raw.z / length};
    if (std::any_of(out.begin(), out.end(), [&](const auto& other) {
          return std::abs(dot(n, other.first)) > kSameAxis;
        }))
      continue;
    // n x (1, 0, 0) or n x (0, 1, 0)
    Vector3 x =
        std::abs(n.x) < .6 ? Vector3{0, n.z, -n.y} : Vector3{-n.z, 0, n.x};
    const double scale = std::hypot(x.x, x.y, x.z);
    out.emplace_back(n, Vector3{x.x / scale, x.y / scale, x.z / scale});
  }
  return Return::Ok(std::move(out));
}
// Notches in a face can reach its boundary in one vertex. Files store both as
// one loop through this vertex twice, STEP needs two.
Result<SplitLoops> BodyWriter::SplitPinchedLoops(const FaceTrimming& source,
                                                 bool closed_edges) const {
  using Return = Result<SplitLoops>;
  FaceTrimming split{source.face, source.surface, source.face_sense, {}};
  std::vector<std::pair<std::size_t, std::size_t>> touching;
  for (const auto& loop : source.loops) {
    if (loop.fins.size() < 2) {
      split.loops.push_back(loop);
      continue;
    }
    const auto first = split.loops.size();
    std::vector<BoundFinGeometry> open;
    for (const auto& fin : loop.fins) {
      open.push_back(fin);
      if (!fin.use.end_vertex.value)
        return Return::Err(Error(fin.use.fin, ErrorCode::kUnsupportedFormat,
                                 "Pinched loops require vertices"));
      if (fin.use.start_vertex == fin.use.end_vertex) {
        if (!closed_edges) continue;
        // The rest of the loop begins and ends at this vertex.
        const auto at = static_cast<std::size_t>(&fin - loop.fins.data());
        FaceTrimLoop rest{loop.loop, {}, {}};
        for (std::size_t i = 1; i < loop.fins.size(); ++i)
          rest.fins.push_back(loop.fins[(at + i) % loop.fins.size()]);
        // It can already be there if it closes before this edge.
        split.loops.resize(first);
        split.loops.push_back({loop.loop, {fin}, {}});
        split.loops.push_back(std::move(rest));
        open.clear();
        break;
      }
      const auto from =
          std::find_if(open.begin(), open.end(), [&](const auto& other) {
            return other.use.start_vertex == fin.use.end_vertex;
          });
      if (from == open.end()) continue;
      split.loops.push_back({loop.loop, {from, open.end()}, {}});
      open.erase(from, open.end());
    }
    if (!open.empty())
      return Return::Err(Error(source.face, ErrorCode::kUnsupportedFormat,
                               "Pinched loop does not close"));
    for (std::size_t i = first; i < split.loops.size(); ++i)
      for (std::size_t j = i + 1; j < split.loops.size(); ++j) {
        const auto& other = split.loops[j].fins;
        if (std::any_of(split.loops[i].fins.begin(), split.loops[i].fins.end(),
                        [&](const auto& a) {
                          return std::any_of(
                              other.begin(), other.end(), [&](const auto& c) {
                                return a.use.start_vertex == c.use.start_vertex;
                              });
                        }))
          touching.emplace_back(i, j);
      }
  }
  if (touching.empty())
    return Return::Err(Error(source.face, ErrorCode::kUnsupportedFormat,
                             "Loops visit no vertex twice"));
  return Return::Ok({std::move(split), std::move(touching)});
}
Result<bool> BodyWriter::PreparePinchedRegionFace(FaceData& face) {
  const auto source = Untrimmed(face);
  auto result = Result<bool>::Ok(false);
  for (const bool closed_edges : {false, true}) {
    auto split = SplitPinchedLoops(*source.source, closed_edges);
    if (!split.ok()) {
      if (!closed_edges) result = Result<bool>::Err(split.error());
      continue;
    }
    DropUses();
    auto parts = source;
    parts.unsplit = parts.source;
    parts.source = &split_faces_.emplace_back(std::move(split.value().face));
    result = PrepareAnalyticRegionFace(parts, split.value().touching);
    face = std::move(parts);
    if (result.ok() || result.error().code == ErrorCode::kResourceLimit) break;
  }
  return result;
}
// A plane face with a loop that visits a vertex twice. Its parts only have the
// vertex in common if they meet there within its tolerance. The curves
// themselves must not touch.
Result<bool> BodyWriter::PreparePinchedPlanarFace(FaceData& face) {
  auto split = SplitPinchedLoops(*face.source);
  if (!split.ok()) return Result<bool>::Err(split.error());
  face.unsplit = face.source;
  face.source = &split_faces_.emplace_back(std::move(split.value().face));
  const auto prepared = PrepareSimplePlanarFace(face);
  if (!prepared.ok()) return prepared;
  for (const auto& loop : face.source->loops)
    for (const auto& fin : loop.fins)
      uses_[fin.use.edge.value].push_back(
          {faces_.size(), fin.use.sense == TopologySense::kForward});
  return prepared;
}
double AxialLevel(const ConeGeometry& cone, Vector3 p) {
  const auto d = Difference(p, cone.origin);
  return d.x * cone.axis.x + d.y * cone.axis.y + d.z * cone.axis.z;
}
// The same cone with its origin at another level.
void MoveOrigin(ConeGeometry& cone, double level) {
  const auto& n = cone.axis;
  cone.origin = {cone.origin.x + level * n.x, cone.origin.y + level * n.y,
                 cone.origin.z + level * n.z};
  cone.radius += level * cone.sin_half_angle / cone.cos_half_angle;
}
// If edges meet at the apex of the cone or its origin is the apex, moves the
// origin to the end of an edge that is farthest from it. The certificate needs
// an origin with a radius.
Result<bool> MoveFromApex(std::span<const std::vector<PlanarCurve>> loops,
                          double tolerance, ConeGeometry& cone) {
  const double apex = -cone.radius * cone.cos_half_angle / cone.sin_half_angle;
  bool corner = false;
  double farthest = apex;
  for (const auto& loop : loops)
    for (const auto& curve : loop) {
      const auto point = EvaluateCurve(*curve.geometry, curve.start);
      if (!point.ok()) return Result<bool>::Err(point.error());
      const auto p = point.value().position;
      const double level = AxialLevel(cone, p);
      const auto d = Difference(p, cone.origin);
      corner = corner ||
               std::hypot(d.x - apex * cone.axis.x, d.y - apex * cone.axis.y,
                          d.z - apex * cone.axis.z) <= tolerance;
      if (std::abs(level - apex) > std::abs(farthest - apex)) farthest = level;
    }
  if (corner || cone.radius <= tolerance) MoveOrigin(cone, farthest);
  return Result<bool>::Ok(corner);
}
Result<bool> BodyWriter::PrepareAnalyticRegionFace(
    FaceData& face,
    std::span<const std::pair<std::size_t, std::size_t>> touching) {
  std::vector<std::vector<PlanarCurve>> loops;
  std::vector<std::size_t> loop_indices;
  std::vector<const FaceTrimLoop*> points;
  // For a torus, the sign tells which of its two poles.
  int apex = 0;
  for (const auto& loop : face.source->loops) {
    if (loop.isolated_vertex && loop.fins.empty() &&
        (face.sphere || face.cylinder ||
         ((face.cone || face.torus) && !apex))) {
      // The apex of a cone, the pole of a torus whose tube crosses the axis, or
      // a point of a sphere, usually its pole, or of a cylinder. The latter two
      // have no influence on the face.
      const auto point = IsolatedPoint(loop);
      if (!point.ok()) return Result<bool>::Err(point.error());
      const auto& p = point.value();
      double distance = 0;
      if (face.sphere) {
        const auto d = Difference(p, face.sphere->center);
        distance = std::abs(std::hypot(d.x, d.y, d.z) - face.sphere->radius);
      } else if (face.cylinder) {
        const auto d = Difference(p, face.cylinder->origin);
        const auto& n = face.cylinder->axis;
        const double along = d.x * n.x + d.y * n.y + d.z * n.z;
        distance = std::abs(std::hypot(d.x - along * n.x, d.y - along * n.y,
                                       d.z - along * n.z) -
                            face.cylinder->radius);
      } else if (face.torus) {
        const auto& torus = *face.torus;
        const auto d = Difference(p, torus.center);
        const auto& n = torus.axis;
        const double side = d.x * n.x + d.y * n.y + d.z * n.z;
        apex = side < 0 ? -1 : 1;
        // Not a number, and thus rejected, if the tube stays off the axis.
        const double level =
            apex * std::sqrt((torus.minor_radius - torus.major_radius) *
                             (torus.minor_radius + torus.major_radius));
        distance = face.ring ? std::numeric_limits<double>::infinity()
                             : std::hypot(d.x - level * n.x, d.y - level * n.y,
                                          d.z - level * n.z);
      } else {
        const auto& cone = *face.cone;
        const double level =
            -cone.radius * cone.cos_half_angle / cone.sin_half_angle;
        const auto d = Difference(p, cone.origin);
        distance =
            std::hypot(d.x - level * cone.axis.x, d.y - level * cone.axis.y,
                       d.z - level * cone.axis.z);
        apex = 1;
      }
      if (!(distance <= tolerance_))
        return Result<bool>::Err(
            Error(face.source->face, ErrorCode::kUnsupportedFormat,
                  "Isolated vertex is not on the surface, at an apex or a "
                  "pole"));
      points.push_back(&loop);
      continue;
    }
    if (loop.isolated_vertex || loop.fins.empty())
      return Result<bool>::Err(Error(face.source->face,
                                     ErrorCode::kUnsupportedFormat,
                                     "Analytic region needs edge loops"));
    loop_indices.push_back(
        static_cast<std::size_t>(&loop - face.source->loops.data()));
    std::vector<PlanarCurve> curves;
    for (const auto& fin : loop.fins) {
      if (fin.use.fin_curve.value ||
          (loop.fins.size() > 1 &&
           (!fin.use.start_vertex.value || !fin.use.end_vertex.value)))
        return Result<bool>::Err(
            Error(fin.use.fin, ErrorCode::kUnsupportedFormat,
                  "Analytic region needs accurate edges with vertices"));
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      const auto* circle = std::get_if<CircleGeometry>(&basis.value()->payload);
      if (circle && loop.fins.size() == 1 && !(circle->radius > tolerance_))
        return Result<bool>::Err(
            Error(fin.use.fin, ErrorCode::kUnsupportedFormat,
                  "Analytic region has a circle within the tolerance"));
      curves.push_back({&basis.value()->payload, fin.start, fin.end});
    }
    loops.push_back(std::move(curves));
  }
  std::optional<ConeGeometry> cone;
  if (face.cone) cone = *face.cone;
  if (cone && !apex) {
    const auto corner = MoveFromApex(loops, tolerance_, *cone);
    if (!corner.ok()) return Result<bool>::Err(corner.error());
  }
  if (cone && apex && !loops.empty()) {
    // The origin can be the apex. The certificate needs one with a radius, so
    // it takes that of the first boundary point.
    const auto& curve = loops.front().front();
    const auto point = EvaluateCurve(*curve.geometry, curve.start);
    if (!point.ok()) return Result<bool>::Err(point.error());
    MoveOrigin(*cone, AxialLevel(*cone, point.value().position));
  }
  const GeometryPayload support = cone ? GeometryPayload{*cone}
                                  : face.cylinder
                                      ? GeometryPayload{*face.cylinder}
                                  : face.sphere ? GeometryPayload{*face.sphere}
                                                : GeometryPayload{*face.torus};
  auto region = ValidateAnalyticRegion(
      loops, support, face.natural_sense, volume_origin_, tolerance_,
      polygon_checks_remaining_, face.ring ? &*face.ring : nullptr, apex,
      std::max(refinement_, 1u), touching);
  if (!region.ok() && face.sphere &&
      region.error().code != ErrorCode::kResourceLimit) {
    // Errors in the other frames would hide the one in the source frame.
    const auto source_error = region.error();
    // The certificate may use any frame of the sphere. Turn its poles away
    // from the boundary; the exported surface keeps the source frame.
    Vector3 sum;
    for (const auto& loop : loops)
      for (const auto& curve : loop)
        for (const double t :
             {curve.start, std::midpoint(curve.start, curve.end)}) {
          const auto point = EvaluateCurve(*curve.geometry, t);
          if (!point.ok()) return Result<bool>::Err(point.error());
          const auto d = Difference(point.value().position, face.sphere->center);
          sum = {sum.x + d.x, sum.y + d.y, sum.z + d.z};
        }
    const double length = std::hypot(sum.x, sum.y, sum.z);
    if (std::isfinite(length) && length > tolerance_) {
      const Vector3 m{sum.x / length, sum.y / length, sum.z / length};
      const Vector3 other = std::abs(m.x) < .6   ? Vector3{1, 0, 0}
                            : std::abs(m.y) < .6 ? Vector3{0, 1, 0}
                                                 : Vector3{0, 0, 1};
      const auto cross = [](Vector3 a, Vector3 b) {
        return Vector3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
                       a.x * b.y - a.y * b.x};
      };
      auto axis = cross(m, other);
      const double scale = std::hypot(axis.x, axis.y, axis.z);
      axis = {axis.x / scale, axis.y / scale, axis.z / scale};
      for (const auto& pole : {axis, cross(m, axis)}) {
        auto turned = *face.sphere;
        turned.axis = pole;
        turned.x_axis = m;
        region = ValidateAnalyticRegion(
            loops, GeometryPayload{turned}, face.natural_sense, volume_origin_,
            tolerance_, polygon_checks_remaining_, nullptr, false,
            std::max(refinement_, 1u));
        if (region.ok()) {
          // Readers only find the right side of a cap in its own frame.
          if (!region.value().outer_loop) face.sphere = turned;
          break;
        }
      }
    }
    if (!region.ok() && region.error().code != ErrorCode::kResourceLimit) {
      const auto poles = PolesAwayFrom(loops, face.sphere->center);
      if (!poles.ok()) return Result<bool>::Err(poles.error());
      for (const auto& [pole, x] : poles.value()) {
        auto turned = *face.sphere;
        turned.axis = pole;
        turned.x_axis = x;
        region = ValidateAnalyticRegion(
            loops, GeometryPayload{turned}, face.natural_sense, volume_origin_,
            tolerance_, polygon_checks_remaining_, nullptr, false,
            std::max(refinement_, 1u));
        if (region.ok()) {
          if (!region.value().outer_loop) face.sphere = turned;
          break;
        }
        if (region.error().code == ErrorCode::kResourceLimit) break;
      }
    }
    if (!region.ok() && region.error().code != ErrorCode::kResourceLimit)
      region = Result<AnalyticRegion>::Err(source_error);
  }
  if (!region.ok())
    return Result<bool>::Err(Error(face.source->face, region.error().code,
                                   region.error().message.c_str()));
  for (const auto* loop : points) {
    const auto singular = AddSingularVertex(*loop);
    if (!singular.ok()) return singular;
  }
  face.analytic_patch = region.value().patch;
  face.outer_loop = std::nullopt;
  if (region.value().outer_loop)
    face.outer_loop = loop_indices[*region.value().outer_loop];
  else if (apex && loop_indices.size() == 1)
    face.outer_loop = loop_indices.front();
  face.reference_point = volume_origin_;
  for (const auto& loop : face.source->loops)
    for (const auto& fin : loop.fins) {
      uses_[fin.use.edge.value].push_back(
          {faces_.size(), fin.use.sense == TopologySense::kForward});
      analytic_boundary_edges_.insert(fin.use.edge.value);
    }
  return Result<bool>::Ok(true);
}
Result<bool> BodyWriter::PrepareNurbsPatchFace(
    FaceData& face, const NurbsSurfaceGeometry& surface) {
  std::vector<std::vector<PlanarCurve>> loops;
  for (const auto& loop : face.source->loops) {
    if (loop.isolated_vertex)
      return Result<bool>::Err(
          Error(face.source->face, ErrorCode::kUnsupportedFormat,
                "Spline surface faces require non-isolated loops"));
    auto& curves = loops.emplace_back();
    for (const auto& fin : loop.fins) {
      // Only a ring that closes itself has no vertices.
      if (fin.use.fin_curve.value ||
          (loop.fins.size() > 1 &&
           (!fin.use.start_vertex.value || !fin.use.end_vertex.value)))
        return Result<bool>::Err(
            Error(fin.use.fin, ErrorCode::kUnsupportedFormat,
                  "Spline surface faces need accurate edges with vertices"));
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      curves.push_back({&basis.value()->payload, fin.start, fin.end});
    }
  }
  auto patch = Result<NurbsPatch>::Err(
      {ErrorCode::kUnsupportedFormat, 0, "Spline patches have one loop"});
  if (loops.size() == 1)
    patch = ValidateNurbsPatch(loops.front(), surface, face.natural_sense,
                               volume_origin_, tolerance_,
                               polygon_checks_remaining_);
  if (patch.ok()) {
    face.nurbs_patch = std::move(patch).value();
  } else {
    auto error = patch.error();
    if (error.code != ErrorCode::kResourceLimit) {
      // Other edges than parameter lines need the general proof.
      auto region = ValidateNurbsRegion(
          loops, surface, face.natural_sense, volume_origin_, tolerance_,
          polygon_checks_remaining_, refinement_, proven_);
      if (!region.ok() && loops.size() >= 2 &&
          region.error().code != ErrorCode::kResourceLimit) {
        auto band = ValidateNurbsBand(
            loops, surface, face.natural_sense, volume_origin_, tolerance_,
            polygon_checks_remaining_, refinement_, proven_);
        if (!band.ok()) error.message += "; band: " + band.error().message;
        if (band.ok()) region = std::move(band);
      }
      if (!region.ok() && region.error().code != ErrorCode::kResourceLimit) {
        const auto moved = MoveNurbsSeam(loops, surface, tolerance_,
                                         polygon_checks_remaining_);
        if (moved.ok()) {
          if (loops.size() == 1)
            patch = ValidateNurbsPatch(loops.front(), moved.value(),
                                       face.natural_sense, volume_origin_,
                                       tolerance_, polygon_checks_remaining_);
          region = patch.ok()
                       ? Result<NurbsRegion>::Ok({patch.value(), std::nullopt})
                       : ValidateNurbsRegion(
                             loops, moved.value(), face.natural_sense,
                             volume_origin_, tolerance_,
                             polygon_checks_remaining_, refinement_, proven_);
        }
      }
      if (region.ok()) {
        face.outer_loop = region.value().outer_loop;
        face.nurbs_patch = std::move(region).value().patch;
      } else {
        error.code = region.error().code;
        error.message += "; general region: " + region.error().message;
      }
    }
    if (!face.nurbs_patch)
      return Result<bool>::Err(
          Error(face.source->face, error.code, error.message.c_str()));
  }
  face.reference_point = volume_origin_;
  for (const auto& loop : face.source->loops)
    for (const auto& fin : loop.fins) {
      uses_[fin.use.edge.value].push_back(
          {faces_.size(), fin.use.sense == TopologySense::kForward});
      analytic_boundary_edges_.insert(fin.use.edge.value);
    }
  return Result<bool>::Ok(true);
}
// As above, with a continuation of the surface if the face needs one.
Result<bool> BodyWriter::PrepareExtendedNurbsFace(
    FaceData& face, const NurbsSurfaceGeometry& surface) {
  auto prepared = PrepareNurbsPatchFace(face, surface);
  if (prepared.ok() || prepared.error().code == ErrorCode::kResourceLimit)
    return prepared;
  const auto loops = BoundaryCurves(face);
  if (!loops.ok()) return Result<bool>::Err(loops.error());
  const auto extended = ExtendNurbsSurface(loops.value(), surface, tolerance_,
                                           polygon_checks_remaining_);
  // The first error tells more than the missing continuation.
  if (!extended.ok()) return prepared;
  return PrepareNurbsPatchFace(face, extended.value());
}
Result<bool> BodyWriter::PrepareBlendFace(FaceData& face) {
  std::vector<PlanarCurve> curves;
  for (const auto& loop : face.source->loops)
    for (const auto& fin : loop.fins) {
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      curves.push_back({&basis.value()->payload, fin.start, fin.end});
    }
  const auto blend = FitBlendFace(model_, face.source->surface, curves,
                                  tolerance_, polygon_checks_remaining_);
  if (!blend.ok())
    return Result<bool>::Err(Error(face.source->face, blend.error().code,
                                   blend.error().message.c_str()));
  // Tolerant edges can run a little beyond the line where the blend touches its
  // support. The straight continuation is tangential to both there.
  return PrepareExtendedNurbsFace(face, blend.value());
}
Result<bool> BodyWriter::PrepareOffsetFace(FaceData& face) {
  std::vector<PlanarCurve> curves;
  for (const auto& loop : face.source->loops)
    for (const auto& fin : loop.fins) {
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Result<bool>::Err(basis.error());
      curves.push_back({&basis.value()->payload, fin.start, fin.end});
    }
  const auto offset = FitOffsetFace(model_, face.source->surface, curves,
                                    tolerance_, polygon_checks_remaining_);
  if (!offset.ok())
    return Result<bool>::Err(Error(face.source->face, offset.error().code,
                                   offset.error().message.c_str()));
  return PrepareNurbsPatchFace(face, offset.value());
}
Result<std::vector<std::vector<PlanarCurve>>> BodyWriter::BoundaryCurves(
    const FaceData& face) const {
  using Return = Result<std::vector<std::vector<PlanarCurve>>>;
  std::vector<std::vector<PlanarCurve>> loops;
  for (const auto& loop : face.source->loops) {
    auto& curves = loops.emplace_back();
    for (const auto& fin : loop.fins) {
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Return::Err(basis.error());
      curves.push_back({&basis.value()->payload, fin.start, fin.end});
    }
  }
  return Return::Ok(std::move(loops));
}
Result<bool> BodyWriter::PrepareSweepAsNurbsFace(
    FaceData& face, const SweptSurfaceGeometry& sweep) {
  face.spline_sweep.reset();
  const auto loops = BoundaryCurves(face);
  if (!loops.ok()) return Result<bool>::Err(loops.error());
  const auto section = Basis(sweep.section);
  if (!section.ok()) return Result<bool>::Err(section.error());
  const auto surface =
      SweepAsNurbs(sweep, section.value()->payload, loops.value(), tolerance_);
  if (!surface.ok())
    return Result<bool>::Err(Error(face.source->face, surface.error().code,
                                   surface.error().message.c_str()));
  return PrepareNurbsPatchFace(face, surface.value());
}
Result<bool> BodyWriter::PrepareSpunAsNurbsFace(
    FaceData& face, const SpunSurfaceGeometry& spun) {
  const auto loops = BoundaryCurves(face);
  if (!loops.ok()) return Result<bool>::Err(loops.error());
  const auto profile = Geometry(spun.profile);
  if (!profile.ok()) return Result<bool>::Err(profile.error());
  const auto surface =
      SpunAsNurbs(spun, profile.value()->payload, loops.value(), tolerance_);
  if (!surface.ok())
    return Result<bool>::Err(Error(face.source->face, surface.error().code,
                                   surface.error().message.c_str()));
  return PrepareNurbsPatchFace(face, surface.value());
}
double BodyWriter::EndTolerance(NodeId vertex) const {
  return openparasolid::VertexTolerance(
      model_, vertex, options_.tolerance,
      options_.use_source_edge_tolerances ? options_.max_edge_tolerance : 0);
}
Result<double> BodyWriter::FaceTolerance(const FaceTrimming& face) const {
  using Return = Result<double>;
  double widest = 0;
  bool misses = false;
  for (const auto& loop : face.loops) {
    std::optional<Vector3> first, previous;
    const auto distance = [](Vector3 a, Vector3 b) {
      return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
    };
    for (const auto& fin : loop.fins) {
      const bool inaccurate =
          EndTolerance(fin.use.start_vertex) > options_.tolerance ||
          EndTolerance(fin.use.end_vertex) > options_.tolerance;
      if (!inaccurate && !previous && loop.fins.size() == 1) continue;
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) return Return::Err(basis.error());
      const auto& payload = basis.value()->payload;
      const auto evaluate = [&](double parameter) {
        // These need the model, or even the settings of their solver.
        if (std::holds_alternative<IntersectionCurveGeometry>(payload) &&
            fin.intersection)
          return EvaluateCurve(model_, fin.curve, parameter, *fin.intersection);
        return std::holds_alternative<SurfaceCurveGeometry>(payload)
                   ? EvaluateCurve(model_, fin.curve, parameter)
                   : EvaluateCurve(payload, parameter);
      };
      const auto start = evaluate(fin.start), end = evaluate(fin.end);
      if (!start.ok()) return Return::Err(start.error());
      if (!end.ok()) return Return::Err(end.error());
      const auto from = start.value().position, to = end.value().position;
      for (const auto& [vertex, at] : {std::pair{fin.use.start_vertex, from},
                                       std::pair{fin.use.end_vertex, to}}) {
        const auto point = points_.find(vertex.value);
        if (point == points_.end()) continue;
        const double gap = distance(point->second, at);
        widest = std::max(widest, gap);
        misses = misses || gap > options_.tolerance;
      }
      if (previous) widest = std::max(widest, distance(*previous, from));
      if (!first) first = from;
      previous = to;
    }
    if (first && previous)
      widest = std::max(widest, distance(*previous, *first));
  }
  if (!misses) return Return::Ok(options_.tolerance);
  // The proofs need some room beyond the gap itself.
  constexpr double kRoom = 1.125;
  return Return::Ok(std::max(options_.tolerance, kRoom * widest));
}
// Forgets the edges of the face that is being prepared.
void BodyWriter::DropUses() {
  for (auto& [edge, uses] : uses_)
    std::erase_if(uses,
                  [&](const auto& use) { return use.face == faces_.size(); });
}
// The surface of a face without the results of an attempt to trim it.
FaceData BodyWriter::Untrimmed(const FaceData& face) {
  FaceData out;
  out.source = face.source;
  out.plane = face.plane;
  out.cylinder = face.cylinder;
  out.cone = face.cone;
  out.torus = face.torus;
  out.sphere = face.sphere;
  out.spherical_spun = face.spherical_spun;
  out.natural_sense = face.natural_sense;
  return out;
}
// A face of a plane or a surface of revolution that is bounded by its loops.
Result<bool> BodyWriter::PrepareTrimmedFace(FaceData& face) {
  const bool apex =
      face.cone && std::any_of(face.source->loops.begin(),
                               face.source->loops.end(), [](const auto& loop) {
                                 return loop.isolated_vertex.has_value();
                               });
  auto prepared =
      apex ? PrepareConeApexFace(face) : PrepareRotationalFace(face);
  if (!prepared.ok() && prepared.error().code != ErrorCode::kResourceLimit &&
      !face.plane) {
    // The special cases above keep closed-form areas. Try the general
    // trimmed region before rejecting the face.
    DropUses();
    auto region = Untrimmed(face);
    auto pinched = region;
    auto general = PrepareAnalyticRegionFace(region);
    if (!general.ok() && general.error().code != ErrorCode::kResourceLimit) {
      const auto split = PreparePinchedRegionFace(pinched);
      if (split.ok()) {
        general = split;
        region = std::move(pinched);
      } else if (pinched.unsplit) {
        general = split;
      }
    }
    if (general.ok()) {
      prepared = general;
      face = std::move(region);
    } else {
      auto error = prepared.error();
      error.message += "; general region: " + general.error().message;
      prepared = Result<bool>::Err(std::move(error));
    }
  }
  return prepared;
}
Result<bool> BodyWriter::PrepareFaces() {
  for (const auto& source : body_.faces) {
    tolerance_ = options_.tolerance;
    if (options_.use_source_edge_tolerances &&
        options_.max_edge_tolerance > options_.tolerance) {
      const auto own = FaceTolerance(source);
      if (!own.ok()) return Result<bool>::Err(own.error());
      if (own.value() > options_.max_edge_tolerance)
        return Result<bool>::Err(
            Error(source.face, ErrorCode::kUnsupportedFormat,
                  "Edges end too far from each other at a vertex"));
      if (own.value() > options_.tolerance) {
        tolerance_ = own.value();
        face_tolerances_.emplace(source.face.value, tolerance_);
        writer_.IncludeSourceTolerance(tolerance_);
      }
    }
    const auto surface = Geometry(source.surface);
    if (!surface.ok()) return Result<bool>::Err(surface.error());
    const auto* plane = std::get_if<PlaneGeometry>(&surface.value()->payload);
    const auto* cylinder =
        std::get_if<CylinderGeometry>(&surface.value()->payload);
    const auto* cone = std::get_if<ConeGeometry>(&surface.value()->payload);
    const auto* torus = std::get_if<TorusGeometry>(&surface.value()->payload);
    const auto* sphere = std::get_if<SphereGeometry>(&surface.value()->payload);
    const auto* swept =
        std::get_if<SweptSurfaceGeometry>(&surface.value()->payload);
    if (swept) {
      const auto section = Geometry(swept->section);
      if (!section.ok()) return Result<bool>::Err(section.error());
      if (const auto flat =
              FlatSweep(*swept, section.value()->payload, tolerance_ / 1024)) {
        plane = &flat_sweeps_.emplace_back(*flat);
        swept = nullptr;
      }
    }
    const auto* nurbs =
        std::get_if<NurbsSurfaceGeometry>(&surface.value()->payload);
    const bool blend =
        std::holds_alternative<BlendedEdgeGeometry>(surface.value()->payload);
    const bool offset = IsSplineOffset(model_, source.surface);
    std::optional<SpunTorus> spun_torus;
    std::optional<SpunSphere> spun_sphere;
    std::optional<EllipticRing> ring;
    const SpunSurfaceGeometry* spun_spline = nullptr;
    if (const auto* spun =
            std::get_if<SpunSurfaceGeometry>(&surface.value()->payload)) {
      const auto profile = Geometry(spun->profile);
      if (!profile.ok()) return Result<bool>::Err(profile.error());
      const auto* circle =
          std::get_if<CircleGeometry>(&profile.value()->payload);
      const auto* ellipse =
          std::get_if<EllipseGeometry>(&profile.value()->payload);
      if (std::holds_alternative<NurbsCurveGeometry>(
              profile.value()->payload) ||
          (ellipse && spun->start_parameter && spun->end_parameter)) {
        spun_spline = spun;
      } else if (!circle && !ellipse) {
        return Result<bool>::Err(
            Error(source.face, ErrorCode::kUnsupportedFormat,
                  "Spun surface export requires a CIRCLE, ELLIPSE or "
                  "B-spline generator"));
      } else if (ellipse) {
        const auto recognized =
            RecognizeSpunEllipse(*spun, *ellipse, tolerance_);
        if (!recognized.ok())
          return Result<bool>::Err(Error(source.face, recognized.error().code,
                                         recognized.error().message.c_str()));
        ring = recognized.value();
      } else if (const auto spherical =
                     RecognizeSpunSphere(*spun, *circle, tolerance_);
                 spherical.ok()) {
        spun_sphere = spherical.value();
      } else {
        const auto recognized = RecognizeSpunTorus(*spun, *circle, tolerance_);
        // The torus route excludes most bounded profiles. Do not replace a
        // spherical-domain or invalid-frame failure with its unrelated error.
        if (spherical.error().code != ErrorCode::kUnsupportedFormat ||
            (!recognized.ok() &&
             (spun->start_parameter || spun->end_parameter)))
          return Result<bool>::Err(Error(source.face, spherical.error().code,
                                         spherical.error().message.c_str()));
        if (recognized.ok()) {
          spun_torus = recognized.value();
        } else if (const auto beside =
                       RecognizeSpunCircle(*spun, *circle, tolerance_);
                   beside.ok()) {
          ring = beside.value();
        } else {
          return Result<bool>::Err(Error(source.face, recognized.error().code,
                                         recognized.error().message.c_str()));
        }
      }
    }
    if (!plane && !cylinder && !cone && !torus && !sphere && !spun_torus &&
        !spun_sphere && !ring && !swept && !nurbs && !blend && !offset &&
        !spun_spline)
      return Result<bool>::Err(Error(
          source.face, ErrorCode::kUnsupportedFormat,
          "Face export requires PLANE/CYLINDER/CONE/SPHERE, ring TORUS or "
          "B_SURFACE surfaces, or supported spline SWEPT_SURF patches"));
    if (!source.face_sense ||
        (*source.face_sense != '+' && *source.face_sense != '-') ||
        !surface.value()->sense ||
        (*surface.value()->sense != '+' && *surface.value()->sense != '-'))
      return Result<bool>::Err(Error(source.face, ErrorCode::kUnsupportedFormat,
                                     "Face and surface senses must be known"));
    FaceData face;
    face.source = &source;
    face.plane = plane;
    face.cylinder = cylinder;
    face.cone = cone;
    if (torus) face.torus = *torus;
    if (spun_torus) face.torus = spun_torus->geometry;
    if (ring) face.torus = ring->torus;
    face.ring = ring;
    if (sphere) face.sphere = *sphere;
    if (spun_sphere) {
      face.sphere = spun_sphere->geometry;
      face.spherical_spun = true;
    }
    face.natural_sense = source.face_sense == surface.value()->sense;
    if (spun_sphere && !spun_sphere->same_normal)
      face.natural_sense = !face.natural_sense;
    if (spun_torus && !spun_torus->same_normal)
      face.natural_sense = !face.natural_sense;
    if (ring && !ring->same_normal) face.natural_sense = !face.natural_sense;
    // Loops without edges only mark points of the surface, usually its poles.
    if (face.sphere && std::all_of(source.loops.begin(), source.loops.end(),
                                   [](const auto& loop) {
                                     return loop.isolated_vertex &&
                                            loop.fins.empty();
                                   })) {
      // A complete sphere. Validate the frame like every other support.
      const auto sample = EvaluateSurface(GeometryPayload{*face.sphere}, 0, 0);
      if (!sample.ok()) return Result<bool>::Err(sample.error());
      if (face.sphere->radius <= tolerance_)
        return Result<bool>::Err(Error(source.face,
                                       ErrorCode::kUnsupportedFormat,
                                       "Complete sphere is degenerate"));
      face.complete_sphere = true;
      for (const auto& loop : source.loops) {
        const auto added = AddSingularVertex(loop);
        if (!added.ok()) return added;
      }
      face.reference_point = face.sphere->center;
      face.outer_loop = std::nullopt;
      faces_.push_back(std::move(face));
      continue;
    }
    if (source.loops.empty()) {
      // A regular complete TORUS, also one that is stored as a spun circle, is
      // compact and needs no trimming boundary.
      // Other unbounded/periodic supports require their own closure proof.
      const auto& ring_torus = face.torus;
      if (!ring_torus || face.ring ||
          !std::isfinite(ring_torus->major_radius) ||
          !std::isfinite(ring_torus->minor_radius) ||
          ring_torus->minor_radius <= tolerance_ ||
          static_cast<long double>(ring_torus->major_radius) -
                  ring_torus->minor_radius <=
              tolerance_)
        return Result<bool>::Err(
            Error(source.face, ErrorCode::kUnsupportedFormat,
                  "Boundary-free faces require a complete SPHERE or regular "
                  "ring TORUS"));
      if (!polygon_checks_remaining_)
        return Result<bool>::Err(Error(source.face, ErrorCode::kResourceLimit,
                                       "Complete torus check limit exceeded"));
      --polygon_checks_remaining_;
      face.torus_band = TorusBand{0, 2 * std::numbers::pi_v<long double>};
      face.reference_point = ring_torus->center;
      faces_.push_back(std::move(face));
      continue;
    }
    if (nurbs) {
      const auto prepared = PrepareExtendedNurbsFace(face, *nurbs);
      if (!prepared.ok()) return prepared;
      faces_.push_back(std::move(face));
      continue;
    }
    if (spun_spline) {
      const auto prepared = PrepareSpunAsNurbsFace(face, *spun_spline);
      if (!prepared.ok()) return prepared;
      faces_.push_back(std::move(face));
      continue;
    }
    if (blend || offset) {
      const auto prepared =
          blend ? PrepareBlendFace(face) : PrepareOffsetFace(face);
      if (!prepared.ok()) return prepared;
      faces_.push_back(std::move(face));
      continue;
    }
    if (ring) {
      const auto prepared = PrepareAnalyticRegionFace(face);
      if (!prepared.ok()) return prepared;
      faces_.push_back(std::move(face));
      continue;
    }
    if (swept) {
      const auto prepared = PrepareSplineSweepFace(face);
      if (!prepared.ok()) {
        if (prepared.error().code == ErrorCode::kResourceLimit) return prepared;
        // Any other boundary needs the general proof of a B-surface.
        const auto general = PrepareSweepAsNurbsFace(face, *swept);
        if (!general.ok()) {
          auto error = prepared.error();
          error.code = general.error().code;
          error.message += "; as B-surface: " + general.error().message;
          return Result<bool>::Err(std::move(error));
        }
      }
      faces_.push_back(std::move(face));
      continue;
    }
    // Only planar faces whose loops all are complete conics.
    const bool all_conic =
        plane && std::all_of(source.loops.begin(), source.loops.end(),
                             [&](const auto& loop) {
                               if (loop.fins.size() != 1) return false;
                               const auto basis = Basis(loop.fins.front().curve);
                               return !basis.ok() ||
                                      !std::holds_alternative<
                                          NurbsCurveGeometry>(
                                          basis.value()->payload);
                             });
    if (!plane || all_conic) {
      auto prepared = PrepareTrimmedFace(face);
      if (!prepared.ok() && !plane && fine_tolerance_ > 0 &&
          prepared.error().code != ErrorCode::kResourceLimit) {
        // Bands can be narrower than the coarse tolerance that edges elsewhere
        // need. Their own edges are often accurate.
        DropUses();
        auto accurate = Untrimmed(face);
        const double coarse = tolerance_;
        tolerance_ = fine_tolerance_;
        const auto fine = PrepareTrimmedFace(accurate);
        tolerance_ = coarse;
        if (fine.ok()) face = std::move(accurate);
        if (fine.ok() || fine.error().code == ErrorCode::kResourceLimit)
          prepared = fine;
      }
      if (!prepared.ok()) return prepared;
      faces_.push_back(std::move(face));
      continue;
    }
    if (plane && HasClosedPart(source)) {
      const auto prepared = PrepareTouchingHolesFace(face);
      if (!prepared.ok()) return prepared;
      faces_.push_back(std::move(face));
      continue;
    }
    if (plane) {
      bool curved = false;
      for (const auto& loop : source.loops) {
        if (loop.fins.size() == 1) {
          const auto basis = Basis(loop.fins.front().curve);
          if (!basis.ok()) return Result<bool>::Err(basis.error());
          curved = curved || std::holds_alternative<NurbsCurveGeometry>(
                                 basis.value()->payload);
          continue;
        }
        for (const auto& fin : loop.fins) {
          const auto basis = Basis(fin.curve);
          if (!basis.ok()) return Result<bool>::Err(basis.error());
          curved = curved || !std::holds_alternative<LineGeometry>(
                                 basis.value()->payload);
        }
      }
      if (curved) {
        const auto boundary = PrepareCurvedPlanarFace(face);
        if (!boundary.ok()) {
          if (boundary.error().code == ErrorCode::kResourceLimit)
            return boundary;
          DropUses();
          auto pinched = Untrimmed(face);
          const auto prepared = PreparePinchedPlanarFace(pinched);
          // Only the faces with such a vertex have another error.
          if (!prepared.ok()) return pinched.unsplit ? prepared : boundary;
          face = std::move(pinched);
        }
        faces_.push_back(std::move(face));
        continue;
      }
    }
    std::vector<ConicBoundary> circles;
    std::vector<std::size_t> circle_indices;
    std::vector<std::size_t> polygon_indices;
    // The loops through the ends of the lines instead of the vertices.
    std::vector<std::vector<Vector3>> lines;
    const double fine = tolerance_ / 16;
    for (std::size_t i = 0; i < source.loops.size(); ++i) {
      const auto& loop = source.loops[i];
      if (loop.fins.size() == 1) {
        const auto conic = ReadConicLoop(source.face, loop);
        if (!conic.ok()) return Result<bool>::Err(conic.error());
        circles.push_back(conic.value());
        circle_indices.push_back(i);
        continue;
      }
      if (loop.isolated_vertex || loop.fins.size() < 3)
        return Result<bool>::Err(
            Error(source.face, ErrorCode::kUnsupportedFormat,
                  "Planar polygon loops require at least three line edges"));
      std::set<uint32_t> vertices;
      std::vector<Vector3> polygon, line;
      for (const auto& fin : loop.fins) {
        if (fin.use.fin_curve.value != 0)
          return Result<bool>::Err(Error(
              fin.use.fin, ErrorCode::kUnsupportedFormat,
              "Tolerant fin curves need an explicit STEP pcurve mapping"));
        const auto curve = Basis(fin.curve);
        if (!curve.ok()) return Result<bool>::Err(curve.error());
        if (!std::holds_alternative<LineGeometry>(curve.value()->payload))
          return Result<bool>::Err(
              Error(fin.use.edge, ErrorCode::kUnsupportedFormat,
                    "Planar polygon faces require LINE edge bases"));
        if (!fin.use.start_vertex.value ||
            !vertices.insert(fin.use.start_vertex.value).second)
          return Result<bool>::Err(
              Error(source.face, ErrorCode::kInvalidRecord,
                    "Polygon vertices must be distinct and non-null"));
        const auto point = points_.find(fin.use.start_vertex.value);
        if (point == points_.end())
          return Result<bool>::Err(Error(fin.use.start_vertex,
                                         ErrorCode::kInvalidRecord,
                                         "Bound vertex point is unavailable"));
        polygon.push_back(point->second);
        for (const double parameter : {fin.start, fin.end}) {
          const auto end = EvaluateCurve(curve.value()->payload, parameter);
          if (!end.ok()) return Result<bool>::Err(end.error());
          line.push_back(end.value().position);
        }
        uses_[fin.use.edge.value].push_back(
            {faces_.size(), fin.use.sense == TopologySense::kForward});
      }
      // Lines that meet at a vertex have one point there.
      const auto same = [&](Vector3 x, Vector3 y) {
        return std::hypot(x.x - y.x, x.y - y.y, x.z - y.z) <= fine / 4;
      };
      line.erase(std::unique(line.begin(), line.end(), same), line.end());
      while (line.size() > 1 && same(line.front(), line.back()))
        line.pop_back();
      lines.push_back(std::move(line));
      polygon_indices.push_back(i);
      face.polygons.push_back(std::move(polygon));
    }
    if (!circles.empty()) {
      const auto boundary = ValidateMixedPlanarLoops(
          face.polygons, circles, *plane, face.natural_sense, tolerance_,
          polygon_checks_remaining_);
      if (!boundary.ok() &&
          boundary.error().code == ErrorCode::kUnsupportedFormat) {
        // Ellipses need the general certificate.
        const auto simple = PrepareSimplePlanarFace(face);
        if (!simple.ok()) return simple;
        faces_.push_back(std::move(face));
        continue;
      }
      if (!boundary.ok())
        return Result<bool>::Err(Error(source.face, boundary.error().code,
                                       boundary.error().message.c_str()));
      face.outer_loop = boundary.value().circular_outer
                            ? circle_indices[boundary.value().outer_loop]
                            : polygon_indices[boundary.value().outer_loop];
      face.planar_area = boundary.value().area;
      face.planar_area_error = 0;
      face.reference_point = face.polygons.front().front();
      faces_.push_back(std::move(face));
      continue;
    }
    auto boundary =
        ValidatePlanarLoops(face.polygons, *plane, face.natural_sense,
                            tolerance_, polygon_checks_remaining_);
    // Slivers can be narrower than the tolerance, which other faces of the body
    // need, and end at one vertex. The lines themselves are more accurate.
    if (!boundary.ok() && boundary.error().code != ErrorCode::kResourceLimit) {
      auto accurate = ValidatePlanarLoops(lines, *plane, face.natural_sense,
                                          fine, polygon_checks_remaining_);
      if (accurate.ok() || accurate.error().code == ErrorCode::kResourceLimit)
        boundary = std::move(accurate);
    }
    if (!boundary.ok())
      return Result<bool>::Err(Error(source.face, boundary.error().code,
                                     boundary.error().message.c_str()));
    face.outer_loop = boundary.value();
    faces_.push_back(std::move(face));
  }
  return Result<bool>::Ok(true);
}
Result<bool> BodyWriter::CheckVertexLinks() {
  // Each polygon corner links its incoming and outgoing edges at one vertex.
  // A manifold vertex has one connected cycle (interior) or chain (boundary).
  // Edge valence alone would miss two shells of a solid pinched at a vertex.
  // Distinguish the two ends of a closed edge at its single seam vertex.
  // Collapsing both ends to the edge ID would falsely report four-valence
  // when a circular edge is shared by a cap and a cylindrical mantle.
  std::map<uint32_t, std::map<uint64_t, std::vector<uint64_t>>> links;
  for (const auto& face : faces_) {
    for (const auto& loop :
         (face.unsplit ? face.unsplit : face.source)->loops) {
      const auto& fins = loop.fins;
      for (std::size_t i = 0; i < fins.size(); ++i) {
        // Vertex-free conic rings have no source vertex link; serialization
        // creates their seam locally on the shared STEP edge.
        if (!fins[i].use.start_vertex.value) continue;
        const auto& previous = fins[(i + fins.size() - 1) % fins.size()].use;
        const auto incoming =
            static_cast<uint64_t>(previous.edge.value) * 2 +
            (previous.sense == TopologySense::kForward ? 1u : 0u);
        const auto outgoing =
            static_cast<uint64_t>(fins[i].use.edge.value) * 2 +
            (fins[i].use.sense == TopologySense::kForward ? 0u : 1u);
        auto& link = links[fins[i].use.start_vertex.value];
        link[incoming].push_back(outgoing);
        link[outgoing].push_back(incoming);
      }
    }
  }
  for (const auto& [vertex, link] : links) {
    if (singular_vertices_.contains(vertex))
      return Result<bool>::Err(
          Error(NodeId{vertex}, ErrorCode::kUnsupportedFormat,
                "Isolated vertex is also incident to another face boundary"));
    unsigned ends = 0;
    for (const auto& [edge, adjacent] : link) {
      (void)edge;
      if (adjacent.size() == 1)
        ++ends;
      else if (adjacent.size() != 2)
        return Result<bool>::Err(Error(NodeId{vertex},
                                       ErrorCode::kUnsupportedFormat,
                                       "Nonmanifold vertex link"));
    }
    // The parts of a sheet can touch in a vertex. Every edge has at most two
    // neighbors here, so that each part is a cycle or a chain by itself.
    if (!solid_) continue;
    if (ends != 0)
      return Result<bool>::Err(Error(NodeId{vertex},
                                     ErrorCode::kUnsupportedFormat,
                                     "Vertex link of a solid is not closed"));
    std::set<uint64_t> visited{link.begin()->first};
    std::vector<uint64_t> pending{link.begin()->first};
    for (std::size_t i = 0; i < pending.size(); ++i) {
      for (const auto next : link.find(pending[i])->second)
        if (visited.insert(next).second) pending.push_back(next);
    }
    if (visited.size() != link.size())
      return Result<bool>::Err(Error(NodeId{vertex},
                                     ErrorCode::kUnsupportedFormat,
                                     "Disconnected vertex link"));
  }
  return Result<bool>::Ok(true);
}
Result<bool> BodyWriter::OrientFaces() {
  reversed_.assign(faces_.size(), false);
  std::vector<std::vector<std::pair<std::size_t, bool>>> neighbors(
      faces_.size());
  std::vector<bool> boundary(faces_.size(), false);
  for (const auto& [edge, uses] : uses_) {
    if (uses.size() > 2 || (uses.size() == 2 && uses[0].face == uses[1].face))
      return Result<bool>::Err(Error(
          NodeId{edge}, ErrorCode::kUnsupportedFormat,
          "STEP shell export requires manifold edge incidence without seams"));
    if (uses.size() == 1)
      boundary[uses[0].face] = true;
    else {
      const bool relation = uses[0].forward == uses[1].forward;
      neighbors[uses[0].face].push_back({uses[1].face, relation});
      neighbors[uses[1].face].push_back({uses[0].face, relation});
    }
  }
  if (solid_) {
    const auto region = MaterialRegion(body_);
    if (!region.ok()) return Result<bool>::Err(region.error());
    const auto* material = region.value();
    std::map<uint32_t, std::size_t> indices;
    for (std::size_t i = 0; i < faces_.size(); ++i)
      indices.emplace(faces_[i].source->face.value, i);
    const auto incomplete = [&] {
      return Result<bool>::Err(Error(
          body_.topology.boundary.body, ErrorCode::kUnsupportedFormat,
          "Material shells must use every exported face on exactly one side"));
    };
    if (!material) return incomplete();
    shell_of_.assign(faces_.size(), material->shells.size());
    std::size_t used = 0;
    for (std::size_t s = 0; s < material->shells.size(); ++s) {
      const auto& shell = material->shells[s];
      for (const auto use : shell.face_uses) {
        const auto found = indices.find(shell.faces[use.boundary].face.value);
        if (found == indices.end())
          return Result<bool>::Err(
              Error(shell.shell, ErrorCode::kInvalidRecord,
                    "Material shell contains an unbound face"));
        if (shell_of_[found->second] != material->shells.size())
          return incomplete();
        shell_of_[found->second] = s;
        ++used;
        // Region lies on the named side; outward is away from the material.
        reversed_[found->second] = use.side == ShellFaceSide::kFront;
      }
    }
    if (used != faces_.size()) return incomplete();
  }
  std::vector<bool> visited(faces_.size(), false);
  for (std::size_t root = 0; root < faces_.size(); ++root) {
    if (visited[root]) continue;
    FaceComponent component;
    component.faces.push_back(root);
    visited[root] = true;
    for (std::size_t at = 0; at < component.faces.size(); ++at) {
      const auto current = component.faces[at];
      component.closed = component.closed && !boundary[current];
      for (const auto& [neighbor, relation] : neighbors[current]) {
        if (solid_ && shell_of_[neighbor] != shell_of_[current])
          return Result<bool>::Err(Error(faces_[neighbor].source->face,
                                         ErrorCode::kInvalidRecord,
                                         "Material shells share an edge"));
        const bool reverse = reversed_[current] != relation;
        if (!visited[neighbor]) {
          if (solid_ && reversed_[neighbor] != reverse)
            return Result<bool>::Err(
                Error(faces_[neighbor].source->face, ErrorCode::kInvalidRecord,
                      "Material face sides disagree along a shared edge"));
          reversed_[neighbor] = reverse;
          visited[neighbor] = true;
          component.faces.push_back(neighbor);
        } else if (reversed_[neighbor] != reverse)
          return Result<bool>::Err(Error(
              faces_[neighbor].source->face, ErrorCode::kUnsupportedFormat,
              "Nonorientable or inconsistently oriented face component"));
      }
    }
    components_.push_back(std::move(component));
  }
  return Result<bool>::Ok(true);
}
// Half of the greatest error of EnclosedVolume() by the gap between the two
// boundary curves of an edge: a strip as wide as its tolerance.
Result<long double> BodyWriter::GapVolume6(const BoundFinGeometry& fin,
                                           Vector3 origin) const {
  using Return = Result<long double>;
  const auto coarse = coarse_edges_.find(fin.use.edge.value);
  if (coarse == coarse_edges_.end()) return Return::Ok(0);
  const auto basis = Basis(fin.curve);
  if (!basis.ok()) return Return::Err(basis.error());
  constexpr unsigned kSamples = 32;
  long double length = 0, distance = 0;
  std::optional<Vector3> previous;
  for (unsigned i = 0; i <= kSamples; ++i) {
    const auto at = EvaluateCurve(
        basis.value()->payload,
        std::lerp(fin.start, fin.end, static_cast<double>(i) / kSamples));
    if (!at.ok()) return Return::Err(at.error());
    const auto p = at.value().position, d = Difference(p, origin);
    distance = std::max<long double>(distance, std::hypot(d.x, d.y, d.z));
    if (previous) {
      const auto step = Difference(p, *previous);
      length += std::hypot(step.x, step.y, step.z);
    }
    previous = p;
  }
  // Twice the area times the distance, with room for the samples.
  constexpr long double kRoom = 2;
  return Return::Ok(kRoom * coarse->second->tolerance * length *
                    (distance + length));
}
// Six times the volume that a closed component encloses, negative around a
// void.
Result<BodyWriter::Volume> BodyWriter::EnclosedVolume(
    const FaceComponent& component) {
  // Use a local boundary point rather than an arbitrary distant surface origin.
  const auto& first = faces_[component.faces.front()];
  const bool analytic = std::any_of(
      component.faces.begin(), component.faces.end(), [&](std::size_t i) {
        return faces_[i].analytic_patch.has_value() ||
               faces_[i].nurbs_patch.has_value();
      });
  const auto origin = analytic                 ? volume_origin_
                      : first.polygons.empty() ? first.reference_point
                                               : first.polygons.front().front();
  long double volume6 = 0, volume_error = 0;
  for (const std::size_t i : component.faces) {
    const auto& face = faces_[i];
    if (!coarse_edges_.empty())
      for (const auto& loop : face.source->loops)
        for (const auto& fin : loop.fins) {
          const auto gap = GapVolume6(fin, origin);
          if (!gap.ok()) return Result<Volume>::Err(gap.error());
          volume_error += gap.value();
        }
    // Corners that are open by the tolerance of their face.
    if (const auto open = face_tolerances_.find(face.source->face.value);
        open != face_tolerances_.end())
      for (const auto& loop : face.source->loops)
        for (const auto& fin : loop.fins) {
          const auto point = points_.find(fin.use.start_vertex.value);
          if (point == points_.end()) continue;
          const auto d = Difference(point->second, origin);
          const long double gap = open->second;
          volume_error += 2 * gap * gap * (std::hypot(d.x, d.y, d.z) + gap);
        }
    if (face.analytic_patch || face.nurbs_patch) {
      const auto sign = face.natural_sense != reversed_[i] ? 1.L : -1.L;
      const auto interval = face.analytic_patch ? face.analytic_patch->volume6
                                                : face.nurbs_patch->volume6;
      volume6 += sign * std::midpoint(interval.low, interval.high);
      volume_error += (interval.high - interval.low) / 2;
      continue;
    }
    if (face.cylinder || face.cone || face.torus || face.sphere ||
        face.planar_area > 0 || face.spline_sweep) {
      const auto sign = face.natural_sense != reversed_[i] ? 1.L : -1.L;
      if (face.spline_sweep) {
        long double flux_error = 0;
        const auto flux = SplineSweepVolume6(
            *face.spline_sweep, origin, polygon_checks_remaining_, &flux_error);
        volume_error += flux_error;
        if (!flux.ok())
          return Result<Volume>::Err(Error(face.source->face, flux.error().code,
                                           flux.error().message.c_str()));
        volume6 += sign * flux.value();
      } else if (face.complete_sphere) {
        const long double radius = face.sphere->radius;
        volume6 += sign * 8 * std::numbers::pi_v<long double> * radius *
                   radius * radius;
      } else if (face.sphere) {
        volume6 +=
            sign * SphereBandVolume6(*face.sphere, *face.sphere_band, origin);
      } else if (face.torus_meridian) {
        volume6 += sign * TorusMeridianVolume6(*face.torus,
                                               *face.torus_meridian, origin);
      } else if (face.torus) {
        volume6 +=
            sign * TorusBandVolume6(*face.torus, *face.torus_band, origin);
      } else if (face.cone_patch) {
        volume6 +=
            sign * ConePatchVolume6(*face.cone, *face.cone_patch, origin);
      } else if (face.cone) {
        const auto& band = *face.cone_band;
        const auto& axis = face.cone->axis;
        const auto distance =
            (static_cast<long double>(band.lower_center.x) - origin.x) *
                axis.x +
            (static_cast<long double>(band.lower_center.y) - origin.y) *
                axis.y +
            (static_cast<long double>(band.lower_center.z) - origin.z) * axis.z;
        const auto slope = static_cast<long double>(face.cone->sin_half_angle) /
                           face.cone->cos_half_angle;
        // For r(z)=r0+k*z, the full radial flux is
        // pi*h*(r0+r1)*(r0-k*d), where d is the lower cut's axial offset.
        volume6 += sign * 2 * std::numbers::pi_v<long double> * band.height *
                   (band.lower_radius + band.upper_radius) *
                   std::fma(-slope, distance, band.lower_radius);
      } else if (face.cylinder_band) {
        volume6 += sign * CylinderBandVolume6(*face.cylinder,
                                              *face.cylinder_band, origin);
      } else if (face.cylinder_patch) {
        volume6 += sign * CylinderPatchVolume6(*face.cylinder,
                                               *face.cylinder_patch, origin);
      } else if (face.cylinder) {
        // Divergence theorem: the complete radial integral of a cylindrical
        // band is 2*pi*r^2*h; translation terms cancel around the full turn.
        const auto radius = static_cast<long double>(face.cylinder->radius);
        volume6 += sign * 4 * std::numbers::pi_v<long double> * radius *
                   radius * face.axial_height;
      } else {
        const auto& p = face.reference_point;
        const auto& n = face.plane->normal;
        const auto distance = (static_cast<long double>(p.x) - origin.x) * n.x +
                              (static_cast<long double>(p.y) - origin.y) * n.y +
                              (static_cast<long double>(p.z) - origin.z) * n.z;
        volume6 += sign * 2 * face.planar_area * distance;
        volume_error += 2 * face.planar_area_error * std::abs(distance);
      }
      continue;
    }
    for (const auto& polygon : face.polygons) {
      const auto a = Difference(polygon.front(), origin);
      for (std::size_t j = 1; j + 1 < polygon.size(); ++j) {
        const auto b = Difference(polygon[j], origin),
                   c = Difference(polygon[j + 1], origin);
        const long double determinant =
            static_cast<long double>(a.x) *
                (static_cast<long double>(b.y) * c.z -
                 static_cast<long double>(b.z) * c.y) +
            static_cast<long double>(a.y) *
                (static_cast<long double>(b.z) * c.x -
                 static_cast<long double>(b.x) * c.z) +
            static_cast<long double>(a.z) *
                (static_cast<long double>(b.x) * c.y -
                 static_cast<long double>(b.y) * c.x);
        volume6 += reversed_[i] ? -determinant : determinant;
      }
    }
  }
  return Result<Volume>::Ok({volume6, volume_error});
}
// One shell encloses the material, all others are voids in it. Moves the outer
// shell to the front.
Result<bool> BodyWriter::CheckSolid() {
  const auto body = body_.topology.boundary.body;
  // Every source shell is one component, as components do not cross shells.
  const auto shells =
      std::set<std::size_t>(shell_of_.begin(), shell_of_.end()).size();
  if (components_.size() != shells ||
      !std::all_of(components_.begin(), components_.end(),
                   [](const auto& c) { return c.closed; }))
    return Result<bool>::Err(
        Error(body, ErrorCode::kUnsupportedFormat,
              "Solid export requires connected closed face shells"));
  std::optional<std::size_t> outer;
  Volume total;
  for (std::size_t i = 0; i < components_.size(); ++i) {
    const auto volume = EnclosedVolume(components_[i]);
    if (!volume.ok()) return Result<bool>::Err(volume.error());
    const auto [value, error] = volume.value();
    if (!std::isfinite(value) || !std::isfinite(error) || value == 0)
      return Result<bool>::Err(
          Error(body, ErrorCode::kInvalidRecord,
                "Closed shell has zero or unrepresentable signed volume"));
    if (std::abs(value) <= error) {
      unresolved_volume_ = true;
      return Result<bool>::Err(
          Error(body, ErrorCode::kUnsupportedFormat,
                "Closed shell signed volume is unresolved within rational "
                "integral bounds"));
    }
    if (value > 0) {
      if (outer)
        return Result<bool>::Err(
            Error(body, ErrorCode::kInvalidRecord,
                  "Material region has more than one outer shell"));
      outer = i;
    }
    total.value += value;
    total.error += error;
  }
  if (!outer)
    return Result<bool>::Err(
        Error(body, ErrorCode::kInvalidRecord,
              "Closed shell has nonpositive signed volume"));
  if (total.value <= total.error)
    return Result<bool>::Err(Error(body, ErrorCode::kInvalidRecord,
                                   "Voids are not smaller than their solid"));
  std::rotate(components_.begin(),
              components_.begin() + static_cast<std::ptrdiff_t>(*outer),
              components_.begin() + static_cast<std::ptrdiff_t>(*outer) + 1);
  return Result<bool>::Ok(true);
}
Id BodyWriter::Surface(const FaceData& face) {
  if (face.nurbs_patch) {
    // Faces with a common surface own different parameter rectangles.
    const auto [found, added] =
        swept_surfaces_.emplace(face.source->face.value, 0);
    if (added)
      found->second = WriteNurbsSurface(writer_, face.nurbs_patch->surface);
    return found->second;
  }
  if (face.spline_sweep) {
    if (const auto found = swept_surfaces_.find(face.source->face.value);
        found != swept_surfaces_.end())
      return found->second;
    // A source support can be shared by several disjoint trims. Each certified
    // finite patch owns its surface domain; do not reuse another trim's extent.
    const auto& patch = *face.spline_sweep;
    const auto& profile = patch.profile;
    std::string rows = "(";
    for (std::size_t i = 0; i < profile.axis.control_count; ++i) {
      if (i) rows += ',';
      std::array<Id, 2> points;
      for (std::size_t j = 0; j < 2; ++j) {
        const long double v = j ? patch.upper : patch.lower;
        const auto at = i * profile.controls.dimension;
        const long double w =
            profile.controls.rational ? profile.controls.values[at + 3] : 1;
        points[j] = writer_.Point(
            {static_cast<double>(
                 std::fma(v, patch.sweep.x, profile.controls.values[at] / w)),
             static_cast<double>(std::fma(v, patch.sweep.y,
                                          profile.controls.values[at + 1] / w)),
             static_cast<double>(std::fma(
                 v, patch.sweep.z, profile.controls.values[at + 2] / w))});
      }
      rows += References(points);
    }
    rows += ')';
    std::string knots = "(", multiplicities = "(";
    for (std::size_t i = 0; i < profile.axis.knots.size(); ++i) {
      if (i) {
        knots += ',';
        multiplicities += ',';
      }
      knots += writer_.Number(profile.axis.knots[i]);
      multiplicities += std::to_string(profile.axis.multiplicities[i]);
    }
    knots += ')';
    multiplicities += ')';
    if (profile.controls.rational) {
      std::string weights = "(";
      for (std::size_t i = 0; i < profile.axis.control_count; ++i) {
        if (i) weights += ',';
        const auto w = writer_.Number(profile.controls.values[4 * i + 3]);
        weights += "(" + w + "," + w + ")";
      }
      weights += ')';
      const auto result = writer_.Add(
          "(BOUNDED_SURFACE() B_SPLINE_SURFACE(" +
          std::to_string(profile.axis.degree) + ",1," + rows +
          ",.UNSPECIFIED.,.F.,.F.,.F.) " + "B_SPLINE_SURFACE_WITH_KNOTS(" +
          multiplicities + ",(2,2)," + knots + ",(" +
          writer_.Number(patch.lower) + "," + writer_.Number(patch.upper) +
          "),.UNSPECIFIED.) " +
          "GEOMETRIC_REPRESENTATION_ITEM() RATIONAL_B_SPLINE_SURFACE(" +
          weights + ") REPRESENTATION_ITEM('') SURFACE())");
      swept_surfaces_.emplace(face.source->face.value, result);
      return result;
    }
    const auto result =
        writer_.Add("B_SPLINE_SURFACE_WITH_KNOTS(''," +
                    std::to_string(profile.axis.degree) + ",1," + rows +
                    ",.UNSPECIFIED.,.F.,.F.,.F.," + multiplicities + ",(2,2)," +
                    knots + ",(" + writer_.Number(patch.lower) + ',' +
                    writer_.Number(patch.upper) + "),.UNSPECIFIED.)");
    swept_surfaces_.emplace(face.source->face.value, result);
    return result;
  }
  if (const auto found = surfaces_.find(face.source->surface.value);
      found != surfaces_.end())
    return found->second;
  Id surface = 0;
  if (face.sphere) {
    const auto& sphere = *face.sphere;
    const auto placement =
        writer_.Placement(sphere.center, sphere.axis, sphere.x_axis);
    surface = writer_.Add("SPHERICAL_SURFACE(''," + Reference(placement) + ',' +
                          writer_.Number(sphere.radius) + ')');
  } else if (face.ring) {
    const auto& ring = *face.ring;
    const auto& ellipse = ring.generator;
    const auto frame =
        writer_.Placement(ellipse.center, ellipse.normal, ellipse.x_axis);
    const auto generator =
        ellipse.major_radius == ellipse.minor_radius
            ? writer_.Add("CIRCLE(''," + Reference(frame) + ',' +
                          writer_.Number(ellipse.major_radius) + ')')
            : writer_.Add("ELLIPSE(''," + Reference(frame) + ',' +
                          writer_.Number(ellipse.major_radius) + ',' +
                          writer_.Number(ellipse.minor_radius) + ')');
    const auto axis =
        writer_.Add("AXIS1_PLACEMENT(''," +
                    Reference(writer_.Point(ring.torus.center)) + ',' +
                    Reference(writer_.Direction(ring.step_axis)) + ')');
    surface = writer_.Add("SURFACE_OF_REVOLUTION(''," + Reference(generator) +
                          ',' + Reference(axis) + ')');
  } else if (IsInnerSpindle(face)) {
    // STEP requires a positive major radius and selects the inner sheet.
    const auto& torus = *face.torus;
    const auto placement =
        writer_.Placement(torus.center, torus.axis, torus.x_axis);
    surface =
        writer_.Add("DEGENERATE_TOROIDAL_SURFACE(''," + Reference(placement) +
                    ',' + writer_.Number(-torus.major_radius) + ',' +
                    writer_.Number(torus.minor_radius) + ",.F.)");
  } else if (face.torus && face.torus->major_radius <= 0) {
    // The circle of a torus without major radius. Its normal turns
    // du x dv out of the tube.
    const auto& torus = *face.torus;
    const auto &x = torus.x_axis, &z = torus.axis;
    const Vector3 center{torus.center.x + torus.major_radius * x.x,
                         torus.center.y + torus.major_radius * x.y,
                         torus.center.z + torus.major_radius * x.z};
    const Vector3 normal{x.y * z.z - x.z * z.y, x.z * z.x - x.x * z.z,
                         x.x * z.y - x.y * z.x};
    const auto frame = writer_.Placement(center, normal, x);
    const auto generator =
        writer_.Add("CIRCLE(''," + Reference(frame) + ',' +
                    writer_.Number(torus.minor_radius) + ')');
    const auto axis = writer_.Add(
        "AXIS1_PLACEMENT(''," + Reference(writer_.Point(torus.center)) + ',' +
        Reference(writer_.Direction(torus.axis)) + ')');
    surface = writer_.Add("SURFACE_OF_REVOLUTION(''," + Reference(generator) +
                          ',' + Reference(axis) + ')');
  } else if (face.torus) {
    const auto& torus = *face.torus;
    const auto placement =
        writer_.Placement(torus.center, torus.axis, torus.x_axis);
    surface = writer_.Add("TOROIDAL_SURFACE(''," + Reference(placement) + ',' +
                          writer_.Number(torus.major_radius) + ',' +
                          writer_.Number(torus.minor_radius) + ')');
  } else if (face.cone) {
    const auto& cone = *face.cone;
    // Use a positive STEP semi-angle. A narrowing source cone retains its
    // geometry and outward normal by reversing the exported axis instead.
    const auto axis = cone.sin_half_angle < 0
                          ? Vector3{-cone.axis.x, -cone.axis.y, -cone.axis.z}
                          : cone.axis;
    const auto placement = writer_.Placement(cone.origin, axis, cone.x_axis);
    const auto angle =
        std::atan2(std::abs(cone.sin_half_angle), cone.cos_half_angle);
    surface = writer_.Add("CONICAL_SURFACE(''," + Reference(placement) + ',' +
                          writer_.Number(cone.radius) + ',' +
                          writer_.Number(angle) + ')');
  } else if (face.cylinder) {
    const auto& cylinder = *face.cylinder;
    const auto placement =
        writer_.Placement(cylinder.origin, cylinder.axis, cylinder.x_axis);
    surface = writer_.Add("CYLINDRICAL_SURFACE(''," + Reference(placement) +
                          ',' + writer_.Number(cylinder.radius) + ')');
  } else {
    const auto placement = writer_.Placement(
        face.plane->origin, face.plane->normal, face.plane->x_axis);
    surface = writer_.Add("PLANE(''," + Reference(placement) + ')');
  }
  surfaces_.emplace(face.source->surface.value, surface);
  return surface;
}
Id BodyWriter::ParameterCurve(const NurbsCurveGeometry& curve, Id surface) {
  std::vector<Id> points;
  for (std::size_t i = 0; i < curve.controls.values.size();
       i += curve.controls.dimension) {
    const long double w =
        curve.controls.rational ? curve.controls.values[i + 2] : 1;
    points.push_back(writer_.Add(
        "CARTESIAN_POINT('',(" +
        writer_.Number(static_cast<double>(curve.controls.values[i] / w)) +
        ',' +
        writer_.Number(static_cast<double>(curve.controls.values[i + 1] / w)) +
        "))"));
  }
  std::string multiplicities = "(", knots = "(";
  for (std::size_t i = 0; i < curve.axis.knots.size(); ++i) {
    if (i) {
      multiplicities += ',';
      knots += ',';
    }
    multiplicities += std::to_string(curve.axis.multiplicities[i]);
    knots += writer_.Number(curve.axis.knots[i]);
  }
  multiplicities += ')';
  knots += ')';
  Id spline = 0;
  if (curve.controls.rational) {
    std::string weights = "(";
    for (std::size_t i = 2; i < curve.controls.values.size(); i += 3) {
      if (i != 2) weights += ',';
      weights += writer_.Number(curve.controls.values[i]);
    }
    weights += ')';
    spline = writer_.Add(
        "(BOUNDED_CURVE() B_SPLINE_CURVE(" + std::to_string(curve.axis.degree) +
        ',' + References(points) + ",.UNSPECIFIED.," +
        Logical(curve.axis.closed) + ",.F.) B_SPLINE_CURVE_WITH_KNOTS(" +
        multiplicities + ',' + knots +
        ",.UNSPECIFIED.) CURVE() GEOMETRIC_REPRESENTATION_ITEM() " +
        "RATIONAL_B_SPLINE_CURVE(" + weights + ") REPRESENTATION_ITEM(''))");
  } else {
    spline = writer_.Add("B_SPLINE_CURVE_WITH_KNOTS(''," +
                         std::to_string(curve.axis.degree) + ',' +
                         References(points) + ",.UNSPECIFIED.," +
                         Logical(curve.axis.closed) + ",.F.," + multiplicities +
                         ',' + knots + ",.UNSPECIFIED.)");
  }
  const auto context = writer_.Add(
      "(GEOMETRIC_REPRESENTATION_CONTEXT(2) REPRESENTATION_CONTEXT('','2D'))");
  const auto representation =
      writer_.Add("DEFINITIONAL_REPRESENTATION('',(" + Reference(spline) +
                  ")," + Reference(context) + ')');
  return writer_.Add("PCURVE(''," + Reference(surface) + ',' +
                     Reference(representation) + ')');
}
// Whether a loop on a cylinder or cone goes around the axis.
bool BodyWriter::WindsAroundAxis(const FaceData& face,
                                 const FaceTrimLoop& loop) const {
  if (!face.cylinder && !face.cone) return false;
  const auto origin = face.cylinder ? face.cylinder->origin : face.cone->origin;
  const auto axis = face.cylinder ? face.cylinder->axis : face.cone->axis;
  const auto x = face.cylinder ? face.cylinder->x_axis : face.cone->x_axis;
  const Vector3 y{axis.y * x.z - axis.z * x.y, axis.z * x.x - axis.x * x.z,
                  axis.x * x.y - axis.y * x.x};
  constexpr unsigned kSteps = 32;
  constexpr double kTurn = 2 * std::numbers::pi;
  double turned = 0;
  std::optional<double> previous;
  for (const auto& fin : loop.fins) {
    const auto curve = Basis(fin.curve);
    if (!curve.ok()) return false;
    for (unsigned i = 0; i <= kSteps; ++i) {
      const auto point = EvaluateCurve(
          curve.value()->payload,
          std::lerp(fin.start, fin.end, static_cast<double>(i) / kSteps));
      if (!point.ok()) return false;
      const auto d = Difference(point.value().position, origin);
      const double angle = std::atan2(d.x * y.x + d.y * y.y + d.z * y.z,
                                      d.x * x.x + d.y * x.y + d.z * x.z);
      if (previous) turned += std::remainder(angle - *previous, kTurn);
      previous = angle;
    }
  }
  return std::abs(turned) > kTurn / 2;
}
// The loops of a face for the file. Two rings around an axis that meet in a
// vertex stay one loop, as stored: readers cut such a face open there, while
// they fail to connect two separate rings that touch.
std::vector<WrittenLoop> BodyWriter::WrittenLoops(const FaceData& face) const {
  const auto& parts = face.source->loops;
  std::set<uint32_t> whole;
  if (face.unsplit)
    for (const auto& loop : face.unsplit->loops) {
      const auto count = std::count_if(
          parts.begin(), parts.end(),
          [&](const auto& part) { return part.loop == loop.loop; });
      if (count > 1 &&
          std::any_of(parts.begin(), parts.end(), [&](const auto& part) {
            return part.loop == loop.loop && WindsAroundAxis(face, part);
          }))
        whole.insert(loop.loop.value);
    }
  std::vector<WrittenLoop> out;
  for (std::size_t i = 0; i < parts.size(); ++i)
    if (!whole.contains(parts[i].loop.value))
      out.push_back({&parts[i], face.outer_loop && i == *face.outer_loop});
  if (!whole.empty())
    for (const auto& loop : face.unsplit->loops)
      if (whole.contains(loop.loop.value)) out.push_back({&loop, false});
  return out;
}
Result<Id> BodyWriter::Face(std::size_t index) {
  const auto& face = faces_[index];
  std::vector<Id> bounds;
  for (const auto& [source, outer] : WrittenLoops(face)) {
    // A certified apex is the cone's singularity, not a regular STEP bound.
    // Keep the exact conical support and its circular FACE_OUTER_BOUND, as in
    // native SolidWorks AP214 output. No face or source edge is removed.
    // The same holds for points on spheres.
    if (source->isolated_vertex) continue;
    std::vector<Id> uses;
    for (const auto& fin : source->fins) {
      const bool forward = fin.use.sense == TopologySense::kForward;
      const auto edge =
          Edge(fin.use.edge, fin.curve,
               forward ? fin.use.start_vertex : fin.use.end_vertex,
               forward ? fin.use.end_vertex : fin.use.start_vertex,
               forward ? fin.start : fin.end, forward ? fin.end : fin.start);
      if (!edge.ok()) return edge;
      uses.push_back(writer_.Add("ORIENTED_EDGE('',*,*," +
                                 Reference(edge.value()) + ',' +
                                 Logical(forward) + ')'));
    }
    const auto loop = writer_.Add("EDGE_LOOP(''," + References(uses) + ')');
    bounds.push_back(writer_.Add(
        std::string(outer ? "FACE_OUTER_BOUND" : "FACE_BOUND") + "(''," +
        Reference(loop) + ',' + Logical(!reversed_[index]) + ')'));
  }
  if (face.complete_sphere) {
    // STEP bounds a complete sphere by a vertex loop, here at a pole.
    const auto& sphere = *face.sphere;
    const auto pole = writer_.Add(
        "VERTEX_POINT(''," +
        Reference(writer_.Point(
            {sphere.center.x + sphere.radius * sphere.axis.x,
             sphere.center.y + sphere.radius * sphere.axis.y,
             sphere.center.z + sphere.radius * sphere.axis.z})) +
        ')');
    ++statistics_.vertices;
    const auto loop = writer_.Add("VERTEX_LOOP(''," + Reference(pole) + ')');
    bounds.push_back(
        writer_.Add("FACE_BOUND(''," + Reference(loop) + ",.T.)"));
  }
  const auto surface = Surface(face);
  // On the inner sheet of a STEP torus, du x dv points into the tube.
  const bool same_sense =
      (face.natural_sense != reversed_[index]) != IsInnerSpindle(face);
  const auto result =
      writer_.Add("ADVANCED_FACE(''," + References(bounds) + "," +
                  Reference(surface) + ',' + Logical(same_sense) + ')');
  ++statistics_.faces;
  const auto* node = model_.FindNode(face.source->face);
  written_faces_.emplace_back(result, node ? node->colour : std::nullopt);
  written_keys_.push_back(node ? node->display_key : std::nullopt);
  if (solid_ && face.cylinder) AddCylinder(result, face, !same_sense);
  return Result<Id>::Ok(result);
}
void BodyWriter::AddCylinder(Id id, const FaceData& face, bool is_hole) {
  const auto& cylinder = *face.cylinder;
  CylinderFace result{id,
                      cylinder.origin,
                      cylinder.axis,
                      cylinder.radius,
                      std::numeric_limits<double>::infinity(),
                      -std::numeric_limits<double>::infinity(),
                      is_hole};
  const auto include = [&](Vector3 point) {
    const double height = (point.x - cylinder.origin.x) * cylinder.axis.x +
                          (point.y - cylinder.origin.y) * cylinder.axis.y +
                          (point.z - cylinder.origin.z) * cylinder.axis.z;
    result.low = std::min(result.low, height);
    result.high = std::max(result.high, height);
  };
  for (const auto& loop : face.source->loops)
    for (const auto& fin : loop.fins) {
      // A closed edge can be without vertices.
      const auto curve = Basis(fin.curve);
      if (!curve.ok()) continue;
      for (const double parameter :
           {fin.start, std::midpoint(fin.start, fin.end), fin.end}) {
        const auto point = EvaluateCurve(curve.value()->payload, parameter);
        if (point.ok()) include(point.value().position);
      }
    }
  if (result.low < result.high) written_cylinders_.push_back(result);
}
Result<BodyShape> BodyWriter::Faces() {
  if (!body_.wires.empty())
    return Result<BodyShape>::Err(
        Error(body_.topology.boundary.body, ErrorCode::kUnsupportedFormat,
              "Mixed face and wire geometry is not yet supported"));
  const auto prepared = PrepareFaces();
  if (!prepared.ok()) return Result<BodyShape>::Err(prepared.error());
  const auto links = CheckVertexLinks();
  if (!links.ok()) return Result<BodyShape>::Err(links.error());
  const auto oriented = OrientFaces();
  if (!oriented.ok()) return Result<BodyShape>::Err(oriented.error());
  if (solid_) {
    const auto solid = CheckSolid();
    if (!solid.ok()) return Result<BodyShape>::Err(solid.error());
  }
  std::vector<Id> shells;
  for (const auto& component : components_) {
    std::vector<Id> faces;
    for (const auto index : component.faces) {
      const auto face = Face(index);
      if (!face.ok()) return Result<BodyShape>::Err(face.error());
      faces.push_back(face.value());
    }
    shells.push_back(writer_.Add(
        std::string(component.closed ? "CLOSED_SHELL" : "OPEN_SHELL") + "(''," +
        References(faces) + ')'));
    ++statistics_.shells;
  }
  if (vertices_.size() + singular_vertices_.size() != points_.size())
    return Result<BodyShape>::Err(
        Error(body_.topology.boundary.body, ErrorCode::kUnsupportedFormat,
              "Body contains vertices outside its exported face boundaries"));
  if (solid_) {
    const auto name =
        '(' + Quote(options_.product_name) + ',' + Reference(shells.front());
    // The normals of all shells point away from the material.
    std::vector<Id> voids;
    for (std::size_t i = 1; i < shells.size(); ++i)
      voids.push_back(writer_.Add("ORIENTED_CLOSED_SHELL('',*," +
                                  Reference(shells[i]) + ",.T.)"));
    const auto solid =
        writer_.Add(voids.empty() ? "MANIFOLD_SOLID_BREP" + name + ')'
                                  : "BREP_WITH_VOIDS" + name + ',' +
                                        References(voids) + ')');
    statistics_.solids = 1;
    const std::array<Id, 1> items{solid};
    return writer_.Shape("ADVANCED_BREP_SHAPE_REPRESENTATION", items,
                          statistics_);
  }
  const auto surface =
      writer_.Add("SHELL_BASED_SURFACE_MODEL(''," + References(shells) + ')');
  const std::array<Id, 1> items{surface};
  return writer_.Shape("MANIFOLD_SURFACE_SHAPE_REPRESENTATION", items,
                        statistics_);
}
Result<BodyShape> BodyWriter::Wires() {
  if (solid_)
    return Result<BodyShape>::Err(
        Error(body_.topology.boundary.body, ErrorCode::kUnsupportedFormat,
              "Solid body has no exportable faces"));
  if (body_.wires.empty()) {
    if (body_.vertices.empty())
      return Result<BodyShape>::Err(
          Error(body_.topology.boundary.body, ErrorCode::kUnsupportedFormat,
                "Empty body has no STEP representation"));
    std::vector<Id> points;
    for (const auto& vertex : body_.vertices)
      points.push_back(writer_.Point(vertex.position));
    const auto geometry =
        writer_.Add("GEOMETRIC_CURVE_SET(''," + References(points) + ')');
    const std::array<Id, 1> items{geometry};
    return writer_.Shape(
        "GEOMETRICALLY_BOUNDED_WIREFRAME_SHAPE_REPRESENTATION", items,
        statistics_);
  }
  std::vector<Id> sets;
  for (const auto& wire : body_.wires) {
    const auto edge = Edge(wire.use.edge, wire.use.curve, wire.use.start_vertex,
                           wire.use.end_vertex, wire.start, wire.end);
    if (!edge.ok()) return Result<BodyShape>::Err(edge.error());
    sets.push_back(writer_.Add("CONNECTED_EDGE_SET('',(" +
                               Reference(edge.value()) + "))"));
  }
  if (vertices_.size() != points_.size())
    return Result<BodyShape>::Err(
        Error(body_.topology.boundary.body, ErrorCode::kUnsupportedFormat,
              "Mixed wire edges and isolated vertices are not yet supported"));
  const auto wires =
      writer_.Add("EDGE_BASED_WIREFRAME_MODEL(''," + References(sets) + ')');
  const std::array<Id, 1> items{wires};
  return writer_.Shape("EDGE_BASED_WIREFRAME_SHAPE_REPRESENTATION", items,
                        statistics_);
}
Result<BodyShape> BodyWriter::Build() {
  const auto* node = model_.FindNode(body_.topology.boundary.body);
  if (!node)
    return Result<BodyShape>::Err(Error(body_.topology.boundary.body,
                                           ErrorCode::kInvalidRecord,
                                           "Body is unavailable"));
  for (const auto& reference : node->references)
    if (reference.field == "child" && reference.target.value)
      return Result<BodyShape>::Err(
          Error(node->id, ErrorCode::kUnsupportedFormat,
                "Compound body export needs explicit child grouping"));
  if (body_.topology.boundary.kind == BodyKind::kGeneral)
    return Result<BodyShape>::Err(
        Error(node->id, ErrorCode::kUnsupportedFormat,
              "General body export is not yet supported"));
  if (body_.topology.boundary.kind == BodyKind::kWire && !body_.faces.empty())
    return Result<BodyShape>::Err(Error(node->id, ErrorCode::kInvalidRecord,
                                           "Wire body contains face geometry"));
  if (body_.topology.boundary.kind == BodyKind::kSheet && body_.faces.empty())
    return Result<BodyShape>::Err(Error(node->id,
                                           ErrorCode::kUnsupportedFormat,
                                           "Sheet body has no face geometry"));
  solid_ = body_.topology.boundary.kind == BodyKind::kSolid;
  for (const auto& vertex : body_.vertices)
    points_.emplace(vertex.vertex.value, vertex.position);
  if (!points_.empty()) {
    // The volume errors grow with the distance from this point.
    auto low = points_.begin()->second, high = low;
    for (const auto& [id, p] : points_) {
      low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
      high = {std::max(high.x, p.x), std::max(high.y, p.y),
              std::max(high.z, p.z)};
    }
    volume_origin_ = {std::midpoint(low.x, high.x),
                      std::midpoint(low.y, high.y),
                      std::midpoint(low.z, high.z)};
  } else {
    for (const auto& face : body_.faces) {
      if (face.loops.empty() || face.loops.front().fins.empty()) continue;
      const auto& fin = face.loops.front().fins.front();
      const auto basis = Basis(fin.curve);
      if (!basis.ok()) continue;
      const auto point = EvaluateCurve(basis.value()->payload, fin.start);
      if (!point.ok()) continue;
      volume_origin_ = point.value().position;
      break;
    }
  }
  auto shape = body_.faces.empty() ? Wires() : Faces();
  if (!shape.ok()) return shape;
  auto value = std::move(shape).value();
  value.faces = std::move(written_faces_);
  value.face_keys = std::move(written_keys_);
  value.cylinders = std::move(written_cylinders_);
  return Result<BodyShape>::Ok(std::move(value));
}
}  // namespace
namespace {
// Trims of splines are stored with fewer digits than their knots. A limit just
// beside a knot would leave a span of almost no length. The limits of a
// complete circle can be more than a turn apart because of rounding.
void SnapIntervals(const Model& model, BodyGeometryBinding& body) {
  constexpr unsigned kMaxTrimDepth = 64;
  constexpr double kTurn = 2 * std::numbers::pi;
  const auto basis = [&](NodeId id) -> const GeometryPayload* {
    for (unsigned depth = 0; depth < kMaxTrimDepth; ++depth) {
      const auto *node = model.FindNode(id);
      if (!node || !node->geometry)
        return nullptr;
      const auto &payload = model.geometry()[*node->geometry].payload;
      const auto *trim = std::get_if<TrimmedCurveGeometry>(&payload);
      if (!trim) return &payload;
      id = trim->basis_curve;
    }
    return nullptr;
  };
  for (auto &face : body.faces)
    for (auto &loop : face.loops)
      for (auto &fin : loop.fins) {
        const auto* payload = basis(fin.curve);
        if (!payload) continue;
        if (std::holds_alternative<CircleGeometry>(*payload) ||
            std::holds_alternative<EllipseGeometry>(*payload)) {
          // The same limits for both directions of an edge.
          const bool forward = fin.start < fin.end;
          auto& low = forward ? fin.start : fin.end;
          auto& high = forward ? fin.end : fin.start;
          if (high - low > kTurn && high - low - kTurn <= 1e-12) {
            high = low + kTurn;
            while (high - low > kTurn) high = std::nextafter(high, low);
          }
          continue;
        }
        const auto* curve = std::get_if<NurbsCurveGeometry>(payload);
        if (!curve || curve->axis.knots.empty())
          continue;
        const auto &knots = curve->axis.knots;
        const double limit = 1e-12 * (knots.back() - knots.front());
        const auto snap = [&](double at) {
          for (const double knot : knots)
            if (std::abs(at - knot) <= limit)
              return knot;
          return at;
        };
        const double start = snap(fin.start), end = snap(fin.end);
        if (start == end)
          continue;
        fin.start = start;
        fin.end = end;
      }
}
} // namespace
namespace {
// A plane can have a single point as a border next to its other loops, for
// example where the tip of a cone touches it. The point takes nothing away from
// the face, and STEP has no such border next to others.
void DropPointsInPlanes(const Model& model, BodyGeometryBinding& body) {
  std::map<uint32_t, uint32_t> vertex_of_loop;
  for (const auto& region : body.topology.boundary.regions)
    for (const auto& shell : region.shells)
      for (const auto& face : shell.faces)
        for (const auto& loop : face.loops)
          if (loop.isolated_vertex)
            vertex_of_loop.emplace(loop.loop.value,
                                   loop.isolated_vertex->vertex.value);
  if (vertex_of_loop.empty()) return;
  std::set<uint32_t> dropped;
  for (auto& face : body.faces) {
    const auto* node = model.FindNode(face.surface);
    if (!node || !node->geometry ||
        !std::holds_alternative<PlaneGeometry>(
            model.geometry()[*node->geometry].payload) ||
        std::none_of(face.loops.begin(), face.loops.end(),
                     [](const auto& loop) { return !loop.fins.empty(); }))
      continue;
    std::erase_if(face.loops, [&](const auto& loop) {
      const auto vertex = vertex_of_loop.find(loop.loop.value);
      if (!loop.isolated_vertex || !loop.fins.empty() ||
          vertex == vertex_of_loop.end())
        return false;
      dropped.insert(vertex->second);
      return true;
    });
  }
  if (dropped.empty()) return;
  // Other faces can still use such a vertex.
  for (const auto& face : body.faces)
    for (const auto& loop : face.loops) {
      if (const auto vertex = vertex_of_loop.find(loop.loop.value);
          vertex != vertex_of_loop.end())
        dropped.erase(vertex->second);
      for (const auto& fin : loop.fins) {
        dropped.erase(fin.use.start_vertex.value);
        dropped.erase(fin.use.end_vertex.value);
      }
    }
  std::erase_if(body.vertices, [&](const auto& vertex) {
    return dropped.contains(vertex.vertex.value);
  });
}
Result<BodyShape> BuildBodyOnce(const Model& model,
                                const BodyGeometryBinding& source,
                                const ExportOptions& options,
                                double fine_tolerance, bool replace_splines) {
  auto body = source;
  const double max_edge_tolerance =
      options.use_source_edge_tolerances ? options.max_edge_tolerance : 0;
  SnapIntervals(model, body);
  DropPointsInPlanes(model, body);
  // Known before the expensive certificates of all edges and faces.
  if (body.topology.boundary.kind == BodyKind::kSolid) {
    const auto material = MaterialRegion(body);
    if (!material.ok()) return Result<BodyShape>::Err(material.error());
  }
  uint64_t remaining = options.max_polygon_checks;
  const auto splines =
      RecoverTolerantSplines(model, body, options.tolerance, remaining, nullptr,
                             max_edge_tolerance, replace_splines);
  if (!splines.ok()) return Result<BodyShape>::Err(splines.error());
  std::set<uint32_t> spline_edges;
  for (const auto& edge : splines.value()) spline_edges.insert(edge.edge.value);
  std::map<uint32_t, ParseError> unsupported;
  const auto recovered = RecoverTolerantCircles(
      model, body, options.tolerance, options.use_source_edge_tolerances,
      remaining, spline_edges, &unsupported);
  if (!recovered.ok()) return Result<BodyShape>::Err(recovered.error());
  std::vector<IntersectionCurveRecovery> traces;
  if (!unsupported.empty()) {
    std::set<uint32_t> edges;
    for (const auto &[edge, error] : unsupported)
      edges.insert(edge);
    auto traced =
        RecoverTolerantSplines(model, body, options.tolerance, remaining,
                               &edges, max_edge_tolerance, replace_splines);
    if (!traced.ok()) {
      auto error = traced.error();
      if (error.code == ErrorCode::kUnsupportedFormat) {
        error = unsupported.begin()->second;
        error.message += "; traced: " + traced.error().message;
      }
      return Result<BodyShape>::Err(std::move(error));
    }
    traces = std::move(traced).value();
    for (const auto &edge : traces)
      unsupported.erase(edge.edge.value);
    if (!unsupported.empty())
      return Result<BodyShape>::Err(unsupported.begin()->second);
  }
  const auto knot_lines =
      RecoverSplineIntersections(model, body, options.tolerance, remaining);
  if (!knot_lines.ok()) return Result<BodyShape>::Err(knot_lines.error());
  const auto surface_curves =
      RecoverSurfaceCurves(model, body, options.tolerance, remaining,
                           replace_splines, max_edge_tolerance);
  if (!surface_curves.ok())
    return Result<BodyShape>::Err(surface_curves.error());
  std::set<uint32_t> knot_edges;
  for (const auto& edge : knot_lines.value())
    knot_edges.insert(edge.edge.value);
  const auto blend_edges = RecoverBlendEdges(model, body, options.tolerance,
                                             remaining, knot_edges);
  if (!blend_edges.ok()) return Result<BodyShape>::Err(blend_edges.error());
  for (const auto& edge : blend_edges.value())
    knot_edges.insert(edge.edge.value);
  auto intersections =
      RecoverIntersectionCurves(model, body, options.tolerance, remaining,
                                knot_edges, max_edge_tolerance);
  if (!intersections.ok())
    return Result<BodyShape>::Err(intersections.error());
  auto curves = std::move(intersections).value();
  curves.insert(curves.end(), splines.value().begin(), splines.value().end());
  curves.insert(curves.end(), traces.begin(), traces.end());
  curves.insert(curves.end(), knot_lines.value().begin(),
                knot_lines.value().end());
  curves.insert(curves.end(), surface_curves.value().begin(),
                surface_curves.value().end());
  curves.insert(curves.end(), blend_edges.value().begin(),
                blend_edges.value().end());
  const auto build = [&](const BodyGeometryBinding& binding) {
    // Most volumes are clear from coarse bounds, which take much less time.
    constexpr std::array<unsigned, 4> kRefinements{0, 1, 2, 4};
    auto shape = Result<BodyShape>::Err({ErrorCode::kUnsupportedFormat, 0, ""});
    ProvenSurfaces proven;
    for (const unsigned refinement : kRefinements) {
      BodyWriter writer(model, binding, options, recovered.value(), remaining,
                        curves, refinement, fine_tolerance, &proven);
      shape = writer.Build();
      if (shape.ok() || !writer.unresolved_volume()) break;
    }
    return shape;
  };
  if (recovered.value().empty() && curves.empty()) return build(body);
  auto normalized = body;
  std::map<uint32_t, const FinParameterInterval*> intersection_uses;
  std::set<uint32_t> coarse;
  for (const auto& edge : curves) {
    if (!edge.own.empty()) coarse.insert(edge.edge.value);
    for (const auto& use : edge.uses)
      intersection_uses.emplace(use.fin.value, &use);
  }
  for (auto& face : normalized.faces)
    for (auto& loop : face.loops)
      for (auto& fin : loop.fins) {
        const auto found = intersection_uses.find(fin.use.fin.value);
        if (found == intersection_uses.end()) continue;
        fin.curve =
            coarse.contains(fin.use.edge.value) ? fin.use.fin : fin.use.edge;
        fin.start = found->second->start;
        fin.end = found->second->end;
        fin.use.fin_curve = {};
      }
  std::map<uint32_t, std::pair<NodeId, const CircularEdgeRecovery::Use*>> uses;
  for (const auto& edge : recovered.value())
    for (const auto& use : edge.uses)
      uses.emplace(use.fin.value, std::pair{edge.curve, &use});
  for (auto& face : normalized.faces)
    for (auto& loop : face.loops)
      for (auto& fin : loop.fins) {
        const auto found = uses.find(fin.use.fin.value);
        if (found == uses.end()) continue;
        fin.curve = found->second.first;
        fin.start = found->second.second->first;
        fin.end = found->second.second->last;
        fin.use.fin_curve = {};
      }
  return build(normalized);
}
}  // namespace
Result<BodyShape> BuildBody(const Model& model,
                            const BodyGeometryBinding& source,
                            const ExportOptions& options,
                            double fine_tolerance) {
  auto shape = BuildBodyOnce(model, source, options, fine_tolerance, false);
  if (shape.ok() || shape.error().code != ErrorCode::kUnsupportedFormat ||
      !HasUnsupportedSplines(model, source))
    return shape;
  // Exact curves are only possible on some faces.
  return BuildBodyOnce(model, source, options, fine_tolerance, true);
}
}  // namespace openswstep::internal
