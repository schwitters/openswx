// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "contour_stream.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "object_stream.h"

// Behind the placement of a sketch are:
//
//   u32 between 1 and 8, i32 -1 or less, u32 zero, u32, u16, object or none
//
// There is no object if the whole sketch is used. Otherwise it is a
// moContourChooser_c, which has only been seen behind -1. Its fields are:
//
//   u16 number of areas, areas, u32 one, number of an object, u32, u32,
//   u16 number of arrays, arrays of chains
//
// An area is what the curves of the sketch enclose, even if they cross each
// other:
//
//   tag, u16 number of edges, edges, u16 one, tag, u32 one, 3 f64 centre of the
//   box in the part, f64 its diagonal or -1, u32 one, number of an object,
//   u16, 14 zeros, u32
//
// An edge has a list of faces like those of fillets, see edge_stream.cc and
// FaceReader::ReadSketchEdge. The number of a curve is the one in front of its
// entry in the sketch.
//
// A chain has whole curves:
//
//   tag, u16 number of curves, their u32 numbers, 30 bytes, text, u16 zero,
//   u32 position, 20 zeros
//
// The fields of areas and chains are known from the notes of
// https://github.com/cadmpeg/cadmpeg.

namespace openswfeat::internal {
namespace {

constexpr std::string_view kChooserClass = "moContourChooser_c";

/// The numbers of its curves.
using StoredContour = std::vector<uint32_t>;

bool IsDeclared(const std::vector<ClassDeclaration>& declarations) {
  return std::ranges::find(declarations, kChooserClass,
                           &ClassDeclaration::name) != declarations.end();
}

// Skips the tag of the chooser.
//
// @return False if this is or can be another object.
bool SkipChooserTag(Cursor& in, std::span<const uint8_t> data,
                    const StreamClasses& classes) {
  const std::size_t begin = in.at();
  Cursor tag = in;
  if (!SkipClass(in, data)) return false;
  const auto& declarations = classes.declarations;
  const auto& ranges = classes.numbers.ranges;
  const auto number = ReadClassTag(tag);
  for (std::size_t i = 0; i < declarations.size(); ++i) {
    if (declarations[i].name != kChooserClass) continue;
    if (!number) return declarations[i].begin == begin;
    return i < ranges.size() && *number >= ranges[i].low &&
           *number <= ranges[i].high;
  }
  return number && IsDeclared(classes.earlier_declarations) &&
         classes.numbers.IsOfOtherStream(*number);
}

// Moves the cursor behind the next mark of a list of faces.
bool SkipFacesMark(Cursor& in, std::span<const uint8_t> data) {
  constexpr std::size_t kMaxDistance = 2000;
  const auto rest =
      data.subspan(in.at(), std::min(kMaxDistance, data.size() - in.at()));
  const auto found = std::ranges::search(rest, kFacesMark);
  if (found.empty()) return false;
  in.Skip(static_cast<std::size_t>(found.end() - rest.begin()));
  return true;
}

// @return The number of the curve that the edge belongs to.
std::optional<uint32_t> ReadEdge(Cursor& in, std::span<const uint8_t> data,
                                 const FaceReader& faces, FeatureId sketch) {
  if (!SkipFacesMark(in, data)) return std::nullopt;
  in.Skip(kFacesOffset);
  const auto curve = faces.ReadSketchEdge(in);
  if (!curve || curve->sketch != sketch) return std::nullopt;
  return curve->number;
}

// Skips the box of an area. It is not used, because it can be outdated.
bool SkipBox(Cursor& in, std::span<const uint8_t> data) {
  constexpr std::size_t kPosition = 2, kZeros = 14, kLast = 4;
  constexpr double kMaxCoordinate = 1e4;  // metres
  constexpr double kNoDiagonal = -1;
  if (in.U16() != 1 || !SkipClass(in, data) || in.U32() != 1) return false;
  for (int i = 0; i < 3; ++i)
    if (!(std::abs(in.F64()) < kMaxCoordinate)) return false;
  const double diagonal = in.F64();
  if (diagonal != kNoDiagonal && !(diagonal > 0 && diagonal < kMaxCoordinate))
    return false;
  if (in.U32() != 1 || !ReadStoredNumber(in)) return false;
  in.Skip(kPosition);
  in.Zeros(kZeros);
  in.Skip(kLast);
  return in.ok();
}

// The size of the last edge is not known.
bool SkipToEndOfBox(Cursor& in, std::span<const uint8_t> data) {
  constexpr std::size_t kMaxDistance = 2000;
  for (std::size_t i = 0; i < kMaxDistance && !in.AtEnd(); ++i) {
    Cursor box = in;
    if (SkipBox(box, data)) {
      in = box;
      return true;
    }
    in.Skip(1);
  }
  return false;
}

std::optional<StoredContour> ReadArea(Cursor& in, std::span<const uint8_t> data,
                                      const FaceReader& faces,
                                      FeatureId sketch) {
  if (!SkipClass(in, data)) return std::nullopt;
  const std::size_t edges = in.U16();
  if (!in.ok() || edges == 0) return std::nullopt;
  StoredContour area;
  for (std::size_t i = 0; i < edges; ++i) {
    const auto curve = ReadEdge(in, data, faces, sketch);
    if (!curve) return std::nullopt;
    area.push_back(*curve);
  }
  if (!SkipToEndOfBox(in, data)) return std::nullopt;
  return area;
}

std::optional<StoredContour> ReadChain(Cursor& in,
                                       std::span<const uint8_t> data) {
  constexpr std::size_t kFields = 30, kNumber = 4, kZeros = 20;
  if (!SkipClass(in, data)) return std::nullopt;
  const std::size_t count = in.U16();
  StoredContour chain;
  for (std::size_t i = 0; i < count && in.ok(); ++i) chain.push_back(in.U32());
  in.Skip(kFields);
  static_cast<void>(in.Text());
  in.Zeros(2);
  in.Skip(kNumber);
  in.Zeros(kZeros);
  if (!in.ok() || chain.empty()) return std::nullopt;
  return chain;
}

// @param in Behind the tag of the chooser.
std::optional<std::vector<StoredContour>> ReadChooser(
    Cursor in, std::span<const uint8_t> data, const FaceReader& faces,
    FeatureId sketch) {
  constexpr std::size_t kUnknown = 8;
  std::vector<StoredContour> result;
  const std::size_t areas = in.U16();
  for (std::size_t i = 0; i < areas; ++i) {
    auto area = ReadArea(in, data, faces, sketch);
    if (!area) return std::nullopt;
    result.push_back(*std::move(area));
  }
  if (in.U32() != 1 || !ReadStoredNumber(in)) return std::nullopt;
  in.Skip(kUnknown);
  const std::size_t arrays = in.U16();
  for (std::size_t i = 0; i < arrays && in.ok(); ++i) {
    if (!SkipClass(in, data)) return std::nullopt;
    const std::size_t chains = in.U16();
    for (std::size_t j = 0; j < chains; ++j) {
      auto chain = ReadChain(in, data);
      if (!chain) return std::nullopt;
      result.push_back(*std::move(chain));
    }
  }
  if (!in.ok()) return std::nullopt;
  return result;
}

// Nothing if a number does not belong to exactly one curve.
std::optional<std::vector<std::size_t>> FindCurves(
    const StoredContour& stored, const std::vector<uint32_t>& numbers) {
  constexpr uint32_t kNoNumber = 0;
  std::vector<std::size_t> result;
  for (const uint32_t number : stored) {
    if (number == kNoNumber || std::ranges::count(numbers, number) != 1)
      return std::nullopt;
    result.push_back(static_cast<std::size_t>(
        std::ranges::find(numbers, number) - numbers.begin()));
  }
  return result;
}

// @param in At the chooser, if there is one.
// @param curve_numbers Of the curves of the sketch.
ContourSelection ReadSelection(Cursor in, std::span<const uint8_t> data,
                               const StreamClasses& classes,
                               const FaceReader& faces,
                               const std::vector<uint32_t>& curve_numbers,
                               FeatureId sketch) {
  const ContourSelection whole{ContourSelectionType::kWholeSketch, {}};
  if (Cursor object = in; ReadStoredNumber(object) == 0U) return whole;
  if (!SkipChooserTag(in, data, classes)) return {};
  const auto stored = ReadChooser(in, data, faces, sketch);
  if (!stored) return {};
  if (stored->empty()) return whole;
  ContourSelection result{ContourSelectionType::kContours, {}};
  for (const auto& contour : *stored) {
    auto curves = FindCurves(contour, curve_numbers);
    if (!curves) return {};
    result.contours.push_back({*std::move(curves)});
  }
  return result;
}

}  // namespace

ContourSelection ReadContourSelection(std::span<const uint8_t> data,
                                      const StreamClasses& classes,
                                      const FaceReader& faces,
                                      const SketchLayout& layout,
                                      FeatureId sketch) {
  constexpr std::size_t kForm = 4, kZeros = 4, kUnknown = 6;
  constexpr uint32_t kNewForm = 0xffffffff;
  const ContourSelection whole{ContourSelectionType::kWholeSketch, {}};
  if (!IsDeclared(classes.declarations) &&
      !IsDeclared(classes.earlier_declarations))
    return whole;
  if (!layout.placement_end) return {};
  Cursor in(data, *layout.placement_end);
  in.Skip(kForm);
  const bool is_new_form = in.U32() == kNewForm;
  in.Zeros(kZeros);
  in.Skip(kUnknown);
  if (Cursor object = in; !is_new_form && ReadStoredNumber(object) != 0U)
    return {};
  return ReadSelection(in, data, classes, faces, layout.curve_numbers, sketch);
}

ContourSelection ReadContourSelectionOfUse(
    std::span<const uint8_t> data, std::size_t begin,
    const StreamClasses& classes, const FaceReader& faces,
    const std::vector<uint32_t>& curve_numbers, FeatureId sketch) {
  return ReadSelection(Cursor(data, begin), data, classes, faces, curve_numbers,
                       sketch);
}

}  // namespace openswfeat::internal

namespace openswfeat {

const char* ToString(ContourSelectionType type) noexcept {
  switch (type) {
    case ContourSelectionType::kUnknown:
      return "unknown";
    case ContourSelectionType::kWholeSketch:
      return "whole sketch";
    case ContourSelectionType::kContours:
      return "contours";
  }
  return "invalid";
}

}  // namespace openswfeat
