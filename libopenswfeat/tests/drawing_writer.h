// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_TESTS_DRAWING_WRITER_H_
#define OPENSWFEAT_TESTS_DRAWING_WRITER_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "stream_writer.h"

namespace openswfeat::test {

inline constexpr int kDrawingVersion = 18000;
inline constexpr uint32_t kFirstDrawingClass = 1;

// Writes the definition of a drawing.
class DrawingWriter : public SketchWriter {
 public:
  DrawingWriter() : SketchWriter(kFirstDrawingClass) {
    AppendZeros(out, 30);
    DeclareCommonClasses();
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moProfileFeature_c", 30, "Sketch1");
  }

  // An edge between two faces of the extrusion `feature`.
  void Edge(uint32_t feature) {
    constexpr uint32_t kPieces = 1, kFaces = 4;
    AppendZeros(out, 100);
    AppendU32(out, kPieces);
    AppendU32(out, 0);
    AppendU32(out, kFaces);
    AppendZeros(out, 8);
    for (int i = 0; i < 2; ++i)
      openswx::test::AppendAll(
          out, {0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49, 0xb2, 0x54});
    AppendU16(out, 0);
    // A few references do not show the number of a class, so each face declares
    // one.
    constexpr std::array kClasses{"moFromSktEntSurfIdRep_c",
                                  "moSimpleSurfIdRep_c", "moFilletSurfIdRep_c",
                                  "moFromSktTopSurfIdRep_c"};
    for (const uint32_t number : {1, 2})
      Face(kClasses.at(faces_++), feature, {number});
    AppendZeros(out, 2 * 2 + 8);
    AppendU32(out, kDrawingVersion);
    AppendU32(out, 0);
    AppendZeros(out, 120);
  }
  StoredHead EdgeHead(uint32_t feature) {
    return {.is_external = true,
            .external_name = "Edge",
            .append_object = [this, feature] { Edge(feature); }};
  }
  // Two points and the lines 0 (drawn), 1 (an edge) and 2 (in a sketch).
  void Lines(uint32_t feature) {
    Count(2);
    Point(0, 0);
    Point(1, 0);
    Count(3);
    Line(0, 1);
    Line(0, 1, EdgeHead(feature));
    Line(0, 1, {.is_external = true, .external_name = "Line4@Sketch2"});
  }

 private:
  // A drawing declares all classes itself, and the other writers expect these
  // ones to have certain numbers.
  void DeclareCommonClasses() {
    Object("moDrawing_c");
    while (next() < kNameTag) Tag(kFirstDrawingClass);
    Object("moName_c");
    while (next() < kFeatureTag) Tag(kFirstDrawingClass);
    Object("moFR_c");
  }
  void Face(const std::string& class_name, uint32_t feature,
            const std::vector<uint32_t>& numbers) {
    constexpr uint32_t kDocument = 20, kTime = 1'700'000'000;
    Object(class_name);
    AppendU16(out, 0);
    Tag(kFeatureTag);
    AppendU16(out, kDocument);
    AppendU32(out, feature);
    AppendU32(out, kTime);
    for (const uint32_t number : numbers) AppendU32(out, number);
  }

  std::size_t faces_ = 0;
};

}  // namespace openswfeat::test
#endif  // OPENSWFEAT_TESTS_DRAWING_WRITER_H_
