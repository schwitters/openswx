// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_DIMENSION_H_
#define OPENSWFEAT_DIMENSION_H_

/// @file
/// @brief Dimensions of features and their tolerances.
#include <cstdint>
#include <optional>
#include <string>
#include <variant>

namespace openswfeat {

struct Length {
  double metres = 0;
  bool operator==(const Length&) const = default;
};
struct Angle {
  double radians = 0;
  bool operator==(const Angle&) const = default;
};
/// Such as the number of instances of a pattern.
struct Count {
  uint32_t value = 0;
  bool operator==(const Count&) const = default;
};
/// A number without a unit, such as the K-factor of sheet metal.
struct Factor {
  double value = 0;
  bool operator==(const Factor&) const = default;
};

using DimensionValue = std::variant<Length, Angle, Count, Factor>;

/// What a length measures.
enum class DimensionForm {
  /// Not a length, or not stored unambiguously.
  kUnknown,
  kDistance,
  kRadius,
  kDiameter,
};

/// The types that SolidWorks offers.
enum class ToleranceType {
  kUnknown,
  kBasic,
  kBilateral,
  kLimit,
  kSymmetric,
  kMin,
  kMax,
  kFit,
  kFitWithTolerance,
  kFitToleranceOnly,
  kBlock,
  kGeneral,
};

struct Tolerance {
  ToleranceType type = ToleranceType::kUnknown;
  /// Deviations from the value in metres or radians. Zero if the type has none.
  double upper = 0;
  double lower = 0;
  /// Such as "H7" and "g6". Empty if the type has none or none was chosen.
  std::string hole_fit;
  std::string shaft_fit;
  bool operator==(const Tolerance&) const = default;
};

struct Dimension {
  /// Name in the feature, such as "D1".
  std::string name;
  DimensionValue value;
  DimensionForm form = DimensionForm::kUnknown;
  std::optional<Tolerance> tolerance;
  bool operator==(const Dimension&) const = default;
};

[[nodiscard]] const char* ToString(DimensionForm form) noexcept;
[[nodiscard]] const char* ToString(ToleranceType type) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_DIMENSION_H_
