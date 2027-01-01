// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "closed_corner_stream.h"

#include <algorithm>
#include <cmath>

#include "object_stream.h"

namespace openswfeat::internal {
namespace {

constexpr std::size_t kCountSize = 2;

std::optional<ClosedCornerType> ToType(uint32_t value) {
  switch (value) {
    case 1:
      return ClosedCornerType::kButt;
    case 2:
      return ClosedCornerType::kOverlap;
    case 3:
      return ClosedCornerType::kUnderlap;
    default:
      return std::nullopt;
  }
}

// Reads a plane, which has a point and its normal.
bool SkipPlane(Cursor& in, std::span<const uint8_t> data) {
  constexpr std::size_t kPointSize = 3 * sizeof(double);
  constexpr double kTolerance = 1e-9;
  if (!SkipClass(in, data)) return false;
  in.Skip(kPointSize);
  const double x = in.F64(), y = in.F64(), z = in.F64();
  return in.ok() && std::abs(std::hypot(x, y, z) - 1) < kTolerance;
}

}  // namespace

ClosedCornerReader::ClosedCornerReader(std::span<const uint8_t> data,
                                       const StreamClasses& classes,
                                       const FaceReader& faces)
    : data_(data),
      faces_(faces),
      parents_(data, classes, faces),
      tags_(data, classes.declarations) {}

std::optional<ClosedCornerReader::Settings> ClosedCornerReader::ReadSettings(
    std::size_t at, std::size_t end) const {
  constexpr double kMaxGap = 1;  // metre
  // Behind the bend region are two numbers without a known meaning.
  constexpr uint32_t kMaxRegion = 5, kMaxSecond = 1, kMaxThird = 2;
  constexpr uint32_t kOpenRegion = 0, kClosedRegion = 1;
  Cursor in(data_.first(end), at);
  const auto type = ToType(in.U32());
  if (!type) return std::nullopt;
  Settings settings;
  auto& corner = settings.corner;
  corner.type = *type;
  corner.gap = in.F64();
  corner.ratio = in.F64();
  const uint32_t region = in.U32();
  const bool is_known =
      region <= kMaxRegion && in.U32() <= kMaxSecond && in.U32() <= kMaxThird;
  settings.planes = in.U16();
  if (!in.ok() || !is_known || settings.planes == 0 ||
      !(corner.gap >= 0 && corner.gap < kMaxGap) ||
      !(corner.ratio >= 0 && corner.ratio <= 1))
    return std::nullopt;
  if (region == kOpenRegion || region == kClosedRegion)
    corner.opens_bend_region = region == kOpenRegion;
  for (std::size_t i = 0; i < settings.planes; ++i)
    if (!SkipPlane(in, data_)) return std::nullopt;
  return settings;
}

std::optional<ClosedCornerReader::Settings> ClosedCornerReader::FindSettings(
    std::size_t begin, std::size_t end) const {
  std::optional<Settings> found;
  for (std::size_t at = begin; at < end; ++at) {
    auto settings = ReadSettings(at, end);
    if (!settings) continue;
    if (found) return std::nullopt;
    found = std::move(settings);
  }
  return found;
}

std::optional<std::size_t> ClosedCornerReader::ReadCount(
    const StoredReference& first) const {
  const auto begin = FindReferenceBegin(tags_, first);
  if (!begin || *begin < kCountSize) return std::nullopt;
  return Cursor(data_, *begin - kCountSize).U16();
}

// A second list can follow up to the end. With one face in each of them, both
// could be the first list, so the first one that fits is taken.
std::optional<std::size_t> ClosedCornerReader::FindFirst(
    std::span<const StoredReference> references, std::size_t count) const {
  for (std::size_t first = 0; first + count <= references.size(); ++first) {
    if (ReadCount(references[first]) != count) continue;
    const auto others = references.subspan(first + count);
    if (others.empty() || ReadCount(others.front()) == others.size())
      return first;
  }
  return std::nullopt;
}

std::optional<ClosedCorner> ClosedCornerReader::Read(
    std::span<const Feature> known, std::size_t begin, std::size_t end) const {
  const auto references = FindReferences(data_, faces_, begin, end);
  if (references.empty()) return std::nullopt;
  auto settings = FindSettings(references.back().fields_end, end);
  if (!settings) return std::nullopt;
  const auto first = FindFirst(references, settings->planes);
  if (!first) return std::nullopt;
  auto& corner = settings->corner;
  for (std::size_t i = *first; i < references.size(); ++i) {
    const auto& stored = references[i];
    const auto type = parents_.FindType(stored);
    if (!stored.is_on_body ||
        (type != ParentType::kFace && type != ParentType::kUnknown))
      return std::nullopt;
    auto& faces = i < *first + settings->planes ? corner.extended_faces
                                                : corner.matched_faces;
    faces.push_back(ParentReader::ToFace(known, stored));
  }
  return std::move(corner);
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const ClosedCorner& corner) {
  const auto is_complete = [](const ParentReference& face) {
    return IsComplete(face);
  };
  return corner.opens_bend_region && !corner.extended_faces.empty() &&
         std::ranges::all_of(corner.extended_faces, is_complete) &&
         std::ranges::all_of(corner.matched_faces, is_complete);
}

const char* ToString(ClosedCornerType type) noexcept {
  switch (type) {
    case ClosedCornerType::kButt:
      return "butt";
    case ClosedCornerType::kOverlap:
      return "overlap";
    case ClosedCornerType::kUnderlap:
      return "underlap";
  }
  return "unknown";
}

}  // namespace openswfeat
