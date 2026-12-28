// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

#include <string_view>

#include "openswx/drawing_geometry.h"

namespace openswx::internal {

/// Returns the pattern with a name such as "CENTER". Others are solid.
[[nodiscard]] inline LinePattern LinePatternNamed(std::string_view name) {
  if (name == "HIDDEN")
    return LinePattern::kHidden;
  if (name == "CENTER")
    return LinePattern::kCenter;
  if (name == "CHAIN")
    return LinePattern::kChain;
  if (name == "CHAIN_THICK" || name == "CHAIN_THICK2")
    return LinePattern::kChainThick;
  if (name == "PHANTOM")
    return LinePattern::kPhantom;
  if (name == "STITCH")
    return LinePattern::kStitch;
  return LinePattern::kSolid;
}

} // namespace openswx::internal
