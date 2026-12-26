// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "tolerant_spline.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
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
// A straight curve in the parameter space of a cylinder that is no parameter
// line is a helix. Cubic pieces with its ends and tangents differ from it by at
// most r h^4 / 384 for a turn of h, because its fourth derivative has length r.
std::optional<NurbsCurveGeometry> Helix(const CylinderGeometry& cylinder,
                                        const NurbsCurveGeometry& curve,
                                        double allowance) {
  if (curve.axis.degree != 1 || curve.axis.control_count != 2)
    return std::nullopt;
  const auto& p = curve.controls.values;
  const double turn = p[2] - p[0], rise = p[3] - p[1];
  if (!std::isfinite(rise) || !(std::abs(turn) < 2 * std::numbers::pi))
    return std::nullopt;
  const double count = std::ceil(
      std::abs(turn) * std::pow(cylinder.radius / (384 * allowance), .25));
  if (!(count >= 1 && count <= 4096)) return std::nullopt;
  const auto pieces = static_cast<unsigned>(count);
  const auto n = cylinder.axis, x = cylinder.x_axis, o = cylinder.origin;
  const Vector3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z,
                  n.x * x.y - n.y * x.x};
  const double low = curve.axis.knots.front(), high = curve.axis.knots.back();
  NurbsCurveGeometry out;
  out.axis.degree = 3;
  out.axis.control_count = 3 * pieces + 1;
  out.controls.dimension = 3;
  for (unsigned i = 0; i <= pieces; ++i) {
    const double part = static_cast<double>(i) / pieces,
                 angle = p[0] + part * turn, height = p[1] + part * rise,
                 c = cylinder.radius * std::cos(angle),
                 s = cylinder.radius * std::sin(angle),
                 step = turn / pieces / 3, climb = rise / pieces / 3;
    // The control points before, at and after this end.
    for (const int side : {-1, 0, 1}) {
      if ((!i && side < 0) || (i == pieces && side > 0)) continue;
      const double a = c - side * step * s, b = s + side * step * c,
                   h = height + side * climb;
      out.controls.values.insert(
          out.controls.values.end(),
          {o.x + a * x.x + b * y.x + h * n.x, o.y + a * x.y + b * y.y + h * n.y,
           o.z + a * x.z + b * y.z + h * n.z});
    }
    out.axis.knots.push_back(i == pieces ? high : std::lerp(low, high, part));
    out.axis.multiplicities.push_back(i && i < pieces ? 3 : 4);
  }
  return out;
}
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
// A curve that is one straight piece along U (`along_u`) or V, at the constant
// other parameter `at`.
struct ParameterSegment {
  bool along_u;
  double at, first, last;  // in the direction of the fin
};
std::optional<ParameterSegment> Segment(const NurbsCurveGeometry& curve,
                                        double first, double last) {
  const auto& p = curve.controls.values;
  if (curve.axis.degree != 1 || curve.axis.control_count != 2 ||
      std::min(first, last) != curve.axis.knots.front() ||
      std::max(first, last) != curve.axis.knots.back())
    return std::nullopt;
  const bool along_u = p[1] == p[3];
  if (along_u == (p[0] == p[2])) return std::nullopt;
  ParameterSegment out{along_u, along_u ? p[1] : p[0], p[along_u ? 0 : 1],
                       p[along_u ? 2 : 3]};
  if (first > last) std::swap(out.first, out.last);
  return out;
}
// A straight or circular line of a cylinder. The arc is an exact rational
// spline whose knots are angles.
struct CylinderLine {
  NurbsCurveGeometry curve;
  std::optional<CircleGeometry> circle;
};
std::optional<CylinderLine> OnCylinder(const CylinderGeometry& cylinder,
                                       const ParameterSegment& segment) {
  const auto n = cylinder.axis, x = cylinder.x_axis, o = cylinder.origin;
  const Vector3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z,
                  n.x * x.y - n.y * x.x};
  const double low = std::min(segment.first, segment.last),
               high = std::max(segment.first, segment.last);
  CylinderLine out;
  auto& controls = out.curve.controls;
  auto& axis = out.curve.axis;
  const auto add = [&](double angle, double height, double scale, double w) {
    const double c = cylinder.radius * scale * std::cos(angle),
                 s = cylinder.radius * scale * std::sin(angle);
    controls.values.insert(controls.values.end(),
                           {w * (o.x + c * x.x + s * y.x + height * n.x),
                            w * (o.y + c * x.y + s * y.y + height * n.y),
                            w * (o.z + c * x.z + s * y.z + height * n.z)});
    if (controls.rational) controls.values.push_back(w);
  };
  if (!segment.along_u) {
    controls.dimension = 3;
    axis.degree = 1;
    axis.control_count = 2;
    axis.knots = {low, high};
    axis.multiplicities = {2, 2};
    add(segment.at, low, 1, 1);
    add(segment.at, high, 1, 1);
    return out;
  }
  if (!(high - low < 2 * std::numbers::pi)) return std::nullopt;
  const auto pieces =
      1 + static_cast<unsigned>((high - low) / (std::numbers::pi / 2));
  const double half = (high - low) / pieces / 2, w = std::cos(half);
  controls.dimension = 4;
  controls.rational = true;
  axis.degree = 2;
  axis.control_count = 2 * pieces + 1;
  add(low, segment.at, 1, 1);
  for (unsigned i = 0; i < pieces; ++i) {
    add(low + (2 * i + 1) * half, segment.at, 1 / w, w);
    add(i + 1 == pieces ? high : low + (2 * i + 2) * half, segment.at, 1, 1);
    axis.knots.push_back(low + 2 * i * half);
    axis.multiplicities.push_back(i ? 2 : 3);
  }
  axis.knots.push_back(high);
  axis.multiplicities.push_back(3);
  out.circle = CircleGeometry{
      {o.x + segment.at * n.x, o.y + segment.at * n.y, o.z + segment.at * n.z},
      n,
      x,
      cylinder.radius};
  return out;
}

