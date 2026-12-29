// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "../src/bernstein.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <vector>

namespace openswstep::internal {
namespace {
namespace b = sweep_bounds;

std::int64_t Choose(unsigned n, unsigned k) {
  std::int64_t out = 1;
  for (unsigned i = 1; i <= k; ++i) out = out * (n + 1 - i) / i;
  return out;
}
struct Polynomial {
  unsigned p, q;
  std::vector<std::int64_t> values;
  std::vector<b::Interval> Widened(double by) const {
    std::vector<b::Interval> out;
    for (const auto x : values) {
      const auto value = static_cast<long double>(x);
      out.push_back({value - by, value + by});
    }
    return out;
  }
};
Polynomial Random(unsigned p, unsigned q, std::mt19937& engine) {
  std::uniform_int_distribution<std::int64_t> value(-1000, 1000);
  Polynomial out{p, q, {}};
  for (unsigned i = 0; i < (p + 1) * (q + 1); ++i)
    out.values.push_back(value(engine));
  return out;
}
// The coefficients of the product times their binomials, which are integers.
std::vector<std::int64_t> Exact(const Polynomial& a, const Polynomial& c) {
  std::vector<std::int64_t> out((a.p + c.p + 1) * (a.q + c.q + 1));
  for (unsigned i = 0; i <= a.p; ++i)
    for (unsigned j = 0; j <= a.q; ++j)
      for (unsigned k = 0; k <= c.p; ++k)
        for (unsigned l = 0; l <= c.q; ++l)
          out[(i + k) * (a.q + c.q + 1) + j + l] +=
              a.values[i * (a.q + 1) + j] * c.values[k * (c.q + 1) + l] *
              Choose(a.p, i) * Choose(a.q, j) * Choose(c.p, k) * Choose(c.q, l);
  return out;
}
void ExpectContained(const Polynomial& a, const Polynomial& c, double by,
                     double width) {
  // The bounds must hold for any choice within the factors, such as these.
  const auto x = a.Widened(by), y = c.Widened(by);
  const auto product = MultiplyBernstein({a.p, a.q, x}, {c.p, c.q, y});
  const auto exact = Exact(a, c);
  ASSERT_EQ(product.size(), exact.size());
  for (std::size_t i = 0; i < exact.size(); ++i) {
    const auto columns = a.q + c.q + 1;
    const auto binomial = static_cast<long double>(
        Choose(a.p + c.p, static_cast<unsigned>(i) / columns) *
        Choose(a.q + c.q, static_cast<unsigned>(i) % columns));
    const auto value = static_cast<long double>(exact[i]);
    EXPECT_LE(product[i].low * binomial, value);
    EXPECT_GE(product[i].high * binomial, value);
    EXPECT_LE(product[i].high - product[i].low, width);
  }
}

TEST(BernsteinTest, ContainsTheExactProduct) {
  std::mt19937 engine(1);
  for (unsigned p = 0; p <= 4; ++p)
    for (unsigned q = 0; q <= 4; ++q) {
      const auto a = Random(p, q, engine), c = Random(q, 3, engine);
      ExpectContained(a, c, 0, 1e-10);
      ExpectContained(a, c, 1, 1e4);
    }
}
TEST(BernsteinTest, ContainsTheProductsOfTheLimitsOfItsFactors) {
  std::mt19937 engine(2);
  std::bernoulli_distribution upper;
  const auto a = Random(3, 2, engine), c = Random(2, 3, engine);
  const auto x = a.Widened(5), y = c.Widened(5);
  const auto product = MultiplyBernstein({3, 2, x}, {2, 3, y});
  for (unsigned round = 0; round < 200; ++round) {
    auto d = a, e = c;
    for (auto& value : d.values) value += upper(engine) ? 5 : -5;
    for (auto& value : e.values) value += upper(engine) ? 5 : -5;
    const auto exact = Exact(d, e);
    for (unsigned i = 0; i < exact.size(); ++i) {
      const auto binomial =
          static_cast<long double>(Choose(5, i / 6) * Choose(5, i % 6));
      EXPECT_LE(product[i].low * binomial, exact[i]);
      EXPECT_GE(product[i].high * binomial, exact[i]);
    }
  }
}
TEST(BernsteinTest, KeepsConstantsAtHighDegrees) {
  const std::vector<b::Interval> ones(33, b::Exact(1));
  const auto product = MultiplyBernstein({0, 32, ones}, {0, 32, ones});
  ASSERT_EQ(product.size(), 65U);
  for (const auto& x : product) {
    EXPECT_LE(x.low, 1);
    EXPECT_GE(x.high, 1);
    EXPECT_LT(x.high - x.low, 1e-15);
  }
}
TEST(BernsteinTest, HasNoBoundsWithoutValidNumbers) {
  const auto expect_unbounded = [](const std::vector<b::Interval>& a,
                                   const std::vector<b::Interval>& c) {
    const auto product =
        MultiplyBernstein({0, static_cast<unsigned>(a.size() - 1), a},
                          {0, static_cast<unsigned>(c.size() - 1), c});
    ASSERT_EQ(product.size(), a.size() + c.size() - 1);
    for (const auto& x : product) EXPECT_FALSE(b::Valid(x));
  };
  const std::vector<b::Interval> one{b::Exact(1)};
  expect_unbounded({b::Unbounded(), b::Unbounded()}, one);
  expect_unbounded(one, {b::Exact(std::numeric_limits<double>::quiet_NaN())});
  expect_unbounded({{2, 1}}, one);
  const auto huge = b::Exact(std::numeric_limits<long double>::max());
  expect_unbounded({huge}, {huge});
  const std::vector<b::Interval> long_one(kMaxBernsteinDegree + 1, b::Exact(1));
  expect_unbounded(long_one, {b::Exact(1), b::Exact(1)});
}
}  // namespace
}  // namespace openswstep::internal
