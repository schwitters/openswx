// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "spline_sweep.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

#include "nurbs_wire.h"
#include "openparasolid/evaluate.h"

namespace openswstep::internal {
namespace {
using namespace openparasolid;
using Vector = std::array<long double, 3>;
Vector Difference(Vector3 a, Vector3 b) {
  return {static_cast<long double>(a.x) - b.x,
          static_cast<long double>(a.y) - b.y,
          static_cast<long double>(a.z) - b.z};
}
long double Dot(const Vector& a, Vector3 b) {
  return a[0] * b.x + a[1] * b.y + a[2] * b.z;
}
long double Distance(Vector3 a, Vector3 b) {
  const auto q = Difference(a, b);
  return std::hypot(q[0], q[1], q[2]);
}
Vector3 Control(const NurbsCurveGeometry& c, std::size_t i) {
  const auto at = i * c.controls.dimension;
  const long double w = c.controls.rational ? c.controls.values[at + 3] : 1;
  return {static_cast<double>(c.controls.values[at] / w),
          static_cast<double>(c.controls.values[at + 1] / w),
          static_cast<double>(c.controls.values[at + 2] / w)};
}
bool SameBasis(const NurbsCurveGeometry& a, const NurbsCurveGeometry& b) {
  return a.axis.degree == b.axis.degree &&
         a.axis.control_count == b.axis.control_count &&
         a.axis.knots == b.axis.knots &&
         a.axis.multiplicities == b.axis.multiplicities &&
         a.controls.rational == b.controls.rational &&
         a.controls.dimension == (a.controls.rational ? 4 : 3) &&
         b.controls.dimension == a.controls.dimension;
}
ParseError Unsupported(const char* message) {
  return {ErrorCode::kUnsupportedFormat, 0, message};
}
ParseError Limit() {
  return {ErrorCode::kResourceLimit, 0,
          "Spline sweep control check limit exceeded"};
}
bool Spend(uint64_t& remaining) {
  if (!remaining) return false;
  --remaining;
  return true;
}
Vector3 Shift(Vector3 p, Vector3 d, double v) {
  return {static_cast<double>(std::fma(static_cast<long double>(v), d.x, p.x)),
          static_cast<double>(std::fma(static_cast<long double>(v), d.y, p.y)),
          static_cast<double>(std::fma(static_cast<long double>(v), d.z, p.z))};
}
}  // namespace
static Result<SplineSweepPatch> RecognizeRectangularSplineSweepPatch(
    const Model& model, NodeId surface, std::span<const PlanarCurve> curves,
    bool natural_sense, double tolerance, uint64_t& remaining_checks) {
  using Return = Result<SplineSweepPatch>;
  if (!std::isfinite(tolerance) || tolerance <= 0)
    return Return::Err({ErrorCode::kInvalidOptions, 0,
                        "Spline sweep requires a positive finite tolerance"});
  const auto* node = model.FindNode(surface);
  const auto* swept = node && node->geometry
                          ? std::get_if<SweptSurfaceGeometry>(
                                &model.geometry()[*node->geometry].payload)
                          : nullptr;
  const auto* section_node = swept ? model.FindNode(swept->section) : nullptr;
  const auto* section =
      section_node && section_node->geometry
          ? std::get_if<NurbsCurveGeometry>(
                &model.geometry()[*section_node->geometry].payload)
          : nullptr;
  if (!section || curves.size() != 4 ||
      section->controls.dimension != (section->controls.rational ? 4 : 3) ||
      section->axis.closed || section->axis.periodic ||
      (section->axis.degree != 2 && section->axis.degree != 3))
    return Return::Err(
        Unsupported("Spline sweeps require an open "
                    "quadratic/cubic section and four edges"));
  std::array<const NurbsCurveGeometry*, 4> profiles{};
  std::array<double, 4> displacement{};
  double low_u = 0, high_u = 0;
  unsigned count = 0;
  for (std::size_t i = 0; i < curves.size(); ++i) {
    const auto& c = curves[i];
    if (!c.geometry || !std::isfinite(c.start) || !std::isfinite(c.end) ||
        c.start == c.end)
      return Return::Err(
          Unsupported("Spline sweep boundary interval is invalid"));
    profiles[i] = std::get_if<NurbsCurveGeometry>(c.geometry);
    if (!profiles[i]) {
      if (!std::holds_alternative<LineGeometry>(*c.geometry))
        return Return::Err(
            Unsupported("Spline sweep boundaries require LINE/B_CURVE"));
      continue;
    }
    const auto first = std::min(c.start, c.end),
               last = std::max(c.start, c.end);
    if (!SameBasis(*section, *profiles[i]) ||
        (count && (first != low_u || last != high_u)))
      return Return::Err(
          Unsupported("Spline sweep profiles require the same "
                      "source knot basis and interval"));
    low_u = first;
    high_u = last;
    ++count;
  }
  if (count != 2 || (profiles[0] != nullptr) == (profiles[1] != nullptr) ||
      (profiles[0] != nullptr) != (profiles[2] != nullptr))
    return Return::Err(Unsupported(
        "Spline sweep boundary must alternate profiles and generators"));
  const auto source =
      RestrictNurbsWire(*section, low_u, high_u, remaining_checks);
  if (!source.ok()) return Return::Err(source.error());
  SplineSweepPatch result;
  result.profile = source.value();
  result.sweep = swept->sweep;
  if (section->axis.multiplicities.front() != section->axis.degree + 1 ||
      section->axis.multiplicities.back() != section->axis.degree + 1)
    return Return::Err(Unsupported(
        "Spline sweep inversion requires a clamped source profile"));
  const auto valid =
      EvaluateSurface(model, surface, section->axis.knots.front(), 0);
  if (!valid.ok()) return Return::Err(valid.error());
  // The inverse's transverse monotonicity certificate excludes a folded or
  // singular support over the source domain. Binding has its own sample checks.
  const auto inverse =
      InvertSurface(model, surface, valid.value().position, tolerance);
  if (!inverse.ok()) return Return::Err(inverse.error());
  const long double norm2 =
      Dot({swept->sweep.x, swept->sweep.y, swept->sweep.z}, swept->sweep);
  result.lower = std::numeric_limits<double>::infinity();
  result.upper = -result.lower;
  for (std::size_t i = 0; i < curves.size(); ++i) {
    if (!profiles[i]) continue;
    const auto selected =
        RestrictNurbsWire(*profiles[i], low_u, high_u, remaining_checks);
    if (!selected.ok()) return Return::Err(selected.error());
    if (!SameBasis(result.profile, selected.value()))
      return Return::Err(
          Unsupported("Restricted sweep profile bases disagree"));
    const long double v = Dot(Difference(Control(selected.value(), 0),
                                         Control(result.profile, 0)),
                              swept->sweep) /
                          norm2;
    if (!std::isfinite(v) || std::abs(v) > std::numeric_limits<double>::max())
      return Return::Err(
          Unsupported("Spline sweep displacement is unrepresentable"));
    displacement[i] = static_cast<double>(v);
    for (std::size_t j = 0; j < result.profile.axis.control_count; ++j) {
      if (!Spend(remaining_checks)) return Return::Err(Limit());
      if (result.profile.controls.rational &&
          selected.value().controls.values[4 * j + 3] !=
              result.profile.controls.values[4 * j + 3])
        return Return::Err(
            Unsupported("Rational sweep profiles require identical weights"));
      long double translation_error = Distance(
          Control(selected.value(), j),
          Shift(Control(result.profile, j), swept->sweep, displacement[i]));
      if (result.profile.controls.rational) {
        const auto a = Control(selected.value(), j),
                   b = Control(result.profile, j);
        const auto scale =
            std::max({std::abs(a.x), std::abs(a.y), std::abs(a.z),
                      std::abs(b.x), std::abs(b.y), std::abs(b.z)});
        // Cover dehomogenization, shifted STEP control rounding and the
        // displacement inferred from rounded Cartesian controls.
        translation_error +=
            16 * std::numeric_limits<double>::epsilon() * scale;
      }
      if (translation_error > tolerance)
        return Return::Err(Unsupported(
            "Spline sweep profile is not a constant source translation"));
    }
    result.lower = std::min(result.lower, displacement[i]);
    result.upper = std::max(result.upper, displacement[i]);
  }
  if (!std::isfinite(result.upper - result.lower) ||
      result.upper - result.lower <= tolerance)
    return Return::Err(Unsupported("Spline sweep height is unresolved"));
  const auto first = EvaluateCurve(result.profile, low_u);
  const auto last = EvaluateCurve(result.profile, high_u);
  if (!first.ok()) return Return::Err(first.error());
  if (!last.ok()) return Return::Err(last.error());
  const std::array<Vector3, 4> corners{
      Shift(first.value().position, swept->sweep, result.lower),
      Shift(last.value().position, swept->sweep, result.lower),
      Shift(last.value().position, swept->sweep, result.upper),
      Shift(first.value().position, swept->sweep, result.upper)};
  std::array<unsigned, 4> starts{}, ends{};
  for (std::size_t i = 0; i < curves.size(); ++i) {
    for (unsigned end = 0; end < 2; ++end) {
      if (!Spend(remaining_checks)) return Return::Err(Limit());
      const auto sample = EvaluateCurve(*curves[i].geometry,
                                        end ? curves[i].end : curves[i].start);
      if (!sample.ok()) return Return::Err(sample.error());
      unsigned matches = 0, index = 0;
      for (unsigned k = 0; k < 4; ++k)
        if (Distance(sample.value().position, corners[k]) <= tolerance) {
          ++matches;
          index = k;
        }
      if (matches != 1)
        return Return::Err(
            Unsupported("Spline sweep corners are ambiguous or inconsistent"));
      (end ? ends : starts)[i] = index;
    }
    const auto delta = (ends[i] + 4 - starts[i]) % 4;
    if (delta != (natural_sense ? 1u : 3u) ||
        (profiles[i] && (starts[i] / 2 != ends[i] / 2)) ||
        (!profiles[i] && ((starts[i] + ends[i]) != 3)))
      return Return::Err(Unsupported(
          "Spline sweep loop does not bound one oriented parameter rectangle"));
  }
  for (std::size_t i = 0; i < curves.size(); ++i)
    if (ends[i] != starts[(i + 1) % 4])
      return Return::Err(
          Unsupported("Spline sweep parameter boundary is not closed"));
  return Return::Ok(std::move(result));
}
Result<SplineSweepPatch> RecognizeSplineSweepPatch(
    const Model& model, NodeId surface, std::span<const PlanarCurve> curves,
    bool natural_sense, double tolerance, uint64_t& remaining_checks) {
  auto rectangle = RecognizeRectangularSplineSweepPatch(
      model, surface, curves, natural_sense, tolerance, remaining_checks);
  if (rectangle.ok() || rectangle.error().code != ErrorCode::kUnsupportedFormat)
    return rectangle;
  return RecognizeSplineSweepStrip(model, surface, curves, natural_sense,
                                   tolerance, remaining_checks);
}
Result<long double> SplineSweepVolume6(const SplineSweepPatch& patch,
                                       Vector3 origin,
                                       uint64_t& remaining_checks,
                                       long double* error) {
  using Return = Result<long double>;
  if (error) *error = 0;
  if (!patch.height_controls.empty()) {
    if (!error)
      return Return::Err(
          Unsupported("Variable sweep flux requires its error bound"));
    const auto flux = SplineSweepStripVolume6(patch, origin, remaining_checks);
    if (!flux.ok()) return Return::Err(flux.error());
    *error = flux.value().error;
    return Return::Ok(flux.value().value);
  }
  if (patch.profile.controls.rational) {
    if (!error)
      return Return::Err(Unsupported(
          "Rational sweep flux requires its certified error bound"));
    const auto integral = RationalCurveIntegral(patch.profile, origin,
                                                patch.sweep, remaining_checks);
    if (!integral.ok()) return Return::Err(integral.error());
    const long double height =
        2 * (static_cast<long double>(patch.upper) - patch.lower);
    if (!std::isfinite(height) || height <= 0)
      return Return::Err(Unsupported("Rational sweep height is invalid"));
    *error = std::nextafter(height * integral.value().error,
                            std::numeric_limits<long double>::infinity());
    const auto value = height * integral.value().value;
    *error += 8 * std::numeric_limits<long double>::epsilon() * std::abs(value);
    if (!std::isfinite(value) || !std::isfinite(*error))
      return Return::Err(Unsupported("Rational sweep flux is unrepresentable"));
    return Return::Ok(value);
  }
  const auto& profile = patch.profile;
  if ((profile.axis.degree != 2 && profile.axis.degree != 3) ||
      profile.controls.rational || profile.controls.dimension != 3 ||
      profile.axis.knots.size() < 2 || !std::isfinite(patch.lower) ||
      !std::isfinite(patch.upper) || patch.upper <= patch.lower)
    return Return::Err(
        Unsupported("Spline sweep flux requires a certified polynomial patch"));
  long double integral = 0;
  for (std::size_t i = 0; i + 1 < profile.axis.knots.size(); ++i) {
    const auto span =
        RestrictNurbsWire(profile, profile.axis.knots[i],
                          profile.axis.knots[i + 1], remaining_checks);
    if (!span.ok()) return Return::Err(span.error());
    std::array<Vector, 4> p;
    const auto degree = span.value().axis.degree;
    for (unsigned j = 0; j <= degree; ++j)
      p[j] = Difference(Control(span.value(), j), origin);
    const uint64_t cost = degree == 2 ? 3 : 6;
    if (remaining_checks < cost) return Return::Err(Limit());
    remaining_checks -= cost;
    const auto cross = [&](unsigned a, unsigned b) {
      return Dot({p[a][1] * p[b][2] - p[a][2] * p[b][1],
                  p[a][2] * p[b][0] - p[a][0] * p[b][2],
                  p[a][0] * p[b][1] - p[a][1] * p[b][0]},
                 patch.sweep);
    };
    if (degree == 2)
      integral += (2 * cross(0, 1) + cross(0, 2) + 2 * cross(1, 2)) / 3;
    else
      integral += (6 * cross(0, 1) + 3 * cross(0, 2) + cross(0, 3) +
                   3 * cross(1, 2) + 3 * cross(1, 3) + 6 * cross(2, 3)) /
                  10;
    if (!std::isfinite(integral))
      return Return::Err(
          Unsupported("Spline sweep polynomial integral is unrepresentable"));
  }
  const long double value =
      2 * (static_cast<long double>(patch.upper) - patch.lower) * integral;
  if (!std::isfinite(value))
    return Return::Err(
        Unsupported("Spline sweep surface flux is unrepresentable"));
  return Return::Ok(value);
}
Result<NurbsSurfaceGeometry> SweepAsNurbs(
    const SweptSurfaceGeometry& sweep, const GeometryPayload& section,
    std::span<const std::vector<PlanarCurve>> loops, double tolerance) {
  using Return = Result<NurbsSurfaceGeometry>;
  const auto failure = [](const char* message) {
    return Return::Err({ErrorCode::kUnsupportedFormat, 0, message});
  };
  NurbsCurveGeometry curve;
  std::optional<EllipseGeometry> ellipse;
  if (const auto* conic = std::get_if<EllipseGeometry>(&section))
    ellipse = *conic;
  else if (const auto* circle = std::get_if<CircleGeometry>(&section))
    // Swept at an angle to its normal, or the surface would be a cylinder.
    ellipse = {circle->center, circle->normal, circle->x_axis, circle->radius,
               circle->radius};
  if (const auto* spline = std::get_if<NurbsCurveGeometry>(&section)) {
    curve = *spline;
  } else if (ellipse) {
    // Four quarters, each with the corner of its tangents.
    const auto &c = ellipse->center, &n = ellipse->normal, &x = ellipse->x_axis;
    const Vector3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z,
                    n.x * x.y - n.y * x.x};
    const double a = ellipse->major_radius, b = ellipse->minor_radius;
    constexpr std::array<std::array<int, 2>, 9> kCorners{{{1, 0},
                                                          {1, 1},
                                                          {0, 1},
                                                          {-1, 1},
                                                          {-1, 0},
                                                          {-1, -1},
                                                          {0, -1},
                                                          {1, -1},
                                                          {1, 0}}};
    curve.axis.degree = 2;
    curve.axis.control_count = 9;
    curve.axis.knots = {0, 1, 2, 3, 4};
    curve.axis.multiplicities = {3, 2, 2, 2, 3};
    curve.controls.dimension = 4;
    curve.controls.rational = true;
    for (std::size_t i = 0; i < kCorners.size(); ++i) {
      const double w = i % 2 ? std::numbers::sqrt2 / 2 : 1,
                   p = a * kCorners[i][0], q = b * kCorners[i][1];
      curve.controls.values.insert(
          curve.controls.values.end(),
          {w * (c.x + p * x.x + q * y.x), w * (c.y + p * x.y + q * y.y),
           w * (c.z + p * x.z + q * y.z), w});
    }
  } else {
    return failure("Sweep section has no B-spline form");
  }
  const std::size_t dimension = curve.controls.dimension,
                    count = curve.axis.control_count;
  if (dimension != (curve.controls.rational ? 4u : 3u) ||
      curve.controls.values.size() != count * dimension ||
      curve.axis.knots.size() < 2)
    return failure("Sweep section is invalid");
  // The heights along the sweep are only sampled. A boundary that leaves the
  // surface fails the check of the face.
  const auto& d = sweep.sweep;
  const auto heights = [&](const GeometryPayload& geometry, double start,
                           double end, std::array<double, 2>& range) {
    constexpr unsigned kSamples = 256;
    for (unsigned i = 0; i <= kSamples; ++i) {
      const auto at = EvaluateCurve(
          geometry, std::lerp(start, end, static_cast<double>(i) / kSamples));
      if (!at.ok()) return false;
      const auto& p = at.value().position;
      const double height = p.x * d.x + p.y * d.y + p.z * d.z;
      range = {std::min(range[0], height), std::max(range[1], height)};
    }
    return true;
  };
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  std::array<double, 2> base{kInfinity, -kInfinity}, top = base;
  if (!heights(GeometryPayload{curve}, curve.axis.knots.front(),
               curve.axis.knots.back(), base))
    return failure("Sweep section cannot be evaluated");
  for (const auto& loop : loops)
    for (const auto& edge : loop)
      if (!heights(*edge.geometry, edge.start, edge.end, top))
        return failure("Sweep boundary cannot be evaluated");
  const double margin = (top[1] - top[0]) / 16 + 4 * tolerance,
               low = top[0] - base[1] - margin,
               high = top[1] - base[0] + margin;
  if (!std::isfinite(low) || !std::isfinite(high) || !(low < high))
    return failure("Sweep boundary has no extent");
  NurbsSurfaceGeometry out;
  out.u = curve.axis;
  out.v.degree = 1;
  out.v.control_count = 2;
  out.v.knots = {low, high};
  out.v.multiplicities = {2, 2};
  out.controls.dimension = curve.controls.dimension;
  out.controls.rational = curve.controls.rational;
  for (std::size_t i = 0; i < count; ++i) {
    const auto* p = &curve.controls.values[i * dimension];
    const double w = curve.controls.rational ? p[3] : 1;
    for (const double v : {low, high}) {
      out.controls.values.insert(
          out.controls.values.end(),
          {p[0] + w * v * d.x, p[1] + w * v * d.y, p[2] + w * v * d.z});
      if (curve.controls.rational) out.controls.values.push_back(w);
    }
  }
  return Return::Ok(std::move(out));
}
namespace {
// A part of an ellipse as a rational B-curve in the same direction.
std::optional<NurbsCurveGeometry> EllipticArc(const EllipseGeometry& ellipse,
                                              double first, double last) {
  constexpr double kPi = std::numbers::pi, kRounding = 1e-9;
  if (!(first < last) || !(last - first <= 2 * kPi + kRounding))
    return std::nullopt;
  const auto &c = ellipse.center, &n = ellipse.normal, &x = ellipse.x_axis;
  const Vector3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z,
                  n.x * x.y - n.y * x.x};
  // Arcs up to a quarter, each with the corner of its tangents.
  const auto arcs =
      static_cast<uint32_t>(std::ceil((last - first) / (kPi / 2) - kRounding));
  const double half = (last - first) / arcs / 2, weight = std::cos(half);
  NurbsCurveGeometry out;
  out.axis.degree = 2;
  out.axis.control_count = 2 * arcs + 1;
  for (uint32_t i = 0; i <= arcs; ++i) {
    out.axis.knots.push_back(i == arcs ? last : first + 2 * i * half);
    out.axis.multiplicities.push_back(i == 0 || i == arcs ? 3 : 2);
  }
  out.controls.dimension = 4;
  out.controls.rational = true;
  for (uint32_t i = 0; i < out.axis.control_count; ++i) {
    const double angle = first + i * half, w = i % 2 ? weight : 1,
                 p = ellipse.major_radius * std::cos(angle),
                 q = ellipse.minor_radius * std::sin(angle);
    out.controls.values.insert(
        out.controls.values.end(),
        {w * c.x + p * x.x + q * y.x, w * c.y + p * x.y + q * y.y,
         w * c.z + p * x.z + q * y.z, w});
  }
  return out;
}
}  // namespace
Result<NurbsSurfaceGeometry> SpunAsNurbs(
    const SpunSurfaceGeometry& spun, const GeometryPayload& profile,
    std::span<const std::vector<PlanarCurve>> loops, double tolerance) {
  using Return = Result<NurbsSurfaceGeometry>;
  constexpr double kPi = std::numbers::pi;
  const auto failure = [](const char* message) {
    return Return::Err({ErrorCode::kUnsupportedFormat, 0, message});
  };
  const auto* curve = std::get_if<NurbsCurveGeometry>(&profile);
  std::optional<NurbsCurveGeometry> arc;
  if (const auto* ellipse = std::get_if<EllipseGeometry>(&profile);
      ellipse && spun.start_parameter && spun.end_parameter) {
    arc = EllipticArc(*ellipse, *spun.start_parameter, *spun.end_parameter);
    if (arc) curve = &*arc;
  }
  if (!curve) return failure("Spun profile has no B-spline form");
  const std::size_t dimension = curve->controls.dimension,
                    count = curve->axis.control_count;
  if (dimension != (curve->controls.rational ? 4u : 3u) ||
      curve->controls.values.size() != count * dimension ||
      curve->axis.knots.size() < 2)
    return failure("Spun profile is invalid");
  const auto &b = spun.base, &n = spun.axis;
  constexpr double kAxisTolerance = 1e-10;
  if (!(std::abs(std::hypot(n.x, n.y, n.z) - 1) <= kAxisTolerance))
    return failure("Spun axis is no unit vector");
  // The part of a vector across the axis, and this part a quarter turn ahead.
  const auto split = [&](Vector3 d) {
    const double h = d.x * n.x + d.y * n.y + d.z * n.z;
    const Vector3 r{d.x - h * n.x, d.y - h * n.y, d.z - h * n.z};
    return std::pair{r, Vector3{n.y * r.z - n.z * r.y, n.z * r.x - n.x * r.z,
                                n.x * r.y - n.y * r.x}};
  };
  const auto dot = [](Vector3 a, Vector3 c) {
    return a.x * c.x + a.y * c.y + a.z * c.z;
  };
  // Angles are measured from the first point of the profile off the axis. As in
  // SweepAsNurbs(), they are only sampled.
  std::optional<std::pair<Vector3, Vector3>> frame;
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  constexpr unsigned kSamples = 256;
  // Adds the angles along a curve, which starts close to `previous`.
  const auto angles = [&](const GeometryPayload& geometry, double start,
                          double end, std::optional<double>& previous,
                          std::array<double, 2>& range) {
    for (unsigned i = 0; i <= kSamples; ++i) {
      const auto at = EvaluateCurve(
          geometry, std::lerp(start, end, static_cast<double>(i) / kSamples));
      if (!at.ok()) return false;
      const auto& p = at.value().position;
      const auto r = split({p.x - b.x, p.y - b.y, p.z - b.z});
      if (!(std::hypot(r.first.x, r.first.y, r.first.z) > tolerance)) continue;
      if (!frame) frame = r;
      double angle =
          std::atan2(dot(r.first, frame->second), dot(r.first, frame->first));
      if (previous)
        angle = *previous + std::remainder(angle - *previous, 2 * kPi);
      previous = angle;
      range = {std::min(range[0], angle), std::max(range[1], angle)};
    }
    return true;
  };
  std::array<double, 2> own{kInfinity, -kInfinity}, bounds = own;
  std::optional<double> previous;
  if (!angles(GeometryPayload{*curve}, curve->axis.knots.front(),
              curve->axis.knots.back(), previous, own) ||
      !frame)
    return failure("Spun profile cannot be evaluated");
  previous.reset();
  for (const auto& loop : loops)
    for (const auto& edge : loop)
      if (!angles(*edge.geometry, edge.start, edge.end, previous, bounds))
        return failure("Spun boundary cannot be evaluated");
  const double margin = (bounds[1] - bounds[0]) / 16,
               low = bounds[0] - own[1] - margin;
  double high = bounds[1] - own[0] + margin;
  if (!std::isfinite(low) || !std::isfinite(high) || !(low < high))
    return failure("Spun boundary has no extent");
  constexpr double kMaxTurn = 2 * kPi - .01;
  const bool closed = high - low > kMaxTurn;
  if (closed) high = low + 2 * kPi;
  // Arcs up to a quarter, each with the corner of its tangents.
  const auto arcs = static_cast<uint32_t>(std::ceil((high - low) / (kPi / 2)));
  const double half = (high - low) / arcs / 2, weight = std::cos(half);
  NurbsSurfaceGeometry out;
  out.u = curve->axis;
  out.v.degree = 2;
  out.v.control_count = 2 * arcs + 1;
  for (uint32_t i = 0; i <= arcs; ++i) {
    out.v.knots.push_back(i == arcs ? high : low + 2 * i * half);
    out.v.multiplicities.push_back(i == 0 || i == arcs ? 3 : 2);
  }
  out.controls.dimension = 4;
  out.controls.rational = true;
  for (std::size_t i = 0; i < count; ++i) {
    const auto* p = &curve->controls.values[i * dimension];
    const double w = curve->controls.rational ? p[3] : 1;
    const Vector3 d{p[0] - w * b.x, p[1] - w * b.y, p[2] - w * b.z};
    const auto [x, y] = split(d);
    for (uint32_t j = 0; j < out.v.control_count; ++j) {
      // A closed surface ends exactly where it starts.
      const bool again = closed && j + 1 == out.v.control_count;
      const double angle = again ? low : low + j * half, c = std::cos(angle),
                   s = std::sin(angle), k = j % 2 ? weight : 1;
      // The corner is farther from the axis by the inverse of its weight.
      const auto value = [&](double base, double all, double r, double q) {
        return k * (w * base + all - r) + r * c + q * s;
      };
      out.controls.values.insert(
          out.controls.values.end(),
          {value(b.x, d.x, x.x, y.x), value(b.y, d.y, x.y, y.y),
           value(b.z, d.z, x.z, y.z), k * w});
    }
  }
  return Return::Ok(std::move(out));
}
}  // namespace openswstep::internal
