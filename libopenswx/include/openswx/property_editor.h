// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

/// @file property_editor.h
/// @brief Edits custom properties in modern SolidWorks files.

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "openswx/container_editor.h"
#include "openswx/document.h"
#include "openswx/types.h"

namespace openswx {

/// @brief Value to store: text, integer, number, Yes/No or date.
///
/// SolidWorks shows and saves `double` values with six decimal places. Use text
/// if more digits matter.
using NewPropertyValue = std::variant<std::string, int32_t, double, bool,
                                      std::chrono::year_month_day>;

/// @brief Returns the custom properties in file order.
///
/// Reads the file-level properties, or those of the configuration with index
/// @p configuration (see Configuration::index). Edits that are not saved yet
/// are included.
[[nodiscard]] Result<std::vector<TypedProperty>> ReadProperties(
    const ContainerEditor& editor,
    std::optional<int> configuration = std::nullopt);

/// @brief Replaces the value of a custom property, or adds the property.
///
/// As in SolidWorks, names that only differ in case denote the same property;
/// this covers ASCII and Latin-1 letters. An existing property keeps its
/// spelling and position. Its type becomes that of @p value, and a formula is
/// replaced by the value.
///
/// Text such as `"SW-Mass@part.SLDPRT"` including the quotes is a formula for
/// SolidWorks, which evaluates it when it opens the file. Until SolidWorks
/// saves the file, it is stored as the value and not as
/// TypedProperty::expression.
///
/// All other properties are kept byte for byte. Values derived from the
/// property, e.g. in drawings or cut lists, are only updated by SolidWorks.
///
/// Fails without changes if the name is empty, if the name or value cannot be
/// stored, or if the file has no properties for @p configuration. SolidWorks
/// stores them for each configuration of a part or assembly, but not for
/// drawings.
/// @param configuration Configuration index, or std::nullopt for the file level.
/// @return true if an existing property was replaced, false if it was added.
[[nodiscard]] Result<bool> SetProperty(ContainerEditor& editor,
                                       std::optional<int> configuration,
                                       std::string_view name,
                                       const NewPropertyValue& value);

/// @brief Removes a custom property including its formula.
///
/// Names are compared as in SetProperty().
/// @return false if the property does not exist.
[[nodiscard]] Result<bool> RemoveProperty(ContainerEditor& editor,
                                          std::optional<int> configuration,
                                          std::string_view name);

}  // namespace openswx
