// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include "openswx/drawing_geometry.h"
#include "openswx/svg_writer.h"

namespace openswx {
namespace {

void AppendF64(std::vector<uint8_t> &data, double value) {
  const std::size_t offset = data.size();
  data.resize(offset + sizeof(value));
  std::memcpy(data.data() + offset, &value, sizeof(value));
}

void AppendF32(std::vector<uint8_t> &data, float value) {
  const std::size_t offset = data.size();
  data.resize(offset + sizeof(value));
  std::memcpy(data.data() + offset, &value, sizeof(value));
}

void AppendU64(std::vector<uint8_t> &data, uint64_t value) {
  for (std::size_t index = 0; index < 8u; ++index) {
    data.push_back(static_cast<uint8_t>((value >> (index * 8u)) & 0xFFu));
  }
}

void AppendU32(std::vector<uint8_t> &data, uint32_t value) {
  for (std::size_t index = 0; index < 4u; ++index) {
    data.push_back(static_cast<uint8_t>((value >> (index * 8u)) & 0xFFu));
  }
}

void AppendTessellationDescriptor(std::vector<uint8_t> &data,
                                  uint32_t item_size, uint32_t kind,
                                  uint32_t count) {
  AppendU32(data, item_size);
  AppendU32(data, kind);
  AppendU32(data, 2u);
  AppendU32(data, count);
}

void AppendUtf16(std::vector<uint8_t> &data, std::string_view value);

void AppendDisplayTextStyle(std::vector<uint8_t> &data, double height) {
  AppendU32(data, 108u);
  AppendU32(data, 10u);
  AppendF64(data, height);
  AppendF64(data, 0.0);
  data.resize(data.size() + 16u, 0);
  AppendUtf16(data, "SWTxt");
}

void AppendInlinePointTextStyle(std::vector<uint8_t> &data,
                                uint32_t point_size) {
  AppendU32(data, 126u);
  AppendU32(data, 10u);
  AppendF64(data, -1.0);
  AppendU32(data, point_size);
  AppendF64(data, 0.0);
  AppendF64(data, 0.001);
  AppendU32(data, 0u);
  AppendUtf16(data, "Century Gothic");
}

void AppendDisplayObjectReference(std::vector<uint8_t> &data, uint32_t id) {
  AppendUtf16(data, "<objID=" + std::to_string(id) + ">");
}

void AppendDefinitionObjectId(std::vector<uint8_t> &data, uint32_t id) {
  AppendU32(data, id);
  data.insert(data.end(), {0, 0, 0, 0, 0, 0, 0x38, 0x4A});
}

void AppendDisplayLine(std::vector<uint8_t> &data, Vec3 start, Vec3 end) {
  AppendU32(data, 80u);
  AppendU32(data, 4u);
  AppendF64(data, start.x);
  AppendF64(data, start.y);
  AppendF64(data, start.z);
  AppendF64(data, end.x);
  AppendF64(data, end.y);
  AppendF64(data, end.z);
}

void AppendDisplayStrokeStyle(std::vector<uint8_t> &data,
                              std::string_view pattern, uint32_t weight,
                              uint32_t layer = 0xFFFFFFFFu) {
  AppendU32(data, static_cast<uint32_t>(58u + 2u * pattern.size()));
  AppendU32(data, 12u);
  AppendU32(data, 0x00C0C0C0u);
  AppendU32(data, weight);
  data.insert(data.end(), {0x80u, 0xBFu});
  AppendU32(data, layer);
  AppendU32(data, 0u);
  AppendUtf16(data, pattern);
}

void AppendDisplayArc(std::vector<uint8_t> &data, Vec3 start, Vec3 end,
                      Vec3 center, double normal_z = 1.0) {
  AppendU32(data, 128u);
  AppendU32(data, 2u);
  for (const Vec3 point : {start, end, center}) {
    AppendF64(data, point.x);
    AppendF64(data, point.y);
    AppendF64(data, point.z);
  }
  AppendF64(data, 0.0);
  AppendF64(data, 0.0);
  AppendF64(data, normal_z);
}

void AppendDisplayText(std::vector<uint8_t> &data, std::string_view text,
                       Vec3 origin, double rotation,
                       uint32_t fixed_bytes = 146u) {
  AppendU32(data, fixed_bytes + 10u * static_cast<uint32_t>(text.size()));
  AppendU32(data, 18u);
  AppendF64(data, origin.x);
  AppendF64(data, origin.y);
  AppendF64(data, origin.z);
  AppendU32(data, 0u);
  AppendF64(data, rotation);
  AppendU32(data, 0u);
  AppendUtf16(data, text);
}

void AppendDisplayTextAdvances(std::vector<uint8_t> &data,
                               std::initializer_list<float> advances) {
  data.insert(data.end(), {1u, 0u});
  AppendU32(data, static_cast<uint32_t>(advances.size()));
  for (const float advance : advances)
    AppendF32(data, advance);
}

void AppendUtf16(std::vector<uint8_t> &data, std::string_view value) {
  data.insert(data.end(),
              {0xFF, 0xFE, 0xFF, static_cast<uint8_t>(value.size())});
  for (const char character : value) {
    data.push_back(static_cast<uint8_t>(character));
    data.push_back(0);
  }
}

TEST(DrawingViewGeometryTest, ReadsDocumentPrintLineWeights) {
  std::vector<uint8_t> printing;
  constexpr std::string_view class_name = "uoPrintMainData_c";
  printing.insert(printing.end(), class_name.begin(), class_name.end());
  AppendUtf16(printing, "\\\\office-printer");
  printing.resize(printing.size() + 52u, 0u);
  constexpr std::array<double, 8> expected = {
      0.00018, 0.00025, 0.00035, 0.0005,
      0.0007,  0.001,   0.0014,  0.002};
  for (const double width : expected) {
    AppendF64(printing, width);
  }

  auto result = DrawingGeometryReader::ReadPrintLineWeights(printing);

  ASSERT_TRUE(result.ok()) << result.error();
  for (std::size_t index = 0; index < expected.size(); ++index) {
    EXPECT_DOUBLE_EQ(result.value()[index], expected[index]);
  }
}

void AppendDrawingSheetClass(std::vector<uint8_t> &data) {
  // The Definition object stream declares moDrSheet once and then uses its
  // two-byte class token for every actual sheet object.
  data.insert(data.end(), {0xFF, 0xFF, 0x01, 0x00, 0x09, 0x00});
  data.insert(data.end(), {'m', 'o', 'D', 'r', 'S', 'h', 'e', 'e', 't'});
}

void AppendDrawingSheetObject(std::vector<uint8_t> &data,
                              std::string_view name) {
  data.insert(data.end(), {0x37, 0x8A});
  AppendUtf16(data, name);
}

void SetF64(std::vector<uint8_t> &data, std::size_t offset, double value) {
  ASSERT_LE(offset + sizeof(value), data.size());
  std::memcpy(data.data() + offset, &value, sizeof(value));
}

void AppendSheetSketchPoint(std::vector<uint8_t> &data, double x, double y,
                            bool current = false, uint16_t state = 4u,
                            uint16_t coordinate_tag = 0x001Eu) {
  const std::size_t offset = data.size();
  data.resize(offset + 142u, 0);
  const std::array<uint8_t, 5> marker =
      current ? std::array<uint8_t, 5>{0xFF, 0xFF, 0x1F, 0x00, 0x03}
              : std::array<uint8_t, 5>{0xFF, 0xFF, 0x07, 0x00, 0x01};
  std::copy(marker.begin(), marker.end(), data.begin() + offset);
  const std::array<uint8_t, 4> locus = {0x05, 0x00, 0x01, 0x00};
  std::copy(locus.begin(), locus.end(), data.begin() + offset + 23u);
  data[offset + 27u] = 1u;
  data[offset + 33u] = 0x80u;
  data[offset + 34u] = 0xBFu;
  data[offset + 37u] = static_cast<uint8_t>(state & 0xFFu);
  data[offset + 38u] = static_cast<uint8_t>(state >> 8u);
  SetF64(data, offset + 48u, 1.0);
  data[offset + 64u] = static_cast<uint8_t>(coordinate_tag & 0xFFu);
  data[offset + 65u] = static_cast<uint8_t>(coordinate_tag >> 8u);
  SetF64(data, offset + 66u, x);
  SetF64(data, offset + 74u, y);
}

void AppendSheetSketchLine(std::vector<uint8_t> &data, uint16_t start,
                           uint16_t end, uint16_t state = 4u) {
  const std::size_t offset = data.size();
  data.resize(offset + 92u, 0);
  const std::array<uint8_t, 5> marker = {0xFF, 0xFF, 0x07, 0x00, 0x01};
  std::copy(marker.begin(), marker.end(), data.begin() + offset);
  const std::array<uint8_t, 4> locus = {0x05, 0x00, 0x01, 0x00};
  std::copy(locus.begin(), locus.end(), data.begin() + offset + 23u);
  data[offset + 27u] = 1u;
  data[offset + 33u] = 0x80u;
  data[offset + 34u] = 0xBFu;
  data[offset + 37u] = static_cast<uint8_t>(state & 0xFFu);
  data[offset + 38u] = static_cast<uint8_t>(state >> 8u);
  SetF64(data, offset + 48u, 1.0);
  data[offset + 64u] = static_cast<uint8_t>(start & 0xFFu);
  data[offset + 65u] = static_cast<uint8_t>(start >> 8u);
  data[offset + 66u] = static_cast<uint8_t>(end & 0xFFu);
  data[offset + 67u] = static_cast<uint8_t>(end >> 8u);
  SetF64(data, offset + 72u, -1.0);
}

void AppendSheetFormatNote(std::vector<uint8_t> &data, std::string_view text,
                           double x, double y, std::string_view font,
                           double height, uint16_t serializer_tag = 0x830Du) {
  data.insert(data.end(), {0x05, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                           static_cast<uint8_t>(serializer_tag & 0xFFu),
                           static_cast<uint8_t>(serializer_tag >> 8u)});
  AppendUtf16(data, text);
  AppendF64(data, x);
  AppendF64(data, y);
  AppendF64(data, 0.0);
  data.insert(data.end(), {1, 0, 0, 0, 0x0F, 0x83});
  AppendUtf16(data, font);
  AppendF64(data, height);
}

void AppendWeldmentCellText(std::vector<uint8_t> &data, std::string_view text,
                            double x, double y, double width,
                            double char_format_height = -1.0,
                            double measured_height = 0.003) {
  AppendUtf16(data, text);
  AppendF64(data, x);
  AppendF64(data, y);
  AppendF64(data, 0.0);
  AppendUtf16(data, "Century Gothic");
  const std::size_t font_end = data.size();
  data.resize(font_end + 120u, 0);
  SetF64(data, font_end, char_format_height);
  AppendF64(data, width);
  AppendF64(data, measured_height);
}

/// A bucket without edges whose hatch has a polyline of three points and one of
/// two. `trailer` bytes follow each of them. Newer versions have a marker and
/// coordinates of 64 bits.
std::vector<uint8_t> HatchOfShadedView(std::size_t trailer, uint32_t count,
                                       bool newer = false) {
  constexpr std::string_view kClass = "uiViewBucket_c";
  std::vector<uint8_t> data = {1, 0, 0, 0, 0xFF, 0xFF, 1, 0, kClass.size(), 0};
  data.insert(data.end(), kClass.begin(), kClass.end());
  const auto append = [&data](auto value) {
    const std::size_t offset = data.size();
    data.resize(offset + sizeof(value));
    std::memcpy(data.data() + offset, &value, sizeof(value));
  };
  for (const double value : {0.0, 0.0, 1.0, 1.0, 10.0}) append(value);
  data.resize(data.size() + 24u, 0u);
  append(count);
  float x = 0.F;
  for (const uint32_t points : {3u, 2u}) {
    for (const uint32_t value :
         {0xFFFFFFFFu, newer ? 1u : 0xFFFFFFFFu, newer ? 0x301u : 0u, points})
      append(value);
    for (uint32_t point = 0u; point < points; ++point) {
      for (const float value : {x, 0.5F, 0.F}) {
        if (newer)
          append(static_cast<double>(value));
        else
          append(value);
      }
      x += 1.F;
    }
    data.resize(data.size() + trailer, 0u);
  }
  return data;
}

TEST(DrawingViewGeometryTest, ReadsHatchOfViewWithoutEdges) {
  for (const auto& data :
       {HatchOfShadedView(21u, 2u), HatchOfShadedView(25u, 2u),
        HatchOfShadedView(29u, 2u), HatchOfShadedView(57u, 2u, true)}) {
    const auto views = DrawingGeometryReader::ReadViewBuckets(data);
    ASSERT_TRUE(views.ok()) << views.error();
    ASSERT_EQ(views.value().size(), 1u);
    const CachedDrawingView& view = views.value().front();
    EXPECT_TRUE(view.source_lines.empty());
    EXPECT_TRUE(view.suppressed_lines.empty());
    EXPECT_FALSE(view.only_suppressed_edges);
    ASSERT_EQ(view.hatch_lines.size(), 3u);
    EXPECT_EQ(view.hatch_lines[1].start.x, 1.0);
    EXPECT_EQ(view.hatch_lines[1].end.x, 2.0);
    EXPECT_EQ(view.hatch_lines[2].start.x, 3.0);
  }
}

TEST(DrawingViewGeometryTest, TellsHatchFromSuppressedEdges) {
  // The bucket also counts edges.
  std::vector<uint8_t> data = HatchOfShadedView(57u, 2u, true);
  constexpr std::size_t kBucket = 24u, kEdgeCount = 60u;
  data[kBucket + kEdgeCount] = 1u;
  const auto views = DrawingGeometryReader::ReadViewBuckets(data);
  ASSERT_TRUE(views.ok()) << views.error();
  ASSERT_EQ(views.value().size(), 1u);
  EXPECT_FALSE(views.value().front().source_lines.empty());
  EXPECT_TRUE(views.value().front().only_suppressed_edges);
}

TEST(DrawingViewGeometryTest, IgnoresDamagedHatchOfViewWithoutEdges) {
  const auto has_hatch = [](const std::vector<uint8_t>& data) {
    const auto views = DrawingGeometryReader::ReadViewBuckets(data);
    return views.ok() && !views.value().empty();
  };
  const std::vector<uint8_t> intact = HatchOfShadedView(25u, 2u);
  ASSERT_TRUE(has_hatch(intact));
  EXPECT_FALSE(has_hatch(HatchOfShadedView(25u, 3u)));
  EXPECT_FALSE(has_hatch(HatchOfShadedView(25u, 0xFFFFFFFFu)));
  EXPECT_FALSE(has_hatch(HatchOfShadedView(27u, 2u)));
  EXPECT_FALSE(has_hatch({intact.begin(), intact.end() - 26}));
}

TEST(DrawingViewGeometryTest, ReadsAndProjectsConfirmedCachedSegment) {
  const std::string_view class_name = "uiViewBucket_c";
  std::vector<uint8_t> data = {
      0x01, 0x00, 0x00,
      0x00, 0xFF, 0xFF,
      0x01, 0x00, static_cast<uint8_t>(class_name.size()),
      0x00};
  data.insert(data.end(), class_name.begin(), class_name.end());
  AppendF64(data, 0.0);
  AppendF64(data, 1.0);
  AppendF64(data, 0.0);
  AppendF64(data, 1.0);
  AppendF64(data, 2.0);
  data.push_back(25);
  data.push_back(0);
  const std::array<uint8_t, 8> marker = {0x21, 0x03, 0x00, 0x00,
                                         0x02, 0x00, 0x00, 0x00};
  data.insert(data.end(), marker.begin(), marker.end());
  for (double value : {2.0, 0.0, 4.0, 4.0, 0.0, 8.0}) {
    AppendF64(data, value);
  }
  const std::array<uint8_t, 8> alternate_marker = {0x23, 0x03, 0x00, 0x00,
                                                   0x02, 0x00, 0x00, 0x00};
  data.insert(data.end(), alternate_marker.begin(), alternate_marker.end());
  for (double value : {6.0, 0.0, 10.0, 8.0, 0.0, 12.0}) {
    AppendF64(data, value);
  }
  const std::array<uint8_t, 8> polyline_marker = {0x21, 0x03, 0x00, 0x00,
                                                  0x03, 0x00, 0x00, 0x00};
  data.insert(data.end(), polyline_marker.begin(), polyline_marker.end());
  for (double value : {8.0, 0.0, 12.0, 9.0, 0.0, 14.0,
                       10.0, 0.0, 12.0}) {
    AppendF64(data, value);
  }
  const std::array<uint8_t, 8> hidden_marker = {0x31, 0x03, 0x00, 0x00,
                                                0x02, 0x00, 0x00, 0x00};
  data.insert(data.end(), hidden_marker.begin(), hidden_marker.end());
  for (double value : {10.0, 0.0, 14.0, 12.0, 0.0, 16.0}) {
    AppendF64(data, value);
  }
  // The cache can repeat a shared topological edge in the opposite direction.
  // It must only be emitted and classified once.
  data.insert(data.end(), marker.begin(), marker.end());
  for (double value : {4.0 + 1e-9, 0.0, 8.0, 2.0, 0.0, 4.0}) {
    AppendF64(data, value);
  }
  const std::array<uint8_t, 8> suppressed_marker = {0x01, 0x03, 0x00, 0x00,
                                                    0x02, 0x00, 0x00, 0x00};
  data.insert(data.end(), suppressed_marker.begin(), suppressed_marker.end());
  for (double value : {10.0, 0.0, 14.0, 12.0, 0.0, 16.0}) {
    AppendF64(data, value);
  }
  const std::string_view reference = "part@Drawing View1";
  data.insert(data.end(),
              {0xFF, 0xFE, 0xFF, static_cast<uint8_t>(reference.size())});
  for (const char character : reference) {
    data.push_back(static_cast<uint8_t>(character));
    data.push_back(0);
  }

  auto result = DrawingGeometryReader::ReadViewBuckets(data);

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  const CachedDrawingView &view = result.value().front();
  EXPECT_EQ(view.name, "Drawing View1");
  EXPECT_EQ(view.referenced_document, "part");
  EXPECT_DOUBLE_EQ(view.scale_denominator, 2.0);
  ASSERT_EQ(view.geometry.entities.size(), 5u);
  const Line2D &line = std::get<Line2D>(view.geometry.entities.front());
  EXPECT_DOUBLE_EQ(line.start.x, -1.0);
  EXPECT_DOUBLE_EQ(line.start.y, 2.0);
  EXPECT_EQ(view.source_lines.size(), 5u);
  EXPECT_EQ(view.source_lines[2].source_offset,
            view.source_lines[3].source_offset);
  EXPECT_DOUBLE_EQ(line.end.x, -2.0);
  EXPECT_EQ(view.source_lines.front().source_offset, 66u);
  EXPECT_EQ(view.source_lines.front().source_record_type, 0x21u);
  EXPECT_EQ(view.source_lines[1].source_offset, 122u);
  EXPECT_EQ(view.source_lines[1].source_record_type, 0x23u);
  EXPECT_EQ(view.source_lines[2].source_record_type, 0x21u);
  EXPECT_EQ(view.source_lines[3].source_record_type, 0x21u);
  EXPECT_EQ(view.source_lines[4].source_record_type, 0x31u);
  EXPECT_EQ(std::get<Line2D>(view.geometry.entities[4]).style.pattern,
            LinePattern::kHidden);
  EXPECT_TRUE(view.has_suppressed_edge_cache);
  EXPECT_DOUBLE_EQ(line.end.y, 4.0);
}

TEST(DrawingViewGeometryTest, ReadsDefinitionMatrixPlacementAndClipBounds) {
  constexpr std::size_t placement_offset = 400u;
  constexpr std::size_t matrix_offset = placement_offset - 317u;
  std::vector<uint8_t> data(placement_offset + 88u, 0);
  const std::string_view name = "Drawing View1";
  const std::array<uint8_t, 5> name_marker = {0x09, 0x89, 0xFF, 0xFE, 0xFF};
  std::copy(name_marker.begin(), name_marker.end(), data.begin());
  data[name_marker.size()] = static_cast<uint8_t>(name.size());
  for (std::size_t index = 0; index < name.size(); ++index) {
    data[name_marker.size() + 1u + index * 2u] =
        static_cast<uint8_t>(name[index]);
  }
  const std::array<double, 9> matrix = {1.0, 0.0, 0.0, 0.0, 1.0,
                                        0.0, 0.0, 0.0, 1.0};
  for (std::size_t index = 0; index < matrix.size(); ++index) {
    SetF64(data, matrix_offset + index * 8u, matrix[index]);
  }
  SetF64(data, matrix_offset + 72u, 0.1);
  SetF64(data, matrix_offset + 80u, 0.2);
  SetF64(data, matrix_offset + 88u, 0.3);
  SetF64(data, matrix_offset + 96u, 1.0 / 15.0);
  const std::array<double, 11> placement = {
      0.10, 0.05, 0.30, 0.25, 0.106, 0.057, 0.291, 0.238, 0.34, 0.02, 0.0};
  for (std::size_t index = 0; index < placement.size(); ++index) {
    SetF64(data, placement_offset + index * 8u, placement[index]);
  }
  const std::vector<std::string> names = {std::string(name)};

  auto result = DrawingGeometryReader::ReadViewPlacements(data, names);

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  const DrawingViewPlacement &parsed = result.value().front();
  EXPECT_EQ(parsed.name, name);
  EXPECT_DOUBLE_EQ(parsed.scale, 1.0 / 15.0);
  EXPECT_DOUBLE_EQ(parsed.center.x, 0.34);
  EXPECT_DOUBLE_EQ(parsed.center.y, 0.02);
  EXPECT_DOUBLE_EQ(parsed.clip_bounds.min.x, 0.106);
  EXPECT_DOUBLE_EQ(parsed.clip_bounds.max.y, 0.238);
  EXPECT_DOUBLE_EQ(parsed.translation.x, 0.1);
  EXPECT_DOUBLE_EQ(parsed.translation.y, 0.2);
  EXPECT_DOUBLE_EQ(parsed.translation.z, 0.3);
  EXPECT_EQ(parsed.model_to_view, matrix);
  EXPECT_FALSE(parsed.display_mode);

  // The mode stands behind optional fields and before constant bytes.
  data.resize(data.size() + 70u, 0u);
  data.insert(data.end(), {2, 0, 0, 0, 1, 0, 1, 0, 2, 0, 0, 0, 0, 0, 0xFF, 0xFF,
                           0xFF, 0xFF});
  result = DrawingGeometryReader::ReadViewPlacements(data, names);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().front().display_mode,
            DrawingDisplayMode::kHiddenLinesRemoved);
  EXPECT_FALSE(result.value().front().shaded_without_edges);

