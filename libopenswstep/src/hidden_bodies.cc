// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "hidden_bodies.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

#include "openparasolid/brep.h"

namespace openswstep::internal {
namespace {
constexpr uint32_t kNoKey = 0xffffffff;

bool IsKey(uint32_t value) { return value != 0 && value != kNoKey; }
uint32_t ReadU16(std::span<const uint8_t> data, std::size_t at) {
  return uint32_t{data[at]} | uint32_t{data[at + 1]} << 8;
}
uint32_t ReadU32(std::span<const uint8_t> data, std::size_t at) {
  return ReadU16(data, at) | ReadU16(data, at + 2) << 16;
}
// Tells whether the mesh of a face starts here: two numbers, sometimes 32 more
// bytes, and a table whose number of items is the second number.
bool IsMesh(std::span<const uint8_t> data, std::size_t at) {
  constexpr std::size_t kNumbers = 8, kMore = 32, kTable = 16;
  const auto is_table = [&](std::size_t table) {
    return table + kTable <= data.size() && ReadU32(data, table) == 4 &&
           ReadU32(data, table + 4) == 8 && ReadU32(data, table + 8) == 2 &&
           ReadU32(data, table + 12) == ReadU32(data, at + 4);
  };
  return is_table(at + kNumbers) || is_table(at + kNumbers + kMore);
}
// Reads the key behind a mesh. Returns no value unless there is exactly one.
std::optional<uint32_t> ReadMeshKey(std::span<const uint8_t> mesh) {
  // Two flags (the second one is set), the key, two flags and three zeros.
  constexpr std::size_t kKey = 8, kSize = 32;
  std::optional<uint32_t> key;
  for (std::size_t at = 0; at + kSize <= mesh.size(); ++at) {
    if (ReadU32(mesh, at) > 1 || ReadU32(mesh, at + 4) != 1 ||
        ReadU32(mesh, at + kKey + 4) > 1 || ReadU32(mesh, at + kKey + 8) > 1 ||
        ReadU32(mesh, at + kKey + 12) != 0 ||
        ReadU32(mesh, at + kKey + 16) != 0 ||
        ReadU32(mesh, at + kKey + 20) != 0)
      continue;
    // Smaller numbers are not keys, but could be counters.
    const auto value = ReadU32(mesh, at + kKey);
    if (value <= 0xffff || !IsKey(value)) continue;
    if (key) return std::nullopt;
    key = value;
  }
  return key;
}
// Tells whether the keys differ by the same number everywhere. A few different
// ones are necessary, because one or two could match by chance.
bool AreShifted(const DisplayedBody& displayed, const DisplayedBody& keys) {
  constexpr std::ptrdiff_t kLeastKeys = 3;
  if (displayed.size() != keys.size() || displayed.empty()) return false;
  auto different = keys;
  different.erase(std::unique(different.begin(), different.end()),
                  different.end());
  if (std::ssize(different) < kLeastKeys) return false;
  // The shift can wrap around, so that the smallest keys need not match.
  return std::any_of(different.begin(), different.end(), [&](uint32_t first) {
    const uint32_t shift = displayed.front() - first;
    auto shifted = keys;
    for (auto& key : shifted) key += shift;
    std::sort(shifted.begin(), shifted.end());
    return shifted == displayed;
  });
}
// Assigns each displayed body to one of the bodies. Returns no value unless
// this is possible in one way only.
std::optional<std::vector<bool>> FindBodiesWithoutMeshes(
    std::span<const DisplayedBody> bodies,
    std::span<const DisplayedBody> displayed) {
  if (displayed.empty()) return std::nullopt;
  std::vector<bool> hidden(bodies.size(), true);
  const auto find = [&](const auto& matches) {
    std::vector<std::size_t> found;
    for (std::size_t i = 0; i < bodies.size(); ++i)
      if (matches(bodies[i])) found.push_back(i);
    return found;
  };
  for (const auto& body : displayed) {
    auto found = find([&](const auto& keys) { return keys == body; });
    if (found.empty())
      found = find([&](const auto& keys) { return AreShifted(body, keys); });
    if (found.size() != 1 || !hidden[found[0]]) return std::nullopt;
    hidden[found[0]] = false;
  }
  return hidden;
}
}  // namespace

std::vector<uint32_t> ReadDisplayedFaces(std::span<const uint8_t> data) {
  // The record behind each mesh has two flags, the key and two more flags, all
  // with 32 bits. Records are not aligned.
  constexpr std::size_t kKey = 8, kSize = 20;
  const auto number = [&](std::size_t at) { return ReadU32(data, at); };
  std::vector<uint32_t> keys;
  for (std::size_t at = 0; at + kSize <= data.size(); ++at) {
    if (number(at) > 1 || number(at + 4) > 1 || number(at + kKey + 4) > 1 ||
        number(at + kKey + 8) > 1)
      continue;
    if (const auto key = number(at + kKey); IsKey(key)) keys.push_back(key);
  }
  std::sort(keys.begin(), keys.end());
  keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
  return keys;
}

std::vector<DisplayedBody> ReadDisplayedBodies(std::span<const uint8_t> data) {
  // MFC writes the name of a class only before its first object. The later ones
  // start with a number that has the highest bit set; the class of the faces
  // follows two numbers behind that of the bodies. A body starts with its
  // number of faces (16 bits), and its faces follow.
  constexpr std::string_view kBody = "uoTempBodyTessData_c";
  constexpr std::string_view kFace(
      "\xff\xff\x01\x00\x14\x00uoTempFaceTessData_c", 26);
  constexpr uint32_t kReference = 0x8000;
  constexpr std::size_t kTag = 2, kCount = 2;
  const auto name =
      std::search(data.begin(), data.end(), kBody.begin(), kBody.end());
  if (name == data.end()) return {};
  const auto count =
      static_cast<std::size_t>(name - data.begin()) + kBody.size();
  const auto first = count + kCount + kFace.size();
  if (first > data.size() ||
      !std::equal(
          kFace.begin(), kFace.end(), data.begin() + count + kCount,
          [](char a, uint8_t b) { return static_cast<uint8_t>(a) == b; }))
    return {};
  struct Body {
    std::size_t announced = 0;
    std::vector<std::size_t> faces;
  };
  std::vector<Body> bodies{{ReadU16(data, count), {first}}};
  std::vector<std::size_t> starts{first};
  uint32_t face_class = 0;
  for (std::size_t at = first; at + kTag <= data.size(); ++at) {
    const auto tag = ReadU16(data, at);
    if (tag <= kReference + 2 || (face_class != 0 && tag != face_class) ||
        !IsMesh(data, at + kTag))
      continue;
    face_class = tag;
    if (ReadU16(data, at - kCount - kTag) == tag - 2)
      bodies.push_back({ReadU16(data, at - kCount), {}});
    bodies.back().faces.push_back(starts.size());
    starts.push_back(at + kTag);
  }
  bodies.front().faces.front() = 0;
  starts.push_back(data.size());
  std::vector<DisplayedBody> result;
  for (const auto& body : bodies) {
    if (body.announced != body.faces.size()) return {};
    DisplayedBody keys;
    for (const auto face : body.faces) {
      const auto key = ReadMeshKey(
          data.subspan(starts[face], starts[face + 1] - starts[face]));
      if (!key) return {};
      keys.push_back(*key);
    }
    std::sort(keys.begin(), keys.end());
    result.push_back(std::move(keys));
  }
  return result;
}

std::vector<bool> FindHiddenBodies(
    const openparasolid::Model& model,
    std::span<const openparasolid::NodeId> bodies,
    std::span<const uint32_t> faces, std::span<const DisplayedBody> displayed,
    const openparasolid::BodyValidationOptions& limits) {
  const std::vector<bool> unknown(bodies.size());
  if (faces.empty()) return unknown;
  std::vector<DisplayedBody> stored;
  for (const auto body : bodies) {
    const auto topology =
        openparasolid::ValidateBodyTopology(model, body, limits);
    if (!topology.ok()) return unknown;
    DisplayedBody keys;
    std::set<uint32_t> seen;  // both sides of a face are listed
    for (const auto& region : topology.value().boundary.regions)
      for (const auto& shell : region.shells)
        for (const auto& face : shell.faces) {
          if (!seen.insert(face.face.value).second) continue;
          const auto* node = model.FindNode(face.face);
          if (!node || !node->display_key || !IsKey(*node->display_key))
            return unknown;
          keys.push_back(*node->display_key);
        }
    if (keys.empty()) return unknown;
    std::sort(keys.begin(), keys.end());
    stored.push_back(std::move(keys));
  }
  bool proved = true;
  std::vector<bool> hidden;
  for (const auto& keys : stored) {
    const auto found =
        std::count_if(keys.begin(), keys.end(), [&](uint32_t key) {
          return std::binary_search(faces.begin(), faces.end(), key);
        });
    proved = proved && (found == 0 || found == std::ssize(keys));
    hidden.push_back(found == 0);
  }
  if (proved && std::find(hidden.begin(), hidden.end(), false) != hidden.end())
    return hidden;
  return FindBodiesWithoutMeshes(stored, displayed).value_or(unknown);
}
}  // namespace openswstep::internal
