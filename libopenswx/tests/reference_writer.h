// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWX_TESTS_REFERENCE_WRITER_H_
#define OPENSWX_TESTS_REFERENCE_WRITER_H_

// Writes references to the model as they are in the definition of a drawing.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "modern_file_builder.h"

namespace openswx::test {

inline constexpr uint32_t kTime = 1700000000;

inline void AppendZeros(Bytes& out, std::size_t count) {
  out.insert(out.end(), count, uint8_t{0});
}
inline void AppendF64(Bytes& out, double value) {
  const auto bits = std::bit_cast<uint64_t>(value);
  AppendU32(out, static_cast<uint32_t>(bits));
  AppendU32(out, static_cast<uint32_t>(bits >> 32));
}
inline void AppendText(Bytes& out, std::string_view text) {
  AppendAll(out, {0xff, 0xfe, 0xff, static_cast<uint8_t>(text.size())});
  for (const char ch : text) AppendU16(out, static_cast<uint8_t>(ch));
}

struct Class {
  std::string declared;  // or else
  uint32_t number = 0;
};
inline void AppendClass(Bytes& out, const Class& value) {
  if (value.declared.empty()) {
    AppendU16(out, 0x8000 | value.number);
    return;
  }
  AppendU32(out, 0x0001ffff);
  AppendU16(out, value.declared.size());
  out.insert(out.end(), value.declared.begin(), value.declared.end());
}

struct InPlace {
  std::string name;
  std::string configuration;
  uint32_t time = 5;
};
struct Step {
  Class type;
  uint32_t feature = 0;
  std::vector<uint32_t> numbers;
  uint32_t document = 700;  // or else
  std::optional<InPlace> in_place;
  std::vector<Step> inner;
};
struct Edge {
  std::vector<std::optional<Step>> faces;
  uint32_t children = 0;
};

inline const Class kFeatureClass{"", 501}, kDocumentClass{"", 502},
    kTextClass{"", 503};

inline void AppendStep(Bytes& out, const Step& step, int version) {
  AppendClass(out, step.type);
  AppendU16(out, 0);
  AppendClass(out, kFeatureClass);
  if (step.in_place) {
    AppendClass(out, kDocumentClass);
    AppendU16(out, 600);  // the path, stored before
    AppendClass(out, kTextClass);
    AppendText(out, step.in_place->name);
    AppendAll(out, {2, 0, 0});
    AppendU32(out, step.in_place->time);
    AppendText(out, "");
    AppendText(out, "");
    AppendZeros(out, 17);
    AppendText(out, step.in_place->configuration);
    AppendZeros(out, version >= 17000 ? 16 : 12);
  } else {
    AppendU16(out, step.document);
  }
  AppendU32(out, step.feature);
  AppendU32(out, kTime + step.feature);
  for (const auto& inner : step.inner) AppendStep(out, inner, version);
  for (const auto number : step.numbers) AppendU32(out, number);
}
// The part that all references have.
inline void AppendFaces(Bytes& out, uint32_t pieces, uint32_t piece,
                        uint32_t count,
                        const std::vector<std::optional<Step>>& faces,
                        int version) {
  AppendU32(out, pieces);
  AppendU32(out, piece);
  AppendU32(out, count);
  AppendU32(out, 0);
  AppendU32(out, 77);
  for (int i = 0; i < 2; ++i)
    AppendAll(out, {0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49, 0xb2, 0x54});
  AppendU16(out, 0);
  for (std::size_t i = 0; i < count; ++i)
    if (i < faces.size() && faces[i])
      AppendStep(out, *faces[i], version);
    else
      AppendU16(out, 0);
  AppendZeros(out, 8);
  if (version >= 14000) {
    AppendU32(out, static_cast<uint32_t>(version));
    AppendU32(out, 0);
  }
}
inline constexpr uint32_t kNone = 0xffffffff;
inline void AppendVertex(Bytes& out,
                         const std::vector<std::optional<Step>>& faces,
                         int version = 18000) {
  AppendFaces(out, kNone, kNone, static_cast<uint32_t>(faces.size()), faces,
              version);
  if (version >= 14000) {
    AppendU32(out, 1);
    AppendZeros(out, 32);
  }
  AppendZeros(out, 60);
}
// Has a curved face, two faces at the ends, and an edge for each of them.
inline void AppendSilhouette(Bytes& out, const Class& type,
                             const std::vector<std::optional<Step>>& faces,
                             int version = 18000, uint32_t inner_edges = 3) {
  AppendClass(out, type);
  AppendFaces(out, kNone, kNone, 3, faces, version);
  for (uint32_t i = 0; i < inner_edges; ++i) {
    AppendClass(out, {"", 640});
    AppendFaces(out, 1, 0, 4 + i, {faces[0], faces[1]}, version);
    AppendU32(out, 0);
  }
  AppendU32(out, 12);
  AppendZeros(out, 56);
  AppendZeros(out, 60);
}
inline void AppendEdge(Bytes& out, const Edge& edge, int version = 18000) {
  AppendFaces(out, 1, 0, 4, edge.faces, version);
  AppendU16(out, 0);
  AppendU32(out, edge.children > 0 ? 23 : 16);
  AppendZeros(out, 48);
  AppendU32(out, 0);
  AppendU32(out, edge.children);
  AppendZeros(out, 60);
}

}  // namespace openswx::test
#endif  // OPENSWX_TESTS_REFERENCE_WRITER_H_
