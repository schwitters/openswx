// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_free_outline.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <optional>

namespace openswx::internal {
namespace {

using Bytes = std::span<const uint8_t>;

// Coordinates are in metres. At a wrong position, they are mostly huge or
// nearly zero.
constexpr double kMaximumM = 1e3;
constexpr double kMinimumM = 1e-12;

uint16_t ReadU16(Bytes data, std::size_t offset) {
  return static_cast<uint16_t>(data[offset] | data[offset + 1u] << 8u);
}

uint32_t ReadU32(Bytes data, std::size_t offset) {
  return ReadU16(data, offset) |
         static_cast<uint32_t>(ReadU16(data, offset + 2u)) << 16u;
}

double ReadF64(Bytes data, std::size_t offset) {
  uint64_t bits = 0u;
  for (std::size_t byte = 8u; byte-- > 0u;)
    bits = bits << 8u | data[offset + byte];
  double value = 0.0;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

bool IsCoordinate(double value) {
  return value == 0.0 ||
         (std::abs(value) > kMinimumM && std::abs(value) < kMaximumM);
}

struct Line {
  uint16_t start = 0;
  uint16_t end = 0;
};

/// The points and the lines of one sketch. More points of the sketch before it
/// can precede its own.
struct Sketch {
  std::vector<Vec2> points;
  std::vector<Line> lines;
};

/// A line has the numbers of its points, four zeros and -1.0.
std::optional<Line> ReadLine(Bytes data, std::size_t offset) {
  constexpr std::array<uint8_t, 12> kLineEnd = {0, 0, 0, 0, 0,    0,
                                                0, 0, 0, 0, 0xF0, 0xBF};
  constexpr uint16_t kMaximumPoint = 5000;
  if (offset + 4u + kLineEnd.size() > data.size() ||
      data[offset + 15u] != kLineEnd.back() ||
      !std::equal(kLineEnd.begin(), kLineEnd.end(),
                  data.begin() + static_cast<std::ptrdiff_t>(offset + 4u)))
    return std::nullopt;
  const Line line{ReadU16(data, offset), ReadU16(data, offset + 2u)};
  if (line.start == line.end || line.start >= kMaximumPoint ||
      line.end >= kMaximumPoint)
    return std::nullopt;
  return line;
}

/// A point has 1.0, up to version 5000 without zeros behind it, the type 0x1E
/// and its coordinates.
std::optional<Vec2> ReadPoint(Bytes data, std::size_t offset) {
  constexpr uint32_t kZero = 0;
  constexpr uint32_t kEndOfOne = 0x3FF00000;
  constexpr uint16_t kPoint = 0x1E;
  if (offset + 22u > data.size() || data[offset + 4u] != kPoint ||
      data[offset + 5u] != 0u)
    return std::nullopt;
  const uint32_t before = ReadU32(data, offset);
  if (before != kZero && before != kEndOfOne) return std::nullopt;
  const Vec2 point{ReadF64(data, offset + 6u), ReadF64(data, offset + 14u)};
  if (!IsCoordinate(point.x) || !IsCoordinate(point.y)) return std::nullopt;
  return point;
}

std::vector<Sketch> ReadSketches(Bytes data) {
  std::vector<Sketch> sketches;
  for (std::size_t offset = 0; offset < data.size(); ++offset) {
    if (const auto line = ReadLine(data, offset)) {
      if (!sketches.empty()) sketches.back().lines.push_back(*line);
    } else if (const auto point = ReadPoint(data, offset)) {
      if (sketches.empty() || !sketches.back().lines.empty())
        sketches.emplace_back();
      sketches.back().points.push_back(*point);
    }
  }
  return sketches;
}

/// Returns the numbers of the points along the lines, or nothing if they are
/// no closed chain in this order.
std::vector<std::size_t> FollowLines(const std::vector<Line>& lines,
                                     std::span<const uint16_t> entities) {
  for (const bool reversed : {false, true}) {
    std::vector<std::size_t> chain;
    for (const uint16_t entity : entities) {
      if (entity >= lines.size()) return {};
      Line line = lines[entity];
      if (chain.empty()) {
        if (reversed) std::swap(line.start, line.end);
        chain.push_back(line.start);
      } else if (line.end == chain.back()) {
        std::swap(line.start, line.end);
      } else if (line.start != chain.back()) {
        break;
      }
      chain.push_back(line.end);
    }
    if (chain.size() != entities.size() + 1u || chain.front() != chain.back())
      continue;
    chain.pop_back();
    return chain;
  }
  return {};
}

bool HasRectangle(std::span<const Vec2> points, Vec2 center, Vec2 side,
                  double tolerance) {
  const Rect2 bounds = BoundsOf(points);
  const auto equal = [&](double a, double b) {
    return std::abs(a - b) <= tolerance;
  };
  return equal((bounds.min.x + bounds.max.x) / 2.0, center.x) &&
         equal((bounds.min.y + bounds.max.y) / 2.0, center.y) &&
         ((side.y == center.y && equal(bounds.max.x, side.x)) ||
          (side.x == center.x && equal(bounds.max.y, side.y)));
}

bool IsSame(std::span<const Vec2> a, std::span<const Vec2> b) {
  return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                    [](Vec2 left, Vec2 right) {
                      return left.x == right.x && left.y == right.y;
                    });
}

/// Twice the area of the triangle, positive if it is counterclockwise.
double Turn(Vec2 a, Vec2 b, Vec2 c) {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

/// Tells whether two sides of the polygon cross.
bool CrossesItself(std::span<const Vec2> polygon) {
  const auto differ = [](double a, double b) {
    return (a > 0.0 && b < 0.0) || (a < 0.0 && b > 0.0);
  };
  for (std::size_t first = 0; first < polygon.size(); ++first) {
    const Vec2 a = polygon[first];
    const Vec2 b = polygon[(first + 1u) % polygon.size()];
    for (std::size_t second = first + 1u; second < polygon.size(); ++second) {
      const Vec2 c = polygon[second];
      const Vec2 d = polygon[(second + 1u) % polygon.size()];
      if (differ(Turn(a, b, c), Turn(a, b, d)) &&
          differ(Turn(c, d, a), Turn(c, d, b)))
        return true;
    }
  }
  return false;
}

/// A cubic spline without weights.
struct Spline {
  static constexpr std::size_t kDegree = 3;
  std::vector<double> knots;
  std::vector<Vec2> poles;

  /// The point at a parameter from knots[span] to knots[span + 1].
  Vec2 At(std::size_t span, double parameter) const {
    std::array<Vec2, kDegree + 1u> points{};
    for (std::size_t index = 0; index <= kDegree; ++index)
      points[index] = poles[span - kDegree + index];
    for (std::size_t level = 1; level <= kDegree; ++level) {
      for (std::size_t index = kDegree; index >= level; --index) {
        const double low = knots[span - kDegree + index];
        const double high = knots[span + 1u + index - level];
        const double part = high > low ? (parameter - low) / (high - low) : 0.0;
        points[index] = {(1.0 - part) * points[index - 1u].x +
                             part * points[index].x,
                         (1.0 - part) * points[index - 1u].y +
                             part * points[index].y};
      }
    }
    return points[kDegree];
  }
};

/// The number of knots, the knots, the number of poles and the poles, whose
/// third coordinate is zero.
std::optional<Spline> ReadSpline(Bytes data, std::size_t offset) {
  constexpr std::size_t kMinimumKnots = 8;
  constexpr std::size_t kMaximumKnots = 1000;
  constexpr double kMaximumKnot = 10.0;
  if (data.size() - offset < 4u) return std::nullopt;
  const std::size_t knots = ReadU32(data, offset);
  if (knots < kMinimumKnots || knots > kMaximumKnots) return std::nullopt;
  const std::size_t poles = knots - Spline::kDegree - 1u;
  const std::size_t count = offset + 4u + knots * 8u;
  if (count + 4u + poles * 24u > data.size() || ReadU32(data, count) != poles)
    return std::nullopt;
  Spline spline;
  for (std::size_t index = 0; index < knots; ++index) {
    const double knot = ReadF64(data, offset + 4u + index * 8u);
    if (!(std::abs(knot) < kMaximumKnot) ||
        (index > 0u && knot < spline.knots.back()))
      return std::nullopt;
    spline.knots.push_back(knot);
  }
  for (std::size_t index = 0; index < poles; ++index) {
    const std::size_t pole = count + 4u + index * 24u;
    const Vec2 point{ReadF64(data, pole), ReadF64(data, pole + 8u)};
    if (!(std::abs(point.x) < kMaximumM) || !(std::abs(point.y) < kMaximumM) ||
        !(std::abs(ReadF64(data, pole + 16u)) < kMinimumM))
      return std::nullopt;
    spline.poles.push_back(point);
  }
  return spline;
}

/// Returns points along the spline, or nothing if it is not closed.
std::vector<Vec2> ClosedPoints(const Spline& spline) {
  constexpr std::size_t kPointsPerSpan = 16;
  constexpr double kToleranceM = 1e-9;
  std::vector<Vec2> points;
  Vec2 end;
  for (std::size_t span = Spline::kDegree;
       span + Spline::kDegree + 1u < spline.knots.size(); ++span) {
    const double low = spline.knots[span];
    const double high = spline.knots[span + 1u];
    if (!(high > low)) continue;
    for (std::size_t index = 0; index < kPointsPerSpan; ++index)
      points.push_back(spline.At(
          span, low + (high - low) * static_cast<double>(index) /
                          static_cast<double>(kPointsPerSpan)));
    end = spline.At(span, high);
  }
  if (points.empty() || std::hypot(points.front().x - end.x,
                                   points.front().y - end.y) > kToleranceM)
    return {};
  return points;
}

}  // namespace

double DistanceToSegment(Vec2 point, Vec2 a, Vec2 b) {
  const Vec2 along{b.x - a.x, b.y - a.y};
  const double square = along.x * along.x + along.y * along.y;
  const double part =
      square > 0.0
          ? std::clamp(((point.x - a.x) * along.x + (point.y - a.y) * along.y) /
                           square,
                       0.0, 1.0)
          : 0.0;
  return std::hypot(a.x + part * along.x - point.x,
                    a.y + part * along.y - point.y);
}

Rect2 BoundsOf(std::span<const Vec2> points) {
  Rect2 bounds{points.front(), points.front()};
  for (const Vec2 point : points) {
    bounds.min = {std::min(bounds.min.x, point.x),
                  std::min(bounds.min.y, point.y)};
    bounds.max = {std::max(bounds.max.x, point.x),
                  std::max(bounds.max.y, point.y)};
  }
  return bounds;
}

std::vector<Vec2> FindLineLoop(Bytes sketch, std::span<const uint16_t> entities,
                               Vec2 center, Vec2 side) {
  constexpr std::size_t kMinimumLines = 3;
  constexpr double kToleranceM = 1e-8;
  if (entities.size() < kMinimumLines) return {};
  const std::vector<Sketch> sketches = ReadSketches(sketch);
  for (auto item = sketches.rbegin(); item != sketches.rend(); ++item) {
    const std::vector<std::size_t> chain = FollowLines(item->lines, entities);
    if (chain.empty()) continue;
    const std::size_t last = *std::max_element(chain.begin(), chain.end());
    // The first points can belong to the sketch before. The right ones have
    // the rectangle and do not cross.
    std::vector<Vec2> found;
    for (std::size_t first = 0; first + last < item->points.size(); ++first) {
      std::vector<Vec2> corners;
      for (const std::size_t point : chain)
        corners.push_back(item->points[first + point]);
      if (!HasRectangle(corners, center, side, kToleranceM) ||
          CrossesItself(corners))
        continue;
      if (!found.empty() && !IsSame(found, corners)) return {};
      found = std::move(corners);
    }
    if (!found.empty()) return found;
  }
  return {};
}

std::vector<Vec2> FindClosedSpline(Bytes sketch, Vec2 center, Vec2 side) {
  constexpr double kRelativeTolerance = 0.05;
  constexpr double kToleranceM = 1e-8;
  const double half = std::hypot(side.x - center.x, side.y - center.y);
  for (std::size_t offset = sketch.size(); offset-- > 0u;) {
    const auto spline = ReadSpline(sketch, offset);
    if (!spline) continue;
    std::vector<Vec2> points = ClosedPoints(*spline);
    if (!points.empty() &&
        (HasRectangle(points, center, side, kRelativeTolerance * half) ||
         HasRectangle(spline->poles, center, side, kToleranceM)))
      return points;
  }
  return {};
}

bool IsInPolygon(std::span<const Vec2> polygon, Vec2 point) {
  bool inside = false;
  for (std::size_t index = 0; index < polygon.size(); ++index) {
    const Vec2 a = polygon[index];
    const Vec2 b = polygon[(index + 1u) % polygon.size()];
    if ((a.y > point.y) != (b.y > point.y) &&
        point.x < a.x + (point.y - a.y) / (b.y - a.y) * (b.x - a.x))
      inside = !inside;
  }
  return inside;
}

std::vector<std::pair<Vec2, Vec2>> ClipLineToPolygon(
    std::span<const Vec2> polygon, Vec2 start, Vec2 end) {
  constexpr double kToleranceM = 1e-7;
  const auto at = [&](double part) {
    return Vec2{start.x + part * (end.x - start.x),
                start.y + part * (end.y - start.y)};
  };
  const auto is_inside = [&](Vec2 point) {
    if (IsInPolygon(polygon, point)) return true;
    for (std::size_t index = 0; index < polygon.size(); ++index) {
      if (DistanceToSegment(point, polygon[index],
                            polygon[(index + 1u) % polygon.size()]) <=
          kToleranceM)
        return true;
    }
    return false;
  };
  std::vector<double> parts = {0.0, 1.0};
  for (std::size_t index = 0; index < polygon.size(); ++index) {
    const Vec2 a = polygon[index];
    const Vec2 b = polygon[(index + 1u) % polygon.size()];
    const Vec2 normal{b.y - a.y, a.x - b.x};
    const double from = normal.x * (start.x - a.x) + normal.y * (start.y - a.y);
    const double to = normal.x * (end.x - a.x) + normal.y * (end.y - a.y);
    if (from == to) continue;
    const double part = from / (from - to);
    if (part > 0.0 && part < 1.0) parts.push_back(part);
  }
  std::sort(parts.begin(), parts.end());
  std::vector<std::pair<double, double>> spans;
  for (std::size_t index = 0; index + 1u < parts.size(); ++index) {
    const double low = parts[index];
    const double high = parts[index + 1u];
    if (!(high > low) || !is_inside(at((low + high) / 2.0))) continue;
    if (!spans.empty() && spans.back().second == low)
      spans.back().second = high;
    else
      spans.emplace_back(low, high);
  }
  std::vector<std::pair<Vec2, Vec2>> pieces;
  for (const auto& [low, high] : spans)
    pieces.emplace_back(low == 0.0 ? start : at(low),
                        high == 1.0 ? end : at(high));
  return pieces;
}

}  // namespace openswx::internal