  // Shaded views tell in the last field of the mode whether they have edges.
  const std::size_t mode = data.size() - 18u;
  data[mode] = 3u;
  for (const bool edges : {true, false}) {
    data[mode + 6u] = edges ? 1u : 0u;
    result = DrawingGeometryReader::ReadViewPlacements(data, names);
    ASSERT_TRUE(result.ok()) << result.error();
    EXPECT_EQ(result.value().front().display_mode, DrawingDisplayMode::kShaded);
    EXPECT_EQ(result.value().front().shaded_without_edges, !edges);
  }
}

TEST(DrawingViewGeometryTest, ReadsDisplayListLinesOwnedBySelectedView) {
  std::vector<uint8_t> display_lists;
  AppendUtf16(display_lists, "part@Drawing View1");
  AppendDisplayLine(display_lists, {0.01, 0.02, -0.1}, {0.11, 0.02, -0.1});
  AppendDisplayLine(display_lists, {0.11, 0.02, -0.1}, {0.01, 0.02, -0.1});
  AppendUtf16(display_lists, "part@Drawing View2");
  AppendDisplayLine(display_lists, {0.20, 0.03, 0.0}, {0.30, 0.03, 0.0});
  AppendDisplayLine(display_lists, {0.20, 0.40, 0.0}, {0.30, 0.40, 0.0});
  const std::vector<std::string> all = {"Drawing View1", "Drawing View2"};
  const std::vector<std::string> selected = {"Drawing View1"};

  auto result = DrawingGeometryReader::ReadDisplayListLines(
      display_lists, all, selected, 0.420, 0.297);

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_DOUBLE_EQ(result.value().front().start.x, 0.01);
  EXPECT_DOUBLE_EQ(result.value().front().end.x, 0.11);
  EXPECT_EQ(result.value().front().source_table,
            "Contents/DisplayLists/line/Drawing View1");
}

TEST(DrawingViewGeometryTest, ReadsDisplayListCircularArcOwnedByObject) {
  std::vector<uint8_t> display_lists;
  AppendDisplayObjectReference(display_lists, 42u);
  AppendDisplayStrokeStyle(display_lists, "CONTINUOUS", 3u);
  AppendDisplayArc(display_lists, {0.08, 0.12, -0.1}, {0.08, 0.16, -0.1},
                   {0.06, 0.14, -0.1});
  const std::array<uint32_t, 1> selected_ids = {42u};

  auto result = DrawingGeometryReader::ReadDisplayListArcs(
      display_lists, {}, {}, 0.420, 0.297, selected_ids);

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_DOUBLE_EQ(result.value().front().start.x, 0.08);
  EXPECT_DOUBLE_EQ(result.value().front().end.y, 0.16);
  EXPECT_DOUBLE_EQ(result.value().front().center.x, 0.06);
  EXPECT_DOUBLE_EQ(result.value().front().normal_z, 1.0);
  EXPECT_EQ(result.value().front().style.source_line_weight, 3);
  EXPECT_EQ(result.value().front().source_table,
            "Contents/DisplayLists/arc/objID=42");
}

TEST(DrawingViewGeometryTest, DoesNotFillClosedWeldSymbolAsArrowhead) {
  const std::string keywords =
      "<Keywords><Sheet Name=\"List2\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition(32u, 0);
  SetF64(definition, 0u, 0.420);
  SetF64(definition, 8u, 0.297);
  AppendUtf16(definition, "List2");
  AppendDefinitionObjectId(definition, 42u);

  std::vector<uint8_t> display_lists;
  AppendDisplayObjectReference(display_lists, 42u);
  // An open V is a cached arrowhead.
  AppendDisplayLine(display_lists, {0.05, 0.05, 0.0}, {0.0525, 0.0503, 0.0});
  AppendDisplayLine(display_lists, {0.05, 0.05, 0.0}, {0.0525, 0.0497, 0.0});
  // Three sides form an outlined weld symbol and must remain unfilled.
  AppendDisplayLine(display_lists, {0.10, 0.10, 0.0}, {0.1036, 0.10, 0.0});
  AppendDisplayLine(display_lists, {0.10, 0.10, 0.0}, {0.1036, 0.10288, 0.0});
  AppendDisplayLine(display_lists, {0.1036, 0.10, 0.0}, {0.1036, 0.10288, 0.0});
  // A wide open V is an engineering symbol, not an arrowhead.
  AppendDisplayLine(display_lists, {0.15, 0.15, 0.0}, {0.15, 0.1536, 0.0});
  AppendDisplayLine(display_lists, {0.15, 0.15, 0.0}, {0.15288, 0.1536, 0.0});
  const auto bytes = [](const std::string &value) {
    return std::span<const uint8_t>(
        reinterpret_cast<const uint8_t *>(value.data()), value.size());
  };

  auto result = DrawingGeometryReader::ReadCachedSheet(
      bytes(keywords), definition, {}, {}, "List2", display_lists);

  ASSERT_TRUE(result.ok()) << result.error();
  std::vector<const FilledTriangle2D *> triangles;
  for (const DrawingEntity &entity : result.value().entities) {
    if (const auto *triangle = std::get_if<FilledTriangle2D>(&entity))
      triangles.push_back(triangle);
  }
  ASSERT_EQ(triangles.size(), 1u);
  EXPECT_DOUBLE_EQ(triangles.front()->points[0].x, 0.05);
  EXPECT_DOUBLE_EQ(triangles.front()->points[0].y, 0.05);
}

TEST(DrawingViewGeometryTest, ReadsLinePatternAndFlatSheetEndOwnership) {
  std::vector<uint8_t> display_lists;
  AppendDisplayStrokeStyle(display_lists, "CONTINUOUS", 2u);
  AppendDisplayLine(display_lists, {0.01, 0.02, 0.0}, {0.11, 0.02, 0.0});
  AppendUtf16(display_lists, "List1");
  AppendDisplayStrokeStyle(display_lists, "CENTER", 0u);
  AppendDisplayLine(display_lists, {0.20, 0.03, 0.0}, {0.30, 0.03, 0.0});
  AppendUtf16(display_lists, "List2-Active");
  const std::vector<std::string> sheets = {"List1", "List2"};

  auto first = DrawingGeometryReader::ReadDisplayListLines(
      display_lists, {}, {}, 0.420, 0.297, {}, sheets, "List1");
  auto second = DrawingGeometryReader::ReadDisplayListLines(
      display_lists, {}, {}, 0.420, 0.297, {}, sheets, "List2");

  ASSERT_TRUE(first.ok()) << first.error();
  ASSERT_TRUE(second.ok()) << second.error();
  ASSERT_EQ(first.value().size(), 1u);
  ASSERT_EQ(second.value().size(), 1u);
  EXPECT_EQ(first.value().front().style.pattern, LinePattern::kSolid);
  EXPECT_EQ(first.value().front().style.source_line_weight, 2);
  EXPECT_EQ(second.value().front().style.pattern, LinePattern::kCenter);
  EXPECT_EQ(second.value().front().style.source_line_weight, 0);
  EXPECT_EQ(second.value().front().source_table,
            "Contents/DisplayLists/line/sheet=List2");
}

TEST(DrawingViewGeometryTest, AssignsCommandsWithoutObjectIdToOnlySheet) {
  std::vector<uint8_t> display;
  AppendDisplayLine(display, {0.01, 0.02, 0.0}, {0.11, 0.02, 0.0});
  AppendUtf16(display, "Sheet1-Active");
  AppendDisplayLine(display, {0.20, 0.03, 0.0}, {0.30, 0.03, 0.0});
  const auto count = [&](std::vector<std::string> sheets) {
    const auto result = DrawingGeometryReader::ReadDisplayListLines(
        display, {}, {}, 0.420, 0.297, {}, sheets, "Sheet1");
    return result.ok() ? result.value().size() : 0u;
  };
  EXPECT_EQ(count({"Sheet1"}), 2u);
  // The second line can belong to the other sheet.
  EXPECT_EQ(count({"Sheet1", "Sheet2"}), 1u);
  AppendDisplayObjectReference(display, 42u);
  EXPECT_EQ(count({"Sheet1"}), 1u);
}

TEST(DrawingViewGeometryTest, ReadsExtendedTextOpcodeOwnedBySheetEnd) {
  std::vector<uint8_t> display_lists;
  AppendInlinePointTextStyle(display_lists, 13u);
  AppendDisplayText(display_lists, "Resolved title", {0.30, 0.02, 0.0}, 0.0);
  AppendDisplayTextAdvances(display_lists, {0.002F, 0.001F, 0.001F, 0.002F,
                                            0.001F, 0.001F, 0.001F, 0.002F,
                                            0.001F, 0.001F, 0.001F, 0.001F,
                                            0.002F, 0.001F});
  AppendUtf16(display_lists, "List1");
  AppendDisplayText(display_lists, "Other sheet", {0.30, 0.02, 0.0}, 0.0);
  AppendUtf16(display_lists, "List2-Active");
  const std::vector<std::string> sheets = {"List1", "List2"};

  auto result = DrawingGeometryReader::ReadDisplayListText(
      display_lists, {}, {}, 0.420, 0.297, {}, sheets, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_EQ(result.value().front().text, "Resolved title");
  EXPECT_NEAR(result.value().front().height,
              13.0 * 0.0254 / 72.0 * 3.0 / 4.0, 1e-12);
  EXPECT_NEAR(result.value().front().rendered_width, 0.018, 1e-9);
  EXPECT_EQ(result.value().front().anchor, TextAnchor::kStart);
  EXPECT_EQ(result.value().front().source_table,
            "Contents/DisplayLists/text/286/sheet=List1");
}

TEST(DrawingViewGeometryTest, ReadsTextStyleOfAnyFontName) {
  std::vector<uint8_t> display_lists;
  AppendDisplayTextStyle(display_lists, 0.004);
  AppendU32(display_lists, 98u + 2u * 7u);
  AppendU32(display_lists, 10u);
  AppendF64(display_lists, 0.0005);
  display_lists.resize(display_lists.size() + 24u, 0u);
  AppendUtf16(display_lists, "Century");
  AppendDisplayText(display_lists, "tiny", {0.30, 0.02, 0.0}, 0.0);
  AppendUtf16(display_lists, "List1");
  const std::vector<std::string> sheets = {"List1"};

  auto result = DrawingGeometryReader::ReadDisplayListText(
      display_lists, {}, {}, 0.420, 0.297, {}, sheets, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_DOUBLE_EQ(result.value().front().height, 0.0005);
  EXPECT_EQ(result.value().front().font_family, "Century");
}

TEST(DrawingViewGeometryTest, ReadsOleImagesOfOneSheet) {
  std::vector<uint8_t> items;
  AppendU32(items, 3u);
  for (const std::string_view sheet : {"List2", "List1", "List1"}) {
    AppendUtf16(items, sheet);
    AppendUtf16(items, "DrSheet");
    for (const double value : {0.40, 0.02, 0.0, 0.41, 0.005, 0.0})
      AppendF64(items, value);
    items.insert(items.end(), {1u, 0u, 0u});
  }
  const std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n',
                                    0,    0,   0,   13,  'I',  'H',  'D',  'R',
                                    0,    0,   1,   2,   0,    0,    0,    3};
  // The last item has no preview.
  const std::vector<std::span<const uint8_t>> images = {png, png, {}};

  auto result = DrawingGeometryReader::ReadOleImages(items, images, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  const RasterImage2D &image = result.value().front();
  EXPECT_DOUBLE_EQ(image.bottom_left.x, 0.40);
  EXPECT_DOUBLE_EQ(image.bottom_left.y, 0.005);
  EXPECT_NEAR(image.width, 0.01, 1e-12);
  EXPECT_NEAR(image.height, 0.015, 1e-12);
  EXPECT_EQ(image.pixel_width, 258u);
  EXPECT_EQ(image.pixel_height, 3u);
  EXPECT_EQ(image.png, png);
  EXPECT_EQ(image.source_table, "OleItemInformation/OLE_Item_Image_1");

  items.pop_back();
  EXPECT_FALSE(
      DrawingGeometryReader::ReadOleImages(items, images, "List1").ok());
  EXPECT_TRUE(DrawingGeometryReader::ReadOleImages({}, {}, "List1").ok());
}

void AppendSketchBitmap(std::vector<uint8_t> &definition, double x,
                        double rotation, uint32_t width, uint32_t height,
                        std::string_view name) {
  for (const double value : {x, 0.03, rotation, 0.0001, 0.0002})
    AppendF64(definition, value);
  AppendU64(definition, 0u);
  AppendU32(definition, width);
  AppendU32(definition, height);
  AppendU32(definition, 0u);
  AppendUtf16(definition, name);
}

TEST(DrawingViewGeometryTest, ReadsSketchBitmapsByStreamName) {
  std::vector<uint8_t> definition(7u);
  AppendSketchBitmap(definition, 0.38, 0.0, 2u, 1u, "SketchBitmap12");
  AppendSketchBitmap(definition, 0.10, 0.0, 1u, 2u, "SketchBitmap1");
  AppendSketchBitmap(definition, 0.20, 0.0, 1u, 2u, "SketchBitmap1");
  AppendSketchBitmap(definition, 0.20, 0.5, 1u, 2u, "SketchBitmap2");
  AppendSketchBitmap(definition, 0.20, 0.0, 1u, 2u, "SketchBitmap3");
  AppendSketchBitmap(definition, 0.20, 0.0, 1u, 2u, "SketchBitmap4");
  // The byte count is a u16, or FF FF and a u32.
  const std::vector<uint8_t> rgb = {6, 0, 1, 2, 3, 4, 5, 6};
  const std::vector<uint8_t> rgba = {0xFF, 0xFF, 8, 0, 0,   0, 255,
                                     0,    0,    9, 0, 255, 0, 8};
  const std::vector<uint8_t> truncated = {6, 0, 1, 2, 3, 4, 5};
  const std::vector<SketchBitmapStream> streams = {
      {"SketchBitmap1", rgb},
      {"SketchBitmap12", rgba},
      {"SketchBitmap2", rgb},
      {"SketchBitmap3", truncated}};

  const auto images =
      DrawingGeometryReader::ReadSketchBitmaps(definition, streams);

  ASSERT_EQ(images.size(), 2u);
  EXPECT_DOUBLE_EQ(images[0].bottom_left.x, 0.38);
  EXPECT_DOUBLE_EQ(images[0].bottom_left.y, 0.03);
  EXPECT_DOUBLE_EQ(images[0].width, 0.0002);
  EXPECT_DOUBLE_EQ(images[0].height, 0.0002);
  EXPECT_EQ(images[0].pixel_width, 2u);
  EXPECT_EQ(images[0].pixel_height, 1u);
  EXPECT_EQ(images[0].rgba, (std::vector<uint8_t>{255, 0, 0, 9, 0, 255, 0, 8}));
  EXPECT_EQ(images[0].source_table, "Contents/SketchBitmap12");
  EXPECT_DOUBLE_EQ(images[1].bottom_left.x, 0.10);
  EXPECT_EQ(images[1].rgba, (std::vector<uint8_t>{1, 2, 3, 255, 4, 5, 6, 255}));

  EXPECT_TRUE(DrawingGeometryReader::ReadSketchBitmaps({}, streams).empty());
  EXPECT_TRUE(DrawingGeometryReader::ReadSketchBitmaps(definition, {}).empty());
}

TEST(DrawingViewGeometryTest, ReadsRotatedDisplayListTextBySelectedView) {
  std::vector<uint8_t> display_lists;
  AppendUtf16(display_lists, "part@Drawing View1");
  AppendDisplayTextStyle(display_lists, 0.00146666666666667);
  AppendDisplayText(display_lists, "22deg", {0.10, 0.20, -0.1},
                    0.2617993877991494);
  AppendDisplayText(display_lists, "1301", {0.12, 0.22, -0.1},
                    6.283185307179586);
  AppendUtf16(display_lists, "part@Drawing View2");
  AppendDisplayText(display_lists, "hidden", {0.20, 0.20, 0.0}, 0.0);
  const std::vector<std::string> all = {"Drawing View1", "Drawing View2"};
  const std::vector<std::string> selected = {"Drawing View1"};

  auto result = DrawingGeometryReader::ReadDisplayListText(
      display_lists, all, selected, 0.420, 0.297);

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 2u);
  EXPECT_EQ(result.value().front().text, "22deg");
  EXPECT_DOUBLE_EQ(result.value().front().origin.x, 0.10);
  EXPECT_NEAR(result.value().front().rotation_radians, 0.2617993877991494,
              1e-12);
  EXPECT_NEAR(result.value().front().height, 0.00146666666666667, 1e-15);
  EXPECT_EQ(result.value().front().anchor, TextAnchor::kStart);
  EXPECT_EQ(result.value().front().source_table,
            "Contents/DisplayLists/text/196/Drawing View1");
  EXPECT_DOUBLE_EQ(result.value().back().rotation_radians, 0.0);
}

TEST(DrawingViewGeometryTest, PrefersDefinitionObjectOwnershipOverViewHint) {
  std::vector<uint8_t> display_lists;
  AppendUtf16(display_lists, "part@Drawing View1");
  AppendDisplayObjectReference(display_lists, 101u);
  AppendDisplayLine(display_lists, {0.01, 0.02, 0.0}, {0.11, 0.02, 0.0});
  AppendDisplayObjectReference(display_lists, 202u);
  AppendDisplayLine(display_lists, {0.20, 0.03, 0.0}, {0.30, 0.03, 0.0});
  const std::vector<std::string> views = {"Drawing View1"};
  const std::vector<uint32_t> selected_ids = {202u};

  auto result = DrawingGeometryReader::ReadDisplayListLines(
      display_lists, views, views, 0.420, 0.297, selected_ids);

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_DOUBLE_EQ(result.value().front().start.x, 0.20);
  EXPECT_EQ(result.value().front().source_table,
            "Contents/DisplayLists/line/objID=202");
}

TEST(DrawingViewGeometryTest, OwnsCuttingPlaneByResultingSectionView) {
  std::vector<uint8_t> display_lists;
  AppendDisplayObjectReference(display_lists, 100u);
  AppendUtf16(display_lists, "Display State-1");
  AppendDisplayStrokeStyle(display_lists, "CHAIN_THICK", 0u);
  AppendDisplayLine(display_lists, {0.01, 0.10, 0.0}, {0.30, 0.10, 0.0});
  AppendDisplayText(display_lists, "D", {0.01, 0.11, 0.0}, 0.0);
  AppendDisplayText(display_lists, "D", {0.30, 0.11, 0.0}, 0.0);
  AppendUtf16(display_lists, "Display State-2");
  AppendDisplayObjectReference(display_lists, 200u);
  AppendDisplayText(display_lists, "D-D", {0.15, 0.20, 0.0}, 0.0);
  const std::array<uint32_t, 1> parent_sheet_ids = {100u};
  const std::array<uint32_t, 1> section_sheet_ids = {200u};

  auto parent = DrawingGeometryReader::ReadDisplayListLines(
      display_lists, {}, {}, 0.420, 0.297, parent_sheet_ids);
  auto section = DrawingGeometryReader::ReadDisplayListLines(
      display_lists, {}, {}, 0.420, 0.297, section_sheet_ids);

  ASSERT_TRUE(parent.ok()) << parent.error();
  ASSERT_TRUE(section.ok()) << section.error();
  EXPECT_TRUE(parent.value().empty());
  ASSERT_EQ(section.value().size(), 1u);
  EXPECT_EQ(section.value().front().style.pattern, LinePattern::kChainThick);
  EXPECT_EQ(section.value().front().source_table,
            "Contents/DisplayLists/line/section-callout=200");
}

TEST(DrawingViewGeometryTest, ReadsDefinitionDisplayObjectIdsBySheet) {
  std::vector<uint8_t> definition;
  AppendUtf16(definition, "List3");
  AppendDefinitionObjectId(definition, 101u);
  AppendUtf16(definition, "List4");
  AppendDefinitionObjectId(definition, 202u);
  const std::vector<std::string> sheets = {"List3", "List4"};

  auto result =
      DrawingGeometryReader::ReadDisplayObjectIds(definition, sheets, "List4");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_EQ(result.value().front(), 202u);
}

TEST(DrawingViewGeometryTest, ReadsSolidWorks19000NameWithoutObjectPrefix) {
  constexpr std::size_t placement_offset = 400u;
  constexpr std::size_t matrix_offset = placement_offset - 317u;
  std::vector<uint8_t> data(placement_offset + 88u, 0);
  const std::string_view name = "Drawing View1";
  const std::array<uint8_t, 3> name_marker = {0xFF, 0xFE, 0xFF};
  std::copy(name_marker.begin(), name_marker.end(), data.begin());
  data[name_marker.size()] = static_cast<uint8_t>(name.size());
  for (std::size_t index = 0; index < name.size(); ++index) {
    data[name_marker.size() + 1u + index * 2u] =
        static_cast<uint8_t>(name[index]);
  }
  const std::array<double, 9> matrix = {1.0,  0.0, 0.0, 0.0, 0.0,
                                        -1.0, 0.0, 1.0, 0.0};
  for (std::size_t index = 0; index < matrix.size(); ++index) {
    SetF64(data, matrix_offset + index * 8u, matrix[index]);
  }
  SetF64(data, matrix_offset + 96u, 0.1);
  const std::array<double, 11> placement = {
      0.05, 0.03, 0.36, 0.25, 0.056, 0.036, 0.354, 0.244, 0.205, 0.14, 0.0};
  for (std::size_t index = 0; index < placement.size(); ++index) {
    SetF64(data, placement_offset + index * 8u, placement[index]);
  }
  const std::vector<std::string> names = {std::string(name)};

  auto result = DrawingGeometryReader::ReadViewPlacements(data, names);

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_EQ(result.value().front().name, name);
  EXPECT_DOUBLE_EQ(result.value().front().scale, 0.1);
}

TEST(DrawingViewGeometryTest,
     MergesShortCoincidentTangentEdgesInObliqueView) {
  const std::string keywords = "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
                               "<View Name=\"View1\"/></Sheet></Keywords>";
  const auto bytes = [](const std::string &value) {
    return std::span<const uint8_t>(
        reinterpret_cast<const uint8_t *>(value.data()), value.size());
  };

  constexpr std::size_t placement_offset = 400u;
  constexpr std::size_t matrix_offset = placement_offset - 317u;
  std::vector<uint8_t> definition(placement_offset + 120u, 0u);
  const std::array<uint8_t, 5> name_marker = {0x09, 0x89, 0xFF, 0xFE, 0xFF};
  std::copy(name_marker.begin(), name_marker.end(), definition.begin());
  definition[name_marker.size()] = 5u;
  for (std::size_t index = 0; index < 5u; ++index) {
    definition[name_marker.size() + 1u + index * 2u] =
        static_cast<uint8_t>("View1"[index]);
  }
  constexpr double diagonal = 0.7071067811865476;
  const std::array<double, 9> matrix = {
      diagonal, 0.0, diagonal, -diagonal, 0.0, diagonal, 0.0, 1.0, 0.0};
  for (std::size_t index = 0; index < matrix.size(); ++index) {
    SetF64(definition, matrix_offset + index * 8u, matrix[index]);
  }
  SetF64(definition, matrix_offset + 72u, 0.10);
  SetF64(definition, matrix_offset + 80u, 0.10);
  SetF64(definition, matrix_offset + 88u, 0.0);
  SetF64(definition, matrix_offset + 96u, 0.1);
  const std::array<double, 11> placement = {
      0.04, 0.04, 0.20, 0.20, 0.05, 0.05,
      0.19, 0.19, 0.12, 0.12, 0.0};
  for (std::size_t index = 0; index < placement.size(); ++index) {
    SetF64(definition, placement_offset + index * 8u, placement[index]);
  }
  constexpr std::string_view line_font_manager = "uiLineFontMgr_c";
  definition.insert(definition.end(), line_font_manager.begin(),
                    line_font_manager.end());
  AppendUtf16(definition, "TanVisible");
  definition.resize(definition.size() + 6u, 0u);
  AppendUtf16(definition, "PHANTOM");
  definition.insert(definition.end(), {0u, 0u});

  const std::string_view bucket_class = "uiViewBucket_c";
  std::vector<uint8_t> vb_lists = {
      0x01, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x01, 0x00,
      static_cast<uint8_t>(bucket_class.size()), 0x00};
  vb_lists.insert(vb_lists.end(), bucket_class.begin(), bucket_class.end());
  AppendF64(vb_lists, diagonal);
  AppendF64(vb_lists, diagonal);
  AppendF64(vb_lists, 0.0);
  AppendF64(vb_lists, 1.0);
  AppendF64(vb_lists, 10.0);
  vb_lists.insert(vb_lists.end(), {0u, 0u});
  const auto append_edge = [&](Vec3 start, Vec3 end) {
    vb_lists.insert(vb_lists.end(),
                    {0x23, 0x03, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00});
    for (const Vec3 point : {start, end}) {
      AppendF64(vb_lists, point.x);
      AppendF64(vb_lists, point.y);
      AppendF64(vb_lists, point.z);
    }
  };
  append_edge({0.0, 0.0, 0.0}, {0.0, 0.0, 0.003});
  append_edge({0.01, 0.01, 0.003}, {0.01, 0.01, 0.0});
  AppendUtf16(vb_lists, "part@View1");

  auto result = DrawingGeometryReader::ReadCachedSheet(
      bytes(keywords), definition, vb_lists, {}, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 1u);
  const auto *line = std::get_if<Line2D>(&result.value().entities.front());
  ASSERT_NE(line, nullptr);
  EXPECT_EQ(line->style.pattern, LinePattern::kPhantom);
  EXPECT_EQ(line->style.source_line_weight, 0);
  EXPECT_NEAR(std::hypot(line->end.x - line->start.x,
                         line->end.y - line->start.y),
              0.0003, 1e-12);
}

TEST(DrawingViewGeometryTest, ReadsSolidWorks19000LinearDimension) {
  std::vector<uint8_t> data(32u, 0);
  AppendUtf16(data, "List1");
  data.insert(data.end(), {0xFF, 0xFE, 0xFF, 0x00});
  AppendF64(data, 0.03);
  AppendF64(data, 0.12);
  AppendF64(data, -0.08295);
  AppendU64(data, 18u);
  data.resize(data.size() + 48u, 0);
  const std::size_t rd_offset = data.size();
  AppendUtf16(data, "RD1");
  data.resize(data.size() + 32u, 0);
  for (double value : {0.0, -0.4, 0.8, 0.0, 0.1, -0.5}) {
    AppendF64(data, value);
  }
  data.resize(data.size() + 24u, 0);
  AppendF64(data, 1.3);
  AppendF64(data, 0.0);
  AppendF64(data, 1.3);
  AppendF64(data, 0.0);
  AppendF64(data, 0.0);
  data.resize(data.size() + 16u, 0);
  AppendUtf16(data, "1300");
  const std::vector<std::string> sheets = {"List1", "List2"};

  auto result =
      DrawingGeometryReader::ReadLegacyDimensions(data, sheets, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  const Dimension &dimension = result.value().front();
  EXPECT_EQ(dimension.text, "1300");
  EXPECT_DOUBLE_EQ(dimension.text_origin.x, 0.03);
  EXPECT_DOUBLE_EQ(dimension.text_origin.y, 0.12);
  EXPECT_DOUBLE_EQ(dimension.measured_value_m, 1.3);
  EXPECT_EQ(dimension.orientation, DimensionOrientation::kVertical);
  EXPECT_EQ(dimension.source_offset, rd_offset);
}

TEST(DrawingViewGeometryTest, ReadsSolidWorks19000BomBalloonAndLeader) {
  std::vector<uint8_t> data;
  AppendUtf16(data, "List1");
  data.resize(96u, 0);
  AppendF64(data, 0.281063416);
  AppendF64(data, 0.191343772);
  AppendF64(data, 0.044809957);
  data.resize(data.size() + 128u, 0);
  const std::size_t label_offset = data.size();
  AppendUtf16(data, "2");
  AppendF64(data, 0.263291903);
  AppendF64(data, 0.188279718);
  AppendF64(data, 0.044809957);
  data.resize(data.size() + 58u, 0);
  AppendF64(data, 0.00573480845333);
  AppendF64(data, 0.00473169014301);
  data.resize(data.size() + 8u, 0);
  AppendF64(data, 0.281063416);
  AppendF64(data, 0.191343772);
  AppendF64(data, 0.044809957);
  const std::vector<std::string> sheets = {"List1"};

  auto result =
      DrawingGeometryReader::ReadLegacyBomBalloons(data, sheets, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  const BomBalloon &balloon = result.value().front();
  EXPECT_EQ(balloon.text, "2");
  EXPECT_DOUBLE_EQ(balloon.text_origin.x, 0.263291903);
  EXPECT_DOUBLE_EQ(balloon.text_origin.y, 0.188279718);
  EXPECT_DOUBLE_EQ(balloon.leader_anchor.x, 0.281063416);
  EXPECT_DOUBLE_EQ(balloon.leader_anchor.y, 0.191343772);
  EXPECT_EQ(balloon.source_offset, label_offset);
  EXPECT_DOUBLE_EQ(balloon.text_height_m, 0.00573480845333);
}

TEST(DrawingViewGeometryTest, UsesSerializedBomBalloonSheetOwnership) {
  std::vector<uint8_t> data;
  AppendUtf16(data, "List1");
  data.resize(96u, 0);
  AppendF64(data, 0.28);
  AppendF64(data, 0.19);
  AppendF64(data, 0.04);
  data.resize(data.size() + 32u, 0);
  AppendUtf16(data, "1");
  AppendF64(data, 0.30);
  AppendF64(data, 0.20);
  AppendF64(data, 0.04);
  data.resize(data.size() + 58u, 0u);
  AppendF64(data, 0.003);
  AppendF64(data, 0.004);
  AppendF64(data, 0.28);
  AppendF64(data, 0.19);
  AppendF64(data, 0.04);
  AppendUtf16(data, "List2");
  data.resize(data.size() + 32u, 0);
  const std::vector<std::string> sheets = {"List1", "List2"};

  auto result =
      DrawingGeometryReader::ReadLegacyBomBalloons(data, sheets, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_EQ(result.value().front().text, "1");
}

TEST(DrawingViewGeometryTest, RejectsIndirectMagnetLineBalloonLabels) {
  std::vector<uint8_t> data;
  AppendUtf16(data, "List1");
  data.insert(data.end(),
              {'m', 'o', 'D', 'i', 's', 'p', 'l', 'a', 'y', 'M', 'a',
               'g', 'n', 'e', 't', 'L', 'i', 'n', 'e', '_', 'c'});
  const std::vector<std::string> sheets = {"List1"};

  auto result =
      DrawingGeometryReader::ReadLegacyBomBalloons(data, sheets, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().empty());
}

TEST(DrawingViewGeometryTest, ComposesTableOnEmptyDrawingSheet) {
  const std::string keywords =
      "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\"/>"
      "<Sheet Name=\"Sheet Format1\" Type=\"Sheet Format\"/></Keywords>";
  std::vector<uint8_t> definition(32u, 0);
  SetF64(definition, 0u, 0.420);
  SetF64(definition, 8u, 0.297);
  const std::vector<uint8_t> vb_lists(8u, 0);
  const std::string tables =
      "<Tables><Table Display_Name=\"Revision table\" SheetName=\"List1\">"
      "<GridLines><Line><StartPt X=\"0.3\" Y=\"0.02\"/>"
      "<EndPt X=\"0.4\" Y=\"0.02\"/></Line></GridLines>"
      "</Table></Tables>";
  const auto bytes = [](const std::string &value) {
    return std::span<const uint8_t>(
        reinterpret_cast<const uint8_t *>(value.data()), value.size());
  };

  auto result = DrawingGeometryReader::ReadCachedSheet(
      bytes(keywords), definition, vb_lists, bytes(tables), "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().name, "List1");
  EXPECT_DOUBLE_EQ(result.value().width_m, 0.420);
  EXPECT_DOUBLE_EQ(result.value().height_m, 0.297);
  ASSERT_EQ(result.value().entities.size(), 1u);
  EXPECT_NE(std::get_if<Line2D>(&result.value().entities.front()), nullptr);
}

TEST(DrawingViewGeometryTest, MovesTextFromCellBottomToBaseline) {
  const std::string keywords =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition(32u, 0u);
  SetF64(definition, 0u, 0.420);
  SetF64(definition, 8u, 0.297);
  AppendUtf16(definition, "A");
  AppendDefinitionObjectId(definition, 42u);
  definition.resize(definition.size() + 32u);
  // An em is 4 mm at this height. The descent is 0.2234 em.
  constexpr double kDescent = 0.004 * 0.2234;
  for (const double rotation : {0.0, 0.4, 1.5707963267948966}) {
    std::vector<uint8_t> display;
    AppendDisplayObjectReference(display, 42u);
    AppendDisplayTextStyle(display, 0.003);
    AppendDisplayText(display, "27", {0.15, 0.10, 0.0}, rotation);
    const auto result = DrawingGeometryReader::ReadCachedSheet(
        {reinterpret_cast<const uint8_t *>(keywords.data()), keywords.size()},
        definition, {}, {}, "A", display);
    ASSERT_TRUE(result.ok()) << result.error();
    ASSERT_EQ(result.value().entities.size(), 1u);
    const auto *text =
        std::get_if<TextAnnotation>(&result.value().entities.front());
    ASSERT_NE(text, nullptr);
    EXPECT_NEAR(text->origin.x, 0.15 - kDescent * std::sin(rotation), 1e-12);
    EXPECT_NEAR(text->origin.y, 0.10 + kDescent * std::cos(rotation), 1e-12);
    EXPECT_EQ(text->anchor, TextAnchor::kStart);
  }
}

// The opcode depends on the release that wrote the drawing.
class DisplayTriangleTest : public testing::TestWithParam<uint32_t> {};
INSTANTIATE_TEST_SUITE_P(DrawingViewGeometryTest, DisplayTriangleTest,
                         testing::Values(92u, 104u, 120u));

TEST_P(DisplayTriangleTest, ReadsArrowheads) {
  const auto append = [&](std::vector<uint8_t> &data, uint32_t count,
                          double x) {
    for (const uint32_t value : {GetParam(), 6u, 1u, count})
      AppendU32(data, value);
    for (const Vec3 point : {Vec3{x, 0.10, 0.02}, Vec3{x + 0.002, 0.101, 0.02},
                             Vec3{x + 0.002, 0.099, 0.02}}) {
      AppendF64(data, point.x);
      AppendF64(data, point.y);
      AppendF64(data, point.z);
    }
  };
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  AppendDisplayStrokeStyle(display, "CONTINUOUS", 2u);
  append(display, 3u, 0.05);
  append(display, 3u, 0.05);  // A repetition
  append(display, 4u, 0.07);  // Not a triangle
  append(display, 3u, 0.50);  // Outside of the sheet
  AppendDisplayObjectReference(display, 43u);
  append(display, 3u, 0.09);  // Of another sheet
  const std::array<uint32_t, 1> ids{42u};
  const auto result = DrawingGeometryReader::ReadDisplayListTriangles(
      display, {}, {}, 0.420, 0.297, ids);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_DOUBLE_EQ(result.value()[0].points[0].x, 0.05);
  EXPECT_DOUBLE_EQ(result.value()[0].points[1].y, 0.101);
  EXPECT_EQ(result.value()[0].rgb, 0xC0C0C0u);
}

TEST(DrawingViewGeometryTest, ReadsCircleOfDiameterSign) {
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  const std::size_t start = display.size();
  AppendDisplayArc(display, {0.11, 0.1, 0.0}, {0.11, 0.1, 0.0},
                   {0.10, 0.1, 0.0});
  display[start + 4u] = 101u;
  const std::array<uint32_t, 1> ids{42u};
  const auto result = DrawingGeometryReader::ReadDisplayListArcs(
      display, {}, {}, 0.420, 0.297, ids);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().size(), 1u);
}

void AppendDisplaySymbol(std::vector<uint8_t> &data, std::string_view library,
                         std::string_view name, Vec3 origin, double rotation,
                         double size) {
  AppendU32(data, 146u);
  AppendU32(data, 19u);
  AppendF64(data, origin.x);
  AppendF64(data, origin.y);
  AppendF64(data, origin.z);
  AppendU32(data, 0u);
  AppendF64(data, rotation);
  AppendF64(data, size);
  AppendUtf16(data, library);
  AppendUtf16(data, name);
}

TEST(DrawingViewGeometryTest, DrawsNamedSymbols) {
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  const double quarter = 1.5707963267948966;
  AppendDisplaySymbol(display, "MOD", "DIAM", {0.1, 0.2, 0.0}, quarter, 0.01);
  AppendDisplaySymbol(display, "MOD", "PM", {0.2, 0.2, 0.0}, 0.0, 0.01);
  AppendDisplaySymbol(display, "WELD", "FILL", {0.3, 0.2, 0.0}, 0.0, 0.01);
  AppendDisplaySymbol(display, "WELD", "FILL", {0.3, 0.1, 0.0}, 0.0, 0.01);
  // Stores its own geometry, which the reader of the lines returns.
  AppendDisplaySymbol(display, "MOD", "PM", {0.2, 0.1, 0.0}, 0.0, 0.01);
  AppendU32(display, 1u);
  AppendDisplayLine(display, {0.2, 0.1, 0.0}, {0.21, 0.1, 0.0});
  const std::array<uint32_t, 1> ids{42u};
  const auto result = DrawingGeometryReader::ReadDisplayListSymbols(
      display, {}, {}, 0.420, 0.297, ids);
  ASSERT_TRUE(result.ok()) << result.error();
  const DisplaySymbols &symbols = result.value();
  ASSERT_EQ(symbols.arcs.size(), 1u);
  EXPECT_NEAR(symbols.arcs[0].center.x, 0.095, 1e-12);
  EXPECT_NEAR(symbols.arcs[0].center.y, 0.205, 1e-12);
  EXPECT_NEAR(symbols.arcs[0].start.y, 0.2078, 1e-12);
  ASSERT_EQ(symbols.lines.size(), 4u);
  EXPECT_NEAR(symbols.lines[0].start.x, 0.099, 1e-12);
  EXPECT_NEAR(symbols.lines[0].start.y, 0.2034, 1e-12);
  EXPECT_NEAR(symbols.lines[1].start.x, 0.2018, 1e-12);
  EXPECT_EQ(symbols.unknown, std::vector<std::string>{"WELD-FILL"});
}

TEST(DrawingViewGeometryTest, DrawsDegreeAndSymmetrySigns) {
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  AppendDisplaySymbol(display, "MOD", "DEG", {0.1, 0.2, 0.0}, 0.0, 0.01);
  AppendDisplaySymbol(display, "IGTOL", "SYMMETRY", {0.2, 0.2, 0.0}, 0.0, 0.01);
  const std::array<uint32_t, 1> ids{42u};
  const auto result = DrawingGeometryReader::ReadDisplayListSymbols(
      display, {}, {}, 0.420, 0.297, ids);
  ASSERT_TRUE(result.ok()) << result.error();
  const DisplaySymbols &symbols = result.value();
  EXPECT_TRUE(symbols.unknown.empty());
  // A small circle at the top of the line.
  ASSERT_EQ(symbols.arcs.size(), 1u);
  EXPECT_NEAR(symbols.arcs[0].center.x, 0.1026, 1e-12);
  EXPECT_NEAR(symbols.arcs[0].center.y, 0.2074, 1e-12);
  EXPECT_NEAR(symbols.arcs[0].start.x, 0.1034, 1e-12);
  // The line in the middle is longer than the other two.
  ASSERT_EQ(symbols.lines.size(), 3u);
  EXPECT_NEAR(symbols.lines[0].end.x - symbols.lines[0].start.x, 0.0064, 1e-12);
  EXPECT_NEAR(symbols.lines[1].end.x - symbols.lines[1].start.x, 0.0112, 1e-12);
  EXPECT_NEAR(symbols.lines[1].start.y, 0.205, 1e-12);
}

TEST(DrawingViewGeometryTest, ReadsNumberedStyleOfHiddenThreads) {
  const auto append_numbered = [](std::vector<uint8_t> &data, uint32_t number,
                                  uint32_t kind) {
    const std::size_t begin = data.size();
    AppendU32(data, 60u);
    AppendU32(data, 9u);
    data.resize(begin + 60u, 0u);
    data[begin + 20u] = static_cast<uint8_t>(number);
    data[begin + 30u] = static_cast<uint8_t>(kind);
  };
  std::vector<uint8_t> display;
  AppendUtf16(display, "part@V");
  AppendDisplayStrokeStyle(display, "CONTINUOUS", 1u);
  append_numbered(display, 3u, 32u);
  AppendDisplayLine(display, {0.01, 0.02, 0.0}, {0.02, 0.02, 0.0});
  append_numbered(display, 1u, 99u);
  AppendDisplayLine(display, {0.01, 0.03, 0.0}, {0.02, 0.03, 0.0});
  const std::vector<std::string> names = {"V"};
  const auto result = DrawingGeometryReader::ReadDisplayListLines(
      display, names, names, 0.420, 0.297);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 2u);
  EXPECT_EQ(result.value()[0].style.pattern, LinePattern::kHidden);
  EXPECT_EQ(result.value()[0].style.source_line_weight, 1);
  EXPECT_EQ(result.value()[1].style.pattern, LinePattern::kSolid);
}

TEST(DrawingViewGeometryTest, NumberedStyleEndsPatternOrSetsColour) {
  const auto append_numbered = [](std::vector<uint8_t> &data, uint32_t first,
                                  uint32_t second, uint32_t rgb,
                                  uint32_t number) {
    const std::size_t begin = data.size();
    for (const uint32_t value : {60u, 9u, first, second, rgb, number})
      AppendU32(data, value);
    data.resize(begin + 60u, 0u);
  };
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  const auto append_line = [&](double y) {
    AppendDisplayLine(display, {0.1, y, 0.0}, {0.2, y, 0.0});
  };
  AppendDisplayStrokeStyle(display, "CENTER", 1u);
  append_numbered(display, 1u, 1u, 0u, 0u);
  append_line(0.01);
  AppendDisplayStrokeStyle(display, "CENTER", 1u);
  append_numbered(display, 1u, 1u, 0u, 5u);
  append_line(0.02);
  append_numbered(display, 0xFFFFFFFEu, 11u, 0x000000FFu, 1u);
  append_line(0.03);
  append_numbered(display, 0xFFFFFFFEu, 11u, 0u, 1u);
  append_line(0.04);
  append_numbered(display, 0xFFFFFFFEu, 10u, 0x000000FFu, 1u);
  append_line(0.05);
  const std::array<uint32_t, 1> ids{42u};
  const auto result = DrawingGeometryReader::ReadDisplayListLines(
      display, {}, {}, 0.420, 0.297, ids);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 5u);
  EXPECT_EQ(result.value()[0].style.pattern, LinePattern::kSolid);
  EXPECT_EQ(result.value()[1].style.pattern, LinePattern::kCenter);
  EXPECT_EQ(result.value()[1].style.rgb, 0xC0C0C0u);
  EXPECT_EQ(result.value()[2].style.rgb, 0xFF0000u);
  EXPECT_EQ(result.value()[2].style.pattern, LinePattern::kCenter);
  EXPECT_EQ(result.value()[3].style.rgb, 0xC0C0C0u);
  EXPECT_EQ(result.value()[4].style.rgb, 0xC0C0C0u);
}

TEST(DrawingViewGeometryTest, AppliesLineStyleUntilNextOne) {
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  AppendDisplayStrokeStyle(display, "CENTER", 1u);
  AppendDisplayLine(display, {0.1, 0.1, 0.0}, {0.2, 0.1, 0.0});
  AppendDisplayLine(display, {0.1, 0.2, 0.0}, {0.2, 0.2, 0.0});
  const std::array<uint32_t, 1> ids{42u};
  const auto result = DrawingGeometryReader::ReadDisplayListLines(
      display, {}, {}, 0.420, 0.297, ids);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 2u);
  for (const Line2D &line : result.value()) {
    EXPECT_EQ(line.style.pattern, LinePattern::kCenter);
    EXPECT_EQ(line.style.source_line_weight, 1);
    EXPECT_EQ(line.style.rgb, 0xC0C0C0u);
  }
}

void AppendLayerStates(std::vector<uint8_t> &data,
                       std::span<const uint32_t> states) {
  constexpr std::string_view kClass = "moLayerMask_c";
  data.insert(data.end(), kClass.begin(), kClass.end());
  AppendU32(data, static_cast<uint32_t>(states.size()));
  AppendU32(data, 0u);
  for (const uint32_t state : states)
    AppendU32(data, state);
  AppendU32(data, 0xFFFFFFFFu);
}

TEST(DrawingViewGeometryTest, ReadsHiddenLayers) {
  const std::array<uint32_t, 5> states{3u, 0u, 2u, 3u, 0u};
  std::vector<uint8_t> definition;
  AppendLayerStates(definition, states);
  EXPECT_EQ(DrawingGeometryReader::ReadHiddenLayers(definition),
            (std::vector<uint32_t>{1u, 4u}));

  // Without the end or with an unknown state nothing is hidden.
  std::vector<uint8_t> damaged = definition;
  damaged.pop_back();
  EXPECT_TRUE(DrawingGeometryReader::ReadHiddenLayers(damaged).empty());
  damaged = definition;
  damaged[damaged.size() - 8u] = 7u;
  EXPECT_TRUE(DrawingGeometryReader::ReadHiddenLayers(damaged).empty());
  EXPECT_TRUE(DrawingGeometryReader::ReadHiddenLayers({}).empty());
}

TEST(DrawingViewGeometryTest, ReadsFilledArcs) {
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  AppendDisplayArc(display, {.2, .1, 0}, {.1, .2, 0}, {.1, .1, 0});
  AppendU32(display, 1u);
  AppendDisplayArc(display, {.1, .2, 0}, {0, .1, 0}, {.1, .1, 0});
  AppendU32(display, 0u);
  // At the end of the data the flag is missing.
  AppendDisplayArc(display, {0, .1, 0}, {.1, 0, 0}, {.1, .1, 0});
  const std::array<uint32_t, 1> ids{42u};

  const auto arcs = DrawingGeometryReader::ReadDisplayListArcs(display, {}, {},
                                                               .42, .297, ids);

  ASSERT_TRUE(arcs.ok()) << arcs.error();
  ASSERT_EQ(arcs.value().size(), 3u);
  EXPECT_TRUE(arcs.value()[0].filled);
  EXPECT_FALSE(arcs.value()[1].filled);
  EXPECT_FALSE(arcs.value()[2].filled);
}

TEST(DrawingViewGeometryTest, LeavesOutCommandsOnHiddenLayers) {
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  for (const uint32_t layer : {1u, 2u, 0xFFFFFFFFu}) {
    // The hidden commands are the first ones and equal the visible ones.
    AppendDisplayStrokeStyle(display, "CONTINUOUS", 0u, layer);
    AppendDisplayLine(display, {0.1, 0.1, 0.0}, {0.2, 0.1, 0.0});
    AppendDisplayArc(display, {.2, .1, 0}, {.2, .1, 0}, {.1, .1, 0});
    AppendDisplayText(display, layer == 1u ? "OLD" : "NEW", {.1, .2, 0}, 0);
  }
  const std::array<uint32_t, 1> ids{42u};
  const auto count = [&](std::span<const uint32_t> hidden) {
    const auto lines = DrawingGeometryReader::ReadDisplayListLines(
        display, {}, {}, .42, .297, ids, {}, {}, hidden);
    const auto arcs = DrawingGeometryReader::ReadDisplayListArcs(
        display, {}, {}, .42, .297, ids, {}, {}, hidden);
    const auto text = DrawingGeometryReader::ReadDisplayListText(
        display, {}, {}, .42, .297, ids, {}, {}, hidden);
    EXPECT_TRUE(lines.ok() && arcs.ok() && text.ok());
    return std::array{lines.value().size(), arcs.value().size(),
                      text.value().size()};
  };
  using Counts = std::array<std::size_t, 3>;
  EXPECT_EQ(count({}), (Counts{1u, 1u, 2u}));
  EXPECT_EQ(count(std::array{1u}), (Counts{1u, 1u, 1u}));
  EXPECT_EQ(count(std::array{1u, 2u}), (Counts{1u, 1u, 1u}));
  EXPECT_EQ(count(std::array{1u, 2u, 0xFFFFFFFFu}), (Counts{0u, 0u, 0u}));
}

TEST(DrawingViewGeometryTest, WritesTextStyleAndOuterBlanks) {
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  AppendDisplayStrokeStyle(display, "CONTINUOUS", 0u);
  const std::size_t style = display.size();
  AppendDisplayTextStyle(display, 0.003);
  display[style + 36u] = 3u;
  AppendDisplayText(display, "47 ", {0.1, 0.2, 0.0}, 0.0);
  const std::array<uint32_t, 1> ids{42u};
  auto result = DrawingGeometryReader::ReadDisplayListText(display, {}, {},
                                                           0.420, 0.297, ids);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  const TextAnnotation &text = result.value().front();
  EXPECT_TRUE(text.italic);
  EXPECT_TRUE(text.underline);
  EXPECT_FALSE(text.bold);
  EXPECT_EQ(text.rgb, 0xC0C0C0u);
  DrawingSheetGeometry sheet;
  sheet.entities.emplace_back(text);
  const auto svg = SvgWriter::WriteSheet(sheet);
  ASSERT_TRUE(svg.ok()) << svg.error();
  for (const char *part :
       {"font-style=\"italic\"", "text-decoration=\"underline\"",
        "xml:space=\"preserve\"", "fill=\"#c0c0c0\"", ">47 </text>"})
    EXPECT_NE(svg.value().find(part), std::string::npos) << part;
}

TEST(DrawingViewGeometryTest, ComposesSectionAssemblyBucketOnOwningSheet) {
  const std::string keywords =
      "<Keywords><Sheet Name=\"List3\" Type=\"Sheet\">"
      "<View Name=\"Section View D-D\"/></Sheet>"
      "<Sheet Name=\"List4\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition;
  AppendDrawingSheetClass(definition);
  AppendDrawingSheetObject(definition, "List3");
  AppendUtf16(definition, "model-SectionAssembly-3");
  // Nested model names in the sheet object are not drawing-view owners when
  // no uiViewBucket_c carries that exact name. This later string must not
  // steal the SectionAssembly-3 placement.
  AppendUtf16(definition, "nested-SectionAssembly-8");
  definition.resize(405u, 0u);
  const std::array<double, 9> identity = {1.0, 0.0, 0.0, 0.0, 1.0,
                                          0.0, 0.0, 0.0, 1.0};
  for (std::size_t index = 0; index < identity.size(); ++index) {
    SetF64(definition, 88u + index * 8u, identity[index]);
  }
  SetF64(definition, 160u, 0.10);
  SetF64(definition, 168u, 0.15);
  SetF64(definition, 176u, 0.0);
  SetF64(definition, 184u, 0.1);
  for (const double value :
       {0.04, 0.08, 0.16, 0.22, 0.05, 0.09, 0.15, 0.21, 0.10, 0.15, 0.0}) {
    AppendF64(definition, value);
  }
  AppendDrawingSheetObject(definition, "List4");
  // This unrelated string must not establish sheet ownership.
  AppendUtf16(definition, "List3");
  // A late reference to the section name also must not pull List3's earlier
  // placement into the final sheet object.
  AppendUtf16(definition, "model-SectionAssembly-3");
  const std::string_view bucket_class = "uiViewBucket_c";
  std::vector<uint8_t> vb_lists = {
      0x01, 0x00, 0x00,
      0x00, 0xFF, 0xFF,
      0x01, 0x00, static_cast<uint8_t>(bucket_class.size()),
      0x00};
  vb_lists.insert(vb_lists.end(), bucket_class.begin(), bucket_class.end());
  for (const double value : {0.0, 0.0, 1.0, 1.0, 1.0})
    AppendF64(vb_lists, value);
  vb_lists.insert(vb_lists.end(),
                  {0u, 0u, 0x21, 0x03, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00});
  for (const double value : {0.0, 0.0, 0.0, 0.4, 0.0, 0.0})
    AppendF64(vb_lists, value);
  vb_lists.insert(vb_lists.end(),
                  {0x31, 0x03, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00});
  for (const double value : {0.0, 0.2, 0.0, 0.4, 0.2, 0.0})
    AppendF64(vb_lists, value);
  AppendUtf16(vb_lists, "part@model-SectionAssembly-3");
  const auto bytes = [](const std::string &value) {
    return std::span<const uint8_t>(
        reinterpret_cast<const uint8_t *>(value.data()), value.size());
  };
  auto result = DrawingGeometryReader::ReadCachedSheet(
      bytes(keywords), definition, vb_lists, {}, "List3");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *line = std::get_if<Line2D>(&result.value().entities.front());
  ASSERT_NE(line, nullptr);
  EXPECT_NEAR(line->start.x, 0.10, 1e-12);
  EXPECT_NEAR(line->end.x, 0.14, 1e-12);
  EXPECT_NEAR(line->start.y, 0.15, 1e-12);
  const auto *hidden = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(hidden, nullptr);
  EXPECT_EQ(hidden->style.pattern, LinePattern::kHidden);
  EXPECT_TRUE(result.value().views_without_edges.empty());
  ASSERT_EQ(result.value().views.size(), 1u);
  const DrawingSheetView &view = result.value().views.front();
  EXPECT_EQ(view.name, "model-SectionAssembly-3");
  EXPECT_EQ(view.document_file, "");
  EXPECT_EQ(view.model_to_view, identity);
  EXPECT_EQ(view.scale, 0.1);
  EXPECT_EQ(view.translation.x, 0.10);
  EXPECT_EQ(view.translation.y, 0.15);
  EXPECT_EQ(line->view, 0u);
  EXPECT_EQ(hidden->view, 0u);

  // A hatch pattern in the view object fills the cached cut face.
  std::vector<uint8_t> hatch;
  AppendUtf16(hatch, "ISO (Steel)");
  AppendF64(hatch, 0.0);
  AppendF64(hatch, 1.0);
  AppendU32(hatch, 0u);
  AppendU32(hatch, 0u);
  AppendU32(hatch, 55u);
  AppendU32(hatch, 0xFFFFFFFFu);
  std::copy(hatch.begin(), hatch.end(), definition.begin() + 200);
  AppendUtf16(vb_lists, "C:\\models\\part.SLDPRT");
  const std::string_view face_class = "uoTempFaceTessData_c";
  vb_lists.insert(
      vb_lists.end(),
      {0xFF, 0xFF, 0x01, 0x00, static_cast<uint8_t>(face_class.size()), 0x00});
  vb_lists.insert(vb_lists.end(), face_class.begin(), face_class.end());
  AppendU32(vb_lists, 1u);
  AppendU32(vb_lists, 1u);
  AppendTessellationDescriptor(vb_lists, 4u, 8u, 1u);
  AppendU32(vb_lists, 3u);
  AppendTessellationDescriptor(vb_lists, 12u, 100u, 3u);
  for (const float value :
       {0.0F, 0.0F, 0.0F, 0.4F, 0.0F, 0.0F, 0.0F, 0.4F, 0.0F})
    AppendF32(vb_lists, value);
  AppendTessellationDescriptor(vb_lists, 12u, 100u, 3u);
  for (std::size_t index = 0; index < 3u; ++index) {
    AppendF32(vb_lists, 0.0F);
    AppendF32(vb_lists, 0.0F);
    AppendF32(vb_lists, 1.0F);
  }
  AppendTessellationDescriptor(vb_lists, 4u, 8u, 0u);
  AppendTessellationDescriptor(vb_lists, 4u, 8u, 1u);
  AppendU32(vb_lists, 4u);
  AppendTessellationDescriptor(vb_lists, 1u, 8u, 0u);
  auto hatched = DrawingGeometryReader::ReadCachedSheet(
      bytes(keywords), definition, vb_lists, {}, "List3");
  ASSERT_TRUE(hatched.ok()) << hatched.error();
  std::size_t hatch_lines = 0u;
  for (const DrawingEntity &entity : hatched.value().entities) {
    const auto *edge = std::get_if<Line2D>(&entity);
    if (edge != nullptr && edge->source_table.find("moHatchOverrideEntry_c") !=
                               std::string::npos) {
      ++hatch_lines;
      EXPECT_EQ(edge->view, 0u);
    }
  }
  // A right triangle with 40 mm legs is 56.6 mm wide across the lines.
  EXPECT_EQ(hatch_lines, 17u);

  auto wrong_sheet = DrawingGeometryReader::ReadCachedSheet(
      bytes(keywords), definition, vb_lists, {}, "List4");
  EXPECT_FALSE(wrong_sheet.ok());
  EXPECT_NE(wrong_sheet.error().find("No cached view"), std::string::npos);
}

TEST(DrawingViewGeometryTest, RejectsBucketWithoutOwningView) {
  const std::string keywords =
      "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
      "<View Name=\"Expected view\"/></Sheet></Keywords>";
  std::vector<uint8_t> definition;
  AppendUtf16(definition, "Expected view");
  definition.resize(405u, 0u);
  for (const std::size_t index : {0u, 4u, 8u})
    SetF64(definition, 88u + index * 8u, 1.0);
  SetF64(definition, 160u, 0.10);
  SetF64(definition, 168u, 0.15);
  SetF64(definition, 184u, 1.0);
  for (const double value :
       {0.04, 0.08, 0.16, 0.22, 0.05, 0.09, 0.15, 0.21, 0.10, 0.15, 0.0}) {
    AppendF64(definition, value);
  }
  const std::string_view bucket_class = "uiViewBucket_c";
  std::vector<uint8_t> vb_lists = {
      0x01, 0x00, 0x00,
      0x00, 0xFF, 0xFF,
      0x01, 0x00, static_cast<uint8_t>(bucket_class.size()),
      0x00};
  vb_lists.insert(vb_lists.end(), bucket_class.begin(), bucket_class.end());
  for (const double value : {0.0, 0.0, 1.0, 1.0, 1.0})
    AppendF64(vb_lists, value);
  vb_lists.insert(vb_lists.end(),
                  {0u, 0u, 0x21, 0x03, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00});
  for (const double value : {0.0, 0.0, 0.0, 0.4, 0.0, 0.0})
    AppendF64(vb_lists, value);
  AppendUtf16(vb_lists, "part@Unowned view");
  const auto bytes = [](const std::string &value) {
    return std::span<const uint8_t>(
        reinterpret_cast<const uint8_t *>(value.data()), value.size());
  };
  auto result = DrawingGeometryReader::ReadCachedSheet(
      bytes(keywords), definition, vb_lists, {}, "List1");
  EXPECT_FALSE(result.ok());
  EXPECT_NE(result.error().find("No cached view"), std::string::npos);
}

TEST(DrawingViewGeometryTest, ReadsNativeWeldmentTableGrid) {
  std::vector<uint8_t> definition;
  AppendUtf16(definition, "List1");
  const auto append_class = [&](std::string_view value) {
    definition.insert(definition.end(), value.begin(), value.end());
  };
  append_class("moWeldmentTableColumn_c");
  AppendF64(definition, 0.01);
  for (double width : {0.05, 0.02}) {
    definition.insert(definition.end(), {0x92, 0x8B});
    AppendF64(definition, width);
  }
  append_class("moWeldmentTableRow_c");
  AppendF64(definition, 0.005);
  append_class("moWeldmentTableGrid_c");
  for (const auto [number, y] :
       std::array<std::pair<std::string_view, double>, 3>{
           {{"3", 0.100}, {"2", 0.095}, {"1", 0.090}}}) {
    AppendWeldmentCellText(definition, number, 0.325, y, 0.009);
  }
  AppendWeldmentCellText(definition, "Top", 0.3305, 0.100, 0.049);
  AppendWeldmentCellText(definition, "Description", 0.3305, 0.0835, 0.049);
  AppendWeldmentCellText(definition, "Hidden", 0.3305, 0.099994, 0.049, 0.0025,
                         1.0e-6);
  append_class("moDisplayWeldmentTable_c");
  definition.resize(definition.size() + 32u, 0);
  AppendF64(definition, 0.400);
  AppendF64(definition, 0.080);
  const std::vector<std::string> sheets = {"List1"};

  auto result = DrawingGeometryReader::ReadLegacyWeldmentTableLines(
      definition, sheets, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 9u);
  EXPECT_DOUBLE_EQ(result.value().front().start.x, 0.32);
  EXPECT_DOUBLE_EQ(result.value().front().start.y, 0.08);
  EXPECT_DOUBLE_EQ(result.value().front().end.y, 0.1025);
  EXPECT_DOUBLE_EQ(result.value().back().start.y, 0.0875);
  EXPECT_EQ(result.value().front().source_table,
            "Contents/Definition/moDisplayWeldmentTable_c/grid");

  auto text_result = DrawingGeometryReader::ReadLegacyWeldmentTableText(
      definition, sheets, "List1");
  ASSERT_TRUE(text_result.ok()) << text_result.error();
  ASSERT_EQ(text_result.value().size(), 5u);
  EXPECT_EQ(text_result.value()[3].text, "Top");
  EXPECT_EQ(text_result.value()[3].anchor, TextAnchor::kStart);
  EXPECT_EQ(text_result.value()[4].text, "Description");
  EXPECT_TRUE(std::none_of(text_result.value().begin(),
                           text_result.value().end(),
                           [](const TextAnnotation &annotation) {
                             return annotation.text == "Hidden";
                           }));
}

TEST(DrawingViewGeometryTest, ReadsCachedWeldmentTableWithDisplayBeforeGrid) {
  std::vector<uint8_t> definition;
  AppendUtf16(definition, "List1");
  const auto append_class = [&](std::string_view value) {
    definition.insert(definition.end(), value.begin(), value.end());
  };
  append_class("moDisplayWeldmentTable_c");
  definition.resize(definition.size() + 400u, 0);
  AppendF64(definition, 0.400);
  AppendF64(definition, 0.080);
  append_class("moWeldmentTableColumn_c");
  AppendF64(definition, 0.01);
  for (double width : {0.05, 0.02}) {
    definition.insert(definition.end(), {0x7E, 0x88});
    AppendF64(definition, width);
  }
  append_class("moWeldmentTableRow_c");
  AppendF64(definition, 0.005);
  append_class("moWeldmentTableGrid_c");
  definition.resize(definition.size() + 700u, 0);
  for (const auto [number, y] :
       std::array<std::pair<std::string_view, double>, 3>{
           {{"3", 0.100}, {"2", 0.095}, {"1", 0.090}}}) {
    AppendWeldmentCellText(definition, number, 0.325, y, 0.009);
  }
  AppendWeldmentCellText(definition, "Description", 0.3305, 0.0835, 0.049);
  const std::vector<std::string> sheets = {"List1"};

  auto lines = DrawingGeometryReader::ReadLegacyWeldmentTableLines(
      definition, sheets, "List1");

  ASSERT_TRUE(lines.ok()) << lines.error();
  ASSERT_EQ(lines.value().size(), 9u);
  EXPECT_DOUBLE_EQ(lines.value().front().start.x, 0.32);
  EXPECT_DOUBLE_EQ(lines.value().front().start.y, 0.08);

  auto text = DrawingGeometryReader::ReadLegacyWeldmentTableText(
      definition, sheets, "List1");
  ASSERT_TRUE(text.ok()) << text.error();
  ASSERT_EQ(text.value().size(), 4u);
  EXPECT_EQ(text.value().back().text, "Description");
}

TEST(DrawingViewGeometryTest, ReadsIndexedSheetFormatSegment) {
  std::vector<uint8_t> definition;
  AppendUtf16(definition, "List1");
  AppendSheetSketchPoint(definition, 0.005, 0.005);
  AppendSheetSketchPoint(definition, 0.415, 0.005, true, 5u);
  AppendSheetSketchPoint(definition, 0.415, 0.292, false, 4u, 0x0012u);
  AppendSheetSketchLine(definition, 0u, 1u);
  AppendSheetSketchLine(definition, 1u, 2u);
  AppendSheetSketchLine(definition, 0u, 2u, 5u);

  const std::vector<std::string> sheets = {"List1"};

  auto result = DrawingGeometryReader::ReadSheetFormatLines(
      definition, sheets, "List1", 0.420, 0.297);

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 2u);
  EXPECT_DOUBLE_EQ(result.value().front().start.x, 0.005);
  EXPECT_DOUBLE_EQ(result.value().front().start.y, 0.005);
  EXPECT_DOUBLE_EQ(result.value().front().end.x, 0.415);
  EXPECT_DOUBLE_EQ(result.value().front().end.y, 0.005);
  EXPECT_EQ(result.value().front().source_table,
            "Contents/Definition/sgSketch/sheet-format/List1");
}

TEST(DrawingViewGeometryTest, SuppressesStateFiveHelpersWithSketchBitmap) {
  std::vector<uint8_t> definition;
  AppendUtf16(definition, "List1");
  AppendSheetSketchPoint(definition, 0.005, 0.005);
  AppendSheetSketchPoint(definition, 0.415, 0.005, true, 5u);
  AppendSheetSketchPoint(definition, 0.415, 0.292, false, 4u, 0x0012u);
  AppendSheetSketchPoint(definition, 0.010, 0.010);
  AppendSheetSketchLine(definition, 0u, 1u);
  AppendSheetSketchLine(definition, 1u, 2u);
  AppendSheetSketchLine(definition, 0u, 3u, 5u);
  const std::vector<std::string> sheets = {"List1"};

  auto fallback = DrawingGeometryReader::ReadSheetFormatLines(
      definition, sheets, "List1", 0.420, 0.297);
  auto with_bitmap = DrawingGeometryReader::ReadSheetFormatLines(
      definition, sheets, "List1", 0.420, 0.297, true);

  ASSERT_TRUE(fallback.ok()) << fallback.error();
  ASSERT_TRUE(with_bitmap.ok()) << with_bitmap.error();
  EXPECT_EQ(fallback.value().size(), 3u);
  EXPECT_EQ(with_bitmap.value().size(), 2u);
}

TEST(DrawingViewGeometryTest, ReadsStaticSheetFormatNote) {
  std::vector<uint8_t> definition;
  AppendUtf16(definition, "List1");
  AppendSheetFormatNote(definition, "TITLE:", 0.2475, 0.0168, "Century Gothic",
                        0.0015);
  AppendSheetFormatNote(definition, "$PRPSHEET:\"Title\"", 0.300, 0.0168,
                        "Century Gothic", 0.0025);
  const std::vector<std::string> sheets = {"List1"};

  auto result =
      DrawingGeometryReader::ReadSheetFormatText(definition, sheets, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_EQ(result.value().front().text, "TITLE:");
  EXPECT_DOUBLE_EQ(result.value().front().origin.x, 0.2475);
  EXPECT_DOUBLE_EQ(result.value().front().origin.y, 0.0168);
  EXPECT_DOUBLE_EQ(result.value().front().height, 0.0015);
  EXPECT_EQ(result.value().front().font_family, "Century Gothic");
}

TEST(DrawingViewGeometryTest, SelectsSheetAndAcceptsSlddrwSerializerTag) {
  std::vector<uint8_t> definition;
  AppendUtf16(definition, "List1");
  AppendSheetFormatNote(definition, "FIRST", 0.25, 0.02, "Century Gothic",
                        0.0015, 0x8AFDu);
  AppendUtf16(definition, "List1(2)");
  AppendSheetFormatNote(definition, "SECOND", 0.26, 0.03, "Century Gothic",
                        0.0015, 0x85DBu);
  const std::vector<std::string> sheets = {"List1", "List1(2)"};

  auto result = DrawingGeometryReader::ReadSheetFormatText(definition, sheets,
                                                           "List1(2)");

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_EQ(result.value().front().text, "SECOND");
  EXPECT_EQ(result.value().front().source_table,
            "Contents/Definition/moDisplayNote_c/List1(2)");
}

TEST(DrawingViewGeometryTest, ReadsCachedFaceTriangleStrip) {
  std::vector<uint8_t> data(7u, 0x55u);
  const std::size_t class_offset = data.size();
  const std::string_view class_name = "uoTempFaceTessData_c";
  data.insert(data.end(), class_name.begin(), class_name.end());
  AppendU32(data, 1u); // triangle count
  AppendU32(data, 1u); // strip count

  AppendTessellationDescriptor(data, 4u, 8u, 1u);
  AppendU32(data, 3u);
  AppendTessellationDescriptor(data, 12u, 100u, 3u);
  for (const auto &vertex : std::array<Vec3, 3>{
           Vec3{0.0, 0.0, 0.0}, Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0}}) {
    AppendF32(data, static_cast<float>(vertex.x));
    AppendF32(data, static_cast<float>(vertex.y));
    AppendF32(data, static_cast<float>(vertex.z));
  }
  AppendTessellationDescriptor(data, 12u, 100u, 3u);
  for (std::size_t index = 0; index < 3u; ++index) {
    AppendF32(data, 0.0F);
    AppendF32(data, 0.0F);
    AppendF32(data, 1.0F);
  }
  AppendTessellationDescriptor(data, 4u, 8u, 4u);
  for (std::size_t index = 0; index < 4u; ++index)
    AppendF32(data, 0.0F);
  AppendTessellationDescriptor(data, 4u, 8u, 1u);
  AppendU32(data, 4u);
  AppendTessellationDescriptor(data, 1u, 8u, 4u);
  data.insert(data.end(), {0u, 0u, 0u, 0u});

  auto result = DrawingGeometryReader::ReadFaceTessellations(data);

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  const FaceTessellation &mesh = result.value().front();
  EXPECT_EQ(mesh.source_offset, class_offset);
  EXPECT_EQ(mesh.source_table_offset,
            class_offset + class_name.size() + 8u);
  EXPECT_EQ(mesh.source_group_offset, 0u);
  ASSERT_EQ(mesh.vertices.size(), 3u);
  ASSERT_EQ(mesh.normals.size(), 3u);
  ASSERT_EQ(mesh.strip_lengths, std::vector<uint32_t>({3u}));
  ASSERT_EQ(mesh.triangles.size(), 1u);
  EXPECT_EQ(mesh.triangles.front(), (std::array<uint32_t, 3>{0u, 1u, 2u}));
  EXPECT_DOUBLE_EQ(mesh.vertices[1].x, 1.0);
}

TEST(DrawingViewGeometryTest, ReadsCachedVisualPropertiesColorAndName) {
  std::vector<uint8_t> data(5u, 0x55u);
  const std::size_t class_offset = data.size();
  const std::string_view class_name = "moVisualProperties_c";
  data.insert(data.end(), class_name.begin(), class_name.end());
  AppendU32(data, 0x00785634u);
  data.resize(data.size() + 12u, 0u);
  AppendUtf16(data, "polishedcarbonsteel");

  const auto appearances = DrawingGeometryReader::ReadAppearances(data);

  ASSERT_EQ(appearances.size(), 1u);
  EXPECT_EQ(appearances.front().name, "polishedcarbonsteel");
  EXPECT_EQ(appearances.front().rgb, 0x00345678u);
  EXPECT_DOUBLE_EQ(appearances.front().opacity, 1.0);
  EXPECT_EQ(appearances.front().source_offset, class_offset);
  EXPECT_EQ(appearances.front().scope,
            DrawingAppearanceScope::kClassDefinition);
}

TEST(DrawingViewGeometryTest, ReadsUtf16VisualPropertiesName) {
  std::vector<uint8_t> data;
  constexpr std::string_view class_name = "moVisualProperties_c";
  data.insert(data.end(), class_name.begin(), class_name.end());
  AppendU32(data, 0x00E3DDDDu);
  data.resize(data.size() + 12u, 0u);
  constexpr std::array<uint16_t, 23> name = {
      'm', 'a', 't', 'e', 'r', 'i', 0x00E1, 'l', 'y', '|', 'H', 'l',
      'i', 'n', 0x00ED, 'k', '|', '2', '4', '5', 0x03A9, 0xD83D, 0xDE80};
  data.insert(data.end(),
              {0xFFu, 0xFEu, 0xFFu, static_cast<uint8_t>(name.size())});
  for (const uint16_t unit : name) {
    data.push_back(static_cast<uint8_t>(unit & 0xFFu));
    data.push_back(static_cast<uint8_t>(unit >> 8u));
  }

  const auto appearances = DrawingGeometryReader::ReadAppearances(data);

  ASSERT_EQ(appearances.size(), 1u);
  EXPECT_EQ(appearances.front().name,
            "materi\xC3\xA1ly|Hlin\xC3\xADk|245\xCE\xA9\xF0\x9F\x9A\x80");
  EXPECT_EQ(appearances.front().rgb, 0x00DDDDE3u);
}

TEST(DrawingViewGeometryTest, ReadsInlineVisualPropertiesRecord) {
  std::vector<uint8_t> data(9u, 0x55u);
  const std::size_t record_offset = data.size();
  data.insert(data.end(), {0x33u, 0x80u});
  AppendU32(data, 0x00030201u);
  data.resize(data.size() + 8u, 0u);
  AppendUtf16(data, "Face override");

  const auto appearances = DrawingGeometryReader::ReadAppearances(data);

  ASSERT_EQ(appearances.size(), 1u);
  EXPECT_EQ(appearances.front().name, "Face override");
  EXPECT_EQ(appearances.front().rgb, 0x00010203u);
  EXPECT_EQ(appearances.front().source_offset, record_offset);
  EXPECT_EQ(appearances.front().scope,
            DrawingAppearanceScope::kInlineUnresolved);
}

TEST(DrawingViewGeometryTest, ReadsDirectionOfOldLights) {
  // Version 3100 has four bytes in front of the direction, 3800 and 4400
  // twelve.
  for (const std::size_t gap : {std::size_t{4u}, std::size_t{12u}}) {
    std::vector<uint8_t> data;
    constexpr std::string_view kClass = "moDirectionLight_c";
    data.insert(data.end(), kClass.begin(), kClass.end());
    const std::size_t payload = data.size();
    for (const double value : {0.2, 0.45, 0.69})
      AppendF64(data, value);
    AppendU32(data, 0x00FFFFFFu);
    data.resize(payload + 40u, 0u);
    AppendU32(data, 1u);
    AppendUtf16(data, "Direction1");
    AppendUtf16(data, "Richtung");
    data.resize(data.size() + gap, 0u);
    for (const double value : {-0.25, 0.25, 0.75})
      AppendF64(data, value);
    data.insert(data.end(), {0xFFu, 0xFFu, 0x01u, 0x00u});
    data.resize(data.size() + 64u, 0u);

    const auto lights = DrawingGeometryReader::ReadSceneLights(data);

    ASSERT_EQ(lights.size(), 1u) << gap;
    EXPECT_DOUBLE_EQ(lights[0].direction.x, -0.25) << gap;
    EXPECT_DOUBLE_EQ(lights[0].direction.y, 0.25) << gap;
    EXPECT_DOUBLE_EQ(lights[0].direction.z, 0.75) << gap;
  }
}

TEST(DrawingViewGeometryTest, ReadsAmbientAndInlineDirectionalLights) {
  std::vector<uint8_t> data;
  const auto append_light =
      [&](std::string_view class_name, std::array<double, 3> coefficients,
          uint32_t rgb, std::string_view name, Vec3 direction) {
        if (!class_name.empty()) {
          data.insert(data.end(), class_name.begin(), class_name.end());
        } else {
          data.insert(data.end(), {0x07u, 0x80u});
        }
        const std::size_t payload = data.size();
        for (const double value : coefficients)
          AppendF64(data, value);
        AppendU32(data, rgb);
        data.resize(payload + 40u, 0u);
        AppendU32(data, 1u);
        AppendUtf16(data, name);
        // The direction follows the localized name and is not aligned.
        AppendUtf16(data, "Richtung");
        data.resize(data.size() + 40u, 0u);
        AppendF64(data, direction.x);
        AppendF64(data, direction.y);
        AppendF64(data, direction.z);
      };
  append_light("moAmbientLight_c", {0.29, 1.0, 0.0}, 0x00FFFFFFu, "Ambient",
               {});
  data.insert(data.end(), {0xFFu, 0xFFu, 0x01u, 0x00u});
  append_light("moDirectionLight_c", {0.2, 0.45, 0.69}, 0x00FFFFFFu,
               "Direction1", {-2.5, 2.5, 7.5});
  append_light({}, {0.13, 0.88, 0.85}, 0x00C08080u, "Direction2",
               {17.0, -2.7, -1.8});
  data.insert(data.end(), {0xFFu, 0xFFu, 0x01u, 0x00u});

  const auto lights = DrawingGeometryReader::ReadSceneLights(data);

  ASSERT_EQ(lights.size(), 3u);
  EXPECT_EQ(lights[0].kind, DrawingLightKind::kAmbient);
  EXPECT_EQ(lights[0].name, "Ambient");
  EXPECT_DOUBLE_EQ(lights[0].ambient, 0.29);
  EXPECT_DOUBLE_EQ(lights[1].diffuse, 0.45);
  EXPECT_DOUBLE_EQ(lights[2].specular, 0.85);
  EXPECT_EQ(lights[1].kind, DrawingLightKind::kDirectional);
  EXPECT_EQ(lights[1].name, "Direction1");
  EXPECT_DOUBLE_EQ(lights[1].direction.z, 7.5);
  EXPECT_EQ(lights[2].name, "Direction2");
  EXPECT_EQ(lights[2].rgb, 0x008080C0u);
  EXPECT_DOUBLE_EQ(lights[2].direction.x, 17.0);
}

TEST(DrawingViewGeometryTest, ReadsSlddrw19000VisualPropertiesPrefix) {
  std::vector<uint8_t> data;
  const std::string_view class_name = "moVisualProperties_c";
  data.insert(data.end(), class_name.begin(), class_name.end());
  AppendU32(data, 0x00C0C0C0u);
  data.resize(data.size() + 8u, 0u);
  AppendUtf16(data, "polishedcarbonsteel");

  const auto appearances = DrawingGeometryReader::ReadAppearances(data);

  ASSERT_EQ(appearances.size(), 1u);
  EXPECT_EQ(appearances.front().name, "polishedcarbonsteel");
  EXPECT_EQ(appearances.front().rgb, 0x00C0C0C0u);
}

TEST(DrawingViewGeometryTest, RejectsIncidentalVisualPropertiesClassName) {
  const std::string value = "moVisualProperties_c without a record";
  const std::vector<uint8_t> data(value.begin(), value.end());

  EXPECT_TRUE(DrawingGeometryReader::ReadAppearances(data).empty());
}

TEST(DrawingViewGeometryTest, ClassifiesLineBehindCachedFace) {
  FaceTessellation face;
  face.vertices = {{0.0, 0.0, 1.0}, {1.0, 0.0, 1.0}, {0.0, 1.0, 1.0}};
  face.triangles = {{0u, 1u, 2u}};
  const std::array<double, 9> identity = {1.0, 0.0, 0.0, 0.0, 1.0,
                                          0.0, 0.0, 0.0, 1.0};
  const std::array<FaceTessellation, 1> faces = {face};

  EXPECT_TRUE(DrawingGeometryReader::IsLineHiddenByTessellation(
      Line3D{{0.2, 0.2, 0.0}, {0.6, 0.2, 0.0}}, faces, identity));
  EXPECT_FALSE(DrawingGeometryReader::IsLineHiddenByTessellation(
      Line3D{{0.2, 0.2, 2.0}, {0.6, 0.2, 2.0}}, faces, identity));
  EXPECT_FALSE(DrawingGeometryReader::IsLineHiddenByTessellation(
      Line3D{{1.2, 1.2, 0.0}, {1.6, 1.2, 0.0}}, faces, identity));
}

TEST(DrawingViewGeometryTest, ClipsProjectedTriangleToViewRectangle) {
  const std::array<Vec2, 3> triangle = {Vec2{-1.0, 0.0}, Vec2{2.0, 0.0},
                                        Vec2{0.5, 2.0}};
  const auto clipped = DrawingGeometryReader::ClipTriangleToRect(
      triangle, Rect2{{0.0, 0.0}, {1.0, 1.0}});

  ASSERT_EQ(clipped.size(), 2u);
  double area = 0.0;
  for (const auto &part : clipped) {
    for (const Vec2 point : part) {
      EXPECT_GE(point.x, 0.0);
      EXPECT_LE(point.x, 1.0);
      EXPECT_GE(point.y, 0.0);
      EXPECT_LE(point.y, 1.0);
    }
    area += std::abs((part[1].x - part[0].x) * (part[2].y - part[0].y) -
                     (part[1].y - part[0].y) * (part[2].x - part[0].x)) /
            2.0;
  }
  EXPECT_NEAR(area, 1.0, 1e-12);
}

TEST(DrawingViewGeometryTest, SplitsPartiallyOccludedCachedLine) {
  FaceTessellation face;
  face.vertices = {
      {0.5, 0.0, 1.0}, {1.0, 0.0, 1.0}, {1.0, 1.0, 1.0}, {0.5, 1.0, 1.0}};
  face.triangles = {{0u, 1u, 2u}, {0u, 2u, 3u}};
  const std::array<double, 9> identity = {1.0, 0.0, 0.0, 0.0, 1.0,
                                          0.0, 0.0, 0.0, 1.0};
  const std::array<FaceTessellation, 1> faces = {face};

  const auto spans = DrawingGeometryReader::SplitLineByTessellation(
      Line3D{{0.0, 0.5, 0.0}, {1.0, 0.5, 0.0}}, faces, identity);

  ASSERT_EQ(spans.size(), 2u);
  EXPECT_FALSE(spans[0].hidden);
  EXPECT_NEAR(spans[0].start_fraction, 0.0, 1e-8);
  EXPECT_NEAR(spans[0].end_fraction, 0.5, 1e-8);
  EXPECT_TRUE(spans[1].hidden);
  EXPECT_NEAR(spans[1].start_fraction, 0.5, 1e-8);
  EXPECT_NEAR(spans[1].end_fraction, 1.0, 1e-8);
}

TEST(DrawingViewGeometryTest,
     UsesOwnedFacesAndSuppressesHiddenEdgesInShadedView) {
  const std::string keywords = "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
                               "<View Name=\"View1\"/></Sheet></Keywords>";
  const auto bytes = [](const std::string &value) {
    return std::span<const uint8_t>(
        reinterpret_cast<const uint8_t *>(value.data()), value.size());
  };

  constexpr std::size_t placement_offset = 400u;
  constexpr std::size_t matrix_offset = placement_offset - 317u;
  std::vector<uint8_t> definition(placement_offset + 120u, 0u);
  const std::array<uint8_t, 5> name_marker = {0x09, 0x89, 0xFF, 0xFE, 0xFF};
  std::copy(name_marker.begin(), name_marker.end(), definition.begin());
  definition[name_marker.size()] = 5u;
  for (std::size_t index = 0; index < 5u; ++index) {
    definition[name_marker.size() + 1u + index * 2u] =
        static_cast<uint8_t>("View1"[index]);
  }
  const std::array<double, 9> identity = {1.0, 0.0, 0.0, 0.0, 1.0,
                                          0.0, 0.0, 0.0, 1.0};
  for (std::size_t index = 0; index < identity.size(); ++index) {
    SetF64(definition, matrix_offset + index * 8u, identity[index]);
  }
  SetF64(definition, matrix_offset + 72u, 0.05);
  SetF64(definition, matrix_offset + 80u, 0.05);
  SetF64(definition, matrix_offset + 88u, 0.0);
  SetF64(definition, matrix_offset + 96u, 0.1);
  const std::array<double, 11> placement = {0.04, 0.04, 0.20, 0.20, 0.05, 0.05,
                                            0.19, 0.19, 0.12, 0.12, 0.0};
  for (std::size_t index = 0; index < placement.size(); ++index) {
    SetF64(definition, placement_offset + index * 8u, placement[index]);
  }
  constexpr std::string_view line_font_manager = "uiLineFontMgr_c";
  definition.insert(definition.end(), line_font_manager.begin(),
                    line_font_manager.end());
  AppendUtf16(definition, "Visible");
  definition.resize(definition.size() + 6u, 0u);
  AppendUtf16(definition, "CONTINUOUS");
  definition.insert(definition.end(), {3u, 0u});

  const std::string_view bucket_class = "uiViewBucket_c";
  std::vector<uint8_t> vb_lists = {
      0x01, 0x00, 0x00,
      0x00, 0xFF, 0xFF,
      0x01, 0x00, static_cast<uint8_t>(bucket_class.size()),
      0x00};
  vb_lists.insert(vb_lists.end(), bucket_class.begin(), bucket_class.end());
  AppendF64(vb_lists, 0.0);
  AppendF64(vb_lists, 0.0);
  AppendF64(vb_lists, 1.0);
  AppendF64(vb_lists, 1.0);
  AppendF64(vb_lists, 1.0);
  vb_lists.insert(vb_lists.end(), {0u, 0u});
  vb_lists.insert(vb_lists.end(),
                  {0x21, 0x03, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00});
  for (const double value : {0.2, 0.2, 2.0, 0.6, 0.2, 2.0}) {
    AppendF64(vb_lists, value);
  }
  vb_lists.insert(vb_lists.end(),
                  {0x31, 0x03, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00});
  for (const double value : {0.2, 0.3, 0.0, 0.6, 0.3, 0.0}) {
    AppendF64(vb_lists, value);
  }
  // A suppressed edge record accompanies the face tessellation in shaded
  // drawing-view buckets. It is the cache signature used for shaded HLR.
  const std::size_t suppressed_record_offset = vb_lists.size();
  vb_lists.insert(vb_lists.end(),
                  {0x01, 0x03, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00});
  for (const double value : {0.2, 0.201, 0.0, 0.6, 0.201, 0.0}) {
    AppendF64(vb_lists, value);
  }
  vb_lists.insert(vb_lists.end(),
                  {0x21, 0x03, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00});
  for (const double value : {0.2, 0.0, 0.0, 0.6, 0.0, 0.0}) {
    AppendF64(vb_lists, value);
  }
  AppendUtf16(vb_lists, "part@View1");

  AppendUtf16(vb_lists, "C:\\models\\part.SLDPRT");
  const std::string_view face_class = "uoTempFaceTessData_c";
  vb_lists.insert(
      vb_lists.end(),
      {0xFF, 0xFF, 0x01, 0x00, static_cast<uint8_t>(face_class.size()), 0x00});
  vb_lists.insert(vb_lists.end(), face_class.begin(), face_class.end());
  AppendU32(vb_lists, 1u);
  AppendU32(vb_lists, 1u);
  const auto append_face = [&](float z) {
    AppendTessellationDescriptor(vb_lists, 4u, 8u, 1u);
    AppendU32(vb_lists, 3u);
    AppendTessellationDescriptor(vb_lists, 12u, 100u, 3u);
    for (const Vec3 vertex :
         {Vec3{0.0, 0.0, z}, Vec3{1.0, 0.0, z}, Vec3{0.0, 1.0, z}}) {
      AppendF32(vb_lists, static_cast<float>(vertex.x));
      AppendF32(vb_lists, static_cast<float>(vertex.y));
      AppendF32(vb_lists, static_cast<float>(vertex.z));
    }
    AppendTessellationDescriptor(vb_lists, 12u, 100u, 3u);
    for (std::size_t index = 0; index < 3u; ++index) {
      AppendF32(vb_lists, 0.0F);
      AppendF32(vb_lists, 0.0F);
      AppendF32(vb_lists, 1.0F);
    }
    AppendTessellationDescriptor(vb_lists, 4u, 8u, 0u);
    AppendTessellationDescriptor(vb_lists, 4u, 8u, 1u);
    AppendU32(vb_lists, 4u);
    AppendTessellationDescriptor(vb_lists, 1u, 8u, 0u);
  };
  append_face(-1.0F);
  // A later cache group for the same document can belong to another drawing
  // view or configuration. Equal document stems must not merge the groups.
  AppendUtf16(vb_lists, "C:\\models\\part.SLDPRT");
  append_face(1.0F);
  AppendUtf16(vb_lists, "C:\\models\\other.SLDPRT");
  append_face(1.0F);

  auto parsed_faces = DrawingGeometryReader::ReadFaceTessellations(vb_lists);
  ASSERT_TRUE(parsed_faces.ok()) << parsed_faces.error();
  ASSERT_EQ(parsed_faces.value().size(), 3u);
  EXPECT_EQ(parsed_faces.value()[0].referenced_document, "part");
  EXPECT_EQ(parsed_faces.value()[1].referenced_document, "part");
  EXPECT_EQ(parsed_faces.value()[2].referenced_document, "other");
  EXPECT_NE(parsed_faces.value()[0].source_group_offset,
            parsed_faces.value()[1].source_group_offset);

  auto result = DrawingGeometryReader::ReadCachedSheet(
      bytes(keywords), definition, vb_lists, {}, "List1");

  ASSERT_TRUE(result.ok()) << result.error();
  // The cached hidden and the suppressed record are missing. Both active ones
  // remain, although a face covers one of them: the cache is already sorted.
  ASSERT_EQ(result.value().entities.size(), 3u);
  EXPECT_TRUE(std::holds_alternative<RasterImage2D>(
      result.value().entities.front()));
  const auto *line = std::get_if<Line2D>(&result.value().entities.back());
  ASSERT_NE(line, nullptr);
  EXPECT_EQ(line->style.pattern, LinePattern::kSolid);
  EXPECT_EQ(line->style.source_line_weight, 3);
  EXPECT_EQ(line->source_table.find("/record=49/"), std::string::npos);

  // The stored display mode decides: no shading with hidden lines removed, and
  // record 0x31 is a silhouette there.
  const auto with_mode = [&](uint8_t mode) {
    std::vector<uint8_t> data = definition;
    const std::array<uint8_t, 18> record = {
        mode, 0, 0, 0, 0, 0, 1, 0, 2, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF};
    std::copy(record.begin(), record.end(),
              data.begin() + placement_offset + 90);
    return DrawingGeometryReader::ReadCachedSheet(bytes(keywords), data,
                                                  vb_lists, {}, "List1");
  };
  const auto count = [](const DrawingSheetGeometry &sheet) {
    std::array<std::size_t, 3> counts{}; // images, solid, hidden
    for (const DrawingEntity &entity : sheet.entities) {
      if (const auto *edge = std::get_if<Line2D>(&entity))
        ++counts[edge->style.pattern == LinePattern::kHidden ? 2u : 1u];
      else
        ++counts[0];
    }
    return counts;
  };
  using Counts = std::array<std::size_t, 3>;
  auto removed = with_mode(2u);
  ASSERT_TRUE(removed.ok()) << removed.error();
  EXPECT_EQ(count(removed.value()), (Counts{0u, 3u, 0u}));
  auto shaded = with_mode(3u);
  ASSERT_TRUE(shaded.ok()) << shaded.error();
  EXPECT_EQ(count(shaded.value()), (Counts{1u, 3u, 0u}));
  auto visible = with_mode(1u);
  ASSERT_TRUE(visible.ok()) << visible.error();
  EXPECT_EQ(count(visible.value())[0], 0u);
  EXPECT_GE(count(visible.value())[2], 1u);
  auto wireframe = with_mode(0u);
  ASSERT_TRUE(wireframe.ok()) << wireframe.error();
  EXPECT_EQ(count(wireframe.value()), (Counts{0u, 3u, 0u}));

  // In a hidden-lines-visible bucket, a rear full-edge record may project
  // within one print stroke of the visible front contour. The visible outline
  // wins, while an explicit cached hidden line remains dashed.
  vb_lists[suppressed_record_offset] = 0x21u;
  auto unshaded = DrawingGeometryReader::ReadCachedSheet(
      bytes(keywords), definition, vb_lists, {}, "List1");
  ASSERT_TRUE(unshaded.ok()) << unshaded.error();
  ASSERT_EQ(unshaded.value().entities.size(), 3u);
  std::size_t solid_count = 0u;
  std::size_t cached_hidden_count = 0u;
  std::size_t computed_hidden_count = 0u;
  for (const DrawingEntity &entity : unshaded.value().entities) {
    const auto *edge = std::get_if<Line2D>(&entity);
    ASSERT_NE(edge, nullptr);
    if (edge->style.pattern == LinePattern::kSolid)
      ++solid_count;
    if (edge->style.pattern == LinePattern::kHidden &&
        edge->source_table.find("/record=49/") != std::string::npos) {
      ++cached_hidden_count;
    }
    if (edge->style.pattern == LinePattern::kHidden &&
        edge->source_table.find("/record=33/") != std::string::npos) {
      ++computed_hidden_count;
    }
  }
  // The second solid edge was hidden by depth, but it is the lower convex
  // boundary of the projected cache and therefore a visible silhouette.
  EXPECT_EQ(solid_count, 2u);
  EXPECT_EQ(cached_hidden_count, 1u);
  EXPECT_EQ(computed_hidden_count, 0u);
}

TEST(DrawingViewGeometryTest, RejectsMalformedCachedFaceDescriptorTable) {
  std::vector<uint8_t> data;
  const std::string_view class_name = "uoTempFaceTessData_c";
  data.insert(data.end(), class_name.begin(), class_name.end());
  AppendU32(data, 1u);
  AppendU32(data, 1u);
  AppendTessellationDescriptor(data, 8u, 8u, 1u); // wrong item size
  AppendU64(data, 3u);

  auto result = DrawingGeometryReader::ReadFaceTessellations(data);

  EXPECT_FALSE(result.ok());
}

std::span<const uint8_t> XmlBytes(const std::string &xml) {
  return {reinterpret_cast<const uint8_t *>(xml.data()), xml.size()};
}

std::vector<uint8_t> PlacementFixture(
    std::string_view name,
    const std::array<double, 9> &matrix = {1, 0, 0, 0, 1, 0, 0, 0, 1},
    double x = 0.1) {
  std::vector<uint8_t> data(520u, 0u);
  const std::array<uint8_t, 5> marker{0x09, 0x89, 0xFF, 0xFE, 0xFF};
  std::copy(marker.begin(), marker.end(), data.begin());
  data[5] = static_cast<uint8_t>(name.size());
  for (std::size_t i = 0; i < name.size(); ++i)
    data[6u + i * 2u] = static_cast<uint8_t>(name[i]);
  for (std::size_t i = 0; i < matrix.size(); ++i)
    SetF64(data, 83u + i * 8u, matrix[i]);
  SetF64(data, 155u, x);
  SetF64(data, 163u, 0.1);
  SetF64(data, 179u, 0.1);
  const std::array<double, 11> rectangle{x - 0.06, 0.04, x + 0.10, 0.20,
                                         x - 0.05, 0.05, x + 0.09, 0.19,
                                         x,        0.1,  0};
  for (std::size_t i = 0; i < rectangle.size(); ++i)
    SetF64(data, 400u + i * 8u, rectangle[i]);
  return data;
}

std::vector<uint8_t> UnnamedBucketFixture(Vec3 direction = {0, 0, 1}) {
  constexpr std::string_view cls = "uiViewBucket_c";
  std::vector<uint8_t> data{
      1, 0, 0, 0, 255, 255, 1, 0, static_cast<uint8_t>(cls.size()), 0};
  data.insert(data.end(), cls.begin(), cls.end());
  for (double value : {direction.x, direction.y, direction.z, 1.0, 10.0})
    AppendF64(data, value);
  data.insert(data.end(), {0, 0, 0x21, 3, 0, 0, 2, 0, 0, 0});
  for (double value : {0.2, 0.0, -0.3, 0.4, 0.0, -0.3})
    AppendF64(data, value);
  return data;
}

TEST(DrawingViewGeometryTest, AcceptsGermanSheetWithoutModelViews) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Blatt\"/></Keywords>";
  std::vector<uint8_t> definition(32u, 0u);
  SetF64(definition, 0u, 0.297);
  SetF64(definition, 8u, 0.210);
  AppendUtf16(definition, "A");
  AppendSheetFormatNote(definition, "TITLE", 0.02, 0.02, "Arial", 0.002);
  auto result = DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                       {}, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().name, "A");
}

