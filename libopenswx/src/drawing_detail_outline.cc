// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_detail_outline.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "drawing_free_outline.h"

namespace openswx::internal {
namespace {

constexpr std::string_view kClass = "moDetailCircle_c";
constexpr std::array<uint8_t, 3> kStringMark = {0xFF, 0xFE, 0xFF};
constexpr uint16_t kClassMark = 0xFFFF;
/// The mark, the version and the length of the name.
constexpr std::size_t kClassHeaderBytes = 6u;
/// The class of all later objects.
constexpr std::size_t kTokenBytes = 2u;

uint16_t ReadU16(std::span<const uint8_t> data, std::size_t offset) {
  return static_cast<uint16_t>(data[offset] | data[offset + 1u] << 8u);
}

uint32_t ReadU32(std::span<const uint8_t> data, std::size_t offset) {
  return ReadU16(data, offset) |
         static_cast<uint32_t>(ReadU16(data, offset + 2u)) << 16u;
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

// Follows the number of a sketch entity. Up to version 4400, the zero is
// missing.
constexpr std::array<uint8_t, 8> kEntityEnd = {0xFF, 0xFF, 0xFF, 0xFF,
                                               0,    0,    0,    0};
constexpr std::size_t kOldEntityEndBytes = 4u;

// Reads the references to `count` sketch entities: the class, the number of
// the entity and `entity_end`. Adds the numbers to `entities` and returns the
// end.
std::optional<std::size_t> ReadEntities(std::span<const uint8_t> data,
                                        std::size_t offset, std::size_t count,
                                        std::span<const uint8_t> entity_end,
                                        std::vector<uint16_t>& entities) {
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
    if (!StartsWith(data, offset + 2u, entity_end)) return std::nullopt;
    entities.push_back(ReadU16(data, offset));
    offset += 2u + entity_end.size();
  }
  return offset;
}

struct Shape {
  /// Their numbers in the sketch.
  std::vector<uint16_t> entities;
  Vec2 center;
  Vec2 border;
  bool hidden = false;
  bool whole = false;
  bool cropped = false;
};

// SolidWorks 2015 and later write an option after the points: the intensity of
// a jagged outline, 0.5 by default, and whether there is no outline at all.
bool IsHidden(std::span<const uint8_t> data, std::size_t points) {
  constexpr std::size_t kIntensity = 89u;
  constexpr std::size_t kNoOutline = 97u;
  if (data.size() - points < kNoOutline + 4u) return false;
  const double intensity = ReadF64(data, points + kIntensity);
  return intensity > 1e-6 && intensity <= 1.0 &&
         ReadU16(data, points + kNoOutline) == 1u &&
         ReadU16(data, points + kNoOutline + 2u) == 0u;
}

// The kind of the outline, its style from 0 to 4 and whether the detail view
// shows all of it follow the points.
bool IsWhole(std::span<const uint8_t> data, std::size_t points) {
  constexpr std::size_t kStyle = 52u;
  constexpr std::size_t kWhole = 56u;
  constexpr uint16_t kLastStyle = 4u;
  if (data.size() - points < kWhole + 4u) return false;
  return ReadU16(data, points + kStyle) <= kLastStyle &&
         ReadU16(data, points + kStyle + 2u) == 0u &&
         ReadU16(data, points + kWhole) == 1u &&
         ReadU16(data, points + kWhole + 2u) == 0u;
}

// The kind is 0 or 1 for a detail and 2 for a cropped view.
bool IsCropped(std::span<const uint8_t> data, std::size_t points) {
  constexpr std::size_t kKind = 48u;
  return data.size() - points >= kKind + 4u &&
         ReadU16(data, points + kKind) == 2u &&
         ReadU16(data, points + kKind + 2u) == 0u;
}

// The number of entities, the entities, the center and a point of the border.
std::optional<Shape> ReadShape(std::span<const uint8_t> data,
                               std::size_t offset,
                               std::span<const uint8_t> entity_end) {
  constexpr double kMaximumM = 1e3;
  if (offset + 2u > data.size()) return std::nullopt;
  Shape shape;
  constexpr std::size_t kMaximumEntities = 200u;
  const std::size_t count = ReadU16(data, offset);
  if (count == 0u || count == 2u || count > kMaximumEntities)
    return std::nullopt;
  const auto points =
      ReadEntities(data, offset + 2u, count, entity_end, shape.entities);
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
  shape.hidden = IsHidden(data, *points);
  shape.whole = IsWhole(data, *points);
  shape.cropped = IsCropped(data, *points);
  return shape;
}

// The center of a circle is a point of the sketch. A single entity can also be
// a spline or an ellipse. It has a center and a point beside it, too, but the
// sketch does not contain them.
bool IsCircle(std::span<const uint8_t> sketch, const Shape& shape) {
  constexpr double kToleranceM = 1e-8;
  for (std::size_t offset = 0; offset + 16u <= sketch.size(); ++offset) {
    if (std::abs(ReadF64(sketch, offset) - shape.center.x) < kToleranceM &&
        std::abs(ReadF64(sketch, offset + 8u) - shape.center.y) < kToleranceM)
      return true;
  }
  return false;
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
  return DetailOutline{false,
                       shape.center,
                       horizontal ? known : *half,
                       horizontal ? *half : known,
                       shape.hidden,
                       shape.whole};
}

// The other outlines are a closed chain of lines or a closed spline.
std::optional<DetailOutline> FindFreeOutline(std::span<const uint8_t> sketch,
                                             const Shape& shape) {
  std::vector<Vec2> corners =
      shape.entities.size() == 1u
          ? FindClosedSpline(sketch, shape.center, shape.border)
          : FindLineLoop(sketch, shape.entities, shape.center, shape.border);
  if (corners.empty()) return std::nullopt;
  const Rect2 bounds = BoundsOf(corners);
  const bool horizontal = shape.border.y == shape.center.y;
  DetailOutline outline{false,
                        shape.center,
                        horizontal ? shape.border.x - shape.center.x
                                   : (bounds.max.x - bounds.min.x) / 2.0,
                        horizontal ? (bounds.max.y - bounds.min.y) / 2.0
                                   : shape.border.y - shape.center.y,
                        shape.hidden,
                        shape.whole};
  for (Vec2& corner : corners)
    corner = {corner.x - shape.center.x, corner.y - shape.center.y};
  outline.corners = std::move(corners);
  return outline;
}

// Returns the rectangle around the outline on the sheet.
Rect2 OutlineBounds(const DetailOutline& outline,
                    const DrawingViewPlacement& placement) {
  const Vec2 center{placement.center.x + placement.scale * outline.center.x,
                    placement.center.y + placement.scale * outline.center.y};
  const double width = placement.scale * outline.half_width;
  const double height = placement.scale * outline.half_height;
  return {{center.x - width, center.y - height},
          {center.x + width, center.y + height}};
}

// Limits the view to the shape of the outline, whose rectangle already limits
// it.
void ClipToShape(const DetailOutline& outline,
                 DrawingViewPlacement& placement) {
  placement.round_clip = outline.round;
  placement.clip_polygon.clear();
  for (const Vec2 corner : outline.corners)
    placement.clip_polygon.push_back(
        {placement.center.x + placement.scale * (outline.center.x + corner.x),
         placement.center.y + placement.scale * (outline.center.y + corner.y)});
}

// Whether all corners are those of a rectangle along the axes of the sketch.
bool IsRectangle(const DetailOutline& outline) {
  constexpr double kToleranceM = 1e-6;
  const Rect2 bounds = BoundsOf(outline.corners);
  const auto is_either = [](double value, double a, double b) {
    return std::abs(value - a) < kToleranceM ||
           std::abs(value - b) < kToleranceM;
  };
  return std::all_of(outline.corners.begin(), outline.corners.end(),
                     [&](Vec2 corner) {
                       return is_either(corner.x, bounds.min.x, bounds.max.x) &&
                              is_either(corner.y, bounds.min.y, bounds.max.y);
                     });
}

std::optional<DetailOutline> FindOutline(std::span<const uint8_t> sketch,
                                         const Shape& shape) {
  // Coordinates at a wrong position can be nearly zero.
  constexpr double kMinimumRadiusM = 1e-6;
  if (shape.entities.size() != 1u) {
    auto loop = FindFreeOutline(sketch, shape);
    if (shape.entities.size() == 4u && (!loop || IsRectangle(*loop))) {
      if (auto rectangle = FindRectangle(sketch, shape)) return rectangle;
    }
    return loop;
  }
  const double radius = std::hypot(shape.border.x - shape.center.x,
                                   shape.border.y - shape.center.y);
  if (!(radius > kMinimumRadiusM)) return std::nullopt;
  if (!IsCircle(sketch, shape)) return FindFreeOutline(sketch, shape);
  return DetailOutline{true,   shape.center, radius,
                       radius, shape.hidden, shape.whole};
}

using Triangle = std::array<Vec2, 3>;
/// A piece of a curve, whose parameter goes from 0 to 1.
using Span = std::pair<double, double>;

struct Segment {
  Vec2 start;
  Vec2 end;

