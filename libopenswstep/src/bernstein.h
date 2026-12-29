// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_BERNSTEIN_H_
#define OPENSWSTEP_SRC_BERNSTEIN_H_
#include <span>
#include <vector>

#include "sweep_bounds.h"
namespace openswstep::internal {
// Highest degree of a product along one parameter. All binomials up to it are
// exact in long double.
inline constexpr unsigned kMaxBernsteinDegree = 64;
// Bernstein coefficients of a tensor product polynomial, those along V next to
// each other. A polynomial of one parameter has the degree zero along U.
struct BernsteinView {
  unsigned degree_u = 0, degree_v = 0;
  std::span<const sweep_bounds::Interval> coefficients;
};
// Bounds of the coefficients of the product, whose degrees are the sums of
// those of the factors. They are unbounded if a factor is, if a number
// overflows, or beyond kMaxBernsteinDegree.
[[nodiscard]] std::vector<sweep_bounds::Interval> MultiplyBernstein(
    const BernsteinView& a, const BernsteinView& c);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_BERNSTEIN_H_
