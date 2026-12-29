// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "sketch_curve_stream.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "object_stream.h"

// Behind the fields that all curves of a sketch have, a parabola continues with
//
//   u32 focus, u32 apex, i32 -2, i32 -2, f64 one, f64 rho
//
// a conic with
//
//   i32 -2, i32 -2, u32 point on the curve, u32 vertex, f64 one, f64 rho
//
// a spline with
//
//   u16 kind, u16 zero, u16 order, object with the list of its points:
//     u16 number, for each: object, u16 position, i32 -1, u32 zero
//   86 bytes, u32 number of knots, f64 knots,
//   u32 number of poles, 3 f64 for each, u32 zero
//   if the poles have weights: i32 -1, u32 one, u32 one
//   u32 number of values, u32 2 or 3 for a 3D sketch, 2 f64 with the start and
//   end of the curve, f64 values
//
// and a text with
//
//   object, text, 3 f64 position, u32 one if it has its own format, object:
//     text with the font, f64 height or -1, u32 height in points, 12 bytes,
//     f64, f64 factor of the width, 16 bytes, f64 factor of the spacing
//
// The values of a spline are its weights, else the parameters of its points.

namespace openswfeat::internal {
namespace {

constexpr double kTolerance = 1e-6;  // metres
constexpr uint32_t kMinusOne = 0xffffffff;

bool IsNear(const SketchPoint& a, const SketchPoint& b) {
  return Distance(a, b) < kTolerance;
}

SketchPoint Between(const SketchPoint& a, const SketchPoint& b, double part) {
  return {a.x + part * (b.x - a.x), a.y + part * (b.y - a.y),
          a.z + part * (b.z - a.z)};
}

// Whether a point has the same distance from the focus and the directrix.
bool IsOnParabola(const SketchParabola& parabola, const SketchPoint& point) {
  const auto& [focus, apex, start, end] = parabola;
  const double length = Distance(focus, apex);
  if (!(length > 0)) return false;
  const double along = ((point.x - apex.x) * (focus.x - apex.x) +
                        (point.y - apex.y) * (focus.y - apex.y) +
                        (point.z - apex.z) * (focus.z - apex.z)) /
                       length;
  return std::abs(along + length - Distance(point, focus)) < kTolerance;
}

// Skips an object of a class. Fails if there is another object.
void SkipClassTag(Cursor& in) {
  const uint32_t tag = in.U16();
  if (tag == kNewClass) {
    in.U16();
    in.Characters(in.U16());
  } else if (tag == kLongIndex) {
    if ((in.U32() & kLongClassFlag) == 0) in.Fail();
  } else if ((tag & kClassFlag) == 0) {
    in.Fail();
  }
}

// Empty if there is no such list.
std::vector<SketchPoint> ReadPointList(Cursor& in, const Points& points) {
  std::vector<SketchPoint> result;
  SkipClassTag(in);
  for (std::size_t count = in.U16(); count > 0; --count) {
    SkipClassTag(in);
    const auto point = PointAt(points, in.U16());
    if (in.U32() != kMinusOne || !point) return {};
    in.Zeros(4);
    if (!in.ok()) return {};
    result.push_back(*point);
  }
  return result;
}

// Fails if the number cannot be right.
std::vector<double> ReadNumbers(Cursor& in, std::size_t count) {
  constexpr std::size_t kMaxCount = 1'000'000;
  std::vector<double> result;
  if (count > kMaxCount) in.Fail();
  for (; count > 0 && in.ok(); --count) {
    result.push_back(in.F64());
    if (!std::isfinite(result.back())) in.Fail();
  }
  return result;
}

// Evaluates the curve by inserting a knot until it is a pole (de Boor).
//
// @param parameter Within the curve.
SketchPoint Evaluate(const SketchSpline& spline, double parameter) {
  const auto& knots = spline.knots;
  const std::size_t degree = spline.degree;
  // The last span that is not empty also has the end of the curve.
  std::size_t span = degree;
  for (std::size_t i = degree; i < spline.poles.size(); ++i)
    if (knots[i] <= parameter && knots[i] < knots[i + 1]) span = i;
  struct Product {
    SketchPoint point;
    double weight;
  };
  std::vector<Product> products;
  for (std::size_t i = span - degree; i <= span; ++i) {
    const auto& [position, weight] = spline.poles[i];
    products.push_back({Between({}, position, weight), weight});
  }
  for (std::size_t level = 1; level <= degree; ++level)
    for (std::size_t i = degree; i >= level; --i) {
      const double low = knots[span - degree + i];
      const double width = knots[span + 1 + i - level] - low;
      const double part = width > 0 ? (parameter - low) / width : 0;
      const auto& a = products[i - 1];
      auto& b = products[i];
      b = {Between(a.point, b.point, part),
           a.weight + part * (b.weight - a.weight)};
    }
  const auto& [point, weight] = products[degree];
  return Between({}, point, 1 / weight);
}

// Reads what is behind the poles.
//
// @return Whether the fields are as expected.
bool ReadWeights(Cursor& in, SketchKind sketch, SketchSpline& spline) {
  const uint32_t dimension = sketch == SketchKind::kPlane ? 2 : 3;
  in.Zeros(4);
  uint32_t count = in.U32();
  const bool has_weights = count == kMinusOne;
  if (has_weights) {
    if (in.U32() != 1 || in.U32() != 1) return false;
    count = in.U32();
    if (count != spline.poles.size()) return false;
  }
  if (in.U32() != dimension) return false;
  const double start = in.F64(), end = in.F64();
  if (!in.ok() || std::abs(start - spline.knots[spline.degree]) > kTolerance ||
      std::abs(end - spline.knots[spline.poles.size()]) > kTolerance)
    return false;
  if (!has_weights) return true;
  for (auto& pole : spline.poles) {
    pole.weight = in.F64();
    if (!in.ok() || !(pole.weight > 0)) return false;
  }
  return true;
}

}  // namespace

std::optional<SketchPoint> PointAt(const Points& points, uint32_t index) {
  if (index >= points.size() || !points[index].is_known) return {};
  return points[index].position;
}

double Distance(const SketchPoint& a, const SketchPoint& b) {
  const double x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
  // With three arguments, the rounding can be different.
  return z == 0 ? std::hypot(x, y) : std::hypot(x, y, z);
}

bool IsConic(std::span<const uint8_t> data, std::size_t at) {
  Cursor in(data, at);
  const bool has_no_focus = in.U32() == kNone && in.U32() == kNone;
  in = Cursor(data, at + 8);
  const bool has_no_vertex = in.U32() == kNone && in.U32() == kNone;
  in = Cursor(data, at + 16);
  return has_no_focus != has_no_vertex && in.F64() == 1.0;
}

std::optional<decltype(SketchCurve::geometry)> ReadConic(
    std::span<const uint8_t> data, std::size_t at, const Points& points,
    uint32_t start_index, uint32_t end_index) {
  Cursor in(data, at);
  const uint32_t focus_index = in.U32(), apex_index = in.U32();
  const uint32_t middle_index = in.U32(), vertex_index = in.U32();
  in.Skip(sizeof(double));
  const double rho = in.F64();
  const auto start = PointAt(points, start_index);
  const auto end = PointAt(points, end_index);
  if (!in.ok() || !(rho > 0) || !(rho < 1) || !start || !end) return {};
  if (middle_index == kNone && vertex_index == kNone) {
    const auto focus = PointAt(points, focus_index);
    const auto apex = PointAt(points, apex_index);
    if (!focus || !apex) return {};
    const SketchParabola result{*focus, *apex, *start, *end};
    if (!IsOnParabola(result, *start) || !IsOnParabola(result, *end)) return {};
    return result;
  }
  if (focus_index != kNone || apex_index != kNone) return {};
  const auto middle = PointAt(points, middle_index);
  const auto vertex = PointAt(points, vertex_index);
  if (!middle || !vertex ||
      !IsNear(*middle, Between(Between(*start, *end, 0.5), *vertex, rho)))
    return {};
  return SketchConic{*start, *end, *vertex, rho};
}

std::optional<SketchSpline> ReadSpline(std::span<const uint8_t> data,
                                       std::size_t at, const Points& points,
                                       uint32_t start_index, uint32_t end_index,
                                       SketchKind sketch) {
  constexpr std::size_t kUnknownSize = 86;
  constexpr uint32_t kMaxOrder = 30;
  constexpr double kMaxHeight = 1e-9;  // metres, for rounding errors
  Cursor in(data, at);
  in.Skip(2);
  in.Zeros(2);
  const uint32_t order = in.U16();
  if (!in.ok() || order < 2 || order > kMaxOrder) return {};
  SketchSpline result;
  result.degree = order - 1;
  result.points = ReadPointList(in, points);
  if (result.points.empty()) return {};
  in.Skip(kUnknownSize);
  result.knots = ReadNumbers(in, in.U32());
  const std::size_t count = in.U32();
  if (!in.ok() || count < order || result.knots.size() != count + order ||
      !std::ranges::is_sorted(result.knots))
    return {};
  for (std::size_t i = 0; i < count; ++i) {
    const auto pole = ReadNumbers(in, 3);
    if (!in.ok()) return {};
    const bool is_plane = sketch == SketchKind::kPlane;
    if (is_plane && !(std::abs(pole[2]) < kMaxHeight)) return {};
    result.poles.push_back({{pole[0], pole[1], is_plane ? 0.0 : pole[2]}});
  }
  const double begin = result.knots[result.degree], end = result.knots[count];
  const auto start_point = PointAt(points, start_index);
  const auto end_point = PointAt(points, end_index);
  if (!ReadWeights(in, sketch, result) || !(begin < end) || !start_point ||
      !end_point || !IsNear(Evaluate(result, begin), *start_point) ||
      !IsNear(Evaluate(result, end), *end_point))
    return {};
  return result;
}

std::optional<SketchText> ReadText(std::span<const uint8_t> data,
                                   std::size_t at) {
  constexpr uint32_t kOwnFormat = 1, kDocumentFormat = 3;
  constexpr double kMaxFactor = 1000;
  constexpr double kNoLength = -1.0;
  Cursor in(data, at);
  SkipClassTag(in);
  SketchText result;
  if (!in.ok()) return {};
  result.text = in.Text();
  const auto position = ReadNumbers(in, 3);
  const uint32_t source = in.U32();
  if (!in.ok()) return {};
  result.position = {position[0], position[1], 0.0};
  if (source == kDocumentFormat && in.U16() == 0 && in.ok()) return result;
  if (source != kOwnFormat) return {};
  SkipClassTag(in);
  if (!in.ok()) return {};
  SketchTextFormat format;
  format.font = in.Text();
  const double height = in.F64();
  const FontPoints font_points{in.U32()};
  if (height == kNoLength)
    format.height = font_points;
  else
    format.height = Length{height};
  in.Skip(20);
  format.width_factor = in.F64();
  in.Skip(16);
  format.spacing_factor = in.F64();
  const bool is_height =
      height == kNoLength ? font_points.value > 0 : height > 0;
  const auto is_factor = [](double value) {
    return value > 0 && value < kMaxFactor;
  };
  if (!in.ok() || !is_height || !is_factor(format.width_factor) ||
      !is_factor(format.spacing_factor))
    return {};
  result.format = std::move(format);
  return result;
}

}  // namespace openswfeat::internal