  Vec2 At(double parameter) const {
    return {start.x + parameter * (end.x - start.x),
            start.y + parameter * (end.y - start.y)};
  }
  double Length() const { return std::hypot(end.x - start.x, end.y - start.y); }
  /// Appends the parameters where the line through `a` and `b` crosses.
  void Cross(Vec2 a, Vec2 b, std::vector<double>& parameters) const {
    const Vec2 normal{b.y - a.y, a.x - b.x};
    const double from = normal.x * (start.x - a.x) + normal.y * (start.y - a.y);
    const double to = normal.x * (end.x - a.x) + normal.y * (end.y - a.y);
    if (from != to) parameters.push_back(from / (from - to));
  }
};

struct Circle {
  Vec2 center;
  double radius = 0.0;

  Vec2 At(double parameter) const {
    const double angle = 2.0 * std::numbers::pi * parameter;
    return {center.x + radius * std::cos(angle),
            center.y + radius * std::sin(angle)};
  }
  double Length() const { return 2.0 * std::numbers::pi * radius; }
  void Cross(Vec2 a, Vec2 b, std::vector<double>& parameters) const {
    const Vec2 normal{b.y - a.y, a.x - b.x};
    const double reach = radius * std::hypot(normal.x, normal.y);
    const double distance =
        normal.x * (a.x - center.x) + normal.y * (a.y - center.y);
    if (!(std::abs(distance) < reach)) return;
    const double middle = std::atan2(normal.y, normal.x);
    const double half = std::acos(distance / reach);
    for (const double angle : {middle - half, middle + half}) {
      const double turns = angle / (2.0 * std::numbers::pi);
      parameters.push_back(turns - std::floor(turns));
    }
  }
};

bool Contains(const Triangle& triangle, Vec2 point) {
  bool left = false;
  bool right = false;
  for (std::size_t corner = 0; corner < triangle.size(); ++corner) {
    const Vec2 a = triangle[corner];
    const Vec2 b = triangle[(corner + 1u) % triangle.size()];
    const double side =
        (b.x - a.x) * (point.y - a.y) - (b.y - a.y) * (point.x - a.x);
    left |= side > 0.0;
    right |= side < 0.0;
  }
  return left != right;
}

// Returns the pieces of the curve within any of the triangles, in order.
template <typename Curve>
std::vector<Span> CoveredSpans(const Curve& curve,
                               std::span<const Triangle> triangles) {
  // Neighbouring faces have different points on their common border.
  constexpr double kMaximumGapM = 2e-5;
  constexpr double kMinimumLengthM = 5e-5;
  std::vector<Span> covered;
  std::vector<double> parameters;
  for (const Triangle& triangle : triangles) {
    parameters.assign({0.0, 1.0});
    for (std::size_t corner = 0; corner < triangle.size(); ++corner)
      curve.Cross(triangle[corner], triangle[(corner + 1u) % triangle.size()],
                  parameters);
    std::sort(parameters.begin(), parameters.end());
    for (std::size_t index = 0; index + 1u < parameters.size(); ++index) {
      const double first = parameters[index];
      const double last = parameters[index + 1u];
      if (first >= 0.0 && last <= 1.0 && first < last &&
          Contains(triangle, curve.At((first + last) / 2.0)))
        covered.emplace_back(first, last);
    }
  }
  std::sort(covered.begin(), covered.end());
  const double length = curve.Length();
  std::vector<Span> spans;
  for (const Span& span : covered) {
    if (!spans.empty() &&
        (span.first - spans.back().second) * length <= kMaximumGapM)
      spans.back().second = std::max(spans.back().second, span.second);
    else
      spans.push_back(span);
  }
  std::erase_if(spans, [&](const Span& span) {
    return (span.second - span.first) * length < kMinimumLengthM;
  });
  return spans;
}

// Returns the triangles on the sheet that reach into the view.
std::vector<Triangle> ProjectFaces(const DrawingViewPlacement& placement,
                                   std::span<const FaceTessellation> faces) {
  const auto& m = placement.model_to_view;
  const auto project = [&](Vec3 point) {
    return Vec2{placement.translation.x +
                    placement.scale *
                        (m[0] * point.x + m[3] * point.y + m[6] * point.z),
                placement.translation.y +
                    placement.scale *
                        (m[1] * point.x + m[4] * point.y + m[7] * point.z)};
  };
  const Rect2& bounds = placement.clip_bounds;
  std::vector<Triangle> triangles;
  for (const FaceTessellation& face : faces) {
    for (const auto& indices : face.triangles) {
      if (std::any_of(indices.begin(), indices.end(), [&](uint32_t index) {
            return index >= face.vertices.size();
          }))
        continue;
      const Triangle triangle = {project(face.vertices[indices[0]]),
                                 project(face.vertices[indices[1]]),
                                 project(face.vertices[indices[2]])};
      const auto [left, right] =
          std::minmax({triangle[0].x, triangle[1].x, triangle[2].x});
      const auto [bottom, top] =
          std::minmax({triangle[0].y, triangle[1].y, triangle[2].y});
      if (right > bounds.min.x && left < bounds.max.x && top > bounds.min.y &&
          bottom < bounds.max.y)
        triangles.push_back(triangle);
    }
  }
  return triangles;
}

// The outline in a broken view is where the view shows it, not where the model
// is, so it is moved along the axis of the break. The size of the rectangle and
// the other axis tell it nevertheless. Returns it at its place in the detail
// view, or nothing if several fit.
std::optional<DetailOutline> FindInBrokenView(
    std::span<const DetailOutline> outlines,
    const DrawingViewPlacement& placement, double margin) {
  constexpr double kToleranceM = 1e-6;
  const Rect2& clip = placement.clip_bounds;
  const Vec2 center{(clip.min.x + clip.max.x) / 2.0,
                    (clip.min.y + clip.max.y) / 2.0};
  const auto equal = [](double a, double b) {
    return std::abs(a - b) < kToleranceM;
  };
  std::optional<DetailOutline> found;
  for (const DetailOutline& outline : outlines) {
    if (outline.cropped || !outline.in_broken_view) continue;
    const Rect2 bounds = OutlineBounds(outline, placement);
    if (!equal(clip.max.x - clip.min.x,
               margin * (bounds.max.x - bounds.min.x)) ||
        !equal(clip.max.y - clip.min.y,
               margin * (bounds.max.y - bounds.min.y)) ||
        (!equal(center.x, (bounds.min.x + bounds.max.x) / 2.0) &&
         !equal(center.y, (bounds.min.y + bounds.max.y) / 2.0)))
      continue;
    // Two of the same size can be beside each other.
    if (found) return std::nullopt;
    found = outline;
    found->broken_center = outline.center;
    found->center = {(center.x - placement.center.x) / placement.scale,
                     (center.y - placement.center.y) / placement.scale};
  }
  return found;
}

// Reads a rotation behind the mark that tells whether there is one.
std::optional<std::array<double, 9>> ReadMarkedRotation(
    std::span<const uint8_t> data, std::size_t offset) {
  constexpr double kTolerance = 1e-9;
  if (data[offset] != 1u) return std::nullopt;
  std::array<double, 9> rotation{};
  for (std::size_t index = 0; index < rotation.size(); ++index)
    rotation[index] = ReadF64(data, offset + 1u + index * sizeof(double));
  for (std::size_t row = 0; row < rotation.size(); row += 3u) {
    const double length =
        std::hypot(rotation[row], rotation[row + 1u], rotation[row + 2u]);
    if (!(std::abs(length - 1.0) < kTolerance)) return std::nullopt;
  }
  return rotation;
}

// Reads the rotation of the sketch, which precedes the class of the outline.
std::optional<std::array<double, 9>> ReadRotation(
    std::span<const uint8_t> definition, std::size_t outline_class) {
  // From the mark to the class. Up to about version 8000, it is shorter.
  for (const std::size_t distance : {136u, 132u}) {
    if (outline_class < distance) continue;
    if (const auto rotation =
            ReadMarkedRotation(definition, outline_class - distance))
      return rotation;
  }
  return std::nullopt;
}

// Gives a rectangle corners, so that it can be turned by any angle.
void AddCorners(DetailOutline& outline) {
  if (outline.round || !outline.corners.empty()) return;
  const double x = outline.half_width;
  const double y = outline.half_height;
  outline.corners = {{-x, -y}, {x, -y}, {x, y}, {-x, y}};
}

// The outline as the view shows it.
DetailOutline TurnToView(DetailOutline outline,
                         const DrawingViewPlacement& placement) {
  constexpr double kTolerance = 1e-6;
  if (!outline.rotation) return outline;
  const std::array<double, 9>& sketch = *outline.rotation;
  const auto& view = placement.model_to_view;
  std::array<double, 9> by_model{};
  for (std::size_t row = 0; row < 3u; ++row)
    for (std::size_t column = 0; column < 3u; ++column)
      for (std::size_t index = 0; index < 3u; ++index)
        by_model[3u * row + column] +=
            view[3u * index + row] * sketch[3u * index + column];
  for (const std::array<double, 9>& turn : {by_model, sketch}) {
    const double cosine = turn[0];
    const double sine = turn[3];
    if (std::abs(turn[8] - 1.0) > kTolerance) continue;
    const bool is_quarter = std::abs(cosine) < kTolerance;
    const bool is_free = !is_quarter && std::abs(sine) > kTolerance;
    if (is_free) AddCorners(outline);
    const auto rotate = [&](const Vec2& point) {
      return Vec2{cosine * point.x - sine * point.y,
                  sine * point.x + cosine * point.y};
    };
    outline.center = rotate(outline.center);
    for (Vec2& corner : outline.corners) corner = rotate(corner);
    if (is_quarter) std::swap(outline.half_width, outline.half_height);
    if (is_free && !outline.corners.empty()) {
      const Rect2 bounds = BoundsOf(outline.corners);
      outline.half_width = (bounds.max.x - bounds.min.x) / 2.0;
      outline.half_height = (bounds.max.y - bounds.min.y) / 2.0;
    }
    return outline;
  }
  return outline;
}

// Returns the view that contains the outline. Its name precedes the outline.
std::optional<std::size_t> FindOwner(
    const DetailOutline& outline,
    std::span<const DrawingViewPlacement> placements) {
  std::optional<std::size_t> owner;
  for (std::size_t index = 0; index < placements.size(); ++index) {
    const uint64_t name = placements[index].name_offset;
    if (name < outline.offset &&
        (!owner || name > placements[*owner].name_offset))
      owner = index;
  }
  return owner;
}

}  // namespace

std::vector<DetailOutline> ReadDetailOutlines(
    std::span<const uint8_t> definition) {
  // Distances found in the files are up to 700 kB and 300 bytes.
  constexpr std::size_t kMaximumSketchBytes = 1u << 20;
  constexpr std::size_t kMaximumHeaderBytes = 512u;
  constexpr std::size_t kIdAfterName = 8u;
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
    const std::size_t begin =
        offset > kMaximumSketchBytes ? offset - kMaximumSketchBytes : 0u;
    const auto sketch = definition.subspan(begin, offset - begin);
    bool found_shape = false;
    for (std::size_t start = header; start < limit && !found_shape; ++start) {
      // The first bytes of a coordinate can be the zero after an entity. Only
      // the right position gives points of the sketch.
      for (const std::size_t end_bytes :
           {kEntityEnd.size(), kOldEntityEndBytes}) {
        const auto shape = ReadShape(definition, start,
                                     std::span(kEntityEnd).first(end_bytes));
        if (!shape) continue;
        found_shape = true;
        if (auto outline = FindOutline(sketch, *shape)) {
          outline->cropped = shape->cropped;
          outline->offset = offset;
          outline->id = ReadU32(definition, header + kIdAfterName);
          outline->rotation = ReadRotation(
              definition,
              offset - (offset == first ? kClassHeaderBytes + kClass.size()
                                        : kTokenBytes));
          outlines.push_back(*outline);
          break;
        }
      }
    }
  }
  return outlines;
}

