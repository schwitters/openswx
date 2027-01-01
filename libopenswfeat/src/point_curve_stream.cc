// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "point_curve_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

#include "object_stream.h"

// A curve through points has a body with the computed curve in front of them:
//
//   16 bytes kBodyMark, u32 size, u32 compressed size, compressed body, 8
//   zeros, u32, 2 zeros, text with the path of the file, u32 number of points,
//   three f64 for each
//
// Then follows the reference to a coordinate system, or u16 zero.

namespace openswfeat::internal {
namespace {

constexpr std::array<uint8_t, 16> kBodyMark{0x23, 0x1d, 0xd5, 0x71, 0xda, 0x81,
                                            0x48, 0xa2, 0xa8, 0x58, 0x98, 0xb2,
                                            0x1b, 0x89, 0xef, 0x99};

// @param in Behind the mark.
std::optional<StoredPointCurve> ReadBehindMark(Cursor in, std::size_t end) {
  constexpr std::size_t kPointSize = 24;
  constexpr double kMax = 1e6;
  in.Skip(4);
  in.Skip(in.U32());
  in.Zeros(8);
  in.Skip(4);
  in.Zeros(2);
  static_cast<void>(in.Text());
  const uint32_t count = in.U32();
  if (!in.ok() || count < 2 || count > (end - in.at()) / kPointSize)
    return std::nullopt;
  StoredPointCurve result;
  result.points.reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    Point point;
    for (double* value : {&point.x, &point.y, &point.z}) {
      *value = in.F64();
      if (!(std::abs(*value) < kMax)) return std::nullopt;
    }
    result.points.push_back(point);
  }
  result.end = in.at();
  result.has_coordinate_system = in.U16() != 0;
  if (!in.ok()) return std::nullopt;
  return result;
}

}  // namespace

std::optional<StoredPointCurve> ReadPointCurve(std::span<const uint8_t> data,
                                               std::size_t begin,
                                               std::size_t end) {
  const auto inside = data.first(end);
  std::optional<StoredPointCurve> found;
  auto next = inside.begin() + static_cast<std::ptrdiff_t>(begin);
  while (true) {
    next = std::search(next, inside.end(), kBodyMark.begin(), kBodyMark.end());
    if (next == inside.end()) return found;
    next += kBodyMark.size();
    auto curve = ReadBehindMark(
        Cursor(inside, static_cast<std::size_t>(next - inside.begin())), end);
    if (!curve) continue;
    if (found) return std::nullopt;
    found = std::move(curve);
  }
}

}  // namespace openswfeat::internal
