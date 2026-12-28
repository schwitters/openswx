// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <utility>
#include <vector>

#include "evaluate_internal.h"

namespace openparasolid::internal {
namespace {
using Vector = std::array<long double, 3>;
constexpr auto kEpsilon = std::numeric_limits<long double>::epsilon();
constexpr unsigned kMaxDegree = 32;
constexpr unsigned kMaxDepth = 48;
constexpr unsigned kMaxSteps = 128;

ParseError Unsupported(const char* message) {
  return {ErrorCode::kUnsupportedFormat, 0, message};
}
ParseError Limit() {
  return {ErrorCode::kResourceLimit, 0,
          "Turning spline inversion exceeds its work limit"};
}
long double Dot(const Vector& a, const Vector& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
Vector Minus(const Vector& a, const Vector& b) {
  return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
long double Length(const Vector& a) { return std::hypot(a[0], a[1], a[2]); }

// A part of the curve between two parameters as a Bezier curve.
struct Piece {
  double low, high;
  std::vector<std::array<long double, 4>> controls;  // homogeneous
  unsigned depth = 0;
};
// Splits a piece at the fraction `t` of its interval.
std::pair<Piece, Piece> Split(const Piece& piece, long double t, double at) {
  const std::size_t n = piece.controls.size();
  Piece left{piece.low, at, piece.controls, piece.depth + 1},
      right{at, piece.high, piece.controls, piece.depth + 1};
  auto row = piece.controls;
  for (std::size_t level = 0; level < n; ++level) {
    left.controls[level] = row[0];
    right.controls[n - 1 - level] = row[n - 1 - level];
    for (std::size_t i = 0; i + level + 1 < n; ++i)
      for (std::size_t k = 0; k < 4; ++k)
        row[i][k] = (1 - t) * row[i][k] + t * row[i + 1][k];
  }
  return {std::move(left), std::move(right)};
}
Piece Restrict(Piece piece, double low, double high) {
  const auto fraction = [&](double at) {
    return (static_cast<long double>(at) - piece.low) /
           (static_cast<long double>(piece.high) - piece.low);
  };
  if (high < piece.high) piece = Split(piece, fraction(high), high).first;
  if (low > piece.low) piece = Split(piece, fraction(low), low).second;
  return piece;
}
// The Bezier controls between two adjacent knots, by blossoms.
Piece ExtractSpan(const NurbsCurveGeometry& curve,
                  const std::vector<double>& knots, std::size_t span) {
  const std::size_t degree = curve.axis.degree, n = curve.controls.dimension;
  std::vector<std::array<long double, 4>> source(degree + 1);
  for (std::size_t i = 0; i <= degree; ++i) {
    const auto* p = &curve.controls.values[n * (span - degree + i)];
    source[i] = {p[0], p[1], p[2], curve.controls.rational ? p[3] : 1.};
  }
  Piece out{knots[span], knots[span + 1], source};
  for (std::size_t control = 0; control <= degree; ++control) {
    auto row = source;
    for (std::size_t level = 1; level <= degree; ++level) {
      const long double at = knots[span + (level > degree - control ? 1 : 0)];
      for (std::size_t j = degree; j >= level; --j) {
        const long double a = knots[span - degree + j],
                          b = knots[span + 1 + j - level],
                          t = (at - a) / (b - a);
        for (std::size_t k = 0; k < 4; ++k)
          row[j][k] = (1 - t) * row[j - 1][k] + t * row[j][k];
      }
    }
    out.controls[control] = row[degree];
  }
  return out;
}

class Inversion {
 public:
  Inversion(const NurbsCurveGeometry& curve, Vector3 point,
            std::optional<Vector3> sweep, double tolerance)
      : curve_(curve),
        point_{point.x, point.y, point.z},
        tolerance_(tolerance) {
    if (sweep) {
      sweep_ = {sweep->x, sweep->y, sweep->z};
      const auto length = Length(sweep_);
      for (auto& value : sweep_) value /= length;
    }
  }
  Result<NurbsFoot> Run() {
    using Return = Result<NurbsFoot>;
    const auto& axis = curve_.axis;
    std::vector<double> knots;
    for (std::size_t i = 0; i < axis.knots.size(); ++i)
      knots.insert(knots.end(), axis.multiplicities[i], axis.knots[i]);
    for (std::size_t span = axis.degree; span < axis.control_count; ++span) {
      if (knots[span] == knots[span + 1]) continue;
      if (!Spend(axis.degree + 1)) return Return::Err(Limit());
      if (auto error = Search(ExtractSpan(curve_, knots, span)))
        return Return::Err(*error);
    }
    if (found_.empty())
      return Return::Err(Unsupported("Point is not on the turning spline"));
    // Neighbouring pieces both find a point near their common end.
    const auto best = std::min_element(
        found_.begin(), found_.end(),
        [](const auto& a, const auto& b) { return a.distance < b.distance; });
    long double between = 0;
    const double first = found_.front().foot.parameter,
                 last = found_.back().foot.parameter;
    for (std::size_t span = axis.degree; span < axis.control_count; ++span) {
      const double low = std::max(first, knots[span]),
                   high = std::min(last, knots[span + 1]);
      if (!(low < high)) continue;
      if (!Spend(axis.degree + 1)) return Return::Err(Limit());
      const auto part = Restrict(ExtractSpan(curve_, knots, span), low, high);
      for (std::size_t i = 1; i < part.controls.size(); ++i)
        between +=
            Length(Minus(At(part.controls[i]), At(part.controls[i - 1])));
      if (between > kSamePlace * tolerance_)
        return Return::Err(
            Unsupported("Point has several places on the turning spline"));
    }
    return Return::Ok(best->foot);
  }

 private:
  // The curve between two places cannot be longer if they are one place.
  static constexpr long double kSamePlace = 4;
  struct Found {
    NurbsFoot foot;
    long double distance;
  };
  bool Spend(uint64_t count) {
    count *= curve_.axis.degree + 1;
    if (count > remaining_) return false;
    remaining_ -= count;
    return true;
  }
  // Relative to the point, without the part along the sweep.
  Vector Flat(Vector p) const {
    p = Minus(p, point_);
    const auto along = Dot(p, sweep_);
    for (std::size_t k = 0; k < 3; ++k) p[k] -= along * sweep_[k];
    return p;
  }
  Vector At(const std::array<long double, 4>& p) const {
    return Flat({p[0] / p[3], p[1] / p[3], p[2] / p[3]});
  }
  // The curve stays inside the box of its controls.
  bool Far(const std::vector<std::array<long double, 4>>& controls) const {
    auto low = At(controls.front()), high = low;
    long double size = Length(point_);
    for (const auto& control : controls) {
      const auto p = At(control);
      size = std::max(size, Length(p));
      for (std::size_t k = 0; k < 3; ++k) {
        low[k] = std::min(low[k], p[k]);
        high[k] = std::max(high[k], p[k]);
      }
    }
    Vector gap{};
    for (std::size_t k = 0; k < 3; ++k)
      gap[k] = std::max({low[k], -high[k], 0.L});
    return Length(gap) > tolerance_ + 256 * kEpsilon * size;
  }
  // Every part of the curve has to be regular, also those far from the point:
  // surfaces with a folded section are not supported.
  std::optional<ParseError> Search(Piece whole) {
    std::vector<Piece> pending{std::move(whole)};
    while (!pending.empty()) {
      const auto piece = std::move(pending.back());
      pending.pop_back();
      if (!Spend(piece.controls.size())) return Limit();
      auto chord = Minus(At(piece.controls.back()), At(piece.controls.front()));
      const auto length = Length(chord);
      if (std::isfinite(length) && length > 0) {
        for (auto& value : chord) value /= length;
        const auto monotone = Monotone(piece, chord);
        if (!monotone.ok()) return monotone.error();
        if (monotone.value()) {
          if (Far(piece.controls)) continue;
          if (auto error = Bisect(piece, chord)) return error;
          continue;
        }
      }
      const double middle = std::midpoint(piece.low, piece.high);
      if (piece.depth >= kMaxDepth || middle == piece.low ||
          middle == piece.high)
        return Unsupported("Spline inversion requires a regular curve");
      const auto t = (static_cast<long double>(middle) - piece.low) /
                     (static_cast<long double>(piece.high) - piece.low);
      auto [left, right] = Split(piece, t, middle);
      pending.push_back(std::move(right));
      pending.push_back(std::move(left));
    }
    return std::nullopt;
  }
  Result<bool> Monotone(const Piece& piece, const Vector& direction) {
    if (!Spend(kCertificateCost)) return Result<bool>::Err(Limit());
    NurbsCurveGeometry part;
    part.axis = curve_.axis;
    part.axis.control_count = curve_.axis.degree + 1;
    part.axis.knots = {piece.low, piece.high};
    const auto end = static_cast<uint16_t>(curve_.axis.degree + 1);
    part.axis.multiplicities = {end, end};
    part.controls.dimension = curve_.controls.dimension;
    part.controls.rational = curve_.controls.rational;
    for (const auto& p : piece.controls)
      for (std::size_t k = 0; k < part.controls.dimension; ++k)
        part.controls.values.push_back(static_cast<double>(p[k]));
    return CertifyMonotoneNurbsProjection(part, direction);
  }
  // The only place of a monotone piece that can be the point.
  std::optional<ParseError> Bisect(const Piece& piece,
                                   const Vector& direction) {
    double low = piece.low, high = piece.high;
    Found best{{}, std::numeric_limits<long double>::infinity()};
    for (unsigned i = 0; i < kMaxSteps + 2; ++i) {
      const double u = i == 0 ? low : i == 1 ? high : std::midpoint(low, high);
      if (!Spend(curve_.axis.degree + 1)) return Limit();
      const auto sample = EvaluateNurbsCurve(curve_, u);
      if (!sample.ok()) return sample.error();
      const auto position = sample.value().position;
      const auto flat = Flat({position.x, position.y, position.z});
      const auto value = Dot(flat, direction);
      if (const auto distance = Length(flat); distance < best.distance)
        best = {{u, position}, distance};
      const bool done = i == 0   ? value >= 0
                        : i == 1 ? value <= 0
                                 : value == 0 || u == low || u == high;
      if (done) {
        if (best.distance <= tolerance_) found_.push_back(best);
        return std::nullopt;
      }
      if (i > 1) (value < 0 ? low : high) = u;
    }
    return Limit();
  }

  static constexpr uint64_t kCertificateCost = 64;
  const NurbsCurveGeometry& curve_;
  Vector point_, sweep_{};
  long double tolerance_;
  uint64_t remaining_ = 4000000;
  std::vector<Found> found_;  // in ascending order
};
}  // namespace
Result<NurbsFoot> InvertTurningNurbsCurve(const NurbsCurveGeometry& curve,
                                          Vector3 point,
                                          std::optional<Vector3> sweep,
                                          double tolerance) {
  using Return = Result<NurbsFoot>;
  const auto domain = NurbsCurveDomain(curve);
  if (!domain.ok()) return Return::Err(domain.error());
  const auto& axis = curve.axis;
  if (curve.controls.dimension != (curve.controls.rational ? 4 : 3) ||
      axis.closed || axis.periodic || axis.degree > kMaxDegree ||
      axis.multiplicities.front() != axis.degree + 1 ||
      axis.multiplicities.back() != axis.degree + 1)
    return Return::Err(Unsupported(
        "Turning spline inversion requires open clamped 3D controls"));
  return Inversion(curve, point, sweep, tolerance).Run();
}
}  // namespace openparasolid::internal
