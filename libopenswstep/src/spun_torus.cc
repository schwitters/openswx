// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "spun_torus.h"

#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>

#include "openparasolid/evaluate.h"

namespace openswstep::internal {
namespace {
using namespace openparasolid;
using Vec = std::array<long double, 3>;
Vec Components(Vector3 p) { return {p.x, p.y, p.z}; }
Vec Cross(Vec a, Vec b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
          a[0] * b[1] - a[1] * b[0]};
}
long double Dot(Vec a, Vec b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
long double Norm(Vec v) { return std::hypot(v[0], v[1], v[2]); }
Result<SpunTorus> Unsupported(const char* message) {
  return Result<SpunTorus>::Err({ErrorCode::kUnsupportedFormat, 0, message});
}
// The part of a circle on one side of the axis.
enum class Side { kCentre, kOpposite };
// The side of the axis that an arc of a unit circle at the distance `major`
// from the axis covers completely, if it does. `x` and `y` are the parts of the
// axes of the circle along the direction to the centre.
std::optional<Side> CoveredSide(long double first, long double last,
                                long double major, long double x,
                                long double y) {
  constexpr long double kTurn = 2 * std::numbers::pi_v<long double>,
                        kTolerance = 1e-9L;
  if (!(major < 1) || !(first < last) || !(last - first < kTurn))
    return std::nullopt;
  const auto from_centre = [&](long double direction) {
    return std::abs(std::remainder(
        std::midpoint(first, last) - std::atan2(y, x) - direction, kTurn));
  };
  const auto reach = std::cos((last - first) / 2);
  if (from_centre(0) <= kTolerance && std::abs(major + reach) <= kTolerance)
    return Side::kCentre;
  if (from_centre(kTurn / 2) <= kTolerance &&
      std::abs(major - reach) <= kTolerance)
    return Side::kOpposite;
  return std::nullopt;
}
}  // namespace
Result<SpunTorus> RecognizeSpunTorus(const SpunSurfaceGeometry& spun,
                                     const CircleGeometry& circle,
                                     double tolerance) {
  using Return = Result<SpunTorus>;
  if (!std::isfinite(tolerance) || tolerance <= 0)
    return Return::Err({ErrorCode::kInvalidOptions, 0,
                        "Spun torus tolerance must be positive and finite"});
  if (spun.start_parameter.has_value() != spun.end_parameter.has_value())
    return Unsupported("Bounded spun profiles need parameter-domain mapping");
  // Bounds a whole turn apart do not restrict the circle.
  constexpr long double kTurn = 2 * std::numbers::pi_v<long double>,
                        kTurnTolerance = 1e-9L;
  const bool bounded =
      spun.start_parameter &&
      !(std::abs(static_cast<long double>(*spun.end_parameter) -
                 *spun.start_parameter - kTurn) <= kTurnTolerance);
  // Reuse the reader's complete circle-frame validation, not sampled
  // membership.
  const auto sample = EvaluateCurve(GeometryPayload{circle}, 0);
  if (!sample.ok()) return Return::Err(sample.error());
  const auto axis = Components(spun.axis), base = Components(spun.base),
             center = Components(circle.center),
             normal = Components(circle.normal);
  constexpr long double kFrameTolerance = 1e-10L;
  if (!std::isfinite(Norm(axis)) ||
      std::abs(Norm(axis) - 1) > kFrameTolerance || !std::isfinite(Norm(base)))
    return Return::Err({ErrorCode::kInvalidRecord, 0,
                        "Spun torus axis must be finite and unit length"});
  // Projection uses the recorded axis line; normalize its accepted roundoff so
  // the canonical STEP frame remains orthonormal.
  Vec unit = axis;
  for (auto& value : unit) value /= Norm(axis);
  Vec relative{}, radial{}, projected{};
  for (std::size_t i = 0; i < 3; ++i) relative[i] = center[i] - base[i];
  const auto height = Dot(relative, unit);
  for (std::size_t i = 0; i < 3; ++i) {
    projected[i] = base[i] + height * unit[i];
    radial[i] = relative[i] - height * unit[i];
  }
  const auto major = Norm(radial);
  if (!std::isfinite(major) || circle.radius <= tolerance ||
      (bounded ? major <= tolerance : circle.radius - major > tolerance))
    return Unsupported("Spun circle does not generate a regular ring torus");
  for (auto& value : radial) value /= major;
  // With the inner sheet, `radial` becomes the direction to its outer meridian,
  // away from the centre of the circle.
  bool inner = false;
  if (bounded) {
    const auto side = CoveredSide(
        *spun.start_parameter, *spun.end_parameter, major / circle.radius,
        Dot(Components(circle.x_axis), radial),
        Dot(Cross(normal, Components(circle.x_axis)), radial));
    if (!side)
      return Unsupported("Bounded spun profiles need parameter-domain mapping");
    if (*side == Side::kOpposite) {
      // The widest part of a thin inner sheet must not vanish.
      if (circle.radius - major <= tolerance)
        return Unsupported("Spun circle does not generate a regular lemon");
      inner = true;
      for (auto& value : radial) value = -value;
    }
  }
  const auto expected_normal = Cross(unit, radial);
  const auto orientation = Dot(normal, expected_normal);
  Vec difference{};
  for (std::size_t i = 0; i < 3; ++i)
    difference[i] = normal[i] - (orientation > 0 ? 1 : -1) * expected_normal[i];
  const auto frame_error = Norm(difference);
  // This bounds the whole supporting circle's plane, rather than inferring
  // equivalence from its endpoints. Near-horn rings stay unsupported as above.
  const auto displacement = 2 * circle.radius * frame_error +
                            (major + circle.radius) * std::abs(Norm(axis) - 1);
  if (!std::isfinite(frame_error) || frame_error > kFrameTolerance ||
      !std::isfinite(displacement) || displacement > tolerance)
    return Unsupported("Spun circle is not in an axial meridian plane");
  for (auto value : projected)
    if (!std::isfinite(value) ||
        std::abs(value) > std::numeric_limits<double>::max())
      return Return::Err({ErrorCode::kInvalidRecord, 0,
                          "Spun torus center is unrepresentable"});
  if (major > std::numeric_limits<double>::max())
    return Return::Err(
        {ErrorCode::kInvalidRecord, 0, "Spun torus radius is unrepresentable"});
  const auto narrow = [](Vec v) {
    return Vector3{static_cast<double>(v[0]), static_cast<double>(v[1]),
                   static_cast<double>(v[2])};
  };
  const TorusGeometry torus{narrow(projected), narrow(unit),
                            static_cast<double>(inner ? -major : major),
                            circle.radius, narrow(radial)};
  const auto rounding = [](Vec exact, Vector3 rounded) {
    const auto actual = Components(rounded);
    for (std::size_t i = 0; i < 3; ++i) exact[i] -= actual[i];
    return Norm(exact);
  };
  const auto output_error =
      rounding(projected, torus.center) +
      std::abs(major - std::abs(torus.major_radius)) +
      (major + circle.radius) *
          (rounding(unit, torus.axis) + rounding(radial, torus.x_axis));
  if (displacement + output_error > tolerance)
    return Unsupported("Spun torus frame cannot preserve the source tolerance");
  // At the outer meridian the rotational tangent is axis x radial. Taking
  // profile du x rotational dv yields an outward normal exactly when the
  // generator normal agrees with axis x radial, regardless of profile phase.
  return Return::Ok({torus, orientation > 0, bounded});
}
}  // namespace openswstep::internal