void MarkOutlinesInBrokenViews(std::span<DetailOutline> outlines,
                               std::span<const DrawingViewPlacement> placements,
                               const std::set<std::string>& broken_views) {
  for (DetailOutline& outline : outlines) {
    const auto owner = FindOwner(outline, placements);
    outline.in_broken_view =
        owner && broken_views.contains(placements[*owner].name);
  }
}

std::vector<std::optional<DetailOutline>> ClipCroppedViews(
    std::span<const DetailOutline> outlines,
    std::span<DrawingViewPlacement> placements) {
  constexpr double kToleranceM = 1e-6;
  std::vector<std::optional<DetailOutline>> found(placements.size());
  std::vector<std::size_t> counts(placements.size());
  std::vector<bool> is_too_small(placements.size(), false);
  for (const DetailOutline& sketched : outlines) {
    if (!sketched.cropped) continue;
    const auto owner = FindOwner(sketched, placements);
    if (!owner) continue;
    const DetailOutline outline = TurnToView(sketched, placements[*owner]);
    const Rect2& clip = placements[*owner].clip_bounds;
    const Rect2 bounds = OutlineBounds(outline, placements[*owner]);
    // The model can end on some sides before a rectangle does.
    const std::array<bool, 4> is_within = {
        bounds.min.x >= clip.min.x - kToleranceM,
        bounds.min.y >= clip.min.y - kToleranceM,
        bounds.max.x <= clip.max.x + kToleranceM,
        bounds.max.y <= clip.max.y + kToleranceM};
    const bool overlaps =
        bounds.min.x < clip.max.x && bounds.max.x > clip.min.x &&
        bounds.min.y < clip.max.y && bounds.max.y > clip.min.y;
    const auto sides = std::count(is_within.begin(), is_within.end(), true);
    // The estimated size can also be too small on every side. A free outline
    // can be much larger than the part of the model that it selects.
    constexpr double kMinimumPart = 0.5;
    const bool is_larger = sides == 0 && !outline.round &&
                           (!outline.corners.empty() ||
                            (clip.max.x - clip.min.x >
                                 kMinimumPart * (bounds.max.x - bounds.min.x) &&
                             clip.max.y - clip.min.y >
                                 kMinimumPart * (bounds.max.y - bounds.min.y)));
    if ((sides < (outline.round ? 4 : 1) && !is_larger) || !overlaps) continue;
    // A view with a free outline is hardly larger than that. Margins found in
    // the files are up to 14 percent.
    constexpr double kFreeMargin = 0.2;
    const Vec2 margin{(bounds.max.x - bounds.min.x) * kFreeMargin,
                      (bounds.max.y - bounds.min.y) * kFreeMargin};
    if (!outline.corners.empty() && (clip.min.x < bounds.min.x - margin.x ||
                                     clip.min.y < bounds.min.y - margin.y ||
                                     clip.max.x > bounds.max.x + margin.x ||
                                     clip.max.y > bounds.max.y + margin.y))
      continue;
    ++counts[*owner];
    found[*owner] = outline;
    is_too_small[*owner] = is_larger;
  }
  for (std::size_t index = 0; index < placements.size(); ++index) {
    if (counts[index] != 1u) {
      found[index].reset();
      continue;
    }
    Rect2& clip = placements[index].clip_bounds;
    const Rect2 bounds = OutlineBounds(*found[index], placements[index]);
    if (is_too_small[index]) clip = bounds;
    clip = {{std::max(clip.min.x, bounds.min.x),
             std::max(clip.min.y, bounds.min.y)},
            {std::min(clip.max.x, bounds.max.x),
             std::min(clip.max.y, bounds.max.y)}};
    ClipToShape(*found[index], placements[index]);
    // SolidWorks estimates the size of the view. Only the outline ends it.
    if (!placements[index].clip_polygon.empty())
      clip = BoundsOf(placements[index].clip_polygon);
  }
  return found;
}

