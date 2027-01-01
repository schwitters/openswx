// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_hidden_line_geometry.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <optional>

namespace openswx {
namespace {

struct ParameterInterval {
  double start = 0.0;
  double end = 1.0;
};

double ColumnDot(const std::array<double, 9> &matrix, std::size_t column,
                 Vec3 point) {
  return matrix[column] * point.x + matrix[3u + column] * point.y +
         matrix[6u + column] * point.z;
}

bool ClipLinearLowerBound(double value_at_start, double value_at_end,
                          double lower_bound, ParameterInterval &interval) {
  constexpr double kLinearTolerance = 1e-18;
  const double delta = value_at_end - value_at_start;
  if (std::abs(delta) < kLinearTolerance) {
    return value_at_start >= lower_bound;
  }
  const double crossing = (lower_bound - value_at_start) / delta;
  if (delta > 0.0) {
    interval.start = std::max(interval.start, crossing);
  } else {
    interval.end = std::min(interval.end, crossing);
  }
  return interval.start < interval.end;
}

constexpr double kDepthToleranceM = 1e-7;

double Length(Vec3 value) { return std::hypot(value.x, value.y, value.z); }

Vec3 Difference(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

double Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Returns the height of an arc over its chord. The arc turns by an angle with
// the given cosine.
double ArcHeight(double chord, double cosine) {
  return chord / 2.0 * std::tan(std::acos(std::clamp(cosine, 0.0, 1.0)) / 4.0);
}

double DistanceToLine(Vec3 point, const Line3D &line) {
  const Vec3 along = Difference(line.end, line.start);
  const Vec3 offset = Difference(point, line.start);
  const double square = Dot(along, along);
  const double t =
      square > 0.0 ? std::clamp(Dot(offset, along) / square, 0.0, 1.0) : 0.0;
  return Length(Difference(offset, {t * along.x, t * along.y, t * along.z}));
}

// Returns how far behind a triangle an edge of the curved face that it
// approximates can be. This follows from the height of the arcs over the sides,
// with the angle between the normals of the face at the corners. It is zero for
// plane faces.
double Deviation(const FaceTessellation &face,
                 const std::array<uint32_t, 3> &indices, Vec3 to_viewer) {
  if (face.normals.size() != face.vertices.size())
    return 0.0;
  double deviation = 0.0;
  for (std::size_t side = 0u; side < 3u; ++side) {
    const uint32_t from = indices[side], to = indices[(side + 1u) % 3u];
    const Vec3 &p = face.vertices[from], &q = face.vertices[to];
    const Vec3 &m = face.normals[from], &n = face.normals[to];
    const double lengths = Length(m) * Length(n);
    if (!(lengths > 0.0))
      return 0.0;
    const double cosine = Dot(m, n) / lengths;
    // The normals are stored in single precision.
    constexpr double kPlaneCosine = 1.0 - 1e-6;
    if (cosine > kPlaneCosine)
      continue;
    const bool bulges = Dot(Difference(n, m), Difference(q, p)) > 0.0;
    const bool faces_viewer = Dot(m, to_viewer) + Dot(n, to_viewer) > 0.0;
    // The mesh of a hollow face is before it. Seen at an angle, its edge can
    // also be behind the next triangle, whose plane is farther away. The mesh
    // of other faces is behind them, but the edge consists of chords, too.
    const double margin = bulges == faces_viewer ? 1.01 : 2.0;
    deviation = std::max(deviation,
                         margin * ArcHeight(Length(Difference(q, p)), cosine));
  }
  return deviation;
}

// Returns the distance along the depth at which a line is on the face of the
// triangle.
double DepthTolerance(const Vec3 &a, const Vec3 &b, const Vec3 &c,
                      double deviation) {
  const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z};
  const Vec3 v{c.x - a.x, c.y - a.y, c.z - a.z};
  const double depth = std::abs(u.x * v.y - u.y * v.x);
  if (deviation == 0.0 || depth == 0.0)
    return kDepthToleranceM;
  const double length =
      std::hypot(u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, depth);
  return kDepthToleranceM + deviation * length / depth;
}

} // namespace

FaceOccluder::Point FaceOccluder::Project(const std::array<double, 9> &matrix,
                                          Vec3 point) {
  return {ColumnDot(matrix, 0u, point), ColumnDot(matrix, 1u, point),
          ColumnDot(matrix, 2u, point)};
}

double FaceOccluder::Along(Vec2 direction, const Point &point) {
  return direction.x * point.x + direction.y * point.y;
}

FaceOccluder::FaceOccluder(std::span<const FaceTessellation> faces,
                           const std::array<double, 9> &model_to_view)
    : model_to_view_(model_to_view), faces_(faces) {
  for (std::size_t face_index = 0u; face_index < faces.size(); ++face_index) {
    const FaceTessellation &face = faces[face_index];
    for (const std::array<uint32_t, 3> &indices : face.triangles) {
      if (std::any_of(indices.begin(), indices.end(), [&](uint32_t index) {
            return index >= face.vertices.size();
          }))
        continue;
      const std::array<Point, 3> triangle = {
          Project(model_to_view, face.vertices[indices[0]]),
          Project(model_to_view, face.vertices[indices[1]]),
          Project(model_to_view, face.vertices[indices[2]])};
      if (std::all_of(triangle.begin(), triangle.end(), [](const Point &point) {
            return std::isfinite(point.x) && std::isfinite(point.y);
          })) {
        triangles_.push_back(triangle);
        triangle_faces_.push_back(face_index);
        const auto corner = [&](std::size_t index) {
          const Point &point = triangle[index];
          return Vec3{point.x, point.y, point.depth};
        };
        depth_tolerances_.push_back(DepthTolerance(
            corner(0u), corner(1u), corner(2u),
            Deviation(face, indices,
                      {model_to_view[2], model_to_view[5], model_to_view[8]})));
      }
    }
  }
  if (triangles_.empty())
    return;

  for (std::size_t axis = 0u; axis < directions_.size(); ++axis) {
    const Vec2 along{model_to_view[3u * axis], model_to_view[3u * axis + 1u]};
    const double length = std::hypot(along.x, along.y);
    // An axis towards the viewer has no direction.
    constexpr double kShortest = 1e-3;
    directions_[axis] = length > kShortest
                            ? Vec2{-along.y / length, along.x / length}
                            : Vec2{1.0, 0.0};
  }
  order_.resize(triangles_.size());
  std::iota(order_.begin(), order_.end(), std::size_t{0u});
  nodes_.reserve(triangles_.size());
  BuildNode(0u, order_.size());
}

// Appends the node of these triangles and all nodes below it.
void FaceOccluder::BuildNode(std::size_t first, std::size_t last) {
  constexpr std::size_t kLeafSize = 4u;
  const std::size_t index = nodes_.size();
  Node node;
  node.first = first;
  node.last = last;
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  node.low.fill(kInfinity);
  node.high.fill(-kInfinity);
  node.depth = -kInfinity;
  const bool is_leaf = last - first <= kLeafSize;
  for (std::size_t i = first; is_leaf && i < last; ++i) {
    for (const Point &point : triangles_[order_[i]]) {
      for (std::size_t k = 0u; k < directions_.size(); ++k) {
        const double value = Along(directions_[k], point);
        node.low[k] = std::min(node.low[k], value);
        node.high[k] = std::max(node.high[k], value);
      }
      node.depth = std::max(node.depth, point.depth);
    }
  }
  nodes_.push_back(node);
  if (is_leaf) return;
  // Three times the coordinate of the center.
  const auto position = [&](std::size_t triangle, std::size_t direction) {
    const auto &[a, b, c] = triangles_[triangle];
    return Along(directions_[direction], a) + Along(directions_[direction], b) +
           Along(directions_[direction], c);
  };
  // The direction in which the centers are farthest apart. The size of the node
  // does not tell it: a single long triangle would choose the same direction
  // again and again, although it does not separate the other ones. Some of the
  // triangles tell it well enough, and any direction gives a correct tree.
  constexpr std::size_t kMaximumSamples = 1024u;
  const std::size_t step = 1u + (last - first) / kMaximumSamples;
  std::size_t widest = 0u;
  double width = -1.0;
  for (std::size_t k = 0u; k < directions_.size(); ++k) {
    double low = kInfinity, high = -kInfinity;
    for (std::size_t i = first; i < last; i += step) {
      const double value = position(order_[i], k);
      low = std::min(low, value);
      high = std::max(high, value);
    }
    if (high - low > width) {
      width = high - low;
      widest = k;
    }
  }
  // Halves the number of triangles, so that the depth of the tree is limited.
  const std::size_t middle = first + (last - first) / 2u;
  {
    std::vector<std::pair<double, std::size_t>> positions;
    positions.reserve(last - first);
    for (std::size_t i = first; i < last; ++i)
      positions.emplace_back(position(order_[i], widest), order_[i]);
    std::nth_element(
        positions.begin(),
        positions.begin() + static_cast<std::ptrdiff_t>(middle - first),
        positions.end());
    for (std::size_t i = first; i < last; ++i)
      order_[i] = positions[i - first].second;
  }
  BuildNode(first, middle);
  const std::size_t right = nodes_.size();
  nodes_[index].right = right;
  BuildNode(middle, last);
  // The box around those of both halves.
  for (const std::size_t child : {index + 1u, right}) {
    const Node part = nodes_[child];
    Node& whole = nodes_[index];
    for (std::size_t k = 0u; k < directions_.size(); ++k) {
      whole.low[k] = std::min(whole.low[k], part.low[k]);
      whole.high[k] = std::max(whole.high[k], part.high[k]);
    }
    whole.depth = std::max(whole.depth, part.depth);
  }
}

FaceOccluder::CurveIndex
FaceOccluder::IndexCurve(std::span<const Line3D> curve) {
  CurveIndex out;
  std::vector<double> lengths(curve.size());
  std::vector<Vec3> directions(curve.size());
  for (std::size_t index = 0u; index < curve.size(); ++index) {
    directions[index] = Difference(curve[index].end, curve[index].start);
    lengths[index] = Length(directions[index]);
  }
  out.tolerances.assign(curve.size(), 1e-6);
  for (std::size_t index = 0u; index < curve.size(); ++index) {
    // The lines of the curve are chords, too.
    double &tolerance = out.tolerances[index];
    for (const std::size_t next : {index - 1u, index + 1u}) {
      if (next >= curve.size())
        continue;
      const double product = lengths[index] * lengths[next];
      if (product > 0.0)
        tolerance =
            std::max(tolerance,
                     1e-6 + ArcHeight(lengths[index],
                                      Dot(directions[index], directions[next]) /
                                          product));
    }
  }

  const std::size_t leaves = std::bit_ceil(curve.size());
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  out.boxes.assign(2u * leaves - 1u, {{kInfinity, kInfinity, kInfinity},
                                      {-kInfinity, -kInfinity, -kInfinity}});
  for (std::size_t index = 0u; index < curve.size(); ++index) {
    // Slightly wider, so that rounding cannot exclude a corner.
    const double margin = 1.001 * out.tolerances[index];
    const Vec3 &a = curve[index].start, &b = curve[index].end;
    out.boxes[leaves - 1u + index] = {
        {std::min(a.x, b.x) - margin, std::min(a.y, b.y) - margin,
         std::min(a.z, b.z) - margin},
        {std::max(a.x, b.x) + margin, std::max(a.y, b.y) + margin,
         std::max(a.z, b.z) + margin}};
  }
  for (std::size_t index = leaves - 1u; index-- > 0u;) {
    const Box &a = out.boxes[2u * index + 1u], &b = out.boxes[2u * index + 2u];
    out.boxes[index] = {{std::min(a.low.x, b.low.x), std::min(a.low.y, b.low.y),
                         std::min(a.low.z, b.low.z)},
                        {std::max(a.high.x, b.high.x),
                         std::max(a.high.y, b.high.y),
                         std::max(a.high.z, b.high.z)}};
  }
  return out;
}

// Returns whether at least two corners of the mesh are on the curve. Corners at
// the end of a face are exactly on its edges.
bool FaceOccluder::EndsAt(std::size_t face, std::span<const Line3D> curve) {
  const auto [known, added] = ends_at_.try_emplace({face, curve.data()}, false);
  if (!added)
    return known->second;
  auto found = curves_.find(curve.data());
  if (found == curves_.end())
    found = curves_.emplace(curve.data(), IndexCurve(curve)).first;
  const CurveIndex &index = found->second;
  const std::size_t inner = index.boxes.size() / 2u;
  // Returns the first line of the curve that the corner is on.
  std::vector<std::size_t> pending;
  const auto line_at = [&](const Vec3 &vertex) -> std::optional<std::size_t> {
    pending.assign(1u, 0u);
    while (!pending.empty()) {
      const std::size_t node = pending.back();
      pending.pop_back();
      const auto &[low, high] = index.boxes[node];
      if (vertex.x < low.x || vertex.x > high.x || vertex.y < low.y ||
          vertex.y > high.y || vertex.z < low.z || vertex.z > high.z)
        continue;
      if (node < inner) {
        pending.push_back(2u * node + 2u);
        pending.push_back(2u * node + 1u);
        continue;
      }
      const std::size_t line = node - inner;
      if (line < curve.size() &&
          !(DistanceToLine(vertex, curve[line]) > index.tolerances[line]))
        return line;
    }
    return std::nullopt;
  };
  std::optional<Vec3> first;
  for (const Vec3 &vertex : faces_[face].vertices) {
    const auto line = line_at(vertex);
    if (!line)
      continue;
    if (first &&
        Length(Difference(vertex, *first)) > 2.0 * index.tolerances[*line])
      return known->second = true;
    if (!first)
      first = vertex;
  }
  return false;
}

std::vector<LineVisibilitySpan>
FaceOccluder::Split(const Line3D &line, std::span<const Line3D> curve) {
  constexpr double kBarycentricTolerance = 1e-9;
  constexpr double kParameterMergeTolerance = 1e-8;
  const Point line_start = Project(model_to_view_, line.start);
  const Point line_end = Project(model_to_view_, line.end);
  if (triangles_.empty() || !std::isfinite(line_start.x) ||
      !std::isfinite(line_start.y) || !std::isfinite(line_end.x) ||
      !std::isfinite(line_end.y))
    return {{0.0, 1.0, false}};
  std::vector<ParameterInterval> hidden_intervals;

  const double farthest = std::min(line_start.depth, line_end.depth);
  std::array<double, 3> starts, ends;
  for (std::size_t k = 0u; k < directions_.size(); ++k) {
    starts[k] = Along(directions_[k], line_start);
    ends[k] = Along(directions_[k], line_end);
  }
  // The hidden parts so far, apart from each other and in ascending order.
  std::vector<ParameterInterval> known;
  const auto is_known = [&](const ParameterInterval &part) {
    return std::any_of(known.begin(), known.end(),
                       [&](const ParameterInterval &item) {
                         return item.start <= part.start &&
                                item.end >= part.end;
                       });
  };
  const auto add_known = [&](ParameterInterval part) {
    auto first = std::find_if(
        known.begin(), known.end(),
        [&](const ParameterInterval &item) { return item.end >= part.start; });
    auto last = first;
    for (; last != known.end() && last->start <= part.end; ++last) {
      part.start = std::min(part.start, last->start);
      part.end = std::max(part.end, last->end);
    }
    known.insert(known.erase(first, last), part);
  };
  // Whether a triangle in the node can hide more of the line.
  const auto can_hide = [&](const Node &node) {
    // Wider than the tolerances of the test against a triangle.
    constexpr double kMarginM = 1e-8;
    if (node.depth + kMarginM < farthest)
      return false;
    ParameterInterval inside;
    for (std::size_t k = 0u; k < directions_.size(); ++k) {
      if (!ClipLinearLowerBound(starts[k], ends[k], node.low[k] - kMarginM,
                                inside) ||
          !ClipLinearLowerBound(-starts[k], -ends[k], -node.high[k] - kMarginM,
                                inside))
        return false;
    }
    return !is_known(inside);
  };
  const auto test_triangle = [&](std::size_t triangle) {
    const auto &[a, b, c] = triangles_[triangle];
    const double denominator =
        (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
    if (std::abs(denominator) < 1e-18)
      return;
    const auto weights = [&, &a = a, &b = b, &c = c](Point point) {
      const double weight_a =
          ((b.y - c.y) * (point.x - c.x) + (c.x - b.x) * (point.y - c.y)) /
          denominator;
      const double weight_b =
          ((c.y - a.y) * (point.x - c.x) + (a.x - c.x) * (point.y - c.y)) /
          denominator;
      return std::array<double, 3>{weight_a, weight_b,
                                   1.0 - weight_a - weight_b};
    };
    const std::array<double, 3> start_weights = weights(line_start);
    const std::array<double, 3> end_weights = weights(line_end);
    ParameterInterval interval;
    bool intersects = true;
    for (std::size_t index = 0u; index < 3u; ++index) {
      if (!ClipLinearLowerBound(start_weights[index], end_weights[index],
                                -kBarycentricTolerance, interval)) {
        intersects = false;
        break;
      }
    }
    if (!intersects)
      return;

    const double face_depth_at_start = start_weights[0] * a.depth +
                                       start_weights[1] * b.depth +
                                       start_weights[2] * c.depth;
    const double face_depth_at_end = end_weights[0] * a.depth +
                                     end_weights[1] * b.depth +
                                     end_weights[2] * c.depth;
    const double depth_difference_at_start =
        face_depth_at_start - line_start.depth;
    const double depth_difference_at_end = face_depth_at_end - line_end.depth;
    const ParameterInterval covered = interval;
    if (!ClipLinearLowerBound(depth_difference_at_start,
                              depth_difference_at_end, kDepthToleranceM,
                              interval)) {
      return;
    }
    const double tolerance = depth_tolerances_[triangle];
    if (tolerance > kDepthToleranceM && !curve.empty() &&
        std::min(depth_difference_at_start, depth_difference_at_end) <
            tolerance &&
        EndsAt(triangle_faces_[triangle], curve)) {
      interval = covered;
      if (!ClipLinearLowerBound(depth_difference_at_start,
                                depth_difference_at_end, tolerance, interval))
        return;
    }
    interval.start = std::clamp(interval.start, 0.0, 1.0);
    interval.end = std::clamp(interval.end, 0.0, 1.0);
    if (interval.end - interval.start > kParameterMergeTolerance &&
        !is_known(interval)) {
      hidden_intervals.push_back(interval);
      add_known(interval);
      hiding_.push_back(triangle);
    }
  };
  const ParameterInterval whole;
  // The next line is often behind the same triangles.
  std::swap(hiding_, last_hiding_);
  hiding_.clear();
  for (const std::size_t triangle : last_hiding_)
    test_triangle(triangle);
  if (is_known(whole))
    return {{0.0, 1.0, true}};
  pending_.assign(1u, 0u);
  while (!pending_.empty()) {
    const std::size_t node_index = pending_.back();
    pending_.pop_back();
    const Node &node = nodes_[node_index];
    if (!can_hide(node))
      continue;
    if (node.right != 0u) {
      // The nearer one first, because it can hide the whole line.
      const bool right_first =
          nodes_[node.right].depth > nodes_[node_index + 1u].depth;
      pending_.push_back(right_first ? node_index + 1u : node.right);
      pending_.push_back(right_first ? node.right : node_index + 1u);
      continue;
    }
    for (std::size_t entry = node.first; entry < node.last; ++entry)
      test_triangle(order_[entry]);
    if (is_known(whole))
      return {{0.0, 1.0, true}};
  }

  if (hidden_intervals.empty())
    return {{0.0, 1.0, false}};
  std::sort(hidden_intervals.begin(), hidden_intervals.end(),
            [](const ParameterInterval &left, const ParameterInterval &right) {
              return left.start < right.start;
            });
  std::vector<ParameterInterval> merged;
  for (const ParameterInterval interval : hidden_intervals) {
    if (merged.empty() ||
        interval.start > merged.back().end + kParameterMergeTolerance) {
      merged.push_back(interval);
    } else {
      merged.back().end = std::max(merged.back().end, interval.end);
    }
  }

  std::vector<LineVisibilitySpan> spans;
  double cursor = 0.0;
  for (const ParameterInterval interval : merged) {
    if (interval.start > cursor + kParameterMergeTolerance) {
      spans.push_back({cursor, interval.start, false});
    }
    spans.push_back({std::max(cursor, interval.start), interval.end, true});
    cursor = interval.end;
  }
  if (cursor < 1.0 - kParameterMergeTolerance) {
    spans.push_back({cursor, 1.0, false});
  }
  return spans;
}

std::vector<LineVisibilitySpan> DrawingGeometryReader::SplitLineByTessellation(
    const Line3D &line, std::span<const FaceTessellation> faces,
    const std::array<double, 9> &model_to_view) {
  return FaceOccluder(faces, model_to_view).Split(line);
}

bool DrawingGeometryReader::IsLineHiddenByTessellation(
    const Line3D &line, std::span<const FaceTessellation> faces,
    const std::array<double, 9> &model_to_view) {
  double hidden_fraction = 0.0;
  for (const LineVisibilitySpan span :
       SplitLineByTessellation(line, faces, model_to_view)) {
    if (span.hidden)
      hidden_fraction += span.end_fraction - span.start_fraction;
  }
  return hidden_fraction >= 0.5;
}

} // namespace openswx