struct Use {
  const BoundFinGeometry* fin;
  NurbsCurveGeometry curve;              // in space
  std::optional<CircleGeometry> circle;  // the same curve, by angles
  bool on_spline;                        // on a B-surface
  bool approximate;                      // `curve` is not exact
  double first, last;                    // in the direction of the fin
};
Result<std::optional<Use>> Lift(const Model& model, const BoundFinGeometry& fin,
                                double allowance, uint64_t& checks) {
  using Return = Result<std::optional<Use>>;
  const auto* curve = ParameterCurve(model, fin);
  const auto* surface = Object(model, fin.surface);
  if (!curve || !surface) return Return::Ok(std::nullopt);
  Use use{&fin, {}, std::nullopt, false, false, fin.start, fin.end};
  auto lifted = Lifted::Ok(std::nullopt);
  if (const auto* plane = std::get_if<PlaneGeometry>(&surface->payload)) {
    lifted = OnPlane(*plane, *curve);
  } else if (const auto segment = Segment(*curve, fin.start, fin.end);
             !segment) {
    const auto* cylinder = std::get_if<CylinderGeometry>(&surface->payload);
    if (!cylinder) return Return::Ok(std::nullopt);
    use.approximate = true;
    lifted = Lifted::Ok(Helix(*cylinder, *curve, allowance));
  } else {
    // The own parameter of a parameter line is used from here.
    if (const auto* spline =
            std::get_if<NurbsSurfaceGeometry>(&surface->payload)) {
      auto line = ParameterLine(*spline, segment->along_u, segment->at, checks);
      if (!line.ok()) return Return::Err(line.error());
      lifted = Lifted::Ok(std::move(line).value());
    } else if (const auto* cylinder =
                   std::get_if<CylinderGeometry>(&surface->payload)) {
      auto line = OnCylinder(*cylinder, *segment);
      if (!line) return Return::Ok(std::nullopt);
      use.circle = line->circle;
      lifted = Lifted::Ok(std::move(line->curve));
    }
    use.first = segment->first;
    use.last = segment->last;
  }
  if (!lifted.ok()) return Return::Err(lifted.error());
  if (!lifted.value()) return Return::Ok(std::nullopt);
  auto part = RestrictNurbsWire(*lifted.value(), use.first, use.last, checks);
  if (!part.ok()) return Return::Err(part.error());
  use.curve = WithoutStops(std::move(part).value(), allowance);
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
  if (use.circle)
    return Return::Ok(Master{*use.circle, use.first, use.last, forward});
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
  // Part of the tolerance for curves that are not exact.
  const double allowance = tolerance / 1024;
  std::vector<Use> uses;
  for (const auto* fin : fins) {
    auto use = Lift(model, *fin, allowance, checks);
    if (!use.ok()) return Return::Err(use.error());
    if (!use.value()) return Return::Ok(std::nullopt);
    uses.push_back(std::move(*use.value()));
  }
  // Lines first, then circles and the parameter lines of the B-surfaces.
  std::stable_sort(uses.begin(), uses.end(), [](const Use& a, const Use& b) {
    const auto rank = [](const Use& use) {
      return use.curve.axis.control_count == 2 ? 0
             : use.circle                      ? 1
             : use.on_spline                   ? 2
                                               : 3;
    };
    return rank(a) < rank(b);
  });
  std::optional<ParseError> first_error;
  for (const auto& candidate : uses) {
    if (candidate.approximate) continue;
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
                       use.first > use.last, tolerance - allowance, checks);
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
  // Edges on cylinders have a second procedure with an existing curve.
  if (std::any_of(fins.begin(), fins.end(), [&](const auto* fin) {
        const auto* surface = Object(model, fin->surface);
        return surface &&
               std::holds_alternative<CylinderGeometry>(surface->payload);
      }))
    return Return::Ok(std::nullopt);
  return Return::Err(first_error
                         ? *first_error
                         : ParseError{ErrorCode::kUnsupportedFormat, 0,
                                      "Tolerant spline edge is degenerate"});
}
}  // namespace
Result<std::optional<LiftedCurve>> LiftParameterCurve(
    const Model& model, const BoundFinGeometry& fin, double allowance,
    uint64_t& checks) {
  using Return = Result<std::optional<LiftedCurve>>;
  auto use = Lift(model, fin, allowance, checks);
  if (!use.ok()) return Return::Err(use.error());
  if (!use.value()) return Return::Ok(std::nullopt);
  return Return::Ok(LiftedCurve{std::move(use.value()->curve),
                                use.value()->first > use.value()->last});
}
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