std::optional<DetailOutline> ClipToOutlineAroundHatch(
    std::span<const DetailOutline> outlines,
    std::span<const DrawingViewPlacement> placements,
    std::span<const Vec2> hatch, DrawingViewPlacement& cropped) {
  constexpr double kToleranceM = 1e-4;
  const DetailOutline* found = nullptr;
  for (const DetailOutline& outline : outlines) {
    const auto owner = FindOwner(outline, placements);
    if (!outline.cropped || !owner || placements[*owner].name != cropped.name)
      continue;
    if (found != nullptr) return std::nullopt;
    found = &outline;
  }
  if (found == nullptr || found->in_broken_view || hatch.empty())
    return std::nullopt;
  const DetailOutline turned = TurnToView(*found, cropped);
  const Rect2 bounds = OutlineBounds(turned, cropped);
  if (!std::all_of(hatch.begin(), hatch.end(), [&](Vec2 point) {
        return point.x > bounds.min.x - kToleranceM &&
               point.x < bounds.max.x + kToleranceM &&
               point.y > bounds.min.y - kToleranceM &&
               point.y < bounds.max.y + kToleranceM;
      }))
    return std::nullopt;
  cropped.clip_bounds = bounds;
  ClipToShape(turned, cropped);
  return turned;
}

const DetailOutline* FindOutlineOfView(std::span<const DetailOutline> outlines,
                                       uint32_t view_id) {
  const DetailOutline* found = nullptr;
  for (const DetailOutline& outline : outlines) {
    if (outline.cropped ||
        (view_id != outline.id + 1u && view_id != outline.id + 3u))
      continue;
    if (found != nullptr) return nullptr;
    found = &outline;
  }
  return found;
}

