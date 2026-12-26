// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_detail_outline.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <optional>
#include <string_view>

namespace openswx::internal {
namespace {

constexpr std::string_view kClass = "moDetailCircle_c";
constexpr std::array<uint8_t, 3> kStringMark = {0xFF, 0xFE, 0xFF};
constexpr uint16_t kClassMark = 0xFFFF;

uint16_t ReadU16(std::span<const uint8_t> data, std::size_t offset) {
  return static_cast<uint16_t>(data[offset] | data[offset + 1u] << 8u);
}

double ReadF64(std::span<const uint8_t> data, std::size_t offset) {
  uint64_t bits = 0u;
  for (std::size_t byte = 8u; byte-- > 0u;)
    bits = bits << 8u | data[offset + byte];
  double value = 0.0;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

bool StartsWith(std::span<const uint8_t> data, std::size_t offset,
                std::span<const uint8_t> prefix) {
  return offset <= data.size() && prefix.size() <= data.size() - offset &&
         std::equal(prefix.begin(), prefix.end(),
                    data.begin() + static_cast<std::ptrdiff_t>(offset));
}

// Reads the references to `count` sketch entities: the class, the number of
// the entity, -1 and 0. Returns the end.
std::optional<std::size_t> SkipEntities(std::span<const uint8_t> data,
                                        std::size_t offset, std::size_t count) {
  constexpr std::array<uint8_t, 8> kEnd = {0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0};
  for (std::size_t index = 0; index < count; ++index) {
    if (offset + 6u > data.size()) return std::nullopt;
    const uint16_t token = ReadU16(data, offset);
    offset += 2u;
    if (token == kClassMark) {
      // The first use contains a schema number and the name.
      const std::size_t length = ReadU16(data, offset + 2u);
      if (ReadU16(data, offset) != 1u || length == 0u || length > 64u)
        return std::nullopt;
      offset += 4u + length;
    } else if ((token & 0x8000u) == 0u) {
      return std::nullopt;
    }
    if (!StartsWith(data, offset + 2u, kEnd)) return std::nullopt;
    offset += 2u + kEnd.size();
  }
  return offset;
}

struct Shape {
  std::size_t entities = 0;
  Vec2 center;
  Vec2 border;
};

// The number of entities, the entities, the center and a point of the border.
std::optional<Shape> ReadShape(std::span<const uint8_t> data,
                               std::size_t offset) {
  constexpr double kMaximumM = 1e3;
  if (offset + 2u > data.size()) return std::nullopt;
  Shape shape;
  shape.entities = ReadU16(data, offset);
  if (shape.entities != 1u && shape.entities != 4u) return std::nullopt;
  const auto points = SkipEntities(data, offset + 2u, shape.entities);
  if (!points || data.size() - *points < 6u * sizeof(double))
    return std::nullopt;
  std::array<double, 6> values{};
  for (std::size_t index = 0; index < values.size(); ++index) {
    values[index] = ReadF64(data, *points + index * sizeof(double));
    if (!(std::abs(values[index]) < kMaximumM)) return std::nullopt;
  }
  if (values[2] != 0.0 || values[5] != 0.0) return std::nullopt;
  shape.center = {values[0], values[1]};
  shape.border = {values[3], values[4]};
  return shape;
}

// The border point of a rectangle is the middle of a side. The points of the
// sketch tell the length of that side.
std::optional<DetailOutline> FindRectangle(std::span<const uint8_t> sketch,
                                           const Shape& shape) {
  constexpr double kToleranceM = 1e-9;
  const Vec2 middle{shape.border.x - shape.center.x,
                    shape.border.y - shape.center.y};
  const bool horizontal = std::abs(middle.y) < kToleranceM;
  if (horizontal == (std::abs(middle.x) < kToleranceM)) return std::nullopt;
  const double known = std::abs(horizontal ? middle.x : middle.y);
  // Corners relative to the center: along the known axis and across.
  struct Corner {
    bool positive;
    double across;
  };
  std::vector<Corner> corners;
  for (std::size_t offset = 0; offset + 16u <= sketch.size(); ++offset) {
    const double x = ReadF64(sketch, offset) - shape.center.x;
    const double y = ReadF64(sketch, offset + 8u) - shape.center.y;
    const double along = horizontal ? x : y;
    const double across = horizontal ? y : x;
    if (std::abs(std::abs(along) - known) < kToleranceM &&
        std::abs(across) > 1e-6 && std::abs(across) < 1e3)
      corners.push_back({along > 0.0, across});
  }
  std::optional<double> half;
  for (const Corner& corner : corners) {
    const bool has_opposite =
        std::any_of(corners.begin(), corners.end(), [&](const Corner& other) {
          return other.positive != corner.positive &&
                 std::abs(other.across + corner.across) < kToleranceM;
        });
    if (!has_opposite) continue;
    if (half && std::abs(*half - std::abs(corner.across)) > kToleranceM)
      return std::nullopt;
    half = std::abs(corner.across);
  }
  if (!half) return std::nullopt;
  return DetailOutline{false, shape.center, horizontal ? known : *half,
                       horizontal ? *half : known};
}

}  // namespace

std::vector<DetailOutline> ReadDetailOutlines(
    std::span<const uint8_t> definition) {
  // Distances found in the files are below 3 kB and 300 bytes.
  constexpr std::size_t kMaximumSketchBytes = 8192u;
  constexpr std::size_t kMaximumHeaderBytes = 512u;
  std::vector<DetailOutline> outlines;
  const auto found = std::search(definition.begin(), definition.end(),
                                 kClass.begin(), kClass.end());
  if (found == definition.end()) return outlines;
  const std::size_t first =
      static_cast<std::size_t>(found - definition.begin()) + kClass.size();
  if (first + 2u > definition.size()) return outlines;
  // The name follows the class and the token of a second one. Later objects
  // have a token for their class, too.
  const uint16_t name_token = ReadU16(definition, first);
  for (std::size_t offset = first; offset + 6u <= definition.size(); ++offset) {
    if (ReadU16(definition, offset) != name_token ||
        !StartsWith(definition, offset + 2u, kStringMark) ||
        (offset != first && (definition[offset - 1u] & 0x80u) == 0u))
      continue;
    const std::size_t header = offset + 6u + 2u * definition[offset + 5u];
    const std::size_t limit =
        std::min(definition.size(), header + kMaximumHeaderBytes);
    for (std::size_t start = header; start < limit; ++start) {
      const auto shape = ReadShape(definition, start);
      if (!shape) continue;
      if (shape->entities == 1u) {
        const double radius = std::hypot(shape->border.x - shape->center.x,
                                         shape->border.y - shape->center.y);
        if (radius > 0.0)
          outlines.push_back({true, shape->center, radius, radius});
      } else {
        const std::size_t begin =
            offset > kMaximumSketchBytes ? offset - kMaximumSketchBytes : 0u;
        if (const auto rectangle = FindRectangle(
                definition.subspan(begin, offset - begin), *shape))
          outlines.push_back(*rectangle);
      }
      break;
    }
  }
  return outlines;
}

void ClipToOutline(std::span<const DetailOutline> outlines,
                   DrawingViewPlacement& placement) {
  constexpr double kMargin = 1.2;
  constexpr double kToleranceM = 1e-7;
  const Rect2 clip = placement.clip_bounds;
  const auto equal = [](double a, double b) {
    return std::abs(a - b) < kToleranceM;
  };
  std::optional<Rect2> found;
  bool round = false;
  for (const DetailOutline& outline : outlines) {
    const Vec2 center{placement.center.x + placement.scale * outline.center.x,
                      placement.center.y + placement.scale * outline.center.y};
    const double width = placement.scale * outline.half_width;
    const double height = placement.scale * outline.half_height;
    const Rect2 bounds{{center.x - width, center.y - height},
                       {center.x + width, center.y + height}};
    if (bounds.min.x < clip.min.x - kToleranceM ||
        bounds.min.y < clip.min.y - kToleranceM ||
        bounds.max.x > clip.max.x + kToleranceM ||
        bounds.max.y > clip.max.y + kToleranceM)
      continue;
    // Outlines of the details of a view are within its clip rectangle, too.
    if (!equal(clip.max.x - clip.min.x, 2.0 * kMargin * width) &&
        !equal(clip.max.y - clip.min.y, 2.0 * kMargin * height))
      continue;
    if (found &&
        (round != outline.round || !equal(found->min.x, bounds.min.x) ||
         !equal(found->min.y, bounds.min.y) ||
         !equal(found->max.x, bounds.max.x) ||
         !equal(found->max.y, bounds.max.y)))
      return;
    found = bounds;
    round = outline.round;
  }
  if (!found) return;
  placement.clip_bounds = *found;
  placement.round_clip = round;
}

}  // namespace openswx::internal