TEST(DrawingViewGeometryTest, PreservesPortraitPaperDimensions) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition(32u, 0u);
  SetF64(definition, 0u, 0.210);
  SetF64(definition, 8u, 0.297);
  AppendUtf16(definition, "A");
  AppendSheetFormatNote(definition, "TITLE", 0.02, 0.02, "Arial", 0.002);
  auto result = DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                       {}, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_DOUBLE_EQ(result.value().width_m, 0.210);
  EXPECT_DOUBLE_EQ(result.value().height_m, 0.297);
}

TEST(DrawingViewGeometryTest,
     UsesSheetBorderToResolveStandardPaperOrientation) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition(32u, 0u);
  SetF64(definition, 0u, 0.297);
  SetF64(definition, 8u, 0.210);
  AppendUtf16(definition, "A");
  for (const Vec2 p : {Vec2{0.01, 0.01}, Vec2{0.20, 0.01}, Vec2{0.20, 0.287},
                       Vec2{0.01, 0.287}})
    AppendSheetSketchPoint(definition, p.x, p.y);
  for (uint16_t i = 0; i < 4; ++i)
    AppendSheetSketchLine(definition, i, static_cast<uint16_t>((i + 1) % 4));
  auto result = DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                       {}, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_DOUBLE_EQ(result.value().width_m, 0.210);
  EXPECT_DOUBLE_EQ(result.value().height_m, 0.297);
}