std::optional<DetailOutline> ClipToOwnOutline(const DetailOutline& outline,
                                              DrawingViewPlacement& detail) {
  if (outline.in_broken_view) return std::nullopt;
  const Rect2& clip = detail.clip_bounds;
  DetailOutline turned = TurnToView(outline, detail);
  const Rect2 bounds = OutlineBounds(turned, detail);
  if (bounds.min.x >= clip.max.x || bounds.max.x <= clip.min.x ||
      bounds.min.y >= clip.max.y || bounds.max.y <= clip.min.y)
    return std::nullopt;
  detail.clip_bounds = bounds;
  ClipToShape(turned, detail);
  return turned;
}

std::optional<DetailOutline> ClipToOutline(
    std::span<const DetailOutline> outlines, DrawingViewPlacement& placement) {
  constexpr double kMargin = 1.2;
  constexpr double kToleranceM = 1e-7;
  constexpr double kRelativeTolerance = 0.005;
  constexpr double kMinimumReach = 0.9;
  constexpr double kMaximumReach = 1.25;
  const Rect2 clip = placement.clip_bounds;
  const auto equal = [](double a, double b) {
    return std::abs(a - b) < kToleranceM;
  };
  std::optional<Rect2> found;
  std::optional<DetailOutline> result;
  for (const DetailOutline& outline : outlines) {
    const Vec2 center{placement.center.x + placement.scale * outline.center.x,
                      placement.center.y + placement.scale * outline.center.y};
    const double width = placement.scale * outline.half_width;
    const double height = placement.scale * outline.half_height;
    if (!(width > 0.0) || !(height > 0.0)) continue;
    // A cropped view belongs to its outline, not to one of the same size.
    if (outline.cropped && !outline.corners.empty()) continue;
    const Rect2 bounds = OutlineBounds(outline, placement);
    // The model can end on every side before the margin does, but it must be
    // larger than the outline somewhere. The distances are relative to the
    // margin.
    const std::array<double, 4> reach = {
        (center.x - clip.min.x) / (kMargin * width),
        (clip.max.x - center.x) / (kMargin * width),
        (center.y - clip.min.y) / (kMargin * height),
        (clip.max.y - center.y) / (kMargin * height)};
    const auto [least, most] = std::minmax_element(reach.begin(), reach.end());
    // The margin can also be larger. It then has the same width on opposite
    // sides, unless the model ends before.
    const auto is_symmetric = [&](double low, double high, double half) {
      return low > 1.0 && std::abs(low - high) * kMargin * half < kToleranceM;
    };
    const bool larger =
        *most < kMaximumReach && (is_symmetric(reach[0], reach[1], width) ||
                                  is_symmetric(reach[2], reach[3], height));
    if (*least < -1.0 || *most < kMinimumReach ||
        (*most > 1.0 + kRelativeTolerance && !larger))
      continue;
    if (found &&
        (result->round != outline.round || !equal(found->min.x, bounds.min.x) ||
         !equal(found->min.y, bounds.min.y) ||
         !equal(found->max.x, bounds.max.x) ||
         !equal(found->max.y, bounds.max.y)))
      return std::nullopt;
    found = bounds;
    result = outline;
  }
  if (!found) {
    result = FindInBrokenView(outlines, placement, kMargin);
    if (!result) return std::nullopt;
    found = OutlineBounds(*result, placement);
  }
  placement.clip_bounds = *found;
  ClipToShape(*result, placement);
  return result;
}

