// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_HIDDEN_BODIES_H_
#define OPENSWSTEP_HIDDEN_BODIES_H_

#include <cstdint>
#include <span>
#include <vector>

#include "openparasolid/brep.h"
#include "openparasolid/model.h"

namespace openswstep::internal {
// Reads the keys of all displayed faces from the stream "Contents/DisplayLists"
// of a part, in ascending order. The result can contain other numbers, too: a
// key that is absent does not belong to a displayed face.
std::vector<uint32_t> ReadDisplayedFaces(std::span<const uint8_t> data);

// The keys of the faces of one displayed body, in ascending order. Several
// faces can have the same key.
using DisplayedBody = std::vector<uint32_t>;

// Reads all displayed bodies from the same stream. Returns nothing unless every
// body has as many meshes as it announces, and every mesh has exactly one key.
std::vector<DisplayedBody> ReadDisplayedBodies(std::span<const uint8_t> data);

// Finds the hidden ones among all solid and sheet bodies of a part. SolidWorks
// saves the meshes of the displayed bodies only. This proves something only in
// two cases; otherwise no body is reported as hidden:
// - Every body is displayed either completely or not at all, and at least one
// is
//   displayed.
// - Each displayed body is exactly one of the bodies. Its keys can differ from
//   those of the body by a constant, because SolidWorks can renumber the faces
//   without saving the meshes again.
//
// `faces` and `displayed` must come from the configuration of the bodies.
std::vector<bool> FindHiddenBodies(
    const openparasolid::Model& model,
    std::span<const openparasolid::NodeId> bodies,
    std::span<const uint32_t> faces, std::span<const DisplayedBody> displayed,
    const openparasolid::BodyValidationOptions& limits = {});
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_HIDDEN_BODIES_H_
