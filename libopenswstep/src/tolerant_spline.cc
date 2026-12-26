// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "tolerant_spline.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>

#include "nurbs_patch.h"
#include "nurbs_wire.h"

namespace openswstep::internal {
namespace {
using namespace openparasolid;
constexpr unsigned kMaxTrimDepth = 64;

const GeometryObject* Object(const Model& model, NodeId id) {
  const auto* node = model.FindNode(id);
  return node && node->geometry ? &model.geometry()[*node->geometry] : nullptr;
}
// The curve of a fin in the parameter space of its surface. Senses do not
// change the course of a curve or its parameter; the ends are compared with the
// vertices later.
const NurbsCurveGeometry* ParameterCurve(const Model& model,
                                         const BoundFinGeometry& fin) {
  auto id = fin.curve;
  for (unsigned depth = 0; depth < kMaxTrimDepth; ++depth) {
    const auto* object = Object(model, id);
    if (!object) return nullptr;
    if (const auto* trim =
            std::get_if<TrimmedCurveGeometry>(&object->payload)) {
      id = trim->basis_curve;
      continue;
    }
    const auto* curve = std::get_if<SurfaceCurveGeometry>(&object->payload);
    if (!curve || curve->surface != fin.surface) return nullptr;
    const auto* basis = Object(model, curve->parameter_curve);
    if (!basis) return nullptr;
    const auto* spline = std::get_if<NurbsCurveGeometry>(&basis->payload);
    if (!spline || spline->controls.rational ||
        spline->controls.dimension != 2 || spline->axis.periodic ||
        spline->axis.closed ||
        spline->controls.values.size() !=
            2 * std::size_t{spline->axis.control_count})
      return nullptr;
    return spline;
  }
  return nullptr;
}
double Length(Vector3 a, Vector3 b) {
  return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}
using Lifted = Result<std::optional<NurbsCurveGeometry>>;
Lifted OnPlane(const PlaneGeometry& plane, NurbsCurveGeometry curve) {
  const auto n = plane.normal, x = plane.x_axis;
  const Vector3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z,
                  n.x * x.y - n.y * x.x};
  const auto uv = std::move(curve.controls.values);
  curve.controls.values.clear();
  curve.controls.dimension = 3;
  for (std::size_t i = 0; i < uv.size(); i += 2)
    curve.controls.values.insert(
        curve.controls.values.end(),
        {plane.origin.x + uv[i] * x.x + uv[i + 1] * y.x,
         plane.origin.y + uv[i] * x.y + uv[i + 1] * y.y,
         plane.origin.z + uv[i] * x.z + uv[i + 1] * y.z});
  return Lifted::Ok(std::move(curve));
}
// `curve` is one straight piece. Its parameter is replaced by the one of the
// surface, `first` and `last` become its ends.
Lifted OnSpline(const NurbsSurfaceGeometry& surface,
                const NurbsCurveGeometry& curve, double& first, double& last,
                uint64_t& checks) {
  const auto& p = curve.controls.values;
  if (curve.axis.degree != 1 || curve.axis.control_count != 2 ||
      std::min(first, last) != curve.axis.knots.front() ||
      std::max(first, last) != curve.axis.knots.back())
    return Lifted::Ok(std::nullopt);
  const bool along_u = p[1] == p[3];
  if (along_u == (p[0] == p[2])) return Lifted::Ok(std::nullopt);
  auto line = ParameterLine(surface, along_u, along_u ? p[1] : p[0], checks);
  if (!line.ok()) return Lifted::Err(line.error());
  const bool backward = first > last;
  first = p[along_u ? 0 : 1];
  last = p[along_u ? 2 : 3];
  if (backward) std::swap(first, last);
  return Lifted::Ok(std::move(line).value());
}
struct Use {
  const BoundFinGeometry* fin;
  NurbsCurveGeometry curve;  // in space
  bool on_spline;            // on a B-surface
  double first, last;        // in the direction of the fin
};
Result<std::optional<Use>> Lift(const Model& model, const BoundFinGeometry& fin,
                                uint64_t& checks) {
  using Return = Result<std::optional<Use>>;
  if (!fin.use.fin_curve.value) return Return::Ok(std::nullopt);
  const auto* curve = ParameterCurve(model, fin);
  const auto* surface = Object(model, fin.surface);
  if (!curve || !surface) return Return::Ok(std::nullopt);
  Use use{&fin, {}, false, fin.start, fin.end};
  auto lifted = Lifted::Ok(std::nullopt);
  if (const auto* plane = std::get_if<PlaneGeometry>(&surface->payload))
    lifted = OnPlane(*plane, *curve);
  else if (const auto* spline =
               std::get_if<NurbsSurfaceGeometry>(&surface->payload))
    lifted = OnSpline(*spline, *curve, use.first, use.last, checks);
  if (!lifted.ok()) return Return::Err(lifted.error());
  if (!lifted.value()) return Return::Ok(std::nullopt);
  auto part = RestrictNurbsWire(*lifted.value(), use.first, use.last, checks);
  if (!part.ok()) return Return::Err(part.error());
  use.curve = std::move(part).value();
  use.on_spline =
      std::holds_alternative<NurbsSurfaceGeometry>(surface->payload);
  return Return::Ok(std::move(use));
}
struct Master {
  GeometryPayload geometry;
  double first, last;
  bool forward;  // sense of the fin that `first` and `last` belong to
};
Result<std::optional<Master>> AsMaster(const Use& use) {
  using Return = Result<std::optional<Master>>;
  const bool forward = use.fin->use.sense == TopologySense::kForward;
  if (use.curve.axis.control_count != 2 || use.curve.controls.rational)
    return Return::Ok(Master{use.curve, use.first, use.last, forward});
  const auto a = EvaluateCurve(GeometryPayload{use.curve}, use.first),
             b = EvaluateCurve(GeometryPayload{use.curve}, use.last);
  if (!a.ok()) return Return::Err(a.error());
  if (!b.ok()) return Return::Err(b.error());
  const auto p = a.value().position, q = b.value().position;
  const double length = Length(p, q);
  if (!(length > 0) || !std::isfinite(length)) return Return::Ok(std::nullopt);
  return Return::Ok(Master{
      LineGeometry{
          p,
          {(q.x - p.x) / length, (q.y - p.y) / length, (q.z - p.z) / length}},
      0, length, forward});
}
Result<std::optional<IntersectionCurveRecovery>> Recover(
    const Model& model, NodeId edge,
    const std::vector<const BoundFinGeometry*>& fins,
    const std::map<uint32_t, Vector3>& vertices, double tolerance,
    uint64_t& checks) {
  using Return = Result<std::optional<IntersectionCurveRecovery>>;
  std::vector<Use> uses;
  for (const auto* fin : fins) {
    auto use = Lift(model, *fin, checks);
    if (!use.ok()) return Return::Err(use.error());
    if (!use.value()) return Return::Ok(std::nullopt);
    uses.push_back(std::move(*use.value()));
  }
  // Lines first, then the parameter lines of the B-surfaces.
  std::stable_sort(uses.begin(), uses.end(), [](const Use& a, const Use& b) {
    const auto rank = [](const Use& use) {
      return use.curve.axis.control_count == 2 ? 0 : use.on_spline ? 1 : 2;
    };
    return rank(a) < rank(b);
  });
  std::optional<ParseError> first_error;
  for (const auto& candidate : uses) {
    const auto master = AsMaster(candidate);
    if (!master.ok()) return Return::Err(master.error());
    if (!master.value()) continue;
    const auto& m = *master.value();
    IntersectionCurveRecovery out{edge, m.geometry, {}};
    std::optional<ParseError> error;
    for (const auto& use : uses) {
      const bool same =
          (use.fin->use.sense == TopologySense::kForward) == m.forward;
      const double first = same ? m.first : m.last,
                   last = same ? m.last : m.first;
      const auto follows =
          FollowsCurve({&m.geometry, first, last}, use.curve,
                       use.first > use.last, tolerance, checks);
      if (!follows.ok()) {
        error = follows.error();
        break;
      }
      for (const auto& [vertex, parameter] :
           {std::pair{use.fin->use.start_vertex, first},
            std::pair{use.fin->use.end_vertex, last}}) {
        const auto found = vertices.find(vertex.value);
        const auto point = EvaluateCurve(m.geometry, parameter);
        if (!point.ok()) return Return::Err(point.error());
        if (found == vertices.end() ||
            Length(point.value().position, found->second) > tolerance)
          error = {ErrorCode::kUnsupportedFormat, 0,
                   "Tolerant spline edge misses its vertices"};
      }
      out.uses.push_back({use.fin->use.fin, first, last});
    }
    if (!error) return Return::Ok(std::move(out));
    if (error->code == ErrorCode::kResourceLimit) return Return::Err(*error);
    if (!first_error) first_error = error;
  }
  return Return::Err(first_error
                         ? *first_error
                         : ParseError{ErrorCode::kUnsupportedFormat, 0,
                                      "Tolerant spline edge is degenerate"});
}
}  // namespace
Result<std::vector<IntersectionCurveRecovery>> RecoverTolerantSplines(
    const Model& model, const BodyGeometryBinding& body, double tolerance,
    uint64_t& remaining_checks) {
  using Return = Result<std::vector<IntersectionCurveRecovery>>;
  std::map<uint32_t, std::vector<const BoundFinGeometry*>> edges;
  for (const auto& face : body.faces)
    for (const auto& loop : face.loops)
      for (const auto& fin : loop.fins)
        edges[fin.use.edge.value].push_back(&fin);
  std::map<uint32_t, Vector3> vertices;
  for (const auto& vertex : body.vertices)
    vertices.emplace(vertex.vertex.value, vertex.position);
  std::vector<IntersectionCurveRecovery> out;
  for (const auto& [id, fins] : edges) {
    if (!std::all_of(fins.begin(), fins.end(), [](const auto* fin) {
          return fin->use.fin_curve.value != 0 &&
                 fin->use.start_vertex != fin->use.end_vertex;
        }))
      continue;
    auto recovered =
        Recover(model, NodeId{id}, fins, vertices, tolerance, remaining_checks);
    if (!recovered.ok())
      return Return::Err({recovered.error().code, recovered.error().offset,
                          "STEP tolerant edge " + std::to_string(id) + ": " +
                              recovered.error().message});
    if (recovered.value()) out.push_back(std::move(*recovered.value()));
  }
  return Return::Ok(std::move(out));
}
}  // namespace openswstep::internal
