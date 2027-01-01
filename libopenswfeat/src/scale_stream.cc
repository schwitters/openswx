// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "scale_stream.h"

#include <cstddef>
#include <optional>

#include "object_stream.h"

namespace openswfeat::internal {
namespace {

std::optional<Scale> ReadAt(std::span<const uint8_t> feature, std::size_t at) {
  constexpr std::size_t kZeros = 18;
  constexpr uint32_t kIsUniform = 1, kCentroid = 0;
  // The limits of SolidWorks are narrower.
  constexpr double kMinFactor = 1e-6, kMaxFactor = 1e6;
  Cursor in(feature, at);
  in.Zeros(kZeros);
  if (!in.ok() || in.U32() != kIsUniform) return std::nullopt;
  const double factor = in.F64();
  const bool are_same = in.F64() == factor && in.F64() == factor;
  const uint32_t center = in.U32();
  if (!in.ok() || !are_same || !(factor >= kMinFactor && factor <= kMaxFactor))
    return std::nullopt;
  return Scale{factor, center == kCentroid ? ScaleCenter::kCentroid
                                           : ScaleCenter::kUnknown};
}

}  // namespace

Scale ReadScale(std::span<const uint8_t> feature) {
  Scale scale;
  for (std::size_t at = 0; at < feature.size(); ++at) {
    const auto found = ReadAt(feature, at);
    if (!found) continue;
    if (scale.factor) return {};
    scale = *found;
  }
  return scale;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const Scale& scale) {
  return scale.factor && scale.center != ScaleCenter::kUnknown;
}

const char* ToString(ScaleCenter center) noexcept {
  switch (center) {
    case ScaleCenter::kUnknown:
      return "unknown";
    case ScaleCenter::kCentroid:
      return "centroid";
  }
  return "unknown";
}

}  // namespace openswfeat
