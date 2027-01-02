// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "sketch_block_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include "object_stream.h"
#include "openswfeat/sketch.h"

// A block is stored inside of the sketch, in front of its own lists: the
// feature that inserts it, and inside of that the one that defines it. The
// definition has the same lists as a sketch. Behind it are the points and
// curves of the sketch itself, if there are any, and then a list with the
// block:
//
//   u32 number of entries, u32 number of the feature that inserts the block,
//   sgBlock: u32 zero, u32 the same number, head of 64 bytes as other entries,
//            rotation (9 f64), u8 one, 7 zeros, 3 f64 translation, f64 scale
//
// A point s of the block is at s + translation in the sketch. All known blocks
// have no rotation and the scale one. How these are applied is not proved.

namespace openswfeat::internal {
namespace {

struct Translation {
  double x = 0;
  double y = 0;
};

struct BlockEntry {
  Translation translation;
  std::size_t end = 0;
};

// @param at Behind the name of the class.
std::optional<BlockEntry> ReadBlockEntry(std::span<const uint8_t> data,
                                         std::size_t at, FeatureId instance) {
  constexpr std::size_t kListSize = 8, kOneAt = 48, kBehindOne = 8;
  constexpr std::size_t kBehindRotation = 7;
  constexpr std::string_view kName = "sgBlock";
  constexpr std::size_t kDeclarationSize = 6 + kName.size();
  constexpr std::array<double, 9> kNoRotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
  constexpr double kMax = 1e4;  // in metres
  if (at < kDeclarationSize + kListSize) return {};
  Cursor list(data, at - kDeclarationSize - kListSize);
  const uint32_t count = list.U32();
  if (count != 1 || list.U32() != instance.value) return {};

  Cursor in(data, at);
  in.Zeros(sizeof(uint32_t));
  if (in.U32() != instance.value) return {};
  in.Skip(kOneAt);
  if (in.F64() != 1.0) return {};
  in.Zeros(kBehindOne);
  for (const double expected : kNoRotation)
    if (in.F64() != expected) return {};
  if (in.U8() != 1) return {};
  in.Zeros(kBehindRotation);
  const Translation by{in.F64(), in.F64()};
  const double z = in.F64(), scale = in.F64();
  // The comparisons also exclude numbers that are not finite.
  const bool is_plausible = std::abs(by.x) < kMax && std::abs(by.y) < kMax;
  if (!in.ok() || !is_plausible || z != 0 || scale != 1) return {};
  return BlockEntry{by, in.at()};
}

// Moves all points of a sketch.
class Mover {
 public:
  explicit Mover(Translation by) : by_(by) {}

  void operator()(SketchPoint& point) const {
    point.x += by_.x;
    point.y += by_.y;
  }
  void operator()(UnreadCurve&) const {}
  void operator()(SketchLine& line) const { Move(line.start, line.end); }
  void operator()(SketchCircle& circle) const { Move(circle.center); }
  void operator()(SketchArc& arc) const {
    Move(arc.center, arc.start, arc.end);
  }
  void operator()(SketchEllipse& ellipse) const {
    Move(ellipse.center, ellipse.first_axis_end, ellipse.second_axis_end);
    if (ellipse.arc) (*this)(*ellipse.arc);
  }
  void operator()(SketchParabola& curve) const {
    Move(curve.focus, curve.apex, curve.start, curve.end);
  }
  void operator()(SketchConic& curve) const {
    Move(curve.start, curve.end, curve.vertex);
  }
  void operator()(SketchSpline& spline) const {
    for (auto& pole : spline.poles) (*this)(pole.position);
    for (auto& point : spline.points) (*this)(point);
  }
  void operator()(SketchText& text) const {
    // A text along a curve has no position.
    if (text.position != SketchPoint{}) (*this)(text.position);
  }

 private:
  template <typename... Points>
  void Move(Points&... points) const {
    ((*this)(points), ...);
  }

  Translation by_;
};

// Adds the content of a block behind that of the sketch.
void AddBlock(const Sketch& block, Translation translation,
              StoredSketch& result) {
  const Mover mover(translation);
  for (SketchPoint point : block.points) {
    mover(point);
    result.sketch->points.push_back(point);
  }
  for (SketchCurve curve : block.curves) {
    std::visit(mover, curve.geometry);
    result.sketch->curves.push_back(std::move(curve));
    // Its own number only counts within the block.
    result.layout.curve_numbers.push_back(0);
  }
}

}  // namespace

StoredSketch ReadSketchOfBlock(std::span<const uint8_t> data,
                               std::span<const ClassDeclaration> declarations,
                               const StoredSketchBlock& block) {
  constexpr std::string_view kBlockClass = "sgBlock";
  const auto& range = block.range;
  const StoredSketch unreadable{
      .has_geometry = true, .sketch = {}, .layout = {}};
  const auto declared =
      std::ranges::find_if(declarations, [&](const ClassDeclaration& item) {
        return item.name == kBlockClass && item.begin >= range.begin &&
               item.end <= range.end;
      });
  if (declared == declarations.end()) return unreadable;
  const auto entry = ReadBlockEntry(data, declared->end, block.instance);
  if (!entry) return unreadable;

  const auto read = [&](std::size_t begin, std::size_t end) {
    return ReadSketch(data, begin, end, SketchKind::kPlane);
  };
  const auto definition = read(range.begin, declared->begin);
  if (!definition.sketch || read(entry->end, range.end).has_geometry)
    return unreadable;
  StoredSketch result = read(definition.layout.end, declared->begin);
  if (!result.has_geometry) {
    result.has_geometry = true;
    result.sketch.emplace();
    result.layout.curves_end = result.layout.end = declared->begin;
  }
  if (!result.sketch || result.layout.end != declared->begin) return unreadable;
  AddBlock(*definition.sketch, entry->translation, result);

  const auto placement = FindPlacement(data, entry->end, range.end);
  result.sketch->placement.reset();
  result.layout.placement_end.reset();
  if (placement) {
    result.sketch->placement = placement->placement;
    result.layout.placement_end = placement->end;
  }
  return result;
}

}  // namespace openswfeat::internal
