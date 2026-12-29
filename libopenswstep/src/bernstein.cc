// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "bernstein.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>

namespace openswstep::internal {
namespace {
namespace b = sweep_bounds;
constexpr auto kBinomials = [] {
  std::array<std::array<long double, kMaxBernsteinDegree + 1>,
             kMaxBernsteinDegree + 1>
      out{};
  for (unsigned n = 0; n <= kMaxBernsteinDegree; ++n) {
    out[n][0] = 1;
    for (unsigned k = 1; k <= n; ++k)
      out[n][k] = out[n - 1][k - 1] + (k < n ? out[n - 1][k] : 0);
  }
  return out;
}();
// Coefficients times their binomials as centers with bounds of the magnitude
// and of the radius, which need no precision.
struct Centered {
  std::vector<long double> center;
  std::vector<double> magnitude, radius;
};
// Rounded up. Zero stays exact.
double UpToDouble(long double x) {
  constexpr double kUp = 1 + 0x1p-50;
  return x == 0 ? 0
                : static_cast<double>(x) * kUp +
                      std::numeric_limits<double>::min();
}
Centered Center(const BernsteinView& t) {
  Centered out;
  const std::size_t size = t.coefficients.size();
  out.center.reserve(size);
  out.magnitude.reserve(size);
  out.radius.reserve(size);
  for (unsigned i = 0; i <= t.degree_u; ++i)
    for (unsigned j = 0; j <= t.degree_v; ++j) {
      const auto& x = t.coefficients[out.center.size()];
      const auto binomial =
          kBinomials[t.degree_u][i] * kBinomials[t.degree_v][j];
      const auto center = std::midpoint(x.low, x.high);
      out.center.push_back(center * binomial);
      out.magnitude.push_back(UpToDouble(std::abs(center) * binomial));
      out.radius.push_back(
          UpToDouble(std::max(x.high - center, center - x.low) * binomial));
    }
  return out;
}
bool IsBounded(const BernsteinView& t) {
  return std::ranges::all_of(t.coefficients, b::Valid);
}
}  // namespace
// The sums of the centers are rounded, and a bound of all errors is added at
// the end. That takes a fraction of the time of interval operations.
std::vector<b::Interval> MultiplyBernstein(const BernsteinView& a,
                                           const BernsteinView& c) {
  const unsigned p = a.degree_u + c.degree_u, q = a.degree_v + c.degree_v;
  const std::size_t width = std::size_t{q} + 1,
                    size = (std::size_t{p} + 1) * width;
  std::vector<b::Interval> out(size, b::Unbounded());
  if (p > kMaxBernsteinDegree || q > kMaxBernsteinDegree || !IsBounded(a) ||
      !IsBounded(c))
    return out;
  // With the binomials as factors, the coefficients multiply like those of
  // power series.
  const auto x = Center(a), y = Center(c);
  std::vector<long double> centers(size);
  std::vector<double> magnitudes(size), radii(size);
  const std::size_t rows = c.degree_u + 1, columns = c.degree_v + 1;
  for (std::size_t i = 0, from = 0; i <= a.degree_u; ++i)
    for (std::size_t j = 0; j <= a.degree_v; ++j, ++from) {
      const auto center = x.center[from];
      const double magnitude = x.magnitude[from], radius = x.radius[from];
      for (std::size_t k = 0; k < rows; ++k) {
        const std::size_t to = (i + k) * width + j, at = k * columns;
        for (std::size_t l = 0; l < columns; ++l)
          centers[to + l] += center * y.center[at + l];
        for (std::size_t l = 0; l < columns; ++l) {
          magnitudes[to + l] += magnitude * y.magnitude[at + l];
          radii[to + l] += magnitude * y.radius[at + l] +
                           radius * (y.magnitude[at + l] + y.radius[at + l]);
        }
      }
    }
  // A sum of n products of rounded factors has a relative error of at most n+3
  // half units in the last place of the sum of the magnitudes. Whole units and
  // the factor below cover the rounding of the bounds, and the last term covers
  // numbers next to zero.
  const auto terms = static_cast<double>(a.coefficients.size() + 8);
  constexpr double kUp = 1 + 0x1p-40;
  constexpr auto kUnit =
      static_cast<double>(std::numeric_limits<long double>::epsilon());
  for (std::size_t i = 0, at = 0; i <= p; ++i)
    for (std::size_t j = 0; j <= q; ++j, ++at) {
      const double error = (radii[at] + terms * kUnit * magnitudes[at]) * kUp +
                           4 * terms * std::numeric_limits<double>::min();
      // An overflow is not finite here, and the division then has no bounds.
      out[at] = b::Div(b::Enclose(centers[at] - error, centers[at] + error),
                       b::Exact(kBinomials[p][i] * kBinomials[q][j]));
    }
  return out;
}
}  // namespace openswstep::internal