TEST(DrawingViewGeometryTest, ResolvesPaperSizeWithinSelectedSheetObject) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/>"
                         "<Sheet Name=\"B\" Type=\"Sheet\"/></Keywords>";
  constexpr std::string_view cls = "moDrSheet";
  std::vector<uint8_t> definition{
      255, 255, 1, 0, static_cast<uint8_t>(cls.size()), 0};
  definition.insert(definition.end(), cls.begin(), cls.end());
  definition.insert(definition.end(), {0x77, 0x88});
  AppendUtf16(definition, "A");
  AppendF64(definition, 0.420);
  AppendF64(definition, 0.297);
  definition.insert(definition.end(), {0x77, 0x88});
  AppendUtf16(definition, "B");
  AppendF64(definition, 0.210);
  AppendF64(definition, 0.297);
  AppendSheetFormatNote(definition, "TITLE", 0.02, 0.02, "Arial", 0.002);
  auto result = DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                       {}, {}, "B");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_DOUBLE_EQ(result.value().width_m, 0.210);
  EXPECT_DOUBLE_EQ(result.value().height_m, 0.297);
}

TEST(DrawingViewGeometryTest, AcceptsPlacementOnRightSideOfA1Sheet) {
  auto data = PlacementFixture("V", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.7);
  const std::array<std::string, 1> names{"V"};
  auto result = DrawingGeometryReader::ReadViewPlacements(data, names);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_DOUBLE_EQ(result.value()[0].translation.x, 0.7);
}

TEST(DrawingViewGeometryTest, AcceptsPlacementWithoutInset) {
  auto data = PlacementFixture("V");
  const std::array<double, 4> clip{0.05, 0.05, 0.19, 0.19};
  for (std::size_t i = 0; i < clip.size(); ++i)
    SetF64(data, 400u + i * 8u, clip[i]);
  const std::array<std::string, 1> names{"V"};
  auto result = DrawingGeometryReader::ReadViewPlacements(data, names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_DOUBLE_EQ(result.value()[0].clip_bounds.min.x, 0.05);

  // An inset on one side only is not a placement.
  SetF64(data, 400u, 0.04);
  result = DrawingGeometryReader::ReadViewPlacements(data, names);
  EXPECT_FALSE(result.ok() && !result.value().empty());
}

TEST(DrawingViewGeometryTest, PreservesDistinctNearbyLabelsAndRotatedText) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition(32u, 0u);
  SetF64(definition, 0u, 0.297);
  SetF64(definition, 8u, 0.210);
  std::vector<uint8_t> display;
  AppendDisplayTextStyle(display, 0.001);
  AppendDisplayText(display, "11", {0.1, 0.05, 0}, 0);
  AppendDisplayText(display, "11", {0.103, 0.05, 0}, 0);
  AppendDisplayText(display, "11", {0.1, 0.05, 0}, 0.5);
  AppendUtf16(display, "A");
  auto result = DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                       {}, {}, "A", display);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(std::count_if(result.value().entities.begin(),
                          result.value().entities.end(),
                          [](const DrawingEntity &e) {
                            return std::holds_alternative<TextAnnotation>(e);
                          }),
            3);
}

TEST(DrawingViewGeometryTest, RetainsUncachedFormatTextBesideCachedSheetText) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition(32u, 0u);
  SetF64(definition, 0u, 0.297);
  SetF64(definition, 8u, 0.210);
  AppendUtf16(definition, "A");
  AppendSheetFormatNote(definition, "TITLE", 0.02, 0.02, "Arial", 0.002);
  std::vector<uint8_t> display;
  AppendDisplayTextStyle(display, 0.001);
  AppendDisplayText(display, "OTHER", {0.1, 0.05, 0}, 0);
  AppendUtf16(display, "A");
  auto result = DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                       {}, {}, "A", display);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(std::count_if(result.value().entities.begin(),
                          result.value().entities.end(),
                          [](const DrawingEntity &e) {
                            return std::holds_alternative<TextAnnotation>(e);
                          }),
            2);
}

TEST(DrawingViewGeometryTest, AssociatesUnnamedCacheByUniqueDirectionAndScale) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  const auto definition = PlacementFixture("V", {1, 0, 0, 0, 0, -1, 0, 1, 0});
  const auto cache = UnnamedBucketFixture({0, 1, 0});
  auto result = DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                       cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 1u);
  const auto *line = std::get_if<Line2D>(&result.value().entities.front());
  ASSERT_NE(line, nullptr);
  EXPECT_NEAR(line->start.x, 0.12, 1e-12);
  EXPECT_NEAR(line->start.y, 0.07, 1e-12);
  EXPECT_NEAR(line->end.x, 0.14, 1e-12);
}

TEST(DrawingViewGeometryTest,
     AssociatesComponentReferenceByUniqueViewSignature) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  const auto definition = PlacementFixture("V", {1, 0, 0, 0, 0, -1, 0, 1, 0});
  auto cache = UnnamedBucketFixture({0, 1, 0});
  AppendUtf16(cache, "component-1@assembly");
  auto result = DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                       cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 1u);
  const auto *line = std::get_if<Line2D>(&result.value().entities.front());
  ASSERT_NE(line, nullptr);
  EXPECT_NEAR(line->start.x, 0.12, 1e-12);
  EXPECT_NEAR(line->start.y, 0.07, 1e-12);
}

// A view with a display mode. Its clip rectangle shows the model from -0.5 to
// 0.9 in x and y.
std::vector<uint8_t> PlacementWithMode(uint8_t mode) {
  auto data = PlacementFixture("V");
  const std::array<uint8_t, 18> record{mode, 0, 0, 0, 0, 0,   1,   0,   2,
                                       0,    0, 0, 0, 0, 255, 255, 255, 255};
  std::copy(record.begin(), record.end(), data.begin() + 490);
  // A sheet without any content would be an error.
  AppendF64(data, 0.297);
  AppendF64(data, 0.210);
  data.resize(data.size() + 16u, 0u);
  AppendUtf16(data, "A");
  AppendSheetFormatNote(data, "TITLE", 0.02, 0.02, "Arial", 0.002);
  return data;
}

// The record type is at offset 66.
constexpr std::size_t kRecordType = 66u;

std::vector<uint8_t> EmptyBucketFixture() {
  auto data = UnnamedBucketFixture();
  data.resize(kRecordType);
  data.resize(data.size() + 80u, 0u);
  return data;
}

void AppendTriangle(std::vector<uint8_t> &data, float low, float high) {
  AppendUtf16(data, "C:\\models\\part.SLDPRT");
  constexpr std::string_view cls = "uoTempFaceTessData_c";
  data.insert(data.end(),
              {255, 255, 1, 0, static_cast<uint8_t>(cls.size()), 0});
  data.insert(data.end(), cls.begin(), cls.end());
  AppendU32(data, 1u);
  AppendU32(data, 1u);
  AppendTessellationDescriptor(data, 4u, 8u, 1u);
  AppendU32(data, 3u);
  AppendTessellationDescriptor(data, 12u, 100u, 3u);
  for (const float value : {low, low, 0.0F, high, low, 0.0F, low, high, 0.0F})
    AppendF32(data, value);
  AppendTessellationDescriptor(data, 12u, 100u, 3u);
  for (std::size_t index = 0; index < 3u; ++index) {
    for (const float value : {0.0F, 0.0F, 1.0F})
      AppendF32(data, value);
  }
  AppendTessellationDescriptor(data, 4u, 8u, 0u);
  AppendTessellationDescriptor(data, 4u, 8u, 1u);
  AppendU32(data, 4u);
  AppendTessellationDescriptor(data, 1u, 8u, 0u);
}

struct ViewContents {
  std::size_t images = 0u;
  std::size_t lines = 0u;
  std::vector<std::string> missing;
};

ViewContents ReadView(uint8_t mode, std::span<const uint8_t> cache) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), PlacementWithMode(mode), cache, {}, "A");
  EXPECT_TRUE(result.ok()) << result.error();
  ViewContents contents;
  if (!result.ok())
    return contents;
  for (const DrawingEntity &entity : result.value().entities) {
    contents.images += std::holds_alternative<RasterImage2D>(entity) ? 1u : 0u;
    contents.lines += std::holds_alternative<Line2D>(entity) ? 1u : 0u;
  }
  contents.missing = result.value().views_without_edges;
  return contents;
}