std::optional<DetailOutline> ClipToOutlineAroundModel(
    std::span<const DetailOutline> outlines,
    std::span<const DrawingViewPlacement> placements,
    DrawingViewPlacement& detail) {
  const Rect2& clip = detail.clip_bounds;
  const auto is_within = [](Vec2 point, const Rect2& bounds) {
    return point.x > bounds.min.x && point.x < bounds.max.x &&
           point.y > bounds.min.y && point.y < bounds.max.y;
  };
  // The center is that of the enlarged parent, which other views do not leave.
  if (is_within(detail.center, clip)) return std::nullopt;
  std::optional<DetailOutline> found;
  for (const DetailOutline& outline : outlines) {
    const auto owner = FindOwner(outline, placements);
    if (outline.cropped || !owner ||
        placements[*owner].name == detail.name ||
        placements[*owner].model_to_view != detail.model_to_view)
      continue;
    const Rect2 bounds = OutlineBounds(outline, detail);
    if (!is_within(clip.min, bounds) || !is_within(clip.max, bounds)) continue;
    if (found) return std::nullopt;
    found = outline;
  }
  if (!found) return std::nullopt;
  detail.clip_bounds = OutlineBounds(*found, detail);
  ClipToShape(*found, detail);
  return found;
}

std::optional<LineStyle> FindOutlineStyle(std::span<const DrawingEntity> drawn,
                                          const DrawingViewPlacement& detail,
                                          const DetailOutline& outline,
                                          const DrawingViewPlacement& parent) {
  constexpr double kToleranceM = 1e-6;
  const auto in_parent = [&](Vec2 point) {
    const double scale = parent.scale / detail.scale;
    return Vec2{
        parent.translation.x + scale * (point.x - detail.translation.x),
        parent.translation.y + scale * (point.y - detail.translation.y)};
  };
  Vec2 low = in_parent(detail.clip_bounds.min);
  Vec2 high = in_parent(detail.clip_bounds.max);
  if (outline.broken_center) {
    DetailOutline shown = outline;
    shown.center = *outline.broken_center;
    const Rect2 bounds = OutlineBounds(shown, parent);
    low = bounds.min;
    high = bounds.max;
  }
  const Vec2 center{(low.x + high.x) / 2.0, (low.y + high.y) / 2.0};
  const auto equal = [](double a, double b) {
    return std::abs(a - b) < kToleranceM;
  };
  const auto is_corner = [&](Vec2 point) {
    return (equal(point.x, low.x) || equal(point.x, high.x)) &&
           (equal(point.y, low.y) || equal(point.y, high.y));
  };
  for (const DrawingEntity& entity : drawn) {
    if (detail.round_clip) {
      const auto* arc = std::get_if<Arc2D>(&entity);
      if (arc != nullptr && !arc->filled && equal(arc->center.x, center.x) &&
          equal(arc->center.y, center.y) &&
          equal(std::hypot(arc->start.x - center.x, arc->start.y - center.y),
                (high.x - low.x) / 2.0))
        return arc->style;
    } else if (const auto* line = std::get_if<Line2D>(&entity)) {
      if (is_corner(line->start) && is_corner(line->end) &&
          equal(line->start.x, line->end.x) !=
              equal(line->start.y, line->end.y))
        return line->style;
    }
  }
  return std::nullopt;
}

