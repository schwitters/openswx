// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_VECTOR_H_
#define OPENSWFEAT_SRC_VECTOR_H_

// Vectors as they are stored. The comparisons fail for values that are not
// numbers.

#include <algorithm>
#include <array>
#include <cmath>

#include "object_stream.h"
#include "openswfeat/extrusion.h"
#include "openswfeat/sketch.h"

namespace openswfeat::internal {

using Vector = std::array<double, 3>;
using Rotation = std::array<Vector, 3>;

[[nodiscard]] inline Vector ReadVector(Cursor& in) {
  return {in.F64(), in.F64(), in.F64()};
}

[[nodiscard]] inline double Dot(const Vector& a, const Vector& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

[[nodiscard]] inline Vector Cross(const Vector& a, const Vector& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
          a[0] * b[1] - a[1] * b[0]};
}

[[nodiscard]] inline bool IsNear(double a, double b) {
  constexpr double kMaxDeviation = 1e-9;
  return std::abs(a - b) <= kMaxDeviation;
}

[[nodiscard]] inline bool IsNear(const Vector& a, const Vector& b) {
  return IsNear(a[0], b[0]) && IsNear(a[1], b[1]) && IsNear(a[2], b[2]);
}

/// @return Whether it can be a point of a part.
[[nodiscard]] inline bool IsPoint(const Vector& point) {
  constexpr double kMaxCoordinate = 1e4;  // metres
  return std::ranges::all_of(
      point, [](double value) { return std::abs(value) <= kMaxCoordinate; });
}

[[nodiscard]] inline bool IsUnit(const Vector& vector) {
  return IsNear(Dot(vector, vector), 1.0);
}

/// @return Whether the rows are perpendicular and have the length one.
[[nodiscard]] inline bool IsRotation(const Rotation& rows) {
  constexpr double kTolerance = 1e-6;
  for (std::size_t i = 0; i < rows.size(); ++i)
    for (std::size_t j = 0; j <= i; ++j) {
      double product = 0;
      for (std::size_t k = 0; k < rows.size(); ++k)
        product += rows[i][k] * rows[j][k];
      if (!(std::abs(product - (i == j ? 1 : 0)) <= kTolerance)) return false;
    }
  return true;
}

[[nodiscard]] inline Point ToPoint(const Vector& vector) {
  return {vector[0], vector[1], vector[2]};
}

[[nodiscard]] inline Direction ToDirection(const Vector& vector) {
  return {vector[0], vector[1], vector[2]};
}

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_VECTOR_H_