TEST(DrawingViewGeometryTest, DrawsShadedViewWithoutEdgesFromFillingFaces) {
  auto cache = EmptyBucketFixture();
  AppendTriangle(cache, -0.5F, 0.9F);
  const ViewContents shaded = ReadView(3u, cache);
  EXPECT_EQ(shaded.images, 1u);
  EXPECT_EQ(shaded.lines, 3u);
  EXPECT_TRUE(shaded.missing.empty());

  // The view is not a hidden one, because no view has edges.
  const ViewContents removed = ReadView(2u, cache);
  EXPECT_EQ(removed.images, 0u);
  EXPECT_EQ(removed.lines, 3u);
  EXPECT_TRUE(removed.missing.empty());
}

TEST(DrawingViewGeometryTest, ReportsViewWithoutEdgesBesideOneWithEdges) {
  auto cache = UnnamedBucketFixture({0, 1, 0});
  AppendTriangle(cache, -0.5F, 0.9F);
  const ViewContents removed = ReadView(2u, cache);
  EXPECT_EQ(removed.lines, 0u);
  EXPECT_EQ(removed.missing, std::vector<std::string>{"V"});
  EXPECT_EQ(ReadView(3u, cache).images, 1u);
}

TEST(DrawingViewGeometryTest, PrefersTheOnlyModelThatFillsTheViewExactly) {
  // On the sheet, the second model is 0.4 mm larger.
  auto cache = EmptyBucketFixture();
  AppendTriangle(cache, -0.5F, 0.9F);
  AppendTriangle(cache, -0.5F, 0.904F);
  EXPECT_EQ(ReadView(3u, cache).images, 1u);

  // Neither of two almost equal models is the right one for sure.
  cache = EmptyBucketFixture();
  AppendTriangle(cache, -0.5F, 0.903F);
  AppendTriangle(cache, -0.5F, 0.904F);
  EXPECT_EQ(ReadView(3u, cache).images, 0u);
}

// Version 3100 makes the rectangle of the view 1.2 times as large as the model.
TEST(DrawingViewGeometryTest, DrawsShadedViewWithOldMargin) {
  auto cache = EmptyBucketFixture();
  AppendTriangle(cache, 0.2F - 0.7F / 1.2F, 0.2F + 0.7F / 1.2F);
  const ViewContents contents = ReadView(3u, cache);
  EXPECT_EQ(contents.images, 1u);
  EXPECT_TRUE(contents.missing.empty());
}

TEST(DrawingViewGeometryTest, ReportsShadedViewThatNoModelFills) {
  auto smaller = EmptyBucketFixture();
  AppendTriangle(smaller, -0.5F, 0.8F);
  const ViewContents contents = ReadView(3u, smaller);
  EXPECT_EQ(contents.images + contents.lines, 0u);
  EXPECT_EQ(contents.missing, std::vector<std::string>{"V"});
}

TEST(DrawingViewGeometryTest, ShadesViewWhoseEdgesDoNotTellTheFaces) {
  // The only edge is much smaller than the model, and behind its face.
  auto cache = UnnamedBucketFixture();
  AppendTriangle(cache, -0.5F, 0.9F);
  const ViewContents filled = ReadView(3u, cache);
  EXPECT_EQ(filled.images, 1u);
  EXPECT_EQ(filled.lines, 0u);

  cache = UnnamedBucketFixture();
  AppendTriangle(cache, -0.5F, 0.8F);
  const ViewContents smaller = ReadView(3u, cache);
  EXPECT_EQ(smaller.images, 0u);
  EXPECT_EQ(smaller.lines, 1u);
}

// The pattern of an edge in a view with visible hidden edges.
LinePattern PatternOfEdge(uint8_t type, double z,
                          std::span<const float> model_sizes,
                          bool in_break_out = false) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  auto cache = UnnamedBucketFixture();
  cache[kRecordType] = type;
  SetF64(cache, kRecordType + 8u + 16u, z);
  SetF64(cache, kRecordType + 8u + 40u, z);
  // A long edge without neighbours would be taken for an outline.
  SetF64(cache, kRecordType + 8u, 0.0);
  SetF64(cache, kRecordType + 8u + 24u, 0.04);
  if (in_break_out) {
    cache.insert(cache.end(), {0x41, 3, 0, 0, 3, 0, 0, 0});
    for (const double value :
         {-10.0, -10.0, 0.0, 10.0, -10.0, 0.0, 0.0, 10.0, 0.0})
      AppendF64(cache, value);
  }
  for (const float high : model_sizes)
    AppendTriangle(cache, -0.5F, high);
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), PlacementWithMode(1u), cache, {}, "A");
  EXPECT_TRUE(result.ok()) << result.error();
  if (!result.ok())
    return LinePattern::kCenter;
  for (const DrawingEntity &entity : result.value().entities) {
    if (const auto *line = std::get_if<Line2D>(&entity))
      return line->style.pattern;
  }
  ADD_FAILURE() << "No line";
  return LinePattern::kCenter;
}

LinePattern SilhouettePattern(double z, std::span<const float> model_sizes) {
  return PatternOfEdge(0x31u, z, model_sizes);
}

TEST(DrawingViewGeometryTest, FillingFacesTellHiddenEdges) {
  // The face is at z = 0 and the observer above it.
  const std::array<float, 1> filling{0.9F};
  EXPECT_EQ(PatternOfEdge(0x21u, 0.3, filling), LinePattern::kSolid);
  EXPECT_EQ(PatternOfEdge(0x21u, -0.3, filling), LinePattern::kHidden);
  // The model does not tell what a break-out uncovers.
  EXPECT_EQ(PatternOfEdge(0x21u, -0.3, filling, true), LinePattern::kSolid);
  const std::array<float, 1> smaller{0.8F};
  EXPECT_EQ(PatternOfEdge(0x21u, -0.3, smaller), LinePattern::kSolid);
}

TEST(DrawingViewGeometryTest, FacesTellHiddenSilhouettes) {
  // The face is at z = 0 and the observer above it.
  const std::array<float, 1> filling{0.9F};
  EXPECT_EQ(SilhouettePattern(0.3, filling), LinePattern::kSolid);
  EXPECT_EQ(SilhouettePattern(-0.3, filling), LinePattern::kHidden);
  // The faces of another model tell nothing.
  const std::array<float, 1> smaller{0.8F};
  EXPECT_EQ(SilhouettePattern(0.3, smaller), LinePattern::kHidden);
  EXPECT_EQ(SilhouettePattern(0.3, {}), LinePattern::kHidden);
}

// Appends a record of the type 0x01 behind the number of its edge.
void AppendNumberedRecord(std::vector<uint8_t> &cache, uint32_t number,
                          double start, double end) {
  AppendU32(cache, number);
  AppendU32(cache, 1u);
  cache.insert(cache.end(), {0x01, 3, 0, 0, 2, 0, 0, 0});
  for (const double value : {start, 0.0, -0.3, end, 0.0, -0.3})
    AppendF64(cache, value);
}

// What follows a record in one of the versions that sort the edges into lists.
struct LegacyLayout {
  bool float32;
  std::size_t fixed_bytes;
  std::size_t box_bytes;
  std::size_t end_bytes;
};

// A bucket with one line per list. The lines are at y = 0, 1, 2, ...
std::vector<uint8_t> SortedLegacyBucket(const LegacyLayout &layout,
                                        std::span<const uint32_t> counts) {
  auto data = UnnamedBucketFixture();
  constexpr std::size_t kStart = 24u;
  data.resize(kStart + 40u);
  AppendU32(data, 100u);
  AppendU32(data, 0u);
  double y = 0.0;
  bool with_box = false;
  for (const uint32_t count : counts) {
    AppendU32(data, count);
    for (uint32_t index = 0u; index < count; ++index, y += 1.0) {
      AppendU32(data, 7u); // number of the edge
      for (const uint32_t value : {1u, 0u, 2u})
        AppendU32(data, value);
      for (const double value : {0.0, y, 0.0, 0.5, y, 0.0}) {
        if (layout.float32)
          AppendF32(data, static_cast<float>(value));
        else
          AppendF64(data, value);
      }
      data.insert(data.end(), 9u, uint8_t{0}); // straight, without values
      for (const uint32_t value : {102u, 0u, 0xFFFFFFFFu})
        AppendU32(data, value);
      data.insert(data.end(), layout.fixed_bytes, uint8_t{0});
      if (layout.box_bytes == 0u)
        continue;
      // Not each record has the box.
      AppendU32(data, with_box ? 1u : 0u);
      data.insert(data.end(), with_box ? layout.box_bytes : 0u, uint8_t{0});
      data.insert(data.end(), layout.end_bytes, uint8_t{0});
      with_box = !with_box;
    }
  }
  data.insert(data.end(), 12u, uint8_t{0});
  return data;
}

TEST(DrawingViewGeometryTest, ReadsSortedEdgesOfOlderVersions) {
  constexpr std::array<LegacyLayout, 7> kLayouts = {{{true, 0u, 0u, 0u},
                                                     {true, 4u, 0u, 0u},
                                                     {true, 8u, 0u, 0u},
                                                     {true, 28u, 0u, 0u},
                                                     {false, 32u, 100u, 4u},
                                                     {false, 28u, 82u, 36u},
                                                     {false, 28u, 83u, 36u}}};
  // Silhouettes and edges, each visible and hidden, then the hatch.
  constexpr std::array<uint32_t, 5> kCounts{1u, 1u, 2u, 1u, 3u};
  for (const LegacyLayout &layout : kLayouts) {
    SCOPED_TRACE(layout.fixed_bytes + layout.box_bytes);
    auto data = SortedLegacyBucket(layout, kCounts);
    auto result = DrawingGeometryReader::ReadViewBuckets(data);
    ASSERT_TRUE(result.ok()) << result.error();
    const CachedDrawingView &view = result.value().at(0);
    EXPECT_TRUE(view.edges_are_sorted);
    std::set<int> visible;
    std::set<int> hidden;
    for (const Line3D &line : view.source_lines)
      (line.source_record_type == 0x33u ? hidden : visible)
          .insert(static_cast<int>(line.start.y));
    EXPECT_EQ(visible, (std::set<int>{0, 2, 3}));
    EXPECT_EQ(hidden, (std::set<int>{1, 4}));
    EXPECT_EQ(view.hatch_lines.size(), 3u);

    // With a wrong count, all lines are edges of unknown visibility.
    data[24u + 48u] = 2u;
    result = DrawingGeometryReader::ReadViewBuckets(data);
    ASSERT_TRUE(result.ok()) << result.error();
    EXPECT_FALSE(result.value().at(0).edges_are_sorted);
    EXPECT_EQ(result.value()[0].source_lines.size(), 8u);
    EXPECT_TRUE(result.value()[0].hatch_lines.empty());
  }
}

TEST(DrawingViewGeometryTest, DrawsSortedEdgesOfOlderVersions) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  constexpr std::array<uint32_t, 5> kCounts{0u, 0u, 0u, 1u, 0u};
  const auto cache = SortedLegacyBucket({false, 28u, 82u, 36u}, kCounts);
  const auto patterns = [&](uint8_t mode) {
    const auto result = DrawingGeometryReader::ReadCachedSheet(
        XmlBytes(kw), PlacementWithMode(mode), cache, {}, "A");
    EXPECT_TRUE(result.ok()) << result.error();
    std::vector<LinePattern> found;
    if (result.ok()) {
      for (const DrawingEntity &entity : result.value().entities) {
        if (const auto *line = std::get_if<Line2D>(&entity))
          found.push_back(line->style.pattern);
      }
    }
    return found;
  };
  EXPECT_EQ(patterns(1u), std::vector{LinePattern::kHidden});
  EXPECT_TRUE(patterns(2u).empty());
  // In shaded views only the faces tell what is hidden. There are none here.
  EXPECT_EQ(patterns(3u), std::vector{LinePattern::kSolid});
}

TEST(DrawingViewGeometryTest, DrawsSuppressedEdgesThatNoLineCovers) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  auto cache = UnnamedBucketFixture();
  AppendNumberedRecord(cache, 7u, 0.5, 0.6);
  const auto views = DrawingGeometryReader::ReadViewBuckets(cache);
  ASSERT_TRUE(views.ok()) << views.error();
  ASSERT_EQ(views.value().at(0).source_lines.size(), 1u);
  const Line3D drawn = views.value()[0].source_lines[0];
  EXPECT_EQ(views.value()[0].suppressed_lines.size(), 1u);
  // Below the edge of the fixture.
  AppendNumberedRecord(cache, 8u, drawn.start.x, drawn.end.x);

  const auto count = [&](uint8_t mode) {
    const auto result = DrawingGeometryReader::ReadCachedSheet(
        XmlBytes(kw), PlacementWithMode(mode), cache, {}, "A");
    EXPECT_TRUE(result.ok()) << result.error();
    std::size_t lines = 0u;
    if (result.ok()) {
      for (const DrawingEntity &entity : result.value().entities)
        lines += std::holds_alternative<Line2D>(entity) ? 1u : 0u;
    }
    return lines;
  };
  EXPECT_EQ(count(1u), 2u);
  // Where hidden edges are removed, the suppressed ones are hidden.
  EXPECT_EQ(count(2u), 1u);
}

TEST(DrawingViewGeometryTest, DrawsOutlineOfBreakOut) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  auto cache = UnnamedBucketFixture();
  cache.insert(cache.end(), {0x41, 3, 0, 0, 3, 0, 0, 0});
  for (const double value : {0.5, 0.0, 0.0, 0.6, 0.1, 0.0, 0.7, 0.0, 0.0})
    AppendF64(cache, value);
  const auto views = DrawingGeometryReader::ReadViewBuckets(cache);
  ASSERT_TRUE(views.ok()) << views.error();
  EXPECT_EQ(views.value().at(0).source_lines.size(), 1u);
  EXPECT_EQ(views.value().at(0).break_out_lines.size(), 2u);

  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), PlacementFixture("V"), cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 3u);
  const auto *outline = std::get_if<Line2D>(&result.value().entities[2]);
  ASSERT_NE(outline, nullptr);
  EXPECT_NEAR(outline->start.x, 0.16, 1e-12);
  EXPECT_NEAR(outline->start.y, 0.11, 1e-12);
  EXPECT_NEAR(outline->end.x, 0.17, 1e-12);
  EXPECT_EQ(outline->style.pattern, LinePattern::kSolid);
}

TEST(DrawingViewGeometryTest, DrawsCachedHatchOnce) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  auto cache = UnnamedBucketFixture();
  AppendNumberedRecord(cache, 0xFFFFFFFFu, 0.5, 0.6);
  AppendNumberedRecord(cache, 0xFFFFFFFFu, 0.6, 0.5);
  // A suppressed edge.
  AppendNumberedRecord(cache, 7u, 0.7, 0.8);
  const auto views = DrawingGeometryReader::ReadViewBuckets(cache);
  ASSERT_TRUE(views.ok()) << views.error();
  ASSERT_EQ(views.value().size(), 1u);
  EXPECT_EQ(views.value()[0].source_lines.size(), 1u);
  ASSERT_EQ(views.value()[0].hatch_lines.size(), 1u);
  EXPECT_EQ(views.value()[0].hatch_lines[0].start.x, 0.5);

  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), PlacementFixture("V"), cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *hatch = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(hatch, nullptr);
  EXPECT_NEAR(hatch->start.x, 0.15, 1e-12);
  EXPECT_NEAR(hatch->end.x, 0.16, 1e-12);
  EXPECT_EQ(hatch->style.source_line_weight, 0);
}

TEST(DrawingViewGeometryTest, UsesSuppressedEdgesOnlyInShadedViews) {
  // The edge does not fill the view. Scale and direction are unique.
  auto cache = UnnamedBucketFixture();
  ASSERT_EQ(cache[kRecordType], 0x21u);
  cache[kRecordType] = 0x01u;
  const ViewContents shaded = ReadView(3u, cache);
  EXPECT_EQ(shaded.lines, 1u);
  EXPECT_TRUE(shaded.missing.empty());

  const ViewContents removed = ReadView(2u, cache);
  EXPECT_EQ(removed.lines, 0u);
  EXPECT_EQ(removed.missing, std::vector<std::string>{"V"});
}

TEST(DrawingViewGeometryTest,
     RetainsSheetLeadersWithDifferentAttachmentDepths) {
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  AppendDisplayLine(display, {.22, .21, -.01}, {.25, .24, .002});
  const std::array<uint32_t, 1> ids{42u};
  auto result = DrawingGeometryReader::ReadDisplayListLines(display, {}, {},
                                                            .42, .297, ids);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_DOUBLE_EQ(result.value().front().start.x, .22);
  EXPECT_DOUBLE_EQ(result.value().front().end.y, .24);
}

TEST(DrawingViewGeometryTest, ReadsLegacyNoteObjectIdsWithinTheirOwnSheet) {
  std::vector<uint8_t> definition;
  AppendUtf16(definition, "A");
  AppendU32(definition, 42u);
  definition.insert(definition.end(), {0, 0, 0, 0, 0, 0, 0x50, 0x46});
  AppendUtf16(definition, "B");
  AppendU32(definition, 43u);
  definition.insert(definition.end(), {0, 0, 0, 0, 0, 0, 0x50, 0x46});
  const std::array<std::string, 2> sheets{"A", "B"};
  auto result =
      DrawingGeometryReader::ReadDisplayObjectIds(definition, sheets, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value(), std::vector<uint32_t>{42u});
}

TEST(DrawingViewGeometryTest, PreservesNativeBalloonFrameAndTextBaseline) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition(32u);
  SetF64(definition, 0u, .42);
  SetF64(definition, 8u, .297);
  AppendUtf16(definition, "A");
  AppendDefinitionObjectId(definition, 42u);
  AppendF64(definition, .28);
  AppendF64(definition, .19);
  AppendF64(definition, .04);
  definition.resize(definition.size() + 32u);
  AppendUtf16(definition, "2");
  AppendF64(definition, .30);
  AppendF64(definition, .20);
  AppendF64(definition, .04);
  definition.resize(definition.size() + 58u);
  AppendF64(definition, .003);
  AppendF64(definition, .004);
  AppendF64(definition, .28);
  AppendF64(definition, .19);
  AppendF64(definition, .04);
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  AppendDisplayLine(display, {.28, .19, 0}, {.298, .198, 0});
  AppendDisplayArc(display, {.302, .198, 0}, {.302, .198, 0}, {.30, .198, 0});
  AppendDisplayTextStyle(display, .003);
  AppendDisplayText(display, "2", {.299, .196, 0}, 0);
  auto result = DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                       {}, {}, "A", display);
  ASSERT_TRUE(result.ok()) << result.error();
  size_t texts = 0, frames = 0;
  for (const auto &entity : result.value().entities) {
    EXPECT_FALSE(std::holds_alternative<BomBalloon>(entity));
    if (const auto *text = std::get_if<TextAnnotation>(&entity)) {
      ++texts;
      EXPECT_EQ(text->text, "2");
      EXPECT_DOUBLE_EQ(text->origin.x, .299);
      EXPECT_NEAR(text->origin.y, .196 + .004 * .2234, 1e-12);
    }
    if (std::holds_alternative<Arc2D>(entity))
      ++frames;
  }
  EXPECT_EQ(texts, 1u);
  EXPECT_EQ(frames, 1u);
}

TEST(DrawingViewGeometryTest, PrefersCachedLabelsWithoutObjectId) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition(32u);
  SetF64(definition, 0u, .42);
  SetF64(definition, 8u, .297);
  AppendUtf16(definition, "A");
  for (const double value : {.28, .19, .04})
    AppendF64(definition, value);
  definition.resize(definition.size() + 32u);
  AppendUtf16(definition, "2");
  for (const double value : {.30, .20, .04})
    AppendF64(definition, value);
  definition.resize(definition.size() + 58u);
  for (const double value : {.003, .004, .28, .19, .04})
    AppendF64(definition, value);

  using Counts = std::array<std::size_t, 3>;
  const auto count = [&](bool with_leader, std::string_view label) {
    std::vector<uint8_t> display;
    AppendDisplayStrokeStyle(display, "CONTINUOUS", 0u);
    AppendDisplayLine(display, {.1, .1, 0}, {.2, .1, 0});
    if (with_leader)
      AppendDisplayLine(display, {.28, .19, 0}, {.298, .198, 0});
    if (!label.empty()) {
      AppendDisplayTextStyle(display, .003);
      AppendDisplayText(display, label, {.299, .196, 0}, 0);
    }
    AppendUtf16(display, "A");
    const auto result = DrawingGeometryReader::ReadCachedSheet(
        XmlBytes(kw), definition, {}, {}, "A", display);
    EXPECT_TRUE(result.ok()) << result.error();
    Counts counts{};
    if (result.ok()) {
      for (const DrawingEntity &entity : result.value().entities) {
        counts[0] += std::holds_alternative<BomBalloon>(entity) ? 1u : 0u;
        counts[1] += std::holds_alternative<TextAnnotation>(entity) ? 1u : 0u;
        counts[2] += std::holds_alternative<Line2D>(entity) ? 1u : 0u;
      }
    }
    return counts;
  };
  EXPECT_EQ(count(true, "2"), (Counts{0u, 1u, 2u}));
  // No leader is made up for a symbol that has none, or for other records.
  EXPECT_EQ(count(false, "2"), (Counts{0u, 1u, 1u}));
  EXPECT_EQ(count(false, "3"), (Counts{0u, 1u, 1u}));
  // Without cached texts, the Definition is the only source.
  EXPECT_EQ(count(true, ""), (Counts{1u, 0u, 2u}));
}

TEST(DrawingViewGeometryTest, LeavesOutFormatTextOnHiddenLayer) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/></Keywords>";
  for (const uint32_t state : {0u, 3u}) {
    std::vector<uint8_t> definition(32u, 0u);
    SetF64(definition, 0u, 0.297);
    SetF64(definition, 8u, 0.210);
    AppendUtf16(definition, "A");
    AppendSheetFormatNote(definition, "TITLE", 0.02, 0.02, "Arial", 0.002);
    AppendLayerStates(definition, std::array{state});
    std::vector<uint8_t> display;
    AppendDisplayStrokeStyle(display, "CONTINUOUS", 0u, 0u);
    AppendDisplayTextStyle(display, 0.002);
    AppendDisplayText(display, "TITLE", {0.02, 0.02, 0}, 0);
    AppendDisplayStrokeStyle(display, "CONTINUOUS", 0u);
    AppendDisplayText(display, "OTHER", {0.1, 0.05, 0}, 0);
    AppendUtf16(display, "A");
    const auto result = DrawingGeometryReader::ReadCachedSheet(
        XmlBytes(kw), definition, {}, {}, "A", display);
    ASSERT_TRUE(result.ok()) << result.error();
    EXPECT_EQ(result.value().entities.size(), state == 0u ? 1u : 2u);
  }
}

TEST(DrawingViewGeometryTest, LeavesOutBalloonOnHiddenLayer) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition(32u);
  SetF64(definition, 0u, .42);
  SetF64(definition, 8u, .297);
  AppendUtf16(definition, "A");
  AppendDefinitionObjectId(definition, 42u);
  for (const double value : {.28, .19, .04})
    AppendF64(definition, value);
  definition.resize(definition.size() + 32u);
  AppendUtf16(definition, "2");
  for (const double value : {.30, .20, .04})
    AppendF64(definition, value);
  definition.resize(definition.size() + 58u);
  for (const double value : {.003, .004, .28, .19, .04})
    AppendF64(definition, value);
  AppendLayerStates(definition, std::array{0u});
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  AppendDisplayTextStyle(display, .003);
  AppendDisplayStrokeStyle(display, "CONTINUOUS", 0u, 0u);
  AppendDisplayText(display, "2", {.299, .196, 0}, 0);
  AppendDisplayArc(display, {.302, .198, 0}, {.302, .198, 0}, {.30, .198, 0});
  // The leader has no layer. The last line does not belong to the balloon.
  AppendDisplayStrokeStyle(display, "CONTINUOUS", 0u);
  AppendDisplayLine(display, {.298, .198, 0}, {.28, .19, 0});
  AppendDisplayLine(display, {.1, .1, 0}, {.2, .1, 0});

  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), definition, {}, {}, "A", display);

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 1u);
  const auto *line = std::get_if<Line2D>(&result.value().entities.front());
  ASSERT_NE(line, nullptr);
  EXPECT_DOUBLE_EQ(line->start.x, .1);
}

TEST(DrawingViewGeometryTest, ReadsCachedTextsOfAllReleases) {
  const std::array<uint32_t, 1> ids{42u};
  // The last size does not fit the number of characters.
  for (const uint32_t fixed_bytes : {98u, 114u, 130u, 138u, 146u, 141u}) {
    std::vector<uint8_t> display;
    AppendDisplayObjectReference(display, 42u);
    AppendDisplayText(display, "12.5", {.10, .20, 0}, 0, fixed_bytes);
    const auto result = DrawingGeometryReader::ReadDisplayListText(
        display, {}, {}, .42, .297, ids);
    ASSERT_TRUE(result.ok()) << result.error();
    ASSERT_EQ(result.value().size(), fixed_bytes == 141u ? 0u : 1u);
    if (!result.value().empty()) {
      EXPECT_EQ(result.value().front().text, "12.5");
    }
  }
}

TEST(DrawingViewGeometryTest, ReadsSmallerCommandsOfOldReleases) {
  const std::array<uint32_t, 1> ids{42u};
  std::vector<uint8_t> display;
  const auto resize = [&](std::size_t command, uint32_t less) {
    display[command] = static_cast<uint8_t>(display[command] - less);
  };
  AppendDisplayObjectReference(display, 42u);
  std::size_t command = display.size();
  AppendDisplayStrokeStyle(display, "CENTER", 1u);
  resize(command, 12u);
  command = display.size();
  AppendDisplayLine(display, {.1, .1, 0}, {.2, .1, 0});
  resize(command, 8u);
  command = display.size();
  AppendDisplayArc(display, {.2, .1, 0}, {.2, .1, 0}, {.1, .1, 0});
  resize(command, 8u);
  command = display.size();
  AppendDisplayTextStyle(display, .004);
  resize(command, 16u);
  AppendDisplayText(display, "12.5", {.10, .20, 0}, 0, 98u);

  const auto lines = DrawingGeometryReader::ReadDisplayListLines(
      display, {}, {}, .42, .297, ids);
  ASSERT_TRUE(lines.ok()) << lines.error();
  ASSERT_EQ(lines.value().size(), 1u);
  EXPECT_EQ(lines.value().front().style.pattern, LinePattern::kCenter);
  EXPECT_EQ(lines.value().front().style.source_line_weight, 1);
  const auto arcs = DrawingGeometryReader::ReadDisplayListArcs(
      display, {}, {}, .42, .297, ids);
  ASSERT_TRUE(arcs.ok()) << arcs.error();
  EXPECT_EQ(arcs.value().size(), 1u);
  const auto texts = DrawingGeometryReader::ReadDisplayListText(
      display, {}, {}, .42, .297, ids);
  ASSERT_TRUE(texts.ok()) << texts.error();
  ASSERT_EQ(texts.value().size(), 1u);
  EXPECT_DOUBLE_EQ(texts.value().front().height, .004);
  EXPECT_EQ(texts.value().front().font_family, "SWTxt");
}

// Versions 2800 and 3100 have no layer, and version 2800 has a shorter text.
TEST(DrawingViewGeometryTest, ReadsCommandsOfOldestReleases) {
  const std::array<uint32_t, 1> ids{42u};
  for (const bool oldest : {false, true}) {
    std::vector<uint8_t> display;
    AppendDisplayObjectReference(display, 42u);
    AppendU32(display, 26u + 2u * 6u);
    AppendU32(display, 12u);
    AppendU32(display, 0x000000FFu);
    AppendU32(display, 1u);
    AppendUtf16(display, "CENTER");
    std::size_t command = display.size();
    AppendDisplayLine(display, {.1, .1, 0}, {.2, .1, 0});
    display[command] = 64u;
    command = display.size();
    AppendDisplayArc(display, {.2, .1, 0}, {.2, .1, 0}, {.1, .1, 0});
    display[command] = 112u;
    const uint32_t hidden[] = {32u, 9u, 5u, 5u, 0u, 3u, 0u, 32u};
    for (const uint32_t value : hidden)
      AppendU32(display, value);
    AppendDisplayLine(display, {.1, .2, 0}, {.2, .2, 0});
    command = display.size();
    AppendDisplayTextStyle(display, .004);
    display[command] = static_cast<uint8_t>(display[command] - 24u);
    command = display.size();
    AppendDisplayText(display, "12.5", {.10, .20, 0}, .5, 74u);
    if (oldest) {
      display[command] = 66u + 10u * 4u;
      const auto field = display.begin() + static_cast<std::ptrdiff_t>(command);
      display.erase(field + 32, field + 36);
    }

    const auto lines = DrawingGeometryReader::ReadDisplayListLines(
        display, {}, {}, .42, .297, ids);
    ASSERT_TRUE(lines.ok()) << lines.error();
    ASSERT_EQ(lines.value().size(), 2u);
    EXPECT_EQ(lines.value()[0].style.pattern, LinePattern::kCenter);
    EXPECT_EQ(lines.value()[0].style.rgb, 0xFF0000u);
    EXPECT_EQ(lines.value()[1].style.pattern, LinePattern::kHidden);
    const auto arcs = DrawingGeometryReader::ReadDisplayListArcs(
        display, {}, {}, .42, .297, ids);
    ASSERT_TRUE(arcs.ok()) << arcs.error();
    EXPECT_EQ(arcs.value().size(), 1u);
    const auto texts = DrawingGeometryReader::ReadDisplayListText(
        display, {}, {}, .42, .297, ids);
    ASSERT_TRUE(texts.ok()) << texts.error();
    ASSERT_EQ(texts.value().size(), 1u);
    EXPECT_EQ(texts.value().front().text, "12.5");
    EXPECT_DOUBLE_EQ(texts.value().front().rotation_radians, .5);
    EXPECT_DOUBLE_EQ(texts.value().front().height, .004);
  }
}

// A text up to version 2200 at (x, y).
void AppendOldestText(std::vector<uint8_t> &data, std::string_view text,
                      double x, double y, double height, uint32_t alignment) {
  AppendU32(data, 130u + 6u * static_cast<uint32_t>(text.size()));
  AppendU32(data, 7u);
  for (const double value : {x, y, 0.0, height, 0.0})
    AppendF64(data, value);
  AppendU32(data, alignment);
  AppendU32(data, 0u);
  AppendUtf16(data, text);
}

TEST(DrawingViewGeometryTest, ReadsTextsOfOldestVersions) {
  const std::array<uint32_t, 1> ids{42u};
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  AppendDisplayTextStyle(display, .003);
  AppendOldestText(display, "TOP\r\nLOW\r\n", .10, .20, .010, 0u);
  AppendOldestText(display, "ONE\r\nTWO", .20, .20, .010, 1u);
  // Tables have no valid height.
  AppendOldestText(display, "MID", .30, .20, 1e5, 5u);
  AppendOldestText(display, "<MOD-DIAM>", .10, .10, .004, 1u);
  // Neither an unknown alignment nor a wrong size is a text.
  AppendOldestText(display, "BAD", .30, .10, .004, 9u);
  const std::size_t damaged = display.size();
  AppendOldestText(display, "BAD", .30, .10, .004, 0u);
  ++display[damaged];

  const auto texts = DrawingGeometryReader::ReadDisplayListText(
      display, {}, {}, .42, .297, ids);
  ASSERT_TRUE(texts.ok()) << texts.error();
  std::map<std::string, TextAnnotation> found;
  for (const TextAnnotation &text : texts.value())
    found.emplace(text.text, text);
  ASSERT_EQ(found.size(), 5u);
  ASSERT_EQ(texts.value().size(), 5u);
  EXPECT_NEAR(found.at("TOP").origin.y, .195, 1e-12);
  EXPECT_NEAR(found.at("LOW").origin.y, .190, 1e-12);
  EXPECT_NEAR(found.at("ONE").origin.y, .205, 1e-12);
  EXPECT_NEAR(found.at("TWO").origin.y, .200, 1e-12);
  EXPECT_NEAR(found.at("MID").origin.y, .196, 1e-12);
  EXPECT_EQ(found.at("MID").anchor, TextAnchor::kMiddle);
  EXPECT_DOUBLE_EQ(found.at("TOP").height, .003);

  const auto symbols = DrawingGeometryReader::ReadDisplayListSymbols(
      display, {}, {}, .42, .297, ids);
  ASSERT_TRUE(symbols.ok()) << symbols.error();
  EXPECT_EQ(symbols.value().arcs.size(), 1u);
  EXPECT_TRUE(symbols.value().unknown.empty());
}

