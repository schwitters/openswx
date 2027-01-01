// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_section_views.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <optional>
#include <set>

namespace openswx::internal {
namespace {

constexpr std::string_view kSectionAssembly = "-SectionAssembly-";

uint32_t ReadU32(std::span<const uint8_t> data, std::size_t offset) {
  return static_cast<uint32_t>(data[offset]) |
         static_cast<uint32_t>(data[offset + 1u]) << 8u |
         static_cast<uint32_t>(data[offset + 2u]) << 16u |
         static_cast<uint32_t>(data[offset + 3u]) << 24u;
}

/// A string with its length in front.
struct StoredString {
  std::size_t begin = 0;
  std::size_t end = 0;
};

/// Finds the string that starts at `offset`. Its characters are not decoded.
std::optional<StoredString> FindString(std::span<const uint8_t> data,
                                       std::size_t offset) {
  constexpr std::size_t kHeaderBytes = 4u;
  if (offset + kHeaderBytes > data.size() || data[offset] != 0xFFu ||
      data[offset + 1u] != 0xFEu || data[offset + 2u] != 0xFFu)
    return std::nullopt;
  const std::size_t units = data[offset + 3u];
  // Longer strings have another header.
  if (units == 0xFFu || data.size() - offset - kHeaderBytes < 2u * units)
    return std::nullopt;
  return StoredString{offset, offset + kHeaderBytes + 2u * units};
}

/// The number at the end of `name` after the marker of section assemblies.
std::optional<uint32_t> ParseAssemblyNumber(std::string_view name,
                                            std::string_view* rest) {
  const std::size_t marker = name.find(kSectionAssembly);
  if (marker == std::string_view::npos) return std::nullopt;
  const std::string_view digits =
      name.substr(marker + kSectionAssembly.size());
  uint32_t number = 0;
  const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), number);
  if (error != std::errc()) return std::nullopt;
  *rest = digits.substr(static_cast<std::size_t>(end - digits.data()));
  return number;
}

std::optional<uint32_t> ReadAssemblyNumber(std::span<const uint8_t> data,
                                           const StoredString& string) {
  std::string name;
  for (std::size_t offset = string.begin + 4u; offset < string.end;
       offset += 2u)
    name.push_back(data[offset + 1u] == 0u ? static_cast<char>(data[offset])
                                           : '?');
  std::string_view rest;
  const auto number = ParseAssemblyNumber(name, &rest);
  return rest.empty() ? number : std::nullopt;
}

bool HasScaleAndDirection(const DrawingViewPlacement& placement,
                          const CachedDrawingView& bucket) {
  constexpr double kTolerance = 1e-7;
  const auto& m = placement.model_to_view;
  return std::abs(placement.scale * bucket.scale_denominator - 1.0) <
             kTolerance &&
         std::hypot(m[6] - bucket.direction.x, m[7] - bucket.direction.y,
                    m[8] - bucket.direction.z) < kTolerance;
}

/// Whether the edges are in the plane of the sheet, relative to the center of
/// the view, and within its clip rectangle.
bool IsOnSheetWithin(const DrawingViewPlacement& placement,
                     const CachedDrawingView& bucket) {
  constexpr double kToleranceM = 1e-4;
  if (bucket.source_lines.empty() || bucket.direction.z != 1.0 ||
      std::abs(placement.scale * bucket.scale_denominator - 1.0) >= 1e-7)
    return false;
  const Rect2& clip = placement.clip_bounds;
  const auto is_within = [&](const Vec3& point) {
    const double x = point.x + placement.center.x;
    const double y = point.y + placement.center.y;
    return std::abs(point.z) < 1e-9 && x > clip.min.x - kToleranceM &&
           x < clip.max.x + kToleranceM && y > clip.min.y - kToleranceM &&
           y < clip.max.y + kToleranceM;
  };
  return std::all_of(bucket.source_lines.begin(), bucket.source_lines.end(),
                     [&](const Line3D& line) {
                       return is_within(line.start) && is_within(line.end);
                     });
}

}  // namespace

std::optional<uint32_t> SectionAssemblyNumber(std::string_view name) {
  std::string_view rest;
  const auto number = ParseAssemblyNumber(name, &rest);
  return rest.empty() ? number : std::nullopt;
}

std::optional<uint32_t> AssemblyNumberOf(const CachedDrawingView& bucket) {
  std::optional<uint32_t> found;
  for (const std::string& component : bucket.components) {
    std::string_view rest;
    const auto number = ParseAssemblyNumber(component, &rest);
    if (!number || (found && *found != *number)) return std::nullopt;
    found = number;
  }
  return found;
}

std::optional<uint32_t> FindViewId(std::span<const uint8_t> definition,
                                   const DrawingViewPlacement& placement) {
  constexpr std::size_t kIdAfterName = 8u;
  std::size_t offset = placement.name_offset;
  auto name = FindString(definition, offset);
  // In some versions, a tag precedes the name.
  if (!name) name = FindString(definition, offset + 2u);
  if (!name || name->end + kIdAfterName + 4u > definition.size())
    return std::nullopt;
  return ReadU32(definition, name->end + kIdAfterName);
}

