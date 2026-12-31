// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_EQUATION_H_
#define OPENSWFEAT_EQUATION_H_

/// @file
/// @brief The equations and global variables of a part.
#include <optional>
#include <string>
#include <vector>

#include "openswfeat/dimension.h"
#include "openswfeat/feature_id.h"

namespace openswfeat {

enum class EquationSymbolKind {
  /// Nothing with this name was found.
  kUnknown,
  kGlobalVariable,
  kDimension,
  /// A feature that an equation suppresses.
  kFeature,
  /// A custom property or one that SolidWorks computes, such as "SW-Mass".
  kFileProperty,
};

/// A name that an equation uses.
struct EquationSymbol {
  EquationSymbolKind kind = EquationSymbolKind::kUnknown;
  /// As in the equation, without the quotes, such as "D1@Sketch1".
  std::string name;
  /// The feature, or the one that a dimension belongs to. Absent for the other
  /// kinds, if the features of the configuration are not stored, and if there
  /// is not exactly one feature with this name.
  std::optional<FeatureId> feature_id;
  bool operator==(const EquationSymbol&) const = default;
};

enum class EquationState {
  /// The file has an unknown state.
  kUnknown,
  kActive,
  /// Not used in this configuration.
  kSuppressed,
  /// Switched off in all configurations.
  kDisabled,
  /// SolidWorks cannot solve it, because it does not find a name.
  kUnresolved,
};

struct Equation {
  /// The whole equation, as SolidWorks shows it.
  std::string text;
  /// What the equation sets. Absent if it is only a comment.
  std::optional<EquationSymbol> target;
  /// The right side without its comment. Numbers without a unit are in the
  /// units of the document, see openswx::Document::length_unit.
  std::string expression;
  /// Without the mark in front of it.
  std::string comment;
  /// The result. Only for active equations that set a dimension or a global
  /// variable. The value of a dimension is absent if its type is not certain.
  /// SolidWorks stores the value of a global variable only where another
  /// equation uses it. Otherwise, it is absent unless the expression is a
  /// number. It is a Factor if it has no unit.
  std::optional<DimensionValue> value;
  EquationState state = EquationState::kUnknown;
  /// The equation comes from Equations::linked_file.
  bool is_linked = false;
  /// The names in the expression, each of them once.
  std::vector<EquationSymbol> references;
  bool operator==(const Equation&) const = default;
};

struct Equations {
  /// In the order in which SolidWorks solves them. The disabled ones follow.
  std::vector<Equation> equations;
  /// Name of the text file that they are linked to, without its folder. Empty
  /// if there is none.
  std::string linked_file;
  bool operator==(const Equations&) const = default;
};

[[nodiscard]] const char* ToString(EquationSymbolKind kind) noexcept;
[[nodiscard]] const char* ToString(EquationState state) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_EQUATION_H_