TEST(DrawingViewGeometryTest, ReadsLayerOfVersion3800) {
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  AppendU32(display, 42u + 2u * 6u);
  AppendU32(display, 12u);
  AppendU32(display, 0u);
  AppendU32(display, 1u);
  AppendU32(display, 7u);
  AppendU32(display, 0u);
  AppendUtf16(display, "CENTER");
  AppendDisplayLine(display, {.1, .1, 0}, {.2, .1, 0});
  const std::array<uint32_t, 1> ids{42u};
  const std::array<uint32_t, 1> hidden{7u};
  const auto all = DrawingGeometryReader::ReadDisplayListLines(display, {}, {},
                                                               .42, .297, ids);
  ASSERT_TRUE(all.ok()) << all.error();
  ASSERT_EQ(all.value().size(), 1u);
  EXPECT_EQ(all.value().front().style.pattern, LinePattern::kCenter);
  const auto visible = DrawingGeometryReader::ReadDisplayListLines(
      display, {}, {}, .42, .297, ids, {}, {}, hidden);
  ASSERT_TRUE(visible.ok()) << visible.error();
  EXPECT_TRUE(visible.value().empty());
}

// A sheet or view as in the Definition of versions 2800 and 3100: flags, ID and
// the first object inside follow the name.
void SetDefinitionObject(std::vector<uint8_t> &data, std::size_t name_end,
                         uint8_t flag, uint8_t id, uint8_t inner_class) {
  data[name_end + 7u] = flag;
  data[name_end + 8u] = id;
  data[name_end + 12u] = 1u;
  const std::array<uint8_t, 10> inner{inner_class, 0x81, 0x09, 0x89, 0xFF,
                                      0xFE,        0xFF, 1u,   'I',  0u};
  std::copy(inner.begin(), inner.end(),
            data.begin() + static_cast<std::ptrdiff_t>(name_end + 14u));
}

std::vector<uint8_t> OldDefinition(std::size_t sheet_count = 1u) {
  std::vector<uint8_t> definition;
  AppendDrawingSheetClass(definition);
  // Each sheet has a template.
  for (std::size_t index = 0; index < 2u * sheet_count; ++index) {
    definition.insert(definition.end(), {0x09, 0x89});
    AppendUtf16(definition, index == 0u ? "A" : "B");
    const std::size_t end = definition.size();
    definition.resize(end + 40u, 0u);
    SetDefinitionObject(definition, end, 0x80u, 2u, 0x10u);
    // The height and width of the paper.
    AppendF64(definition, 0.210);
    AppendF64(definition, 0.297);
    definition.resize(definition.size() + 16u, 0u);
  }
  // Also has an object inside, but is no view.
  definition.insert(definition.end(), {0x09, 0x89});
  AppendUtf16(definition, "Feature");
  std::size_t end = definition.size();
  definition.resize(end + 40u, 0u);
  SetDefinitionObject(definition, end, 0u, 3u, 0x12u);

  constexpr std::string_view view_class("moAbsoluteView\0\0", 16u);
  definition.insert(definition.end(), view_class.begin(), view_class.end());
  for (const std::string_view name : {"V", "W"}) {
    auto view =
        name == "V"
            ? PlacementFixture(name)
            : PlacementFixture(name, {1, 0, 0, 0, 0, -1, 0, 1, 0}, 0.15);
    SetDefinitionObject(view, 8u, 0u, name == "V" ? 20u : 21u, 0x11u);
    definition.insert(definition.end(), view.begin(), view.end());
  }
  return definition;
}

TEST(DrawingViewGeometryTest, ReadsDrawingWithoutKeyWordsAndVbLists) {
  // The caches of the views are between the annotations.
  std::vector<uint8_t> display;
  AppendDisplayLine(display, {.01, .01, 0}, {.02, .01, 0});
  AppendUtf16(display, "A-Active");
  auto cache = UnnamedBucketFixture();
  display.insert(display.end(), cache.begin(), cache.end());
  AppendDisplayLine(display, {.01, .02, 0}, {.02, .02, 0});
  cache = UnnamedBucketFixture({0, 1, 0});
  constexpr std::ptrdiff_t kClassBytes = 24;
  cache.erase(cache.begin(), cache.begin() + kClassBytes);
  cache[40u] = 25u;
  display.insert(display.end(), {0x1D, 0x80});
  display.insert(display.end(), cache.begin(), cache.end());
  AppendDisplayLine(display, {.01, .03, 0}, {.02, .03, 0});

  const auto result = DrawingGeometryReader::ReadCachedSheet(
      {}, OldDefinition(), {}, {}, "", display);
  ASSERT_TRUE(result.ok()) << result.error();
  const DrawingSheetGeometry &sheet = result.value();
  EXPECT_EQ(sheet.name, "A");
  EXPECT_EQ(sheet.sheet_count, 1u);
  EXPECT_TRUE(sheet.views_without_edges.empty());
  std::set<std::pair<int, int>> starts;
  for (const DrawingEntity &entity : sheet.entities) {
    const auto *line = std::get_if<Line2D>(&entity);
    ASSERT_NE(line, nullptr);
    starts.emplace(static_cast<int>(std::lround(line->start.x * 1000.0)),
                   static_cast<int>(std::lround(line->start.y * 1000.0)));
  }
  EXPECT_EQ(starts, (std::set<std::pair<int, int>>{
                        {10, 10}, {10, 20}, {10, 30}, {120, 100}, {170, 70}}));

  EXPECT_FALSE(DrawingGeometryReader::ReadCachedSheet({}, OldDefinition(), {},
                                                      {}, "X", display)
                   .ok());
  // It is not known to which sheet each view belongs.
  EXPECT_FALSE(DrawingGeometryReader::ReadCachedSheet({}, OldDefinition(2u), {},
                                                      {}, "", display)
                   .ok());
  EXPECT_FALSE(
      DrawingGeometryReader::ReadCachedSheet({}, {}, {}, {}, "", display).ok());
}

TEST(DrawingViewGeometryTest, FindsOldViewBehindItsSections) {
  auto definition = OldDefinition();
  // The model of the section has no ID, and the section has flags.
  std::vector<uint8_t> sections;
  for (const auto &[name, flag, id] :
       {std::tuple{"Cut", uint8_t{0}, uint8_t{0}},
        std::tuple{"Section", uint8_t{0x40}, uint8_t{7}}}) {
    sections.insert(sections.end(), {0x09, 0x89});
    AppendUtf16(sections, name);
    const std::size_t end = sections.size();
    sections.resize(end + 40u, 0u);
    SetDefinitionObject(sections, end, flag, id, 0x13u);
  }
  constexpr std::string_view kViewClass = "moAbsoluteView";
  const auto view_class = std::search(definition.begin(), definition.end(),
                                      kViewClass.begin(), kViewClass.end());
  ASSERT_NE(view_class, definition.end());
  const auto behind_class = definition.insert(view_class + kViewClass.size(),
                                              sections.begin(), sections.end());
  constexpr std::array<uint8_t, 6> kClassHeader = {
      0xFF, 0xFF, 0x01, 0x00, kViewClass.size(), 0x00};
  definition.insert(behind_class - kViewClass.size(), kClassHeader.begin(),
                    kClassHeader.end());

  std::vector<uint8_t> display;
  AppendDisplayLine(display, {.01, .01, 0}, {.02, .01, 0});
  AppendUtf16(display, "A-Active");
  const auto cache = UnnamedBucketFixture();
  display.insert(display.end(), cache.begin(), cache.end());
  const auto result = DrawingGeometryReader::ReadCachedSheet({}, definition, {},
                                                             {}, "", display);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().views_without_edges,
            (std::vector<std::string>{"W"}));
  EXPECT_EQ(result.value().entities.size(), 2u);
}

TEST(DrawingViewGeometryTest, ReadsBoldCachedNoteStyle) {
  std::vector<uint8_t> display;
  AppendDisplayObjectReference(display, 42u);
  const auto style_start = display.size();
  AppendDisplayTextStyle(display, .003);
  display[style_start + 36u] = 8u;
  AppendDisplayText(display, "Instruction", {.10, .20, 0}, 0);
  const std::array<uint32_t, 1> ids{42u};
  auto result = DrawingGeometryReader::ReadDisplayListText(display, {}, {}, .42,
                                                           .297, ids);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_TRUE(result.value().front().bold);
}

TEST(DrawingViewGeometryTest, DoesNotGuessBetweenPlacementsWithSameSignature) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
      "<View Name=\"V\"/><View Name=\"W\"/></Sheet></Keywords>";
  auto definition = PlacementFixture("V");
  auto other = PlacementFixture("W");
  definition.insert(definition.end(), other.begin(), other.end());
  const auto cache = UnnamedBucketFixture();
  const std::string tables =
      "<Tables><Table SheetName=\"A\"><GridLines><Line>"
      "<StartPt X=\"0.01\" Y=\"0.02\"/><EndPt X=\"0.03\" Y=\"0.04\"/>"
      "</Line></GridLines></Table></Tables>";
  auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), definition, cache, XmlBytes(tables), "A");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 1u);
  const auto *line = std::get_if<Line2D>(&result.value().entities.front());
  ASSERT_NE(line, nullptr);
  EXPECT_DOUBLE_EQ(line->start.x, 0.01);
  EXPECT_DOUBLE_EQ(line->start.y, 0.02);
  // The sheet names the views it could not draw.
  EXPECT_EQ(result.value().views_without_edges,
            (std::vector<std::string>{"V", "W"}));
}

TEST(DrawingViewGeometryTest, DoesNotTruncateBucketAtUnframedClassMarker) {
  auto data = UnnamedBucketFixture();
  data.insert(data.end(), {255, 255, 1, 0, 0, 0, 0, 0});
  data.insert(data.end(), {0x21, 3, 0, 0, 2, 0, 0, 0});
  for (double value : {0.5, 0.0, 0.1, 0.6, 0.0, 0.2})
    AppendF64(data, value);
  AppendUtf16(data, "part@V");
  auto result = DrawingGeometryReader::ReadViewBuckets(data);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_EQ(result.value().front().name, "V");
  EXPECT_EQ(result.value().front().source_lines.size(), 2u);
}

TEST(DrawingViewGeometryTest,
     RetainsCachedSheetTextStyleWithoutInlineOverride) {
  std::vector<uint8_t> display;
  AppendDisplayTextStyle(display, 0.0025);
  AppendDisplayText(display, "TITLE", {0.1, 0.05, 0}, 0);
  AppendUtf16(display, "A");
  const std::array<std::string, 1> sheets{"A"};
  auto result = DrawingGeometryReader::ReadDisplayListText(
      display, {}, {}, 0.297, 0.210, {}, sheets, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_DOUBLE_EQ(result.value().front().height, 0.0025);
}

TEST(DrawingViewGeometryTest, ReadsArialPointSizeAndHonorsLaterStyleOverride) {
  std::vector<uint8_t> display;
  AppendU32(display, 108u);
  AppendU32(display, 10u);
  AppendF64(display, -1.0);
  AppendU32(display, 8u);
  display.resize(40u, 0u);
  AppendUtf16(display, "Arial");
  AppendDisplayText(display, "POINTS", {0.1, 0.05, 0}, 0);
  AppendDisplayTextStyle(display, 0.002);
  AppendDisplayText(display, "METRES", {0.1, 0.06, 0}, 0);
  AppendUtf16(display, "A");
  const std::array<std::string, 1> sheets{"A"};
  auto result = DrawingGeometryReader::ReadDisplayListText(
      display, {}, {}, 0.297, 0.210, {}, sheets, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 2u);
  EXPECT_NEAR(result.value()[0].height, 8.0 * 0.0254 / 72.0 * 0.75, 1e-12);
  EXPECT_EQ(result.value()[0].font_family, "Arial");
  EXPECT_DOUBLE_EQ(result.value()[1].height, 0.002);
  EXPECT_EQ(result.value()[1].font_family, "SWTxt");
}

TEST(DrawingViewGeometryTest, ReadsHeightOfLargeNotes) {
  const auto height = [](uint32_t points) {
    std::vector<uint8_t> display;
    AppendInlinePointTextStyle(display, points);
    AppendDisplayText(display, "LARGE", {0.1, 0.05, 0}, 0);
    AppendUtf16(display, "A");
    const std::array<std::string, 1> sheets{"A"};
    const auto result = DrawingGeometryReader::ReadDisplayListText(
        display, {}, {}, 0.297, 0.210, {}, sheets, "A");
    return result.ok() && result.value().size() == 1u
               ? result.value().front().height
               : 0.0;
  };
  EXPECT_NEAR(height(100u), 100.0 * 0.0254 / 72.0 * 0.75, 1e-12);
  // This cannot be a number of points, so the default remains.
  EXPECT_DOUBLE_EQ(height(100000u), 0.0025);
}

TEST(DrawingViewGeometryTest, RejectsNumericTableCellWithoutBalloonMetrics) {
  std::vector<uint8_t> data;
  AppendUtf16(data, "A");
  AppendF64(data, 0.08);
  AppendF64(data, 0.09);
  AppendF64(data, 0.0);
  data.resize(data.size() + 64u, 0u);
  AppendUtf16(data, "1");
  AppendF64(data, 0.1);
  AppendF64(data, 0.1);
  AppendF64(data, 0.0);
  AppendF64(data, 0.08);
  AppendF64(data, 0.09);
  AppendF64(data, 0.0);
  const std::array<std::string, 1> sheets{"A"};
  auto result = DrawingGeometryReader::ReadLegacyBomBalloons(data, sheets, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().empty());
}

TEST(DrawingViewGeometryTest, ReadsBalloonAfterLongFirstClassHeader) {
  std::vector<uint8_t> data;
  AppendUtf16(data, "A");
  AppendF64(data, 0.08);
  AppendF64(data, 0.09);
  AppendF64(data, 0.0);
  data.resize(data.size() + 2600u, 0u);
  AppendUtf16(data, "3");
  AppendF64(data, 0.1);
  AppendF64(data, 0.1);
  AppendF64(data, 0.0);
  data.resize(data.size() + 58u, 0u);
  AppendF64(data, 0.003);
  AppendF64(data, 0.004);
  AppendF64(data, 0.08);
  AppendF64(data, 0.09);
  AppendF64(data, 0.0);
  const std::array<std::string, 1> sheets{"A"};
  auto result = DrawingGeometryReader::ReadLegacyBomBalloons(data, sheets, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_EQ(result.value().front().text, "3");
  EXPECT_DOUBLE_EQ(result.value().front().leader_anchor.x, 0.08);
  EXPECT_DOUBLE_EQ(result.value().front().text_height_m, 0.003);
}

std::vector<uint8_t> LegacyViewBucket(double scale) {
  std::vector<uint8_t> vb = {0x01, 0x00, 0x00, 0x00, 0xFF, 0xFF,
                             0x01, 0x00, 0x0E, 0x00};
  constexpr std::string_view cls = "uiViewBucket_c";
  vb.insert(vb.end(), cls.begin(), cls.end());
  AppendF64(vb, 0.0);
  AppendF64(vb, 0.0);
  AppendF64(vb, 1.0);
  AppendU64(vb, 0u);
  AppendF64(vb, scale);
  vb.insert(vb.end(), {0x19, 0x00});
  return vb;
}

void AppendLegacyEdge(std::vector<uint8_t> &vb, bool float32,
                      uint32_t component, uint32_t tangent,
                      const std::vector<Vec3> &points, uint32_t curve_type,
                      uint32_t value_count, uint32_t style) {
  AppendU32(vb, component);
  AppendU32(vb, tangent);
  AppendU32(vb, static_cast<uint32_t>(points.size()));
  for (const Vec3 &point : points)
    for (const double value : {point.x, point.y, point.z}) {
      if (float32)
        AppendF32(vb, static_cast<float>(value));
      else
        AppendF64(vb, value);
    }
  vb.push_back(0u);
  AppendU32(vb, curve_type);
  AppendU32(vb, value_count);
  for (uint32_t index = 0; index < value_count; ++index)
    AppendF64(vb, 0.25);
  if (value_count != 0u)
    AppendU32(vb, 0u);
  AppendU32(vb, style);
  AppendU32(vb, 0u);
  AppendU32(vb, 0xFFFFFFFFu);
}

TEST(DrawingViewGeometryTest, ReadsAllLegacyViewBucketEdges) {
  for (const bool float32 : {false, true}) {
    auto vb = LegacyViewBucket(2.0);
    // A line, a circle of a later component and a tangent ellipse without style.
    AppendLegacyEdge(vb, float32, 1u, 0u, {{0, 0, 0}, {0.5, 0, 0}}, 0u, 0u,
                     0x166u);
    vb.insert(vb.end(), 8u, 0u);
    AppendLegacyEdge(vb, float32, 55u, 0u,
                     {{0, 0, 0}, {0, 0.25, 0}, {0, 0.5, 0.125}}, 1u, 12u,
                     0x66u);
    vb.insert(vb.end(), 5u, 0u);
    AppendLegacyEdge(vb, float32, 2u, 1u, {{0, 0, 0}, {-0.5, 0.25, 0}}, 2u,
                     17u, 0u);
    AppendUtf16(vb, "part@Zeichenansicht1");

    const auto views = DrawingGeometryReader::ReadViewBuckets(vb);
    ASSERT_TRUE(views.ok()) << views.error();
    ASSERT_EQ(views.value().size(), 1u);
    const auto &view = views.value()[0];
    EXPECT_EQ(view.name, "Zeichenansicht1");
    ASSERT_EQ(view.source_lines.size(), 4u);
    ASSERT_EQ(view.geometry.entities.size(), 4u);
    EXPECT_EQ(view.source_lines[0].end.x, 0.5);
    EXPECT_EQ(view.source_lines[2].end.y, 0.5);
    EXPECT_EQ(view.source_lines[2].end.z, 0.125);
    EXPECT_EQ(view.source_lines[3].end.x, -0.5);
    EXPECT_EQ(view.source_lines[0].source_record_type, 0x21u);
    EXPECT_EQ(view.source_lines[2].source_record_type, 0x21u);
    EXPECT_EQ(view.source_lines[3].source_record_type, 0x23u);
    const auto *line = std::get_if<Line2D>(&view.geometry.entities[0]);
    ASSERT_NE(line, nullptr);
    EXPECT_DOUBLE_EQ(std::abs(line->end.x - line->start.x), 0.25);
    EXPECT_EQ(line->style.pattern, LinePattern::kSolid);
  }
}

// The bytes before a record look like a header, too. The real header must not
// become a point near the origin.
TEST(DrawingViewGeometryTest, SkipsChanceHeaderBeforeLegacyEdge) {
  auto vb = LegacyViewBucket(1.0);
  AppendU32(vb, 0u);
  AppendU32(vb, 0u);
  AppendU32(vb, 4u);
  AppendLegacyEdge(vb, true, 1u, 1u,
                   {{0.5, 0.5, 0}, {0.5, 0.75, 0}, {0.75, 0.75, 0}}, 1u, 12u,
                   0x66u);
  const auto views = DrawingGeometryReader::ReadViewBuckets(vb);
  ASSERT_TRUE(views.ok()) << views.error();
  ASSERT_EQ(views.value().size(), 1u);
  const auto &lines = views.value()[0].source_lines;
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0].start.x, 0.5);
  EXPECT_EQ(lines[0].end.y, 0.75);
  EXPECT_EQ(lines[1].end.x, 0.75);
  EXPECT_EQ(lines[0].source_record_type, 0x23u);
}

TEST(DrawingViewGeometryTest, SkipsChanceHeaderBeforeLegacyEdgeInFloat64) {
  // The header with one more point is as long as a point before the real one.
  auto vb = LegacyViewBucket(1.0);
  AppendU32(vb, 0u);
  AppendU32(vb, 0u);
  AppendU32(vb, 4u);
  vb.insert(vb.end(), 12u, uint8_t{0});
  AppendLegacyEdge(vb, false, 1u, 1u,
                   {{0.5, 0.5, 0}, {0.5, 0.75, 0}, {0.75, 0.75, 0}}, 1u, 12u,
                   0x66u);
  const auto views = DrawingGeometryReader::ReadViewBuckets(vb);
  ASSERT_TRUE(views.ok()) << views.error();
  ASSERT_EQ(views.value().size(), 1u);
  const auto &lines = views.value()[0].source_lines;
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0].start.x, 0.5);
  EXPECT_EQ(lines[1].end.x, 0.75);
}

// The curve of a circular edge can look like the header of the next view, apart
// from the scale.
TEST(DrawingViewGeometryTest, DoesNotTakeUnitVectorOfCurveForView) {
  const auto count = [](double scale) {
    auto vb = LegacyViewBucket(1.0);
    AppendLegacyEdge(vb, true, 1u, 0u, {{0, 0, 0}, {0.5, 0, 0}}, 0u, 0u, 1u);
    vb.insert(vb.end(), {0x01, 0x80});
    for (const double value : {0.0, 0.0, 1.0, 0.0, scale})
      AppendF64(vb, value);
    vb.insert(vb.end(), {0x19, 0x00});
    AppendLegacyEdge(vb, true, 1u, 0u, {{0, 1, 0}, {0.5, 1, 0}}, 0u, 0u, 1u);
    const auto views = DrawingGeometryReader::ReadViewBuckets(vb);
    EXPECT_TRUE(views.ok()) << views.error();
    return views.ok() ? views.value().size() : 0u;
  };
  EXPECT_EQ(count(2.0), 2u);
  EXPECT_EQ(count(2e-312), 1u);
}

TEST(DrawingViewGeometryTest, SkipsEmptyEntriesBeforeFirstView) {
  auto cache = UnnamedBucketFixture();
  cache.insert(cache.begin() + 4, 4u, uint8_t{0});
  cache[0] = 3u;
  const auto views = DrawingGeometryReader::ReadViewBuckets(cache);
  ASSERT_TRUE(views.ok()) << views.error();
  EXPECT_EQ(views.value().size(), 1u);

  // There cannot be more empty entries than entries.
  cache[0] = 1u;
  EXPECT_FALSE(DrawingGeometryReader::ReadViewBuckets(cache).ok());
  cache[0] = 3u;
  cache[6] = 1u;
  EXPECT_FALSE(DrawingGeometryReader::ReadViewBuckets(cache).ok());
  EXPECT_FALSE(DrawingGeometryReader::ReadViewBuckets(
                   std::span<const uint8_t>(cache).first(8u))
                   .ok());
}

// Up to version 2200, the edges end with their style.
TEST(DrawingViewGeometryTest, ReadsEdgeListsOfOldestVersions) {
  auto vb = LegacyViewBucket(1.0);
  AppendU32(vb, 100u);
  vb.resize(vb.size() + 2u, 0u);
  double y = 0.0;
  for (const uint32_t count : {1u, 1u, 2u, 1u, 1u}) {
    AppendU32(vb, count);
    for (uint32_t index = 0u; index < count; ++index, y += 1.0) {
      AppendU32(vb, 7u);
      AppendLegacyEdge(vb, true, 1u, 0u, {{0, y, 0}, {0.5, y, 0}}, 0u, 0u,
                       0x66u);
      vb.resize(vb.size() - 8u);
    }
  }
  const auto views = DrawingGeometryReader::ReadViewBuckets(vb);
  ASSERT_TRUE(views.ok()) << views.error();
  ASSERT_EQ(views.value().size(), 1u);
  const CachedDrawingView &view = views.value()[0];
  EXPECT_TRUE(view.edges_are_sorted);
  EXPECT_EQ(view.source_lines.size(), 5u);
  EXPECT_EQ(std::count_if(view.source_lines.begin(), view.source_lines.end(),
                          [](const Line3D &line) {
                            return line.source_record_type == 0x33u;
                          }),
            2);
  EXPECT_EQ(view.hatch_lines.size(), 1u);

  // Without all lists, nothing tells the edges from other bytes.
  vb.resize(vb.size() - 20u);
  EXPECT_FALSE(DrawingGeometryReader::ReadViewBuckets(vb).ok());
}

TEST(DrawingViewGeometryTest, ReadsLongLegacyPolyline) {
  auto vb = LegacyViewBucket(1.0);
  std::vector<Vec3> points;
  for (int index = 0; index <= 300; ++index)
    points.push_back({index / 1024.0, 0.0, 0.0});
  AppendLegacyEdge(vb, false, 1u, 0u, points, 0u, 0u, 0x66u);
  const auto views = DrawingGeometryReader::ReadViewBuckets(vb);
  ASSERT_TRUE(views.ok()) << views.error();
  EXPECT_EQ(views.value().at(0).source_lines.size(), 300u);
}

void AppendCurrentEdge(std::vector<uint8_t> &vb, uint8_t type, double x) {
  vb.insert(vb.end(), {type, 0x03, 0x00, 0x00});
  AppendU32(vb, 2u);
  for (const double value : {0.0, 0.0, 0.0, x, 0.5, 0.0})
    AppendF64(vb, value);
}

TEST(DrawingViewGeometryTest, UsesTheViewBucketFormatWithMoreEdges) {
  // Bytes in an old bucket that look like one current edge do not hide it.
  auto old = LegacyViewBucket(1.0);
  AppendCurrentEdge(old, 0x33u, 3.0);
  AppendLegacyEdge(old, false, 1u, 0u, {{0, 0, 0}, {0.5, 0, 0}}, 0u, 0u, 1u);
  AppendLegacyEdge(old, false, 1u, 0u, {{0, 0, 0}, {0.25, 0, 0}}, 0u, 0u, 1u);
  const auto first = DrawingGeometryReader::ReadViewBuckets(old);
  ASSERT_TRUE(first.ok()) << first.error();
  ASSERT_EQ(first.value().at(0).source_lines.size(), 2u);
  EXPECT_EQ(first.value()[0].source_lines[0].end.x, 0.5);

  // A small current view keeps its edges.
  auto current = LegacyViewBucket(1.0);
  AppendCurrentEdge(current, 0x21u, 0.5);
  AppendCurrentEdge(current, 0x31u, 0.25);
  const auto second = DrawingGeometryReader::ReadViewBuckets(current);
  ASSERT_TRUE(second.ok()) << second.error();
  ASSERT_EQ(second.value().at(0).source_lines.size(), 2u);
  EXPECT_EQ(second.value()[0].source_lines[1].source_record_type, 0x31u);
}

TEST(DrawingViewGeometryTest, RejectsDamagedLegacyViewBucketEdges) {
  auto vb = LegacyViewBucket(1.0);
  const std::size_t start = vb.size();
  AppendLegacyEdge(vb, false, 1u, 0u, {{0, 0, 0}, {0.5, 0, 0}}, 1u, 12u, 1u);
  ASSERT_TRUE(DrawingGeometryReader::ReadViewBuckets(vb).ok());
  for (std::size_t size = start; size < vb.size(); ++size) {
    const std::span<const uint8_t> part(vb.data(), size);
    EXPECT_FALSE(DrawingGeometryReader::ReadViewBuckets(part).ok()) << size;
  }
  auto changed = vb;
  changed.back() = 0u;
  EXPECT_FALSE(DrawingGeometryReader::ReadViewBuckets(changed).ok());
  changed = vb;
  changed[start + 4u] = 2u;
  EXPECT_FALSE(DrawingGeometryReader::ReadViewBuckets(changed).ok());
}

TEST(DrawingViewGeometryTest, PrefersStoredPaperOrientation) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\"/></Keywords>";
  std::vector<uint8_t> definition;
  AppendUtf16(definition, "A");
  // The default format in portrait, then the sheet in landscape. Both store the
  // height before the width.
  for (const auto &[height, width] :
       {std::pair{0.420, 0.297}, std::pair{0.297, 0.420}}) {
    AppendF64(definition, 1.0);
    AppendF64(definition, 5.0);
    definition.insert(definition.end(), {0x0C, 0x0C});
    AppendF64(definition, height);
    AppendF64(definition, width);
    definition.push_back(1u);
  }
  AppendSheetFormatNote(definition, "TITLE", 0.02, 0.02, "Arial", 0.002);
  auto result = DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                       {}, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_DOUBLE_EQ(result.value().width_m, 0.420);
  EXPECT_DOUBLE_EQ(result.value().height_m, 0.297);
}

// A view with an alternate position: its name, the alternate position with its
// placement and then the placement of the view.
std::vector<uint8_t> AlternatePositionFixture() {
  auto definition = PlacementFixture("V");
  definition.resize(20u);
  constexpr std::string_view kClass = "moOverlayView";
  definition.insert(definition.end(),
                    {0xFF, 0xFF, 1, 0, static_cast<uint8_t>(kClass.size()), 0});
  definition.insert(definition.end(), kClass.begin(), kClass.end());
  const auto overlay = PlacementFixture("O");
  definition.insert(definition.end(), overlay.begin(), overlay.end());
  auto view = PlacementFixture("V");
  std::fill_n(view.begin(), 20u, uint8_t{0});
  definition.insert(definition.end(), view.begin(), view.end());
  return definition;
}

// Appends another bucket of the same view direction.
void AppendUnnamedBucket(std::vector<uint8_t> &cache, double start, double end,
                         double scale_denominator = 10.0) {
  cache.insert(cache.end(), {0x01, 0x80});
  for (const double value : {0.0, 0.0, 1.0, 1.0, scale_denominator})
    AppendF64(cache, value);
  cache.insert(cache.end(), {0, 0, 0x21, 3, 0, 0, 2, 0, 0, 0});
  for (const double value : {start, 0.0, -0.3, end, 0.0, -0.3})
    AppendF64(cache, value);
}

TEST(DrawingViewGeometryTest, ReadsPlacementOfViewWithAlternatePosition) {
  const std::vector<std::string> names = {"V", "O"};
  const auto result = DrawingGeometryReader::ReadViewPlacements(
      AlternatePositionFixture(), names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 2u);
  EXPECT_EQ(result.value()[0].name, "O");
  EXPECT_TRUE(result.value()[0].alternate_position);
  EXPECT_EQ(result.value()[1].name, "V");
  EXPECT_FALSE(result.value()[1].alternate_position);
}

TEST(DrawingViewGeometryTest, DrawsAlternatePositionBelowItsView) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
      "<View Name=\"V\"/><View Name=\"O\"/></Sheet></Keywords>";
  auto cache = UnnamedBucketFixture();
  AppendUnnamedBucket(cache, 0.5, 0.6);
  auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), AlternatePositionFixture(), cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *overlay = std::get_if<Line2D>(&result.value().entities[0]);
  const auto *view = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(overlay, nullptr);
  ASSERT_NE(view, nullptr);
  EXPECT_EQ(overlay->style.pattern, LinePattern::kPhantom);
  EXPECT_NEAR(overlay->start.x, 0.15, 1e-12);
  EXPECT_NEAR(overlay->end.x, 0.16, 1e-12);
  EXPECT_EQ(view->style.pattern, LinePattern::kSolid);
  EXPECT_NEAR(view->start.x, 0.12, 1e-12);
  EXPECT_NEAR(view->end.x, 0.14, 1e-12);
}

TEST(DrawingViewGeometryTest, DrawsAlternatePositionBesideKnownView) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/><View Name=\"O\"/>"
                         "<View Name=\"W\"/></Sheet></Keywords>";
  auto definition = AlternatePositionFixture();
  const auto other = PlacementFixture("W", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.3);
  definition.insert(definition.end(), other.begin(), other.end());
  // The first bucket tells its view.
  auto cache = UnnamedBucketFixture();
  AppendUtf16(cache, "part@W");
  AppendUnnamedBucket(cache, 0.2, 0.4);
  AppendUnnamedBucket(cache, 0.5, 0.6);
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  std::map<LinePattern, std::vector<double>> starts;
  for (const DrawingEntity &entity : result.value().entities) {
    if (const auto *line = std::get_if<Line2D>(&entity))
      starts[line->style.pattern].push_back(line->start.x);
  }
  ASSERT_EQ(starts[LinePattern::kPhantom].size(), 1u);
  EXPECT_NEAR(starts[LinePattern::kPhantom][0], 0.15, 1e-12);
  EXPECT_EQ(starts[LinePattern::kSolid].size(), 2u);
}

