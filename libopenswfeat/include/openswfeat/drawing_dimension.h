// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_DRAWING_DIMENSION_H_
#define OPENSWFEAT_DRAWING_DIMENSION_H_

/// @file
/// @brief Reads the dimensions that a drawing stores in its sketches.
#include <cstdint>
#include <span>
#include <vector>

#include "openswx/container.h"
#include "openswx/dimension_references.h"
#include "openswx/types.h"

namespace openswfeat {

/// Reads the dimensions of all sketches of a drawing. These are its ordinate
/// dimensions and some of the others, for example those that the user added to
/// a sketch. openswx::ReadDimensionReferences() lists the remaining ones.
///
/// The result has the dimensions of blocks, too. They do not refer to a model.
/// Sketches that cannot be read are missing.
///
/// @param inspection Complete result of openswx::InspectContainer().
/// @param document The same drawing.
/// @return The dimensions in the order of the file, all with
/// openswx::DimensionReferences::sketch. Files before model version 10000 are
/// an error.
[[nodiscard]] openswx::Result<std::vector<openswx::DimensionReferences>>
ReadSketchDimensionReferences(const openswx::ContainerInspection& inspection,
                              const openswx::Document& document);

/// Reads the decoded stream `Contents/Definition`.
///
/// @param version openswx::Document::version.
[[nodiscard]] openswx::Result<std::vector<openswx::DimensionReferences>>
ParseSketchDimensionReferences(std::span<const uint8_t> definition,
                               int version);

}  // namespace openswfeat
#endif  // OPENSWFEAT_DRAWING_DIMENSION_H_
