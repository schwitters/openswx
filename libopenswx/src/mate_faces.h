// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWX_SRC_MATE_FACES_H_
#define OPENSWX_SRC_MATE_FACES_H_

#include <optional>
#include <string_view>
#include <vector>

#include "openswx/mates.h"

namespace openswx::internal {

/// Reads the text with the faces of one side of a mate. It has a line for each
/// face, such as "moLPatternSurfIdRep_c,40,2,0,<moEndFaceSurfIdRep_c,32,1,0>,
/// ". A line has the class of the step, the number of its feature, further
/// numbers and, if there is one, the next step.
///
/// @return Nothing if the text has another form.
[[nodiscard]] std::optional<std::vector<MateFace>> ParseMateFaces(
    std::string_view text);

}  // namespace openswx::internal
#endif  // OPENSWX_SRC_MATE_FACES_H_