TEST(DrawingViewGeometryTest, DoesNotGuessBetweenViewAndAlternatePosition) {
  const std::string kw =
      "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
      "<View Name=\"V\"/><View Name=\"O\"/></Sheet></Keywords>";
  const std::string tables =
      "<Tables><Table SheetName=\"A\"><GridLines><Line>"
      "<StartPt X=\"0.01\" Y=\"0.02\"/><EndPt X=\"0.03\" Y=\"0.04\"/>"
      "</Line></GridLines></Table></Tables>";
  auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), AlternatePositionFixture(), UnnamedBucketFixture(),
      XmlBytes(tables), "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().views_without_edges,
            (std::vector<std::string>{"O", "V"}));
}

constexpr std::string_view kTwoViews =
    "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
    "<View Name=\"V\"/><View Name=\"W\"/></Sheet></Keywords>";

TEST(DrawingViewGeometryTest, MatchesRemainingBucketToRemainingView) {
  auto definition = PlacementFixture("V", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.1);
  SetF64(definition, 416u, 0.15);
  SetF64(definition, 448u, 0.14);
  const auto wide = PlacementFixture("W", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.5);
  definition.insert(definition.end(), wide.begin(), wide.end());
  // The first bucket fits both views, the second one only the wide view.
  auto cache = UnnamedBucketFixture();
  AppendUnnamedBucket(cache, 0.7, 0.9);
  auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(std::string(kTwoViews)), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_TRUE(result.value().views_matched_by_order.empty());
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *first = std::get_if<Line2D>(&result.value().entities[0]);
  const auto *second = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_NEAR(first->start.x, 0.12, 1e-12);
  EXPECT_NEAR(second->start.x, 0.57, 1e-12);
}

TEST(DrawingViewGeometryTest, MatchesEqualViewsInTheirOrderAndReportsThem) {
  auto definition = PlacementFixture("V", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.1);
  const auto other = PlacementFixture("W", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.5);
  definition.insert(definition.end(), other.begin(), other.end());
  auto cache = UnnamedBucketFixture();
  AppendUnnamedBucket(cache, 0.5, 0.6);
  auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(std::string(kTwoViews)), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_EQ(result.value().views_matched_by_order,
            (std::vector<std::string>{"V", "W"}));
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *first = std::get_if<Line2D>(&result.value().entities[0]);
  const auto *second = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_NEAR(first->start.x, 0.12, 1e-12);
  EXPECT_NEAR(second->start.x, 0.55, 1e-12);
}

bool HasLineFrom(const DrawingSheetGeometry &sheet, double x) {
  return std::any_of(sheet.entities.begin(), sheet.entities.end(),
                     [&](const DrawingEntity &entity) {
                       const auto *line = std::get_if<Line2D>(&entity);
                       return line != nullptr &&
                              std::abs(line->start.x - x) < 1e-9;
                     });
}

// The entries of the cache have the order of the IDs, not that of the views.
TEST(DrawingViewGeometryTest, NamesEntriesByIdIfEachViewHasOne) {
  constexpr std::size_t kIdOffset = 16u;
  constexpr std::array<double, 9> kFront = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  auto definition = PlacementFixture("V", kFront, 0.1);
  auto other = PlacementFixture("W", kFront, 0.5);
  definition[kIdOffset] = 20u;
  other[kIdOffset] = 10u;
  definition.insert(definition.end(), other.begin(), other.end());
  auto cache = UnnamedBucketFixture();
  AppendUnnamedBucket(cache, 0.5, 0.6);
  const auto draw = [&] {
    return DrawingGeometryReader::ReadCachedSheet(
        XmlBytes(std::string(kTwoViews)), definition, cache, {}, "A");
  };
  const auto result = draw();
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_TRUE(result.value().views_matched_by_order.empty());
  EXPECT_TRUE(HasLineFrom(result.value(), 0.15));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.52));

  // An entry that no view can have disproves the order.
  AppendUnnamedBucket(cache, 0.5, 0.6, 3.0);
  const auto more = draw();
  ASSERT_TRUE(more.ok()) << more.error();
  EXPECT_FALSE(more.value().views_matched_by_order.empty() &&
               more.value().views_without_edges.empty());
}

TEST(DrawingViewGeometryTest, MatchesEqualViewsInTheOrderOfTheirIds) {
  constexpr std::size_t kIdOffset = 16u;
  auto definition = PlacementFixture("V", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.1);
  definition[kIdOffset] = 9u;
  auto other = PlacementFixture("W", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.5);
  other[kIdOffset] = 5u;
  definition.insert(definition.end(), other.begin(), other.end());
  auto cache = UnnamedBucketFixture();
  AppendUnnamedBucket(cache, 0.5, 0.6);
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(std::string(kTwoViews)), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 2u);
  EXPECT_TRUE(HasLineFrom(result.value(), 0.52));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.15));
}

// The second bucket has the scale 1:1, but its edges fill the view.
TEST(DrawingViewGeometryTest, MatchesBucketWithDefaultScale) {
  auto definition = PlacementFixture("V");
  auto other = PlacementFixture("W", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.4);
  SetF64(other, 179u, 0.2);
  definition.insert(definition.end(), other.begin(), other.end());
  const auto draw = [&](double end) {
    auto cache = UnnamedBucketFixture();
    AppendUnnamedBucket(cache, -0.25, end, 1.0);
    SetF64(cache, cache.size() - 40u, -0.25);
    SetF64(cache, cache.size() - 16u, 0.45);
    return DrawingGeometryReader::ReadCachedSheet(
        XmlBytes(std::string(kTwoViews)), definition, cache, {}, "A");
  };
  const auto result = draw(0.45);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_EQ(result.value().views_matched_by_order,
            (std::vector<std::string>{"W"}));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.35));

  const auto smaller = draw(0.40);
  ASSERT_TRUE(smaller.ok()) << smaller.error();
  EXPECT_EQ(smaller.value().views_without_edges,
            (std::vector<std::string>{"W"}));
}

// The first sheet of KeyWords is the oldest one, that of Definition the first
// one of the drawing.
TEST(DrawingViewGeometryTest, DrawsFirstSheetWithContentsByDefault) {
  const auto draw = [](bool first_is_empty) {
    const std::string kw =
        std::string("<Keywords><Sheet Name=\"B\" Type=\"Sheet\">"
                    "<View Name=\"V\"/></Sheet>"
                    "<Sheet Name=\"A\" Type=\"Sheet\">") +
        (first_is_empty ? "" : "<View Name=\"W\"/>") + "</Sheet></Keywords>";
    std::vector<uint8_t> definition;
    AppendDrawingSheetClass(definition);
    AppendDrawingSheetObject(definition, "A");
    if (!first_is_empty) {
      const auto view = PlacementFixture("W");
      definition.insert(definition.end(), view.begin(), view.end());
    }
    AppendDrawingSheetObject(definition, "B");
    const auto view = PlacementFixture("V");
    definition.insert(definition.end(), view.begin(), view.end());
    auto cache = UnnamedBucketFixture();
    AppendUtf16(cache, "part@V");
    AppendUnnamedBucket(cache, 0.2, 0.4);
    AppendUtf16(cache, "part@W");
    return DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                  cache, {}, "");
  };
  const auto first = draw(false);
  ASSERT_TRUE(first.ok()) << first.error();
  EXPECT_EQ(first.value().name, "A");
  const auto second = draw(true);
  ASSERT_TRUE(second.ok()) << second.error();
  EXPECT_EQ(second.value().name, "B");
}

TEST(DrawingViewGeometryTest, ReadsTwoAlternatePositionsOfOneView) {
  auto definition = AlternatePositionFixture();
  // The object of the second one is between the first one and the placement of
  // the view.
  const auto second = PlacementFixture("P");
  definition.insert(definition.end() - static_cast<std::ptrdiff_t>(
                                           PlacementFixture("V").size()),
                    second.begin(), second.end());
  const std::vector<std::string> names = {"V", "O", "P"};
  const auto result =
      DrawingGeometryReader::ReadViewPlacements(definition, names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 3u);
  EXPECT_EQ(result.value()[0].name, "O");
  EXPECT_TRUE(result.value()[0].alternate_position);
  EXPECT_EQ(result.value()[1].name, "P");
  EXPECT_TRUE(result.value()[1].alternate_position);
  EXPECT_EQ(result.value()[2].name, "V");
  EXPECT_FALSE(result.value()[2].alternate_position);
}

// A view object of a current file. Its class token precedes the name.
std::vector<uint8_t> ViewObject(std::string_view name, double x,
                                double scale) {
  auto data = PlacementFixture(name, {1, 0, 0, 0, 1, 0, 0, 0, 1}, x);
  data[0] = 0x2C;
  data[1] = 0x82;
  SetF64(data, 179u, scale);
  return data;
}

TEST(DrawingViewGeometryTest, FindsObjectOfRenamedView) {
  auto definition = ViewObject("View1", 0.1, 0.1);
  // A reference to a view within the object of another one.
  auto reference = ViewObject("View2", 0.1, 0.1);
  reference.resize(20u);
  definition.insert(definition.begin() + 20, reference.begin(),
                    reference.end());
  definition.erase(definition.begin() + 40, definition.begin() + 60);
  for (const auto &view :
       {ViewObject("View2", 0.2, 0.1), ViewObject("View3", 0.3, 0.2)})
    definition.insert(definition.end(), view.begin(), view.end());
  const std::vector<std::string> names = {"View1", "View2", "Detail X"};
  const auto result =
      DrawingGeometryReader::ReadViewPlacements(definition, names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 3u);
  EXPECT_EQ(result.value()[0].name, "View1");
  EXPECT_DOUBLE_EQ(result.value()[0].translation.x, 0.1);
  EXPECT_EQ(result.value()[1].name, "View2");
  EXPECT_FALSE(result.value()[1].renamed);
  EXPECT_EQ(result.value()[2].name, "View3");
  EXPECT_TRUE(result.value()[2].renamed);
}

TEST(DrawingViewGeometryTest, FindsPlacementOfRenamedViewAroundAnother) {
  auto definition = ViewObject("View1", 0.1, 0.1);
  // The placement of a section follows that of the detail within its object.
  auto section = ViewObject("View3", 0.3, 0.2);
  const auto detail = ViewObject("View4", 0.4, 0.5);
  section.insert(section.begin() + 20, detail.begin(), detail.end());
  definition.insert(definition.end(), section.begin(), section.end());
  const std::vector<std::string> names = {"View1", "Section A-A", "Detail X"};
  const auto result =
      DrawingGeometryReader::ReadViewPlacements(definition, names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 3u);
  EXPECT_EQ(result.value()[1].name, "View4");
  EXPECT_DOUBLE_EQ(result.value()[1].translation.x, 0.4);
  EXPECT_EQ(result.value()[2].name, "View3");
  EXPECT_DOUBLE_EQ(result.value()[2].translation.x, 0.3);
}

TEST(DrawingViewGeometryTest, ReadsPlacementOfOldestVersions) {
  auto definition = PlacementFixture("V");
  std::fill(definition.begin() + 400, definition.end(), uint8_t{0});
  // The clip rectangle, its centre and the scale.
  const std::array<double, 9> record{0.05, 0.06, 0.15, 0.18, 0.10,
                                     0.12, 0.0,  1.0,  10.0};
  for (std::size_t i = 0; i < record.size(); ++i)
    SetF64(definition, 400u + i * 8u, record[i]);
  const std::array<uint8_t, 16> mode{2, 0, 0, 0, 0,   0,   2,   0,
                                     0, 0, 0, 0, 255, 255, 255, 255};
  std::copy(mode.begin(), mode.end(), definition.begin() + 490);
  const std::vector<std::string> names = {"V"};
  const auto result =
      DrawingGeometryReader::ReadViewPlacements(definition, names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  const DrawingViewPlacement &view = result.value()[0];
  EXPECT_DOUBLE_EQ(view.clip_bounds.min.y, 0.06);
  EXPECT_DOUBLE_EQ(view.clip_bounds.max.x, 0.15);
  EXPECT_DOUBLE_EQ(view.center.y, 0.12);
  EXPECT_EQ(view.display_mode, DrawingDisplayMode::kHiddenLinesRemoved);

  // The centre must be in the middle.
  SetF64(definition, 432u, 0.11);
  EXPECT_FALSE(DrawingGeometryReader::ReadViewPlacements(definition, names)
                   .ok());
}

TEST(DrawingViewGeometryTest, FindsObjectOfViewWithoutNumber) {
  auto definition = ViewObject("View1", 0.1, 0.1);
  // A reference to the view within the object of another one.
  auto reference = ViewObject("own", 0.1, 0.1);
  reference[0] = 0x10; // another class
  reference.resize(20u);
  definition.insert(definition.begin() + 20, reference.begin(),
                    reference.end());
  definition.erase(definition.begin() + 40, definition.begin() + 60);
  for (const auto &view :
       {ViewObject("View2", 0.2, 0.1), ViewObject("own", 0.3, 0.2)})
    definition.insert(definition.end(), view.begin(), view.end());
  const std::vector<std::string> names = {"View1", "View2", "own"};
  const auto result =
      DrawingGeometryReader::ReadViewPlacements(definition, names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 3u);
  EXPECT_EQ(result.value()[0].name, "View1");
  EXPECT_EQ(result.value()[2].name, "own");
  EXPECT_DOUBLE_EQ(result.value()[2].translation.x, 0.3);
}

TEST(DrawingViewGeometryTest, IgnoresSectionAssemblyAsComponent) {
  const auto view = PlacementFixture("P-SectionAssembly-1");
  auto definition = view;
  const auto component = PlacementFixture(
      "P-SectionAssembly-1-1", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.3);
  definition.insert(definition.end(), component.begin(), component.end());
  const std::vector<std::string> names = {"P-SectionAssembly-1",
                                          "P-SectionAssembly-1-1"};
  const auto result =
      DrawingGeometryReader::ReadViewPlacements(definition, names);
  ASSERT_TRUE(result.ok()) << result.error();
  for (const DrawingViewPlacement &placement : result.value())
    EXPECT_EQ(placement.name, "P-SectionAssembly-1");
}

TEST(DrawingViewGeometryTest, ReadsPlacementFarBehindItsName) {
  auto definition = PlacementFixture("V");
  definition.insert(definition.begin() + 20, 400000u, uint8_t{0});
  const std::vector<std::string> names = {"V"};
  const auto result =
      DrawingGeometryReader::ReadViewPlacements(definition, names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
}

TEST(DrawingViewGeometryTest, ReadsPlacementBehindThatOfNestedView) {
  auto definition = PlacementFixture("V");
  definition.resize(20u);
  const auto nested = PlacementFixture("W", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.3);
  definition.insert(definition.end(), nested.begin(), nested.end());
  auto outer = PlacementFixture("V");
  std::fill_n(outer.begin(), 20u, uint8_t{0});
  definition.insert(definition.end(), outer.begin(), outer.end());
  const std::vector<std::string> names = {"V", "W"};
  const auto result =
      DrawingGeometryReader::ReadViewPlacements(definition, names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 2u);
  EXPECT_EQ(result.value()[0].name, "W");
  EXPECT_DOUBLE_EQ(result.value()[0].translation.x, 0.3);
  EXPECT_EQ(result.value()[1].name, "V");
  EXPECT_DOUBLE_EQ(result.value()[1].translation.x, 0.1);
  EXPECT_FALSE(result.value()[1].alternate_position);
  EXPECT_LT(result.value()[1].name_offset, result.value()[0].name_offset);
}

// A view and two sections of it that look alike.
Result<DrawingSheetGeometry> DrawSections(std::span<const uint8_t> cache,
                                          std::string_view more_views = {}) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"View1\"/><View Name=\"Section A\"/>"
                         "<View Name=\"Section B\"/>" +
                         std::string(more_views) + "</Sheet></Keywords>";
  std::vector<uint8_t> definition;
  AppendDrawingSheetClass(definition);
  AppendDrawingSheetObject(definition, "A");
  for (const auto &view :
       {ViewObject("View1", 0.1, 0.1), ViewObject("View2", 0.3, 0.2),
        ViewObject("View3", 0.5, 0.2)})
    definition.insert(definition.end(), view.begin(), view.end());
  return DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition, cache,
                                                {}, "A");
}

TEST(DrawingViewGeometryTest, MatchesSectionsBehindTheirViewInOrder) {
  auto cache = UnnamedBucketFixture();
  AppendUnnamedBucket(cache, 0.1, 0.2, 5.0);
  AppendUnnamedBucket(cache, 0.2, 0.3, 5.0);
  const auto result = DrawSections(cache);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_EQ(result.value().views_matched_by_order,
            (std::vector<std::string>{"View2", "View3"}));
  ASSERT_EQ(result.value().entities.size(), 3u);
  const auto *first = std::get_if<Line2D>(&result.value().entities[1]);
  const auto *second = std::get_if<Line2D>(&result.value().entities[2]);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  EXPECT_NEAR(first->start.x, 0.32, 1e-12);
  EXPECT_NEAR(second->start.x, 0.54, 1e-12);

  // One bucket too many leaves a choice.
  AppendUnnamedBucket(cache, 0.1, 0.3, 5.0);
  const auto ambiguous = DrawSections(cache);
  ASSERT_TRUE(ambiguous.ok()) << ambiguous.error();
  EXPECT_EQ(ambiguous.value().views_without_edges,
            (std::vector<std::string>{"View2", "View3"}));
}

TEST(DrawingViewGeometryTest, MatchesOnlyBucketWithDefaultDirection) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/><View Name=\"W\"/>"
                         "</Sheet></Keywords>";
  auto definition = PlacementFixture("V");
  auto turned = PlacementFixture("W", {1, 0, 0, 0, 0, 1, 0, -1, 0}, 0.3);
  SetF64(turned, 179u, 0.2);
  definition.insert(definition.end(), turned.begin(), turned.end());
  auto cache = UnnamedBucketFixture();
  AppendUnnamedBucket(cache, 0.1, 0.2, 5.0);
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_EQ(result.value().views_matched_by_order,
            (std::vector<std::string>{"W"}));
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *line = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(line, nullptr);
  EXPECT_NEAR(line->start.x, 0.32, 1e-12);
  EXPECT_NEAR(line->start.y, 0.16, 1e-12);

  // The scale still has to be that of the view.
  auto other_scale = UnnamedBucketFixture();
  AppendUnnamedBucket(other_scale, 0.1, 0.2, 4.0);
  const auto rejected = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), definition, other_scale, {}, "A");
  ASSERT_TRUE(rejected.ok()) << rejected.error();
  EXPECT_EQ(rejected.value().views_without_edges,
            (std::vector<std::string>{"W"}));
}

// The bucket of the turned view starts with an edge in the plane of the sheet.
TEST(DrawingViewGeometryTest, LeavesOutSheetEdgesOfCroppedView) {
  auto definition = PlacementFixture("V");
  auto turned = PlacementFixture("W", {1, 0, 0, 0, 0, 1, 0, -1, 0}, 0.3);
  SetF64(turned, 179u, 0.2);
  definition.insert(definition.end(), turned.begin(), turned.end());
  const auto count_lines = [&](double end_of_first) {
    auto cache = UnnamedBucketFixture();
    AppendUnnamedBucket(cache, 0.01, end_of_first, 5.0);
    SetF64(cache, cache.size() - 32u, 0.0);
    SetF64(cache, cache.size() - 8u, 0.0);
    // An edge of the model that starts in this plane.
    cache.insert(cache.end(), {0x21, 3, 0, 0, 2, 0, 0, 0});
    for (const double value : {0.2, 0.0, 0.0, 0.2, 0.0, -0.3})
      AppendF64(cache, value);
    const auto result = DrawingGeometryReader::ReadCachedSheet(
        XmlBytes("<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                 "<View Name=\"V\"/><View Name=\"W\"/></Sheet></Keywords>"),
        definition, cache, {}, "A");
    EXPECT_TRUE(result.ok()) << result.error();
    return result.ok() ? result.value().entities.size() : 0u;
  };
  EXPECT_EQ(count_lines(0.02), 2u);
  // The model has edges in this plane as well if they are connected.
  EXPECT_EQ(count_lines(0.2), 3u);
}

TEST(DrawingViewGeometryTest, MatchesSeveralCroppedViewsInOrder) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/><View Name=\"W\"/>"
                         "<View Name=\"X\"/></Sheet></Keywords>";
  constexpr std::array<double, 9> kTurned = {1, 0, 0, 0, 0, 1, 0, -1, 0};
  auto definition = PlacementFixture("V");
  for (const auto &[name, x] : {std::pair{"W", 0.3}, std::pair{"X", 0.5}}) {
    auto view = PlacementFixture(name, kTurned, x);
    SetF64(view, 179u, 0.2);
    definition.insert(definition.end(), view.begin(), view.end());
  }
  const auto draw = [&](double second_start) {
    auto cache = UnnamedBucketFixture();
    AppendUnnamedBucket(cache, 0.1, 0.2, 5.0);
    AppendUnnamedBucket(cache, second_start, second_start + 0.1, 5.0);
    return DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                  cache, {}, "A");
  };
  const auto result = draw(0.2);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().views_matched_by_order,
            (std::vector<std::string>{"W", "X"}));
  ASSERT_EQ(result.value().entities.size(), 3u);
  const auto *line = std::get_if<Line2D>(&result.value().entities[2]);
  ASSERT_NE(line, nullptr);
  EXPECT_NEAR(line->start.x, 0.54, 1e-12);

  // No edge would be in the rectangle of the last view.
  const auto outside = draw(5.0);
  ASSERT_TRUE(outside.ok()) << outside.error();
  EXPECT_EQ(outside.value().views_without_edges,
            (std::vector<std::string>{"W", "X"}));
}

// The model is larger than the rectangle of the cropped view. The view between
// has no bucket.
TEST(DrawingViewGeometryTest, MatchesCroppedViewBehindOneWithoutBucket) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/><View Name=\"W\"/>"
                         "<View Name=\"X\"/></Sheet></Keywords>";
  auto definition = PlacementFixture("V");
  for (const auto &[name, x, scale] :
       {std::tuple{"W", 0.3, 0.5}, std::tuple{"X", 0.5, 0.2}}) {
    auto view = PlacementFixture(name, {1, 0, 0, 0, 1, 0, 0, 0, 1}, x);
    SetF64(view, 179u, scale);
    definition.insert(definition.end(), view.begin(), view.end());
  }
  const auto draw = [&](double start) {
    auto cache = UnnamedBucketFixture();
    AppendUnnamedBucket(cache, start, 5.0, 5.0);
    return DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                  cache, {}, "A");
  };
  const auto result = draw(0.1);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().views_without_edges,
            (std::vector<std::string>{"W"}));
  EXPECT_EQ(result.value().views_matched_by_order,
            (std::vector<std::string>{"X"}));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.52));

  // No edge starts in the rectangle.
  const auto outside = draw(4.0);
  ASSERT_TRUE(outside.ok()) << outside.error();
  EXPECT_EQ(outside.value().views_without_edges,
            (std::vector<std::string>{"W", "X"}));
}

// Both views have the same size. The component names the view of the model.
TEST(DrawingViewGeometryTest, MatchesModelToViewOfItsComponents) {
  auto definition = PlacementFixture("V");
  const auto other = PlacementFixture("W", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.4);
  definition.insert(definition.end(), other.begin(), other.end());
  const auto draw = [&](std::string_view component) {
    auto cache = UnnamedBucketFixture();
    AppendUtf16(cache, component);
    return DrawingGeometryReader::ReadCachedSheet(
        XmlBytes(std::string(kTwoViews)), definition, cache, {}, "A");
  };
  const auto result = draw("sub-1@W/part-1@sub");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().views_without_edges,
            (std::vector<std::string>{"V"}));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.42));
}

// In old versions, the clip rectangle is 1.2 times as large as the model.
TEST(DrawingViewGeometryTest, PrefersViewThatModelFillsWithOldMargin) {
  auto definition = PlacementFixture("V");
  SetF64(definition, 432u, 0.045);
  const auto other = PlacementFixture("W", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.4);
  definition.insert(definition.end(), other.begin(), other.end());
  auto cache = UnnamedBucketFixture();
  constexpr double kLow = 0.2 - 0.7 / 1.2, kHigh = 0.2 + 0.7 / 1.2;
  const std::array<double, 6> model{kLow, kLow, -0.3, kHigh, kHigh, -0.3};
  for (std::size_t i = 0; i < model.size(); ++i)
    SetF64(cache, cache.size() - 48u + i * 8u, model[i]);
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(std::string(kTwoViews)), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().views_without_edges,
            (std::vector<std::string>{"V"}));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.4 + 0.1 * kLow));
}

// The bucket has the name of the other view, but the direction and the size of
// the first one.
TEST(DrawingViewGeometryTest, CorrectsNamesOfRenamedViews) {
  auto definition = PlacementFixture("V");
  const auto turned = PlacementFixture("W", {1, 0, 0, 0, 0, 1, 0, -1, 0}, 0.4);
  definition.insert(definition.end(), turned.begin(), turned.end());
  const auto draw = [&](double high) {
    auto cache = UnnamedBucketFixture();
    const std::array<double, 6> model{-0.5, -0.5, -0.3, high, high, -0.3};
    for (std::size_t i = 0; i < model.size(); ++i)
      SetF64(cache, cache.size() - 48u + i * 8u, model[i]);
    AppendUtf16(cache, "part@W");
    AppendUnnamedBucket(cache, 0.2, 0.4);
    // The direction of the second bucket is that of the turned view.
    constexpr std::size_t kDirectionFromEnd = 98u;
    SetF64(cache, cache.size() - kDirectionFromEnd + 8u, -1.0);
    SetF64(cache, cache.size() - kDirectionFromEnd + 16u, 0.0);
    return DrawingGeometryReader::ReadCachedSheet(
        XmlBytes(std::string(kTwoViews)), definition, cache, {}, "A");
  };
  const auto result = draw(0.9);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_TRUE(HasLineFrom(result.value(), 0.05));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.42));

  // The edges do not fill the first view, so the name counts.
  const auto smaller = draw(0.8);
  ASSERT_TRUE(smaller.ok()) << smaller.error();
  EXPECT_EQ(smaller.value().views_without_edges,
            (std::vector<std::string>{"V"}));
}

TEST(DrawingViewGeometryTest, ReportsListedViewWithoutPlacement) {
  auto cache = UnnamedBucketFixture();
  AppendUnnamedBucket(cache, 0.1, 0.2, 5.0);
  AppendUnnamedBucket(cache, 0.2, 0.3, 5.0);
  // The flat pattern is a view of the model, not of the sheet.
  const auto result = DrawSections(
      cache, "<View Name=\"View4\"/><View Name=\"Flat pattern1\"/>");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().views_without_edges,
            (std::vector<std::string>{"View4"}));
}

// Appends an unnamed bucket with one edge in the plane z = 0.
void AppendFlatBucket(std::vector<uint8_t> &cache, Vec2 start, Vec2 end) {
  cache.insert(cache.end(), {0x01, 0x80});
  for (const double value : {0.0, 0.0, 1.0, 1.0, 10.0})
    AppendF64(cache, value);
  cache.insert(cache.end(), {0, 0, 0x21, 3, 0, 0, 2, 0, 0, 0});
  for (const double value : {start.x, start.y, 0.0, end.x, end.y, 0.0})
    AppendF64(cache, value);
}

// Draws the only view of a sheet, whose clip rectangle ranges from 0.05 to
// 0.19 in both directions around the center (0.1, 0.1).
Result<DrawingSheetGeometry>
DrawFlatBuckets(std::initializer_list<std::array<Vec2, 2>> edges,
                bool named = false) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  auto cache = UnnamedBucketFixture();
  cache.resize(24u);
  bool first = true;
  for (const auto &edge : edges) {
    AppendFlatBucket(cache, edge[0], edge[1]);
    if (first)  // The class name takes the place of the class token.
      cache.erase(cache.begin() + 24, cache.begin() + 26);
    first = false;
    if (named)
      AppendUtf16(cache, "part@V");
  }
  return DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), PlacementFixture("V"), cache, {}, "A");
}

// The object of view V. Without its break from x = 0.05 to 0.16, it ranges from
// 0 to 0.24 on the sheet.
std::vector<uint8_t> BrokenViewFixture() {
  auto data = PlacementFixture("V");
  data.resize(700u, 0u);
  const std::array<double, 4> whole{0.0, 0.05, 0.24, 0.19};
  for (std::size_t i = 0; i < whole.size(); ++i)
    SetF64(data, 520u + i * 8u, whole[i]);
  SetF64(data, 553u, -1.0);
  SetF64(data, 580u, 0.01);
  std::vector<uint8_t> view_break;
  for (const double value : {-0.05, 0.0, 0.0, 0.06, 0.0, 0.0})
    AppendF64(view_break, value);
  view_break.push_back(1u);
  for (const double value : {-0.05, 0.01, 0.0, -0.05, -0.01, 0.0, //
                             0.06, 0.01, 0.0, 0.06, -0.01, 0.0})
    AppendF64(view_break, value);
  view_break.insert(view_break.end(), 4u, uint8_t{0});
  view_break.insert(view_break.end(), 8u, uint8_t{0xFF});
  data.insert(data.begin() + 20, view_break.begin(), view_break.end());
  return data;
}

// Draws the broken view from edges on the sheet and one edge of the model
// from corner to corner.
Result<DrawingSheetGeometry>
DrawBrokenView(std::initializer_list<std::array<Vec2, 2>> edges) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  auto cache = UnnamedBucketFixture();
  const std::array<double, 6> model{-1.0, -0.5, -0.3, 1.4, 0.9, -0.3};
  for (std::size_t i = 0; i < model.size(); ++i)
    SetF64(cache, cache.size() - 48u + i * 8u, model[i]);
  for (const auto &edge : edges)
    AppendFlatBucket(cache, edge[0], edge[1]);
  return DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), BrokenViewFixture(), cache, {}, "A");
}

void ExpectPiecesOfModel(const Result<DrawingSheetGeometry> &result) {
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *left = std::get_if<Line2D>(&result.value().entities[0]);
  const auto *right = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(left, nullptr);
  ASSERT_NE(right, nullptr);
  constexpr double kSlope = 0.14 / 0.24;
  EXPECT_NEAR(left->start.x, 0.05, 1e-7);
  EXPECT_NEAR(left->start.y, 0.05, 1e-7);
  EXPECT_NEAR(left->end.x, 0.10, 1e-7);
  EXPECT_NEAR(left->end.y, 0.05 + 0.05 * kSlope, 1e-7);
  EXPECT_NEAR(right->start.x, 0.11, 1e-7);
  EXPECT_NEAR(right->start.y, 0.05 + 0.16 * kSlope, 1e-7);
  EXPECT_NEAR(right->end.x, 0.19, 1e-7);
  EXPECT_NEAR(right->end.y, 0.19, 1e-7);
}

TEST(DrawingViewGeometryTest, BreaksViewWithEdgesOfWholeModel) {
  ExpectPiecesOfModel(DrawBrokenView({}));
}

TEST(DrawingViewGeometryTest, BreaksWholeModelIfPieceIsMissing) {
  ExpectPiecesOfModel(DrawBrokenView({{{{-0.05, -0.05}, {0.0, 0.09}}}}));
}