std::vector<DrawingEntity> DrawOutline(const DrawingViewPlacement& placement,
                                       std::span<const FaceTessellation> faces,
                                       const LineStyle& style, bool whole) {
  const Rect2& bounds = placement.clip_bounds;
  const std::vector<Triangle> triangles =
      whole ? std::vector<Triangle>{} : ProjectFaces(placement, faces);
  const auto visible_spans = [&](const auto& curve) {
    return whole ? std::vector<Span>{{0.0, 1.0}}
                 : CoveredSpans(curve, triangles);
  };
  const std::string source =
      "Contents/Definition/" + std::string(kClass) + "/" + placement.name;
  std::vector<DrawingEntity> pieces;
  if (placement.round_clip) {
    const Circle circle{{(bounds.min.x + bounds.max.x) / 2.0,
                         (bounds.min.y + bounds.max.y) / 2.0},
                        (bounds.max.x - bounds.min.x) / 2.0};
    std::vector<Span> spans = visible_spans(circle);
    // The first and the last piece of a circle meet.
    if (spans.size() > 1u && spans.front().first <= 0.0 &&
        spans.back().second >= 1.0) {
      spans.front().first = spans.back().first - 1.0;
      spans.pop_back();
    }
    for (const Span& span : spans) {
      const bool closed = span.second - span.first >= 1.0;
      pieces.emplace_back(Arc2D{circle.At(span.first),
                                circle.At(closed ? span.first : span.second),
                                circle.center, 1.0, style, source});
    }
    return pieces;
  }
  std::vector<Vec2> corners = placement.clip_polygon;
  if (corners.empty())
    corners = {bounds.min,
               {bounds.max.x, bounds.min.y},
               bounds.max,
               {bounds.min.x, bounds.max.y}};
  for (std::size_t side = 0; side < corners.size(); ++side) {
    const Segment segment{corners[side], corners[(side + 1u) % corners.size()]};
    for (const Span& span : visible_spans(segment))
      pieces.emplace_back(Line2D{segment.At(span.first),
                                 segment.At(span.second), style, source});
  }
  return pieces;
}

bool EndOnLines(std::span<const DrawingEntity> pieces,
                std::span<const DrawingEntity> lines) {
  constexpr double kSamePointM = 1e-9;
  // The faces and the edges are approximated differently.
  constexpr double kToleranceM = 2e-4;
  std::vector<Vec2> ends;
  for (const DrawingEntity& entity : pieces) {
    if (const auto* line = std::get_if<Line2D>(&entity)) {
      ends.push_back(line->start);
      ends.push_back(line->end);
    }
  }
  return std::all_of(ends.begin(), ends.end(), [&](const Vec2& end) {
    const auto meets = [&](const Vec2& other) {
      return &other != &end &&
             std::hypot(other.x - end.x, other.y - end.y) < kSamePointM;
    };
    return std::any_of(ends.begin(), ends.end(), meets) ||
           std::any_of(lines.begin(), lines.end(),
                       [&](const DrawingEntity& entity) {
                         const auto* line = std::get_if<Line2D>(&entity);
                         return line != nullptr &&
                                DistanceToSegment(end, line->start,
                                                  line->end) < kToleranceM;
                       });
  });
}

}  // namespace openswx::internal
