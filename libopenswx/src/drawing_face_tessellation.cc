// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "drawing_material.h"
#include "openswx/drawing_geometry.h"

namespace openswx {
namespace {

constexpr std::string_view kFaceTessellationClass = "uoTempFaceTessData_c";
constexpr std::size_t kDescriptorCount = 6u;
constexpr uint32_t kMaximumItems = 20'000'000u;

uint32_t ReadU32Le(std::span<const uint8_t> data, std::size_t offset) {
  return static_cast<uint32_t>(data[offset]) |
         (static_cast<uint32_t>(data[offset + 1u]) << 8u) |
         (static_cast<uint32_t>(data[offset + 2u]) << 16u) |
         (static_cast<uint32_t>(data[offset + 3u]) << 24u);
}

float ReadF32Le(std::span<const uint8_t> data, std::size_t offset) {
  const uint32_t bits = ReadU32Le(data, offset);
  float value = 0.0F;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

bool Has(std::span<const uint8_t> data, std::size_t offset,
         std::size_t length) {
  return offset <= data.size() && length <= data.size() - offset;
}

struct Descriptor {
  uint32_t item_size = 0;
  uint32_t kind = 0;
  uint32_t flags = 0;
  uint32_t count = 0;
  std::size_t payload_offset = 0;
};

struct ParsedTable {
  FaceTessellation mesh;
  std::size_t end = 0;
};

struct ModelReference {
  std::size_t offset = 0;
  std::string stem;
};

struct StoredString {
  std::size_t offset = 0;
  std::size_t end = 0;
  std::string value;
};

uint16_t ReadU16Le(std::span<const uint8_t> data, std::size_t offset) {
  return static_cast<uint16_t>(data[offset]) |
         static_cast<uint16_t>(static_cast<uint16_t>(data[offset + 1u]) << 8u);
}

void AppendUtf8(std::string& output, uint16_t codepoint) {
  if (codepoint <= 0x7Fu) {
    output.push_back(static_cast<char>(codepoint));
  } else if (codepoint <= 0x7FFu) {
    output.push_back(static_cast<char>(0xC0u | (codepoint >> 6u)));
    output.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
  } else {
    output.push_back(static_cast<char>(0xE0u | (codepoint >> 12u)));
    output.push_back(static_cast<char>(0x80u | ((codepoint >> 6u) & 0x3Fu)));
    output.push_back(static_cast<char>(0x80u | (codepoint & 0x3Fu)));
  }
}

char AsciiLower(char value) {
  return value >= 'A' && value <= 'Z'
             ? static_cast<char>(value - 'A' + 'a')
             : value;
}

bool EndsWithAsciiCaseInsensitive(std::string_view value,
                                  std::string_view suffix) {
  if (value.size() < suffix.size()) return false;
  value.remove_prefix(value.size() - suffix.size());
  return std::equal(value.begin(), value.end(), suffix.begin(), suffix.end(),
                    [](char left, char right) {
                      return AsciiLower(left) == AsciiLower(right);
                    });
}

/// All MFC strings of up to 254 UTF-16 units that contain no surrogates.
std::vector<StoredString> FindStrings(std::span<const uint8_t> data) {
  std::vector<StoredString> strings;
  for (std::size_t offset = 0; offset + 4u <= data.size(); ++offset) {
    if (data[offset] != 0xFFu || data[offset + 1u] != 0xFEu ||
        data[offset + 2u] != 0xFFu) {
      continue;
    }
    const std::size_t units = data[offset + 3u];
    const std::size_t start = offset + 4u;
    if (units == 0u || start > data.size() ||
        units > (data.size() - start) / 2u) {
      continue;
    }
    std::string value;
    value.reserve(units);
    bool valid = true;
    for (std::size_t index = 0; index < units; ++index) {
      const uint16_t codepoint = ReadU16Le(data, start + index * 2u);
      if (codepoint == 0u ||
          (codepoint >= 0xD800u && codepoint <= 0xDFFFu)) {
        valid = false;
        break;
      }
      AppendUtf8(value, codepoint);
    }
    if (valid)
      strings.push_back({offset, start + units * 2u, std::move(value)});
  }
  return strings;
}

/// The file name without folder and extension if the string is a model path.
std::string ModelStem(std::string_view value) {
  if (!EndsWithAsciiCaseInsensitive(value, ".sldprt") &&
      !EndsWithAsciiCaseInsensitive(value, ".sldasm"))
    return {};
  const std::size_t separator = value.find_last_of("/\\");
  if (separator != std::string_view::npos) value.remove_prefix(separator + 1u);
  return std::string(value.substr(0u, value.find_last_of('.')));
}

std::vector<ModelReference> FindModelReferences(
    std::span<const StoredString> strings) {
  std::vector<ModelReference> references;
  for (const StoredString& text : strings) {
    std::string stem = ModelStem(text.value);
    if (!stem.empty()) references.push_back({text.offset, std::move(stem)});
  }
  return references;
}

double ReadF64Le(std::span<const uint8_t> data, std::size_t offset) {
  const uint64_t bits =
      ReadU32Le(data, offset) |
      (static_cast<uint64_t>(ReadU32Le(data, offset + 4u)) << 32u);
  double value = 0.0;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

/// A component name ends with "name-<number>@<assembly>".
bool IsComponentName(std::string_view value) {
  value.remove_prefix(value.find_last_of('/') + 1u);  // npos + 1 is zero
  const std::size_t at = value.find('@');
  if (at == std::string_view::npos || at + 1u >= value.size()) return false;
  const std::string_view instance = value.substr(0u, at);
  const std::size_t dash = instance.find_last_of('-');
  return dash != std::string_view::npos && dash > 0u &&
         dash + 1u < instance.size() &&
         std::all_of(instance.begin() + static_cast<std::ptrdiff_t>(dash + 1u),
                     instance.end(),
                     [](char c) { return c >= '0' && c <= '9'; });
}

/// The classes of the records of components: of parts and of subassemblies.
/// Either can be the first one.
constexpr std::array<std::string_view, 2> kComponentClasses = {
    "uoTempAssemblySHDData_c", "uoTempSubAssemblySHDData_c"};

/// Whether the name at `offset` begins the record of a component. Its class or
/// a reference to that precedes it, but not the names in other lists.
bool IsComponentRecord(std::span<const uint8_t> data, std::size_t offset) {
  constexpr uint16_t kClassReference = 0x8000u;
  if (offset >= 2u && (ReadU16Le(data, offset - 2u) & kClassReference) != 0u)
    return true;
  return std::any_of(kComponentClasses.begin(), kComponentClasses.end(),
                     [&](std::string_view name) {
                       return offset >= name.size() &&
                              std::equal(
                                  name.begin(), name.end(),
                                  data.begin() + static_cast<std::ptrdiff_t>(
                                                     offset - name.size()));
                     });
}

/// Reads a byte that tells whether the component is turned, only then the nine
/// numbers of the rotation, and always three of a translation and a scale.
/// Returns the end or nothing if there is no placement.
std::optional<std::size_t> ReadPlacement(std::span<const uint8_t> data,
                                         std::size_t offset,
                                         DrawingComponent& component) {
  if (!Has(data, offset, 1u) || data[offset] > 1u) return std::nullopt;
  const std::size_t first = data[offset] == 1u ? 0u : 9u;
  ++offset;
  std::array<double, 13> values = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  if (!Has(data, offset, (values.size() - first) * sizeof(double)))
    return std::nullopt;
  for (std::size_t index = first; index < values.size(); ++index) {
    values[index] = ReadF64Le(data, offset);
    if (!std::isfinite(values[index])) return std::nullopt;
    offset += sizeof(double);
  }
  constexpr double kTolerance = 1e-6;
  for (std::size_t row = 0; row < 3u; ++row) {
    for (std::size_t other = row; other < 3u; ++other) {
      double product = 0.0;
      for (std::size_t column = 0; column < 3u; ++column)
        product += values[row * 3u + column] * values[other * 3u + column];
      if (std::abs(product - (row == other ? 1.0 : 0.0)) > kTolerance)
        return std::nullopt;
    }
  }
  if (!(values[12] > 0.0)) return std::nullopt;
  std::copy_n(values.begin(), 9u, component.rotation.begin());
  component.translation = {values[9], values[10], values[11]};
  component.scale = values[12];
  return offset;
}

/// Reads the box of a component: the centre of a sphere, two opposite corners
/// and the radius of the sphere. Its centre can differ from that of the box.
std::optional<std::array<Vec3, 2>> ReadBox(std::span<const uint8_t> data,
                                           std::size_t offset) {
  constexpr double kToleranceM = 1e-6;
  std::array<double, 10> values{};
  if (!Has(data, offset, values.size() * sizeof(double))) return std::nullopt;
  for (double& value : values) {
    value = ReadF64Le(data, offset);
    if (!std::isfinite(value)) return std::nullopt;
    offset += sizeof(double);
  }
  bool same_centre = true;
  bool contains_centre = true;
  double half_size = 0.0;
  double farthest_square = 0.0;
  for (std::size_t axis = 0; axis < 3u; ++axis) {
    const double high = values[3u + axis];
    const double low = values[6u + axis];
    const double centre = values[axis];
    same_centre &= std::abs(centre - (high + low) / 2.0) <= kToleranceM;
    contains_centre &=
        centre <= high + kToleranceM && centre >= low - kToleranceM;
    half_size = std::max(half_size, (high - low) / 2.0);
    const double farthest = std::max(high - centre, centre - low);
    farthest_square += farthest * farthest;
  }
  // The sphere is around the model, which touches all sides of the box.
  const double radius = values[9];
  const bool sphere_fits =
      contains_centre && radius >= half_size - kToleranceM &&
      radius <= std::sqrt(farthest_square) + kToleranceM;
  if (!same_centre && !sphere_fits) return std::nullopt;
  const std::array<Vec3, 2> box = {Vec3{values[3], values[4], values[5]},
                                   Vec3{values[6], values[7], values[8]}};
  const double size =
      std::max({std::abs(box[0].x - box[1].x), std::abs(box[0].y - box[1].y),
                std::abs(box[0].z - box[1].z)});
  if (!(size > kToleranceM)) return std::nullopt;
  return box;
}

const ModelReference* ModelReferenceAt(
    std::span<const ModelReference> references,
    std::size_t offset) {
  const auto owner = std::upper_bound(
      references.begin(), references.end(), offset,
      [](std::size_t value, const ModelReference& reference) {
        return value < reference.offset;
      });
  return owner == references.begin() ? nullptr : &*std::prev(owner);
}

std::optional<ParsedTable> ParseTable(std::span<const uint8_t> data,
                                      std::size_t table_offset,
                                      std::size_t limit) {
  if (limit > data.size() || table_offset >= limit) return std::nullopt;

  std::array<Descriptor, kDescriptorCount> descriptors{};
  std::size_t cursor = table_offset;
  for (Descriptor& descriptor : descriptors) {
    if (cursor > limit || limit - cursor < 16u) return std::nullopt;
    descriptor.item_size = ReadU32Le(data, cursor);
    descriptor.kind = ReadU32Le(data, cursor + 4u);
    descriptor.flags = ReadU32Le(data, cursor + 8u);
    descriptor.count = ReadU32Le(data, cursor + 12u);
    descriptor.payload_offset = cursor + 16u;
    if (descriptor.item_size == 0u || descriptor.count > kMaximumItems) {
      return std::nullopt;
    }
    const uint64_t payload_size =
        static_cast<uint64_t>(descriptor.item_size) * descriptor.count;
    if (payload_size > static_cast<uint64_t>(limit - descriptor.payload_offset)) {
      return std::nullopt;
    }
    cursor = descriptor.payload_offset + static_cast<std::size_t>(payload_size);
  }

  const auto signature = [&](std::size_t index, uint32_t item_size,
                             uint32_t kind) {
    const Descriptor& descriptor = descriptors[index];
    return descriptor.item_size == item_size && descriptor.kind == kind &&
           descriptor.flags == 2u;
  };
  if (!signature(0u, 4u, 8u) || !signature(1u, 12u, 100u) ||
      !signature(2u, 12u, 100u) || !signature(3u, 4u, 8u) ||
      !signature(4u, 4u, 8u) || !signature(5u, 1u, 8u)) {
    return std::nullopt;
  }

  ParsedTable parsed;
  parsed.end = cursor;
  parsed.mesh.source_table_offset = table_offset;
  parsed.mesh.strip_lengths.reserve(descriptors[0].count);
  uint64_t vertex_count_from_strips = 0u;
  uint64_t endpoint_count = 0u;
  for (uint32_t index = 0; index < descriptors[0].count; ++index) {
    const uint32_t length =
        ReadU32Le(data, descriptors[0].payload_offset + index * 4u);
    if (length < 3u) return std::nullopt;
    parsed.mesh.strip_lengths.push_back(length);
    vertex_count_from_strips += length;
    endpoint_count += static_cast<uint64_t>(length) * 2u - 2u;
  }
  if (vertex_count_from_strips != descriptors[1].count ||
      (descriptors[2].count != 0u &&
       descriptors[2].count != descriptors[1].count) ||
      endpoint_count > std::numeric_limits<uint32_t>::max()) {
    return std::nullopt;
  }

  if (descriptors[4].count != descriptors[0].count) return std::nullopt;
  for (uint32_t index = 0; index < descriptors[4].count; ++index) {
    const uint32_t expected = parsed.mesh.strip_lengths[index] * 2u - 2u;
    if (ReadU32Le(data, descriptors[4].payload_offset + index * 4u) != expected) {
      return std::nullopt;
    }
  }
  const bool no_endpoint_data =
      descriptors[3].count == 0u && descriptors[5].count == 0u;
  const bool complete_endpoint_data =
      descriptors[3].count == endpoint_count &&
      descriptors[5].count == endpoint_count;
  if (!no_endpoint_data && !complete_endpoint_data) return std::nullopt;
  for (uint32_t index = 0; index < descriptors[3].count; ++index) {
    if (!std::isfinite(ReadF32Le(
            data, descriptors[3].payload_offset + index * 4u))) {
      return std::nullopt;
    }
  }

  parsed.mesh.vertices.reserve(descriptors[1].count);
  for (uint32_t index = 0; index < descriptors[1].count; ++index) {
    const std::size_t offset = descriptors[1].payload_offset + index * 12u;
    const Vec3 vertex{ReadF32Le(data, offset), ReadF32Le(data, offset + 4u),
                      ReadF32Le(data, offset + 8u)};
    if (!std::isfinite(vertex.x) || !std::isfinite(vertex.y) ||
        !std::isfinite(vertex.z)) {
      return std::nullopt;
    }
    parsed.mesh.vertices.push_back(vertex);
  }
  parsed.mesh.normals.reserve(descriptors[2].count);
  for (uint32_t index = 0; index < descriptors[2].count; ++index) {
    const std::size_t offset = descriptors[2].payload_offset + index * 12u;
    const Vec3 normal{ReadF32Le(data, offset), ReadF32Le(data, offset + 4u),
                      ReadF32Le(data, offset + 8u)};
    if (!std::isfinite(normal.x) || !std::isfinite(normal.y) ||
        !std::isfinite(normal.z)) {
      return std::nullopt;
    }
    parsed.mesh.normals.push_back(normal);
  }

  uint32_t base = 0u;
  for (const uint32_t length : parsed.mesh.strip_lengths) {
    for (uint32_t index = 0; index + 2u < length; ++index) {
      if ((index & 1u) == 0u) {
        parsed.mesh.triangles.push_back(
            {base + index, base + index + 1u, base + index + 2u});
      } else {
        parsed.mesh.triangles.push_back(
            {base + index, base + index + 2u, base + index + 1u});
      }
    }
    base += length;
  }
  return parsed;
}

std::vector<std::size_t> FindClassOffsets(std::span<const uint8_t> data) {
  std::vector<std::size_t> offsets;
  const auto begin = data.begin();
  auto cursor = begin;
  while (cursor != data.end()) {
    cursor = std::search(cursor, data.end(), kFaceTessellationClass.begin(),
                         kFaceTessellationClass.end());
    if (cursor == data.end()) break;
    offsets.push_back(static_cast<std::size_t>(cursor - begin));
    cursor += static_cast<std::ptrdiff_t>(kFaceTessellationClass.size());
  }
  return offsets;
}

/// Materials are written in full once and referred to by number afterwards. The
/// numbers count all objects of the archive in their order, but are not stored
/// with the materials.
class MaterialTable {
 public:
  void Add(const DrawingMaterial& material) {
    entries_.push_back({material, std::nullopt});
  }

  std::optional<DrawingMaterial> Find(uint16_t number) {
    // The material is between those with the next smaller and larger number.
    std::size_t begin = 0;
    std::size_t end = entries_.size();
    for (std::size_t index = 0; index < entries_.size(); ++index) {
      const auto& known = entries_[index].number;
      if (!known) continue;
      if (*known == number) return entries_[index].material;
      if (*known > number) {
        end = index;
        break;
      }
      begin = index + 1u;
    }
    if (begin == end) return std::nullopt;
    // The first reference to the latest material usually follows it at once.
    // Between two known ones, only a single one is certain.
    if (end != entries_.size() && end - begin != 1u) return std::nullopt;
    entries_[end - 1u].number = number;
    return entries_[end - 1u].material;
  }

 private:
  struct Entry {
    DrawingMaterial material;
    std::optional<uint16_t> number;
  };
  std::vector<Entry> entries_;
};

/// Precedes each reference to a material in versions after 3800.
constexpr std::array<uint8_t, 8> kMaterialMark = {1u,    0u,    0u,    0u,
                                                  0xFFu, 0xFFu, 0xFFu, 0xFFu};

/// Returns the offset behind the next mark that ends before `limit`. The header
/// of a face can contain the same bytes. Its first list then follows them at a
/// fixed distance.
std::optional<std::size_t> FindMaterialReference(std::span<const uint8_t> data,
                                                 std::size_t offset,
                                                 std::size_t limit) {
  constexpr std::size_t kListOffset = 12u;
  constexpr std::array<uint8_t, 16> kFirstList = {
      1u, 0u, 0u, 0u, 8u, 0u, 0u, 0u, 100u, 0u, 0u, 0u, 2u, 0u, 0u, 0u};
  const auto end = data.begin() + static_cast<std::ptrdiff_t>(limit);
  auto cursor = data.begin() + static_cast<std::ptrdiff_t>(offset);
  while (true) {
    cursor =
        std::search(cursor, end, kMaterialMark.begin(), kMaterialMark.end());
    if (cursor == end) return std::nullopt;
    cursor += static_cast<std::ptrdiff_t>(kMaterialMark.size());
    const auto at = static_cast<std::size_t>(cursor - data.begin());
    if (!Has(data, at + kListOffset, kFirstList.size()) ||
        !std::equal(kFirstList.begin(), kFirstList.end(),
                    cursor + static_cast<std::ptrdiff_t>(kListOffset)))
      return at;
  }
}

/// Up to version 3800, the material of a face directly follows its data. That
/// of the body follows its last face. The arguments are those of ReadMaterials.
void ReadOldMaterials(std::span<const uint8_t> data, std::size_t offset,
                      std::size_t limit, MaterialTable& table,
                      std::vector<FaceTessellation>& meshes,
                      std::size_t& body) {
  // The end of the data of a face: two empty lists and a zero.
  constexpr std::array<uint8_t, 36> kFaceEnd = {
      12u, 0u, 0u, 0u, 100u, 0u, 0u, 0u, 2u,   0u, 0u, 0u,
      0u,  0u, 0u, 0u, 12u,  0u, 0u, 0u, 100u, 0u, 0u, 0u,
      2u,  0u, 0u, 0u, 0u,   0u, 0u, 0u, 0u,   0u, 0u, 0u};
  // The next face starts at most this far behind the material of a face.
  constexpr std::size_t kMaximumFaceBytes = 80u;
  constexpr std::size_t kMaximumBodyBytes = 128u;
  const auto end = data.begin() + static_cast<std::ptrdiff_t>(limit);
  const auto found =
      std::search(data.begin() + static_cast<std::ptrdiff_t>(offset), end,
                  kFaceEnd.begin(), kFaceEnd.end());
  if (found == end) return;
  std::size_t cursor =
      static_cast<std::size_t>(found - data.begin()) + kFaceEnd.size();
  const auto read_inline =
      [&](std::size_t at) -> std::optional<internal::StoredMaterial> {
    if (at + 2u > limit || (ReadU16Le(data, at) & 0x8000u) == 0u)
      return std::nullopt;
    auto stored = internal::ReadMaterial(data, at + 2u);
    if (stored) table.Add(stored->material);
    return stored;
  };
  // Version 3100 has two more zeros before the material.
  if (cursor + 2u <= limit && ReadU16Le(data, cursor) == 0u) cursor += 2u;
  if (cursor + 2u > limit) return;
  if (const auto stored = read_inline(cursor)) {
    meshes.back().material = stored->material;
    cursor = stored->end;
  } else {
    const uint16_t tag = ReadU16Le(data, cursor);
    // Otherwise, this is the next face already.
    if ((tag & 0x8000u) != 0u) return;
    if (tag != 0u) meshes.back().material = table.Find(tag);
    cursor += 2u;
  }
  if (limit - cursor <= kMaximumFaceBytes && limit < data.size()) return;
  std::optional<DrawingMaterial> material;
  for (const std::size_t last = std::min(limit, cursor + kMaximumBodyBytes);
       cursor < last && !material; ++cursor) {
    if (const auto stored = read_inline(cursor)) material = stored->material;
  }
  for (; body < meshes.size(); ++body) {
    if (!meshes[body].material) meshes[body].material = material;
  }
}

/// Reads the materials of the last face in `meshes` and, after the last face of
/// a body, of the body from the data between two meshes. `body` is the first
/// face of the current body.
void ReadMaterials(std::span<const uint8_t> data, std::size_t offset,
                   std::size_t limit, MaterialTable& table,
                   std::vector<FaceTessellation>& meshes, std::size_t& body) {
  // The first reference belongs to the face. The one of the body follows the
  // object with the properties of the body.
  constexpr std::string_view kBodyClass = "uoBodyPropInfo_c";
  constexpr std::size_t kMaximumBytes = 8192u;
  limit = std::min(limit, offset + kMaximumBytes);
  enum class Next { kFace, kOther, kBody } next = Next::kFace;
  while (const auto reference = FindMaterialReference(data, offset, limit)) {
    const std::size_t at = offset = *reference;
    if (!Has(data, at, 2u) || at + 2u > limit) return;
    const uint16_t tag = ReadU16Le(data, at);
    std::optional<DrawingMaterial> material;
    bool other_object = false;
    if (tag == 0xFFFFu) {
      other_object =
          Has(data, at + 6u, kBodyClass.size()) &&
          std::equal(kBodyClass.begin(), kBodyClass.end(),
                     data.begin() + static_cast<std::ptrdiff_t>(at + 6u));
    } else if ((tag & 0x8000u) != 0u) {
      if (const auto stored = internal::ReadMaterial(data, at + 2u)) {
        material = stored->material;
        table.Add(*material);
      } else {
        other_object = true;
      }
    } else if (tag != 0u && next != Next::kOther) {
      material = table.Find(tag);
    }
    if (next == Next::kFace) {
      meshes.back().material = material;
    } else if (next == Next::kBody) {
      for (; body < meshes.size(); ++body) {
        if (!meshes[body].material) meshes[body].material = material;
      }
      return;
    }
    next = other_object ? Next::kBody : Next::kOther;
  }
}

}  // namespace

Result<std::vector<FaceTessellation>>
DrawingGeometryReader::ReadFaceTessellations(
    std::span<const uint8_t> data) {
  const std::vector<std::size_t> class_offsets = FindClassOffsets(data);
  if (class_offsets.empty()) {
    return Result<std::vector<FaceTessellation>>::Ok({});
  }
  const std::vector<ModelReference> model_references =
      FindModelReferences(FindStrings(data));

  std::vector<FaceTessellation> meshes;
  for (std::size_t class_index = 0; class_index < class_offsets.size();
       ++class_index) {
    const std::size_t class_offset = class_offsets[class_index];
    const std::size_t header = class_offset + kFaceTessellationClass.size();
    const std::size_t limit = class_index + 1u < class_offsets.size()
                                  ? class_offsets[class_index + 1u]
                                  : data.size();
    if (!Has(data, header, 8u) || header + 8u > limit) continue;

    const uint32_t triangle_count = ReadU32Le(data, header);
    const uint32_t strip_count = ReadU32Le(data, header + 4u);
    std::size_t table_offset = header + 8u;
    if (Has(data, header, 40u) && header + 40u <= limit &&
        ReadU32Le(data, header + 8u) == 1u &&
        ReadU32Le(data, header + 12u) == 0u &&
        ReadU32Le(data, header + 16u) == 0u &&
        ReadU32Le(data, header + 20u) != 0u &&
        std::all_of(data.begin() + static_cast<std::ptrdiff_t>(header + 24u),
                    data.begin() + static_cast<std::ptrdiff_t>(header + 40u),
                    [](uint8_t byte) { return byte == 0u; })) {
      table_offset = header + 40u;
    }

    auto first = ParseTable(data, table_offset, limit);
    if (!first || first->mesh.strip_lengths.size() != strip_count ||
        first->mesh.triangles.size() != triangle_count) {
      continue;
    }
    first->mesh.source_offset = class_offset;
    if (const ModelReference* reference =
            ModelReferenceAt(model_references, table_offset)) {
      first->mesh.referenced_document = reference->stem;
      first->mesh.source_group_offset = reference->offset;
    }
    std::size_t cursor = first->end;
    std::size_t end = first->end;
    std::size_t body = meshes.size();
    MaterialTable materials;
    const bool old_materials = !FindMaterialReference(data, first->end, limit);
    const auto read_materials =
        old_materials ? ReadOldMaterials : ReadMaterials;
    meshes.push_back(std::move(first->mesh));

    while (cursor + 4u <= limit) {
      if (ReadU32Le(data, cursor) != 4u) {
        ++cursor;
        continue;
      }
      auto table = ParseTable(data, cursor, limit);
      if (!table) {
        cursor += 4u;
        continue;
      }
      table->mesh.source_offset = class_offset;
      if (const ModelReference* reference =
              ModelReferenceAt(model_references, cursor)) {
        table->mesh.referenced_document = reference->stem;
        table->mesh.source_group_offset = reference->offset;
      }
      read_materials(data, end, cursor, materials, meshes, body);
      if (meshes.back().source_group_offset != table->mesh.source_group_offset)
        body = meshes.size();
      cursor = end = table->end;
      meshes.push_back(std::move(table->mesh));
    }
    read_materials(data, end, limit, materials, meshes, body);
  }

  if (meshes.empty()) {
    return Result<std::vector<FaceTessellation>>::Err(
        "uoTempFaceTessData_c was found but no valid descriptor table decoded");
  }
  return Result<std::vector<FaceTessellation>>::Ok(std::move(meshes));
}

std::vector<DrawingComponent> DrawingGeometryReader::ReadComponents(
    std::span<const uint8_t> data) {
  // The records follow the edges of the views, which contain the names, too.
  std::size_t class_offset = data.size();
  for (const std::string_view name : kComponentClasses) {
    const auto found =
        std::search(data.begin(), data.end(), name.begin(), name.end());
    class_offset =
        std::min(class_offset, static_cast<std::size_t>(found - data.begin()));
  }
  if (class_offset == data.size()) return {};
  // The record of the top assembly precedes those of its components, the first
  // one also the class.
  constexpr std::size_t kMaximumTopBytes = 4096u;
  const std::size_t start =
      class_offset > kMaximumTopBytes ? class_offset - kMaximumTopBytes : 0u;

  // A record is the name, the placement, sizes, an optional appearance,
  // configuration, title and path of the model.
  constexpr std::size_t kMaximumHeaderBytes = 2048u;
  const std::vector<StoredString> strings = FindStrings(data.subspan(start));
  std::vector<DrawingComponent> components;
  std::map<std::string, std::string, std::less<>> top_configurations;
  const auto read_top = [&](std::size_t index) {
    // The name of a top assembly has no instance number. The placement and the
    // configuration follow.
    constexpr std::size_t kMaximumPlacementBytes = 256u;
    if (index + 1u >= strings.size()) return;
    const StoredString& top = strings[index];
    const StoredString& next = strings[index + 1u];
    DrawingComponent placed;
    if (!top.value.empty() && top.value.find('@') == std::string::npos &&
        next.offset >= top.end &&
        next.offset - top.end <= kMaximumPlacementBytes &&
        ReadPlacement(data, start + top.end, placed))
      top_configurations[top.value] = next.value;
  };
  for (std::size_t index = 0; index < strings.size(); ++index) {
    const StoredString& name = strings[index];
    if (!IsComponentName(name.value)) {
      read_top(index);
      continue;
    }
    if (start + name.offset < class_offset ||
        !IsComponentRecord(data, start + name.offset))
      continue;
    DrawingComponent component;
    component.source_offset = start + name.offset;
    component.name = name.value;
    const std::string_view path = name.value;
    const std::string_view top = path.substr(0u, path.find('/'));
    if (const auto found =
            top_configurations.find(top.substr(top.find('@') + 1u));
        found != top_configurations.end())
      component.top_configuration = found->second;
    const auto placement = ReadPlacement(data, start + name.end, component);
    if (!placement) continue;
    // A byte and its box with the radius precede a material of its own.
    constexpr std::size_t kSizeBytes = 81u;
    component.box = ReadBox(data, *placement + 1u);
    const std::size_t material = *placement + kSizeBytes;
    if (Has(data, material, 2u) && (data[material + 1u] & 0x80u) != 0u) {
      if (const auto stored = internal::ReadMaterial(data, material + 2u))
        component.material = stored->material;
    }
    for (std::size_t next = index + 1u;
         next < strings.size() &&
         strings[next].offset - name.end <= kMaximumHeaderBytes &&
         !IsComponentName(strings[next].value);
         ++next) {
      component.referenced_document = ModelStem(strings[next].value);
      if (component.referenced_document.empty()) continue;
      component.source_group_offset = start + strings[next].offset;
      if (next >= index + 3u)
        component.configuration = strings[next - 2u].value;
      components.push_back(std::move(component));
      break;
    }
  }
  return components;
}

}  // namespace openswx