// The edges lack the outlines of round faces, so they do not fill the view.
TEST(DrawingViewGeometryTest, BreaksViewWithoutOutlinesOfRoundFaces) {
  const auto draw = [](double start, double end) {
    const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                           "<View Name=\"V\"/></Sheet></Keywords>";
    auto cache = UnnamedBucketFixture();
    SetF64(cache, cache.size() - 48u, start);
    SetF64(cache, cache.size() - 24u, end);
    AppendUtf16(cache, "part@V");
    return DrawingGeometryReader::ReadCachedSheet(
        XmlBytes(kw), BrokenViewFixture(), cache, {}, "A");
  };
  const auto broken = draw(-0.9, 1.3);
  ASSERT_TRUE(broken.ok()) << broken.error();
  ASSERT_EQ(broken.value().entities.size(), 2u);
  const auto *left = std::get_if<Line2D>(&broken.value().entities[0]);
  const auto *right = std::get_if<Line2D>(&broken.value().entities[1]);
  ASSERT_NE(left, nullptr);
  ASSERT_NE(right, nullptr);
  EXPECT_NEAR(left->start.x, 0.06, 1e-7);
  EXPECT_NEAR(left->end.x, 0.10, 1e-7);
  EXPECT_NEAR(right->start.x, 0.11, 1e-7);
  EXPECT_NEAR(right->end.x, 0.18, 1e-7);

  // Edges within the broken view do not tell that they are those of the whole.
  const auto unknown = draw(-0.4, 0.8);
  ASSERT_TRUE(unknown.ok()) << unknown.error();
  ASSERT_EQ(unknown.value().entities.size(), 1u);
  const auto *line = std::get_if<Line2D>(&unknown.value().entities[0]);
  ASSERT_NE(line, nullptr);
  EXPECT_NEAR(line->start.x, 0.06, 1e-7);
  EXPECT_NEAR(line->end.x, 0.18, 1e-7);
}

TEST(DrawingViewGeometryTest, PrefersAllPiecesOnSheetToWholeModel) {
  const auto result = DrawBrokenView(
      {{{{-0.05, -0.05}, {0.0, 0.09}}}, {{{0.01, -0.05}, {0.09, 0.09}}}});
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *left = std::get_if<Line2D>(&result.value().entities[0]);
  ASSERT_NE(left, nullptr);
  EXPECT_NEAR(left->end.x, 0.10, 1e-12);
  EXPECT_NEAR(left->end.y, 0.19, 1e-12);
}

TEST(DrawingViewGeometryTest, DrawsDetailViewInScaleOfSheet) {
  constexpr double kMargin = 0.14 / 12.0;
  const auto result = DrawFlatBuckets(
      {{{{-0.05 + kMargin, -0.05 + kMargin}, {0.09 - kMargin, 0.03}}}});
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 1u);
  const auto *line = std::get_if<Line2D>(&result.value().entities[0]);
  ASSERT_NE(line, nullptr);
  EXPECT_NEAR(line->start.x, 0.05 + kMargin, 1e-12);
  EXPECT_NEAR(line->start.y, 0.05 + kMargin, 1e-12);
  EXPECT_NEAR(line->end.x, 0.19 - kMargin, 1e-12);
  EXPECT_NEAR(line->end.y, 0.13, 1e-12);
}

// Its edges in the plane of the sheet do not reach the margin.
TEST(DrawingViewGeometryTest, PlacesFlatEdgesInTheOnlyViewTheyFit) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/><View Name=\"D\"/>"
                         "<View Name=\"W\"/><View Name=\"X\"/>"
                         "</Sheet></Keywords>";
  constexpr std::array<double, 9> kTurned = {1, 0, 0, 0, 0, 1, 0, -1, 0};
  auto definition = PlacementFixture("V");
  // The scales tell the detail view from the others.
  for (const auto &[name, x, scale] :
       {std::tuple{"D", 0.3, 0.5}, std::tuple{"W", 0.5, 0.2},
        std::tuple{"X", 0.7, 0.2}}) {
    auto view = PlacementFixture(name, kTurned, x);
    SetF64(view, 179u, scale);
    definition.insert(definition.end(), view.begin(), view.end());
  }
  auto cache = UnnamedBucketFixture();
  AppendUnnamedBucket(cache, 0.1, 0.2, 5.0);
  AppendUnnamedBucket(cache, 0.2, 0.3, 5.0);
  // The detail view is out of order. It does not prevent the other matches.
  const std::size_t detail = cache.size();
  AppendFlatBucket(cache, {0.0, 0.0}, {0.03, 0.02});
  SetF64(cache, detail + 2u + 32u, 2.0);
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_EQ(result.value().views_matched_by_order,
            (std::vector<std::string>{"W", "X"}));
  const auto draws_from = [](const DrawingSheetGeometry &sheet, double x,
                             double y) {
    return std::any_of(sheet.entities.begin(), sheet.entities.end(),
                       [&](const DrawingEntity &entity) {
                         const auto *line = std::get_if<Line2D>(&entity);
                         return line != nullptr &&
                                std::abs(line->start.x - x) < 1e-9 &&
                                std::abs(line->start.y - y) < 1e-9;
                       });
  };
  EXPECT_TRUE(draws_from(result.value(), 0.3, 0.1));

  // Two that overlap are not the pieces of a broken view.
  const std::size_t second = cache.size();
  AppendFlatBucket(cache, {0.01, 0.01}, {0.04, 0.03});
  SetF64(cache, second + 2u + 32u, 2.0);
  const auto ambiguous = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), definition, cache, {}, "A");
  ASSERT_TRUE(ambiguous.ok()) << ambiguous.error();
  EXPECT_FALSE(draws_from(ambiguous.value(), 0.3, 0.1));
}

// The edges of both views are in the plane of the sheet. Those of the narrow
// one have the height of the wide one as well.
TEST(DrawingViewGeometryTest, PrefersViewThatFlatEdgesFillInBothDirections) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/><View Name=\"D\"/>"
                         "</Sheet></Keywords>";
  auto definition = PlacementFixture("V");
  auto narrow = PlacementFixture("D", {0, 0, -1, 0, 1, 0, 1, 0, 0}, 0.4);
  SetF64(narrow, 432u, 0.37);
  SetF64(narrow, 448u, 0.43);
  definition.insert(definition.end(), narrow.begin(), narrow.end());
  constexpr double kMargin = 1.0 / 12.0;
  auto cache = UnnamedBucketFixture();
  cache.resize(24u);
  AppendFlatBucket(cache, {-0.05 + 0.14 * kMargin, -0.05 + 0.14 * kMargin},
                   {0.09 - 0.14 * kMargin, 0.09 - 0.14 * kMargin});
  cache.erase(cache.begin() + 24, cache.begin() + 26);
  AppendFlatBucket(cache, {-0.03 + 0.06 * kMargin, -0.05 + 0.14 * kMargin},
                   {0.03 - 0.06 * kMargin, 0.09 - 0.14 * kMargin});
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *wide = std::get_if<Line2D>(&result.value().entities[0]);
  const auto *other = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(wide, nullptr);
  ASSERT_NE(other, nullptr);
  EXPECT_NEAR(wide->start.x, 0.05 + 0.14 * kMargin, 1e-9);
  EXPECT_NEAR(other->start.x, 0.37 + 0.06 * kMargin, 1e-9);
}

TEST(DrawingViewGeometryTest, DrawsAllPartsOfBrokenView) {
  const auto result = DrawFlatBuckets({{{{-0.05, -0.05}, {-0.01, 0.09}}},
                                       {{{0.02, -0.05}, {0.09, 0.09}}}});
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *left = std::get_if<Line2D>(&result.value().entities[0]);
  const auto *right = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(left, nullptr);
  ASSERT_NE(right, nullptr);
  EXPECT_NEAR(left->end.x, 0.09, 1e-12);
  EXPECT_NEAR(right->start.x, 0.12, 1e-12);
  EXPECT_NEAR(right->end.y, 0.19, 1e-12);
}

// Both views have the same size. The components name the view of the pieces.
TEST(DrawingViewGeometryTest, PlacesPiecesInViewOfTheirComponents) {
  auto definition = PlacementFixture("V");
  const auto other = PlacementFixture("W", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.4);
  definition.insert(definition.end(), other.begin(), other.end());
  auto cache = UnnamedBucketFixture();
  for (const auto &[start, end] :
       {std::pair{Vec2{-0.05, -0.05}, Vec2{-0.01, 0.09}},
        std::pair{Vec2{0.02, -0.05}, Vec2{0.08, 0.09}}}) {
    AppendFlatBucket(cache, start, end);
    AppendUtf16(cache, "sub-1@W/part-1@sub");
  }
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(std::string(kTwoViews)), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  ASSERT_EQ(result.value().entities.size(), 3u);
  EXPECT_TRUE(HasLineFrom(result.value(), 0.12));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.35));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.42));
}

// A piece beside the edges of the whole model is not that of another view.
TEST(DrawingViewGeometryTest, KeepsPieceBesideModelOutOfOtherViews) {
  auto definition = BrokenViewFixture();
  const auto other = PlacementFixture("W", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 0.5);
  definition.insert(definition.end(), other.begin(), other.end());
  auto cache = UnnamedBucketFixture();
  const std::array<double, 6> model{-1.0, -0.5, -0.3, 1.4, 0.9, -0.3};
  for (std::size_t i = 0; i < model.size(); ++i)
    SetF64(cache, cache.size() - 48u + i * 8u, model[i]);
  AppendFlatBucket(cache, {0.01, 0.01}, {0.02, 0.02});
  AppendUtf16(cache, "sub-1@V/part-1@sub");
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(std::string(kTwoViews)), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().views_without_edges,
            (std::vector<std::string>{"W"}));
}

TEST(DrawingViewGeometryTest, DrawsHatchOfAllPartsOfBrokenView) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  auto cache = UnnamedBucketFixture();
  cache.resize(24u);
  AppendFlatBucket(cache, {-0.05, -0.05}, {-0.01, 0.09});
  // The class name takes the place of the class token.
  cache.erase(cache.begin() + 24, cache.begin() + 26);
  AppendNumberedRecord(cache, 0xFFFFFFFFu, -0.04, -0.03);
  AppendFlatBucket(cache, {0.02, -0.05}, {0.09, 0.09});
  AppendNumberedRecord(cache, 0xFFFFFFFFu, 0.05, 0.06);
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), PlacementFixture("V"), cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  std::vector<double> hatch;
  for (const DrawingEntity &entity : result.value().entities) {
    const auto *line = std::get_if<Line2D>(&entity);
    if (line != nullptr && line->style.source_line_weight == 0)
      hatch.push_back(line->start.x);
  }
  ASSERT_EQ(hatch.size(), 2u);
  EXPECT_NEAR(hatch[0], 0.06, 1e-12);
  EXPECT_NEAR(hatch[1], 0.15, 1e-12);
}

// Appends an entry of the history of the drawing.
void AppendHistoryEntry(std::vector<uint8_t> &data, uint32_t id,
                        std::string_view name) {
  AppendUtf16(data, "Created");
  AppendU32(data, id);
  AppendUtf16(data, name);
}

// The object of the section view S, which the history assigns to the section
// assembly 1. It looks along the y axis in the scale 1:5.
std::vector<uint8_t> SectionViewFixture() {
  constexpr uint32_t kId = 40u;
  std::vector<uint8_t> data;
  AppendHistoryEntry(data, 0u, "asm-SectionAssembly-1");
  for (uint32_t folder = 1u; folder <= 8u; ++folder)
    AppendHistoryEntry(data, folder, "Folder");
  AppendHistoryEntry(data, kId, "View");
  auto view = PlacementFixture("S", {1, 0, 0, 0, 0, 1, 0, -1, 0}, 0.9);
  SetF64(view, 179u, 0.2);
  // It follows the name and eight other bytes.
  view[16] = static_cast<uint8_t>(kId);
  data.insert(data.end(), view.begin(), view.end());
  return data;
}

// Appends the bucket of view S.
void AppendSectionBucket(std::vector<uint8_t> &cache) {
  const std::size_t offset = cache.size();
  AppendUnnamedBucket(cache, 0.0, 0.1, 5.0);
  SetF64(cache, offset + 2u + 8u, -1.0);
  SetF64(cache, offset + 2u + 16u, 0.0);
  AppendUtf16(cache, "part-1@asm-SectionAssembly-1/part-1@asm");
}

TEST(DrawingViewGeometryTest, KeepsRestOfSectionOutOfOtherViews) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"S\"/><View Name=\"V\"/>"
                         "</Sheet></Keywords>";
  auto definition = SectionViewFixture();
  const auto view = PlacementFixture("V");
  definition.insert(definition.end(), view.begin(), view.end());
  const auto views_without_edges = [&](std::string_view component) {
    auto cache = UnnamedBucketFixture();
    cache.resize(24u);
    AppendFlatBucket(cache, {0.01, 0.01}, {0.02, 0.02});
    cache.erase(cache.begin() + 24, cache.begin() + 26);
    AppendUtf16(cache, component);
    AppendSectionBucket(cache);
    const auto result = DrawingGeometryReader::ReadCachedSheet(
        XmlBytes(kw), definition, cache, {}, "A");
    EXPECT_TRUE(result.ok()) << result.error();
    return result.ok() ? result.value().views_without_edges
                       : std::vector<std::string>{"error"};
  };
  EXPECT_EQ(views_without_edges("part-1@asm-SectionAssembly-1/part-2@asm"),
            (std::vector<std::string>{"V"}));
  EXPECT_TRUE(views_without_edges("part-1@asm").empty());
}

// The section precedes the other views, but its bucket does not.
TEST(DrawingViewGeometryTest, MatchesInOrderDespiteSectionOutOfOrder) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"S\"/><View Name=\"V\"/>"
                         "<View Name=\"W\"/></Sheet></Keywords>";
  auto definition = SectionViewFixture();
  const auto view = PlacementFixture("V");
  definition.insert(definition.end(), view.begin(), view.end());
  auto cropped = PlacementFixture("W", {1, 0, 0, 0, 0, 1, 0, -1, 0}, 0.3);
  SetF64(cropped, 179u, 0.25);
  definition.insert(definition.end(), cropped.begin(), cropped.end());
  auto cache = UnnamedBucketFixture();
  AppendSectionBucket(cache);
  AppendUnnamedBucket(cache, 0.1, 0.2, 4.0);
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_EQ(result.value().views_matched_by_order,
            (std::vector<std::string>{"W"}));
}

// Older versions leave the margin of a detail view around a broken view, too.
TEST(DrawingViewGeometryTest, DrawsPartsOfBrokenViewWithMargin) {
  constexpr double kLow = -0.05 + 0.14 / 12.0, kHigh = 0.09 - 0.14 / 12.0;
  const auto result = DrawFlatBuckets(
      {{{{0.03, kLow}, {kHigh, kHigh}}}, {{{kLow, kLow}, {0.01, kHigh}}}},
      true);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *right = std::get_if<Line2D>(&result.value().entities[0]);
  const auto *left = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(right, nullptr);
  ASSERT_NE(left, nullptr);
  EXPECT_NEAR(right->start.x, 0.13, 1e-12);
  EXPECT_NEAR(right->end.y, 0.1 + kHigh, 1e-12);
  EXPECT_NEAR(left->start.x, 0.1 + kLow, 1e-12);
  EXPECT_NEAR(left->end.x, 0.11, 1e-12);

  // Whether both edges are drawn at their places on the sheet.
  const auto joined = [&](std::array<Vec2, 2> first,
                          std::array<Vec2, 2> second) {
    const auto other = DrawFlatBuckets({first, second}, true);
    if (!other.ok() || other.value().entities.size() != 2u)
      return false;
    const auto *line = std::get_if<Line2D>(&other.value().entities[0]);
    return line != nullptr &&
           std::abs(line->start.x - 0.1 - first[0].x) < 1e-12;
  };
  EXPECT_TRUE(joined({{{kLow, 0.03}, {kHigh, kHigh}}},
                     {{{kLow, kLow}, {kHigh, 0.01}}}));
  // A flat model has one bucket only, so these are pieces as well.
  EXPECT_TRUE(joined({{{kLow, kLow}, {0.03, kHigh}}},
                     {{{0.01, kLow}, {kHigh, kHigh}}}));
  EXPECT_TRUE(
      joined({{{kLow, kLow}, {0.01, kHigh}}}, {{{0.03, kLow}, {0.05, kHigh}}}));
}

// The edges on the sheet fit both turned views, so only the order tells them.
TEST(DrawingViewGeometryTest, MatchesCroppedViewsOnSheetInOrder) {
  constexpr double kLow = -0.05 + 0.14 / 12.0, kHigh = 0.09 - 0.14 / 12.0;
  constexpr std::array<double, 9> kTurned = {1, 0, 0, 0, 0, 1, 0, -1, 0};
  auto definition = PlacementFixture("V");
  for (const auto &[name, x] : {std::pair{"W", 0.3}, std::pair{"X", 0.5}}) {
    const auto view = PlacementFixture(name, kTurned, x);
    definition.insert(definition.end(), view.begin(), view.end());
  }
  auto cache = UnnamedBucketFixture();
  AppendUtf16(cache, "part@V");
  AppendFlatBucket(cache, {kLow, kLow}, {kHigh, kHigh});
  AppendFlatBucket(cache, {kHigh, kLow}, {kLow, kHigh});
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes("<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
               "<View Name=\"V\"/><View Name=\"W\"/><View Name=\"X\"/>"
               "</Sheet></Keywords>"),
      definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_EQ(result.value().views_matched_by_order,
            (std::vector<std::string>{"W", "X"}));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.3 + kLow));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.5 + kHigh));
}

TEST(DrawingViewGeometryTest, DrawsUnnamedPartsOfBrokenViewWithMargin) {
  constexpr double kLow = -0.05 + 0.14 / 12.0, kHigh = 0.09 - 0.14 / 12.0;
  const auto result = DrawFlatBuckets(
      {{{{0.03, kLow}, {kHigh, kHigh}}}, {{{kLow, kLow}, {0.01, kHigh}}}});
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  EXPECT_EQ(result.value().entities.size(), 2u);
  EXPECT_TRUE(HasLineFrom(result.value(), 0.13));
  EXPECT_TRUE(HasLineFrom(result.value(), 0.1 + kLow));
}

TEST(DrawingViewGeometryTest, JoinsPartsThatTogetherReachOppositeSides) {
  const auto result = DrawFlatBuckets(
      {{{{-0.05, -0.04}, {-0.01, 0.08}}}, {{{0.02, 0.01}, {0.09, 0.02}}}});
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *right = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(right, nullptr);
  EXPECT_NEAR(right->end.x, 0.19, 1e-12);
}

TEST(DrawingViewGeometryTest, KeepsOutlineOnClipRectangle) {
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"V\"/></Sheet></Keywords>";
  // The clip rectangle ends at y = 0.19.
  const auto draw = [&](double y) {
    auto definition = PlacementFixture("V");
    SetF64(definition, 163u, y);
    // A second edge inside, so that the sheet is never empty.
    auto cache = UnnamedBucketFixture();
    cache.insert(cache.end(), {0, 0, 0x21, 3, 0, 0, 2, 0, 0, 0});
    for (const double value : {0.2, 0.0, -0.3, 0.2, -0.5, -0.3})
      AppendF64(cache, value);
    return DrawingGeometryReader::ReadCachedSheet(XmlBytes(kw), definition,
                                                  cache, {}, "A");
  };
  const auto on_edge = draw(0.19 + 4e-17);
  ASSERT_TRUE(on_edge.ok()) << on_edge.error();
  ASSERT_EQ(on_edge.value().entities.size(), 2u);
  const auto *line = std::get_if<Line2D>(&on_edge.value().entities[0]);
  ASSERT_NE(line, nullptr);
  EXPECT_EQ(line->start.y, 0.19);
  const auto rounded = draw(0.19 + 5e-8);
  ASSERT_TRUE(rounded.ok()) << rounded.error();
  EXPECT_EQ(rounded.value().entities.size(), 2u);
  const auto outside = draw(0.19 + 1e-6);
  ASSERT_TRUE(outside.ok()) << outside.error();
  EXPECT_EQ(outside.value().entities.size(), 1u);
}

TEST(DrawingViewGeometryTest, DrawsDetailFromSuppressedEdgesAndHatch) {
  constexpr double kMargin = 0.14 / 12.0;
  auto cache = UnnamedBucketFixture();
  cache.resize(24u);
  AppendFlatBucket(cache, {-0.05 + kMargin, -0.05 + kMargin},
                   {0.09 - kMargin, 0.03});
  cache.erase(cache.begin() + 24, cache.begin() + 26);
  cache[kRecordType] = 0x01u;
  // The hatch has no edge number.
  AppendU32(cache, 0xFFFFFFFFu);
  AppendU32(cache, 1u);
  cache.insert(cache.end(), {0x01, 3, 0, 0, 2, 0, 0, 0});
  for (const double value : {0.0, 0.0, 0.0, 0.01, 0.01, 0.0})
    AppendF64(cache, value);
  // Hidden edges are removed, but these are those of the finished view.
  const ViewContents contents = ReadView(2u, cache);
  EXPECT_EQ(contents.lines, 2u);
  EXPECT_TRUE(contents.missing.empty());
}

// The bucket of a detail has the name of the view that it enlarges. The edges
// can end before the margin, because the detail is round.
TEST(DrawingViewGeometryTest, DrawsRoundDetailOfNamedView) {
  std::vector<uint8_t> definition;
  AppendDrawingSheetClass(definition);
  AppendDrawingSheetObject(definition, "A");
  for (const auto &view :
       {ViewObject("View1", 0.1, 0.1), ViewObject("View2", 0.3, 0.2)})
    definition.insert(definition.end(), view.begin(), view.end());
  const std::string kw = "<Keywords><Sheet Name=\"A\" Type=\"Sheet\">"
                         "<View Name=\"View1\"/><View Name=\"Detail X\"/>"
                         "</Sheet></Keywords>";
  auto cache = UnnamedBucketFixture();
  AppendUtf16(cache, "part@View1");
  const std::size_t detail = cache.size();
  AppendFlatBucket(cache, {0.0, 0.0}, {0.02, 0.03});
  SetF64(cache, detail + 2u + 32u, 5.0);
  AppendUtf16(cache, "part@View1");
  const auto result = DrawingGeometryReader::ReadCachedSheet(
      XmlBytes(kw), definition, cache, {}, "A");
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().views_without_edges.empty());
  ASSERT_EQ(result.value().entities.size(), 2u);
  const auto *line = std::get_if<Line2D>(&result.value().entities[1]);
  ASSERT_NE(line, nullptr);
  EXPECT_NEAR(line->start.x, 0.3, 1e-12);
  EXPECT_NEAR(line->end.x, 0.32, 1e-12);
}

TEST(DrawingViewGeometryTest, KeepsFlatModelInScaleOfModel) {
  const auto result = DrawFlatBuckets({{{{0.0, 0.0}, {0.2, 0.2}}}});
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 1u);
  const auto *line = std::get_if<Line2D>(&result.value().entities[0]);
  ASSERT_NE(line, nullptr);
  EXPECT_NEAR(line->end.x, 0.12, 1e-12);
}

TEST(DrawingViewGeometryTest, AcceptsBoundsWidenedByAnnotations) {
  auto definition = PlacementFixture("V");
  SetF64(definition, 400u + 16u, 0.10 + 0.29);  // 200 mm beyond the clip bounds
  const std::vector<std::string> names = {"V"};
  const auto result =
      DrawingGeometryReader::ReadViewPlacements(definition, names);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_DOUBLE_EQ(result.value().front().outer_bounds.max.x, 0.39);
}

// The bytes before the transforms depend on the release.
class IdentityPlacementTest
    : public testing::TestWithParam<std::pair<uint8_t, uint8_t>> {};
INSTANTIATE_TEST_SUITE_P(DrawingViewGeometryTest, IdentityPlacementTest,
                         testing::Values(std::pair{uint8_t{2}, uint8_t{0xD7}},
                                         std::pair{uint8_t{4}, uint8_t{1}},
                                         std::pair{uint8_t{5}, uint8_t{1}}));

TEST_P(IdentityPlacementTest, ReadsIdentityViewPlacementTransform) {
  std::vector<uint8_t> def;
  AppendUtf16(def, "Zeichenansicht1");
  def.resize(def.size() + 32u, 0u);
  def.insert(def.end(), {GetParam().first, 0x00, GetParam().second, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
  for (int t = 0; t < 3; ++t) {
    def.push_back(0x00);
    AppendF64(def, t == 0 ? 0.0343 : 0.0);
    AppendF64(def, t == 0 ? 0.1941 : 0.0);
    AppendF64(def, 0.0);
    AppendF64(def, t == 0 ? 0.5 : 1.0);
    def.push_back(0x00);
  }
  for (double v : {0.0301, 0.1899, 0.1385, 0.2583, 0.0343, 0.1941, 0.1343,
                   0.2541, 0.0843, 0.2241, 0.0}) {
    AppendF64(def, v);
  }
  const std::vector<std::string> names = {"Zeichenansicht1"};
  auto result = DrawingGeometryReader::ReadViewPlacements(def, names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_EQ(result.value()[0].name, "Zeichenansicht1");
  EXPECT_DOUBLE_EQ(result.value()[0].scale, 0.5);
  EXPECT_DOUBLE_EQ(result.value()[0].translation.x, 0.0343);
  EXPECT_DOUBLE_EQ(result.value()[0].translation.y, 0.1941);
  EXPECT_DOUBLE_EQ(result.value()[0].model_to_view[0], 1.0);
  EXPECT_DOUBLE_EQ(result.value()[0].model_to_view[4], 1.0);
  EXPECT_DOUBLE_EQ(result.value()[0].model_to_view[8], 1.0);
}

TEST(DrawingViewGeometryTest, ReadsMixedRotatedAndIdentityViewPlacementTransform) {
  std::vector<uint8_t> def;
  AppendUtf16(def, "Zeichenansicht1");
  def.resize(def.size() + 32u, 0u);
  def.insert(def.end(), {0x05, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
  const std::array<double, 9> rot = {0.0, 1.0, 0.0, -1.0, 0.0, 0.0, 0.0, 0.0, 1.0};
  for (int t = 0; t < 3; ++t) {
    const bool has_rot = t < 2;
    def.push_back(has_rot ? 0x01 : 0x00);
    if (has_rot) {
      for (double v : rot) AppendF64(def, v);
    }
    AppendF64(def, t == 0 ? 0.3158 : 0.0);
    AppendF64(def, t == 0 ? 0.2272 : 0.0);
    AppendF64(def, 0.0);
    AppendF64(def, 1.0);
    def.push_back(0x00);
  }
  for (double v : {0.26, 0.17, 0.37, 0.28, 0.265, 0.175, 0.365, 0.275,
                   0.315, 0.225, 0.0}) {
    AppendF64(def, v);
  }
  const std::vector<std::string> names = {"Zeichenansicht1"};
  auto result = DrawingGeometryReader::ReadViewPlacements(def, names);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().size(), 1u);
  EXPECT_DOUBLE_EQ(result.value()[0].scale, 1.0);
  EXPECT_DOUBLE_EQ(result.value()[0].translation.x, 0.3158);
  EXPECT_DOUBLE_EQ(result.value()[0].model_to_view[1], 1.0);
  EXPECT_DOUBLE_EQ(result.value()[0].model_to_view[3], -1.0);
}

TEST(DrawingViewGeometryTest, ReadsLegacySchemaVersionDisplayObjectIds) {
  std::vector<uint8_t> def;
  AppendUtf16(def, "Blatt1");
  def.resize(def.size() + 16u, 0u);
  // SW 2023 (16000 = 0x3E80) and SW 2020 (13000 = 0x32C8) object IDs.
  AppendU32(def, 1798u);
  def.insert(def.end(), {0, 0, 0, 0, 0, 0, 0x80, 0x3E});
  AppendU32(def, 1815u);
  def.insert(def.end(), {0, 0, 0, 0, 0, 0, 0xC8, 0x32});
  // Objects from older releases keep their version in the same drawing.
  for (const uint16_t version : {3100, 3400, 3800, 4545, 4700}) {
    AppendU32(def, 2000u + version);
    def.insert(def.end(), {0, 0, 0, 0, 0, 0, static_cast<uint8_t>(version),
                           static_cast<uint8_t>(version >> 8)});
  }
  // Not a version.
  AppendU32(def, 1816u);
  def.insert(def.end(), {0, 0, 0, 0, 0, 0, 0x49, 0x0D});
  const std::vector<std::string> sheets = {"Blatt1"};
  auto ids = DrawingGeometryReader::ReadDisplayObjectIds(def, sheets, "Blatt1");
  ASSERT_TRUE(ids.ok()) << ids.error();
  ASSERT_EQ(ids.value().size(), 7u);
  EXPECT_EQ(ids.value()[0], 1798u);
  EXPECT_EQ(ids.value()[1], 1815u);
  EXPECT_EQ(ids.value()[2], 5100u);
  EXPECT_EQ(ids.value()[6], 6700u);
}

TEST(DrawingViewGeometryTest, ReadsIdsOfAllVersionsBehindLineStyles) {
  const std::vector<uint8_t> style_end = {0, 0, 0x80, 0xBF, 0, 0, 0, 0};
  std::vector<uint8_t> def;
  AppendUtf16(def, "Sheet1");
  const auto add = [&](uint32_t id, uint16_t version, bool styled) {
    def.resize(def.size() + 16u, 0u);
    if (styled)
      def.insert(def.end(), style_end.begin(), style_end.end());
    else
      def.insert(def.end(), style_end.size(), 0x11u);
    AppendU32(def, id);
    def.insert(def.end(), {0, 0, 0, 0, 0, 0, static_cast<uint8_t>(version),
                           static_cast<uint8_t>(version >> 8)});
  };
  add(501u, 2200u, true);
  add(502u, 4400u, true);
  add(503u, 1000u, true);
  // Elsewhere, only known versions prove an object.
  add(504u, 2200u, false);
  // Not versions.
  add(505u, 999u, true);
  add(506u, 25001u, true);
  const std::vector<std::string> sheets = {"Sheet1"};
  const auto ids =
      DrawingGeometryReader::ReadDisplayObjectIds(def, sheets, "Sheet1");
  ASSERT_TRUE(ids.ok()) << ids.error();
  EXPECT_EQ(ids.value(), (std::vector<uint32_t>{501u, 502u, 503u}));
}

TEST(DrawingViewGeometryTest, ReadsIdsOfNotesWithLinkedObjects) {
  const auto style_end = [](std::vector<uint8_t> &data) {
    data.insert(data.end(), {0, 0, 0x80, 0xBF, 0, 0, 0, 0});
  };
  const auto class_name = [](std::vector<uint8_t> &data,
                             std::string_view name) {
    data.insert(data.end(),
                {0xFF, 0xFF, 1, 0, static_cast<uint8_t>(name.size()), 0});
    data.insert(data.end(), name.begin(), name.end());
  };
  std::vector<uint8_t> def;
  AppendUtf16(def, "Sheet1");
  style_end(def);
  AppendU32(def, 2116u);
  class_name(def, "moLinkedDispObjArray_c");
  def.insert(def.end(), {1, 0});
  class_name(def, "moLinkToDispObj_c");
  AppendU32(def, 2110u);
  // Later notes have the tokens of the two classes.
  style_end(def);
  AppendU32(def, 2117u);
  def.insert(def.end(), {0xE2, 0xA5, 2, 0, 0xE4, 0xA5});
  // Without a line style, without links and with an unrelated second token.
  AppendU32(def, 2118u);
  def.insert(def.end(), {0xE2, 0xA5, 2, 0, 0xE4, 0xA5});
  style_end(def);
  AppendU32(def, 2119u);
  def.insert(def.end(), {0xE2, 0xA5, 0, 0, 0xE4, 0xA5});
  style_end(def);
  AppendU32(def, 2120u);
  def.insert(def.end(), {0xE2, 0xA5, 2, 0, 0xE8, 0xA5});
  AppendUtf16(def, "Sheet2");
  style_end(def);
  AppendU32(def, 2121u);
  def.insert(def.end(), {0xE2, 0xA5, 1, 0, 0xE4, 0xA5});
  const std::vector<std::string> sheets = {"Sheet1", "Sheet2"};
  const auto first =
      DrawingGeometryReader::ReadDisplayObjectIds(def, sheets, "Sheet1");
  ASSERT_TRUE(first.ok()) << first.error();
  EXPECT_EQ(first.value(), (std::vector<uint32_t>{2116u, 2117u}));
  const auto second =
      DrawingGeometryReader::ReadDisplayObjectIds(def, sheets, "Sheet2");
  ASSERT_TRUE(second.ok()) << second.error();
  EXPECT_EQ(second.value(), (std::vector<uint32_t>{2121u}));
}

} // namespace
} // namespace openswx