std::vector<SectionView> ReadSectionViews(std::span<const uint8_t> definition) {
  // Three planes, the origin, two folders, the cut and its sketch.
  constexpr std::size_t kEntriesOfAssembly = 8u;
  std::vector<SectionView> views;
  std::optional<uint32_t> number;
  std::size_t entries = 0;
  std::optional<std::size_t> previous_end;
  for (std::size_t offset = 0; offset < definition.size(); ++offset) {
    const auto string = FindString(definition, offset);
    if (!string) continue;
    // An entry is the last change, the identifier and the name.
    const bool is_entry =
        previous_end.has_value() && string->begin == *previous_end + 4u;
    previous_end = string->end;
    offset = string->end - 1u;
    if (!is_entry) continue;
    if (const auto assembly = ReadAssemblyNumber(definition, *string)) {
      number = assembly;
      entries = 0;
    } else if (number && entries++ >= kEntriesOfAssembly) {
      const uint32_t id = ReadU32(definition, string->begin - 4u);
      if (entries == kEntriesOfAssembly + 1u) {
        views.push_back({*number, id, std::nullopt});
      } else {
        views.back().next_id = id;
        number.reset();
      }
    }
  }
  return views;
}

void ResolveSectionBuckets(std::span<const uint8_t> definition,
                           std::span<const DrawingViewPlacement> placements,
                           std::vector<CachedDrawingView>& buckets) {
  const auto has_bucket = [&](const DrawingViewPlacement& placement) {
    return std::any_of(buckets.begin(), buckets.end(),
                       [&](const CachedDrawingView& bucket) {
                         return bucket.name == placement.name;
                       });
  };
  const auto is_resolved = [&](const CachedDrawingView& bucket) {
    return std::any_of(placements.begin(), placements.end(),
                       [&](const DrawingViewPlacement& placement) {
                         return bucket.name == placement.name;
                       });
  };
  struct Match {
    std::size_t bucket = 0;
    std::size_t placement = 0;
  };
  std::vector<SectionView> views = ReadSectionViews(definition);
  if (views.empty()) return;
  std::vector<std::optional<uint32_t>> ids;
  for (const DrawingViewPlacement& placement : placements)
    ids.push_back(FindViewId(definition, placement));
  const auto is_view = [&](uint32_t id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
  };
  for (SectionView& view : views) {
    if (!is_view(view.view_id) && view.next_id && is_view(*view.next_id))
      view.view_id = *view.next_id;
  }
  std::vector<Match> matches;
  std::vector<Match> pieces;
  for (std::size_t i = 0; i < buckets.size(); ++i) {
    const auto number = AssemblyNumberOf(buckets[i]);
    if (!number || is_resolved(buckets[i])) continue;
    for (std::size_t j = 0; j < placements.size(); ++j) {
      const bool shows_assembly =
          std::any_of(views.begin(), views.end(), [&](const SectionView& view) {
            return view.assembly_number == *number && ids[j] == view.view_id;
          });
      if (!shows_assembly || has_bucket(placements[j])) continue;
      // The direction of a view along the z axis is also that of the sheet.
      if (IsOnSheetWithin(placements[j], buckets[i]))
        pieces.push_back({i, j});
      else if (HasScaleAndDirection(placements[j], buckets[i]))
        matches.push_back({i, j});
    }
  }
  const auto is_only_choice = [&](const Match& match) {
    return std::count_if(matches.begin(), matches.end(),
                         [&](const Match& other) {
                           return other.bucket == match.bucket ||
                                  other.placement == match.placement;
                         }) == 1;
  };
  for (const Match& match : matches) {
    if (!is_only_choice(match)) continue;
    buckets[match.bucket].name = placements[match.placement].name;
    buckets[match.bucket].geometry.name = placements[match.placement].name;
  }

  std::set<std::size_t> joined;
  for (std::size_t j = 0; j < placements.size(); ++j) {
    std::vector<std::size_t> own;
    bool is_known = !has_bucket(placements[j]);
    for (const Match& piece : pieces) {
      if (piece.placement != j) continue;
      own.push_back(piece.bucket);
      is_known &= std::count_if(pieces.begin(), pieces.end(),
                                [&](const Match& other) {
                                  return other.bucket == piece.bucket;
                                }) == 1;
    }
    is_known &= std::none_of(matches.begin(), matches.end(),
                             [&](const Match& match) {
                               return match.placement == j;
                             });
    if (own.empty() || !is_known) continue;
    CachedDrawingView& target = buckets[own.front()];
    target.name = placements[j].name;
    target.geometry.name = placements[j].name;
    target.on_sheet = true;
    target.joined_pieces = own.size() > 1u;
    for (std::size_t k = 1; k < own.size(); ++k) {
      const CachedDrawingView& piece = buckets[own[k]];
      target.source_lines.insert(target.source_lines.end(),
                                 piece.source_lines.begin(),
                                 piece.source_lines.end());
      target.hatch_lines.insert(target.hatch_lines.end(),
                                piece.hatch_lines.begin(),
                                piece.hatch_lines.end());
      joined.insert(own[k]);
    }
  }
  std::size_t index = 0;
  std::erase_if(buckets, [&](const CachedDrawingView&) {
    return joined.contains(index++);
  });
}

}  // namespace openswx::internal
