// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_HOLE_SPECIFICATION_H_
#define OPENSWFEAT_SRC_HOLE_SPECIFICATION_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "openswfeat/dimension.h"
#include "openswfeat/hole.h"

namespace openswfeat::internal {

/// What the hole wizard stores behind the end of a hole.
struct HoleSpecification {
  /// Names of the diameter and the depth in the language of SolidWorks.
  std::string diameter_name;
  std::string depth_name;
  /// Which dimensions there are. See hole_specification.cc.
  uint32_t shape = 0;
  uint32_t category = 0;
  std::string standard;
  std::string fastener;
  std::string size;
  /// Their meaning depends on the shape. See hole_specification.cc.
  std::array<double, 5> parameters{};
  /// Absent if the hole is not a slot or if this cannot be read.
  std::optional<double> slot_length;
  bool operator==(const HoleSpecification&) const = default;
};

/// @param at Position of the names of the dimensions.
/// @return Nothing if something else is stored there.
[[nodiscard]] std::optional<HoleSpecification> ReadHoleSpecification(
    std::span<const uint8_t> data, std::size_t at);

[[nodiscard]] HoleType ToHoleType(const HoleSpecification& specification);

/// @param dimensions Those of the profile of the hole, in their order.
/// @return Nothing if they do not fit the specification.
[[nodiscard]] std::optional<HoleDimensions> ToHoleDimensions(
    const HoleSpecification& specification, EndCondition end,
    std::span<const Dimension> dimensions);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_HOLE_SPECIFICATION_H_
