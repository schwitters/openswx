// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <string_view>

#include "openswx/svg_writer.h"

namespace openswx {
namespace {

TEST(SvgWriterTest, WritesAutoCroppedUprightSvg) {
  DrawingSheetGeometry sheet{"List & 1", {}};
  sheet.entities.emplace_back(
      Line2D{{0.01, 0.02}, {0.03, 0.04}, {}, "Revision & table"});
  sheet.entities.emplace_back(TextAnnotation{
      "A & B", {0.01, 0.02}, 0.5, 0.002, 0.006, "Arial", "Notes"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  const std::string &svg = result.value();
  EXPECT_NE(svg.find("<svg xmlns="), std::string::npos);
  EXPECT_NE(svg.find("<title>List &amp; 1</title>"), std::string::npos);
  EXPECT_NE(svg.find("<line x1=\"10\" y1=\"-20\""), std::string::npos);
  EXPECT_NE(svg.find(">A &amp; B</text>"), std::string::npos);
  EXPECT_NE(svg.find("rotate(-28.647"), std::string::npos);
  EXPECT_NE(svg.find("Revision &amp; table"), std::string::npos);
}

TEST(SvgWriterTest, WritesBoldTextWeight) {
  DrawingSheetGeometry sheet{"Notes", {}};
  TextAnnotation text{"Instruction", {.01, .02}, 0, .003};
  text.bold = true;
  sheet.entities.emplace_back(text);
  auto result = SvgWriter::WriteSheet(sheet);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("font-weight=\"bold\""), std::string::npos);
}

TEST(SvgWriterTest, WritesFilledArcsAndRegions) {
  DrawingSheetGeometry sheet;
  sheet.name = "Fills";
  Arc2D sector{{.02, .01}, {.01, .02}, {.01, .01}, 1.0, {}, "sector", true};
  Arc2D disc{{.05, .01}, {.05, .01}, {.04, .01}, 1.0, {}, "disc", true};
  disc.style.rgb = 0x0000FFu;
  FilledRegion2D region;
  region.loops = {{{0, 0}, {.004, 0}, {.004, .004}},
                  {{.002, .001}, {.003, .001}, {.003, .002}}};
  sheet.entities = {sector, disc, region};

  const auto svg = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(svg.ok()) << svg.error();
  EXPECT_NE(svg.value().find("M 10 -10 L 20 -10 A 10 10 0 0 0 10 -20 Z\" "
                             "fill=\"#000000\" stroke=\"none\""),
            std::string::npos);
  // The outline itself is not closed.
  EXPECT_NE(svg.value().find("M 20 -10 A 10 10 0 0 0 10 -20\" fill=\"none\""),
            std::string::npos);
  EXPECT_NE(svg.value().find("r=\"10\" fill=\"#0000ff\""), std::string::npos);
  EXPECT_NE(svg.value().find("M 0 -0 L 4 -0 L 4 -4 Z M 2 -1 L 3 -1 L 3 -2 Z \" "
                             "fill=\"#000000\" fill-rule=\"evenodd\""),
            std::string::npos);
}

TEST(SvgWriterTest, GroupsTheEntitiesOfViewsInTheirOrder) {
  DrawingSheetGeometry sheet;
  sheet.name = "Views";
  sheet.views = {{"View & 1",
                  "plate.SLDPRT",
                  {1, 0, 0, 0, 0, -1, 0, 1, 0},
                  0.5,
                  {0.1, 0.2}},
                 {"View2", "", {1, 0, 0, 0, 1, 0, 0, 0, 1}, 1.0, {0, 0}}};
  for (const std::optional<std::size_t> view :
       {std::optional<std::size_t>(), std::optional<std::size_t>(0u),
        std::optional<std::size_t>(0u), std::optional<std::size_t>(1u),
        std::optional<std::size_t>(0u)}) {
    Line2D line{{0, 0}, {.01, .01}, {}, "line"};
    line.view = view;
    sheet.entities.emplace_back(line);
  }

  const auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  const std::string first =
      "<g data-swx-view=\"View &amp; 1\" data-swx-doc=\"plate.SLDPRT\" "
      "data-swx-matrix=\"1 0 0 0 0 -1 0 1 0\" data-swx-scale=\"0.5\" "
      "data-swx-translation=\"0.1 0.2\">";
  const std::string second =
      "<g data-swx-view=\"View2\" data-swx-matrix=\"1 0 0 0 1 0 0 0 1\" "
      "data-swx-scale=\"1\" data-swx-translation=\"0 0\">";
  std::string structure;
  std::size_t at = 0;
  while ((at = result.value().find('<', at)) != std::string::npos) {
    const std::string_view rest = std::string_view(result.value()).substr(at++);
    if (rest.starts_with(first))
      structure += "1(";
    else if (rest.starts_with(second))
      structure += "2(";
    else if (rest.starts_with("</g>"))
      structure += ")";
    else if (rest.starts_with("<line"))
      structure += "-";
  }
  // The last one closes the group around all entities.
  EXPECT_EQ(structure, "-1(--)2(-)1(-))");
}

TEST(SvgWriterTest, RejectsEntityOfMissingView) {
  DrawingSheetGeometry sheet;
  Line2D line{{0, 0}, {.01, .01}, {}, "line"};
  line.view = 0u;
  sheet.entities.emplace_back(line);
  EXPECT_FALSE(SvgWriter::WriteSheet(sheet).ok());
}

TEST(SvgWriterTest, RejectsEmptySheet) {
  auto result = SvgWriter::WriteSheet({"Empty", {}});
  EXPECT_FALSE(result.ok());
}

TEST(SvgWriterTest, UsesDocumentWidthsForSourceLineWeights) {
  DrawingSheetGeometry sheet{"Line weights", {}};
  sheet.line_weights_m = {0.000180000002728775, 0.00025,
                          0.000349999987520278, 0.0005,
                          0.0007,  0.001,   0.0014,  0.002};
  LineStyle thin;
  thin.source_line_weight = 0;
  LineStyle thick;
  thick.source_line_weight = 2;
  sheet.entities.emplace_back(
      Line2D{{0.01, 0.01}, {0.02, 0.01}, thin, "thin"});
  sheet.entities.emplace_back(
      Arc2D{{0.04, 0.01}, {0.04, 0.01}, {0.03, 0.01}, 1.0, thick,
            "thick"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("stroke-width=\"0.18\""), std::string::npos);
  EXPECT_NE(result.value().find("stroke-width=\"0.35\""), std::string::npos);
}

TEST(SvgWriterTest, WritesExplicitTextAnchor) {
  DrawingSheetGeometry sheet{"Anchors", {}};
  sheet.entities.emplace_back(TextAnnotation{"Middle",
                                             {0.01, 0.02},
                                             0.0,
                                             0.002,
                                             0.006,
                                             "Arial",
                                             "Table",
                                             TextAnchor::kMiddle});
  sheet.entities.emplace_back(TextAnnotation{"End",
                                             {0.02, 0.02},
                                             0.0,
                                             0.002,
                                             0.006,
                                             "Arial",
                                             "Table",
                                             TextAnchor::kEnd});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("text-anchor=\"middle\""), std::string::npos);
  EXPECT_NE(result.value().find("text-anchor=\"end\""), std::string::npos);
}

TEST(SvgWriterTest, ConvertsCapHeightAndUsesCachedTextRunWidth) {
  DrawingSheetGeometry sheet{"Text metrics", {}};
  TextAnnotation annotation{"AB", {0.01, 0.02}, 0.0, 0.003, 0.0,
                            "Century Gothic", "DisplayLists"};
  annotation.rendered_width = 0.0075;
  sheet.entities.emplace_back(annotation);

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("font-size=\"4\""), std::string::npos);
  EXPECT_NE(result.value().find(
                "textLength=\"7.5\" lengthAdjust=\"spacing\""),
            std::string::npos);
}

TEST(SvgWriterTest, ContinuesDashPatternAcrossShortCollinearSegments) {
  DrawingSheetGeometry sheet{"Dashes", {}};
  LineStyle centre;
  centre.pattern = LinePattern::kCenter;
  LineStyle hidden;
  hidden.pattern = LinePattern::kHidden;
  sheet.entities.emplace_back(
      Line2D{{0.01, 0.02}, {0.015, 0.02}, centre, "axis"});
  sheet.entities.emplace_back(
      Line2D{{0.015, 0.02}, {0.02, 0.02}, centre, "axis"});
  sheet.entities.emplace_back(
      Line2D{{0.02, 0.02}, {0.025, 0.02}, centre, "axis"});
  // Turns, disconnected pieces, style changes and different owners restart.
  sheet.entities.emplace_back(
      Line2D{{0.025, 0.02}, {0.025, 0.025}, centre, "axis"});
  sheet.entities.emplace_back(
      Line2D{{0.03, 0.03}, {0.03, 0.035}, centre, "axis"});
  sheet.entities.emplace_back(
      Line2D{{0.03, 0.035}, {0.03, 0.04}, hidden, "axis"});
  sheet.entities.emplace_back(
      Line2D{{0.03, 0.04}, {0.03, 0.045}, hidden, "other"});
  auto result = SvgWriter::WriteSheet(sheet);
  ASSERT_TRUE(result.ok()) << result.error();
  const auto &svg = result.value();
  EXPECT_NE(svg.find("stroke-dashoffset=\"5\""), std::string::npos);
  EXPECT_NE(svg.find("stroke-dashoffset=\"10\""), std::string::npos);
  std::size_t count = 0;
  for (std::size_t at = 0;
       (at = svg.find("stroke-dashoffset=", at)) != std::string::npos; ++at) {
    ++count;
  }
  EXPECT_EQ(count, 2u);
}

TEST(SvgWriterTest, ContinuesDashPatternAlongCurves) {
  DrawingSheetGeometry sheet{"Dashes", {}};
  LineStyle hidden;
  hidden.pattern = LinePattern::kHidden;
  // Two pieces of a curve, each one shorter than a dash, then a corner.
  sheet.entities.emplace_back(
      Line2D{{0.010, 0.02}, {0.011, 0.02}, hidden, "edge"});
  sheet.entities.emplace_back(
      Line2D{{0.011, 0.02}, {0.0118, 0.0204}, hidden, "edge"});
  sheet.entities.emplace_back(
      Line2D{{0.0118, 0.0204}, {0.0114, 0.0212}, hidden, "edge"});
  const auto result = SvgWriter::WriteSheet(sheet);
  ASSERT_TRUE(result.ok()) << result.error();
  const std::string &svg = result.value();
  const std::size_t found = svg.find("stroke-dashoffset=");
  ASSERT_NE(found, std::string::npos);
  EXPECT_NEAR(std::stod(svg.substr(found + 19u)), 1.0, 1e-9);
  EXPECT_EQ(svg.find("stroke-dashoffset=", found + 1u), std::string::npos);
}

TEST(SvgWriterTest, UsesPhysicalSheetSizeWhenAvailable) {
  DrawingSheetGeometry sheet{"List1", {}};
  sheet.width_m = 0.420;
  sheet.height_m = 0.297;
  sheet.entities.emplace_back(Line2D{{0.0, 0.0}, {0.1, 0.1}, {}, "view"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("width=\"420mm\" height=\"297mm\""),
            std::string::npos);
  EXPECT_NE(result.value().find("viewBox=\"0 -297 420 297\""),
            std::string::npos);
}

TEST(SvgWriterTest, WritesCenterLineDashPattern) {
  DrawingSheetGeometry sheet{"List2", {}};
  LineStyle style;
  style.pattern = LinePattern::kCenter;
  sheet.entities.emplace_back(
      Line2D{{0.01, 0.02}, {0.10, 0.02}, style, "DisplayLists"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find(
                "stroke-dasharray=\"15.24 1.27 1.27 1.27\""),
            std::string::npos);
}

TEST(SvgWriterTest, WritesNativeHiddenAndCuttingPlaneDashPatterns) {
  DrawingSheetGeometry sheet{"List2", {}};
  LineStyle hidden;
  hidden.pattern = LinePattern::kHidden;
  LineStyle chain;
  chain.pattern = LinePattern::kChain;
  sheet.entities.emplace_back(
      Line2D{{0.01, 0.02}, {0.10, 0.02}, hidden, "DisplayLists"});
  sheet.entities.emplace_back(
      Line2D{{0.01, 0.03}, {0.10, 0.03}, chain, "DisplayLists"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("stroke-dasharray=\"1.27 0.635\""),
            std::string::npos);
  EXPECT_NE(result.value().find("stroke-linecap=\"butt\""),
            std::string::npos);
  EXPECT_NE(result.value().find(
                "stroke-dasharray=\"6.35 1.27 1.27 1.27\""),
            std::string::npos);
}

TEST(SvgWriterTest, CentersCuttingPlanePatternAtBothEnds) {
  DrawingSheetGeometry sheet{"List2", {}};
  LineStyle chain;
  chain.pattern = LinePattern::kChain;
  sheet.entities.emplace_back(
      Line2D{{0.01, 0.02}, {0.02, 0.02}, chain, "DisplayLists"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("stroke-dashoffset=\"3.255\""),
            std::string::npos);
}

TEST(SvgWriterTest, WritesThickEndsForCuttingPlanePattern) {
  DrawingSheetGeometry sheet{"List2", {}};
  sheet.line_weights_m[0] = 0.00018;
  LineStyle chain;
  chain.pattern = LinePattern::kChainThick;
  sheet.entities.emplace_back(
      Line2D{{0.01, 0.02}, {0.04, 0.02}, chain, "DisplayLists"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find(
                "x1=\"10\" y1=\"-20\" x2=\"20\" y2=\"-20\""),
            std::string::npos);
  EXPECT_NE(result.value().find(
                "x1=\"40\" y1=\"-20\" x2=\"30\" y2=\"-20\""),
            std::string::npos);
  EXPECT_NE(result.value().find(
                "stroke-width=\"0.54\" stroke-linecap=\"butt\""),
            std::string::npos);
  std::size_t ends = 0;
  for (std::size_t at = 0;
       (at = result.value().find("data-role=\"cutting-plane-end\"", at)) !=
       std::string::npos;
       ++at) {
    ++ends;
  }
  EXPECT_EQ(ends, 2u);
}

TEST(SvgWriterTest, WritesCircularDisplayListArc) {
  DrawingSheetGeometry sheet{"Arc", {}};
  sheet.width_m = 0.420;
  sheet.height_m = 0.297;
  sheet.entities.emplace_back(Arc2D{{0.08, 0.12},
                                    {0.07, 0.16},
                                    {0.06, 0.14},
                                    1.0,
                                    LineStyle{},
                                    "Contents/DisplayLists/arc/objID=42"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("<path d=\"M 80 -120 A"), std::string::npos);
  EXPECT_NE(result.value().find("0 0 70 -160\" fill=\"none\""),
            std::string::npos);
  EXPECT_NE(result.value().find("DisplayLists/arc/objID=42"),
            std::string::npos);
}

TEST(SvgWriterTest, WritesFullCircleArcAsCircle) {
  DrawingSheetGeometry sheet{"Full circle", {}};
  sheet.width_m = 0.420;
  sheet.height_m = 0.297;
  sheet.entities.emplace_back(Arc2D{{0.395, 0.285},
                                    {0.395, 0.285},
                                    {0.3935, 0.285},
                                    1.0,
                                    LineStyle{},
                                    "Contents/DisplayLists/arc/sheet=List2"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("<circle cx=\"393.5\" cy=\"-285\" r=\"1.5\""),
            std::string::npos);
  EXPECT_NE(result.value().find("DisplayLists/arc/sheet=List2"),
            std::string::npos);
  EXPECT_EQ(result.value().find("<path d=\"M 395 -285 A 1.5 1.5"),
            std::string::npos);
}

TEST(SvgWriterTest, WritesFilledTriangleWithoutTessellationEdges) {
  DrawingSheetGeometry sheet{"Shaded", {}};
  sheet.entities.emplace_back(
      FilledTriangle2D{{{{0.01, 0.02}, {0.03, 0.02}, {0.02, 0.04}}},
                       0xC0D0E0u,
                       0.75,
                       "Contents/VBLists/uoTempFaceTessData_c"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("<polygon points=\"10,-20 30,-20 20,-40 \""),
            std::string::npos);
  EXPECT_NE(result.value().find("fill=\"#c0d0e0\" stroke=\"none\""),
            std::string::npos);
  EXPECT_NE(result.value().find("fill-opacity=\"0.75\""), std::string::npos);
}

TEST(SvgWriterTest, EmbedsRgbaSketchBitmapAsPng) {
  DrawingSheetGeometry sheet{"Bitmap", {}};
  sheet.width_m = 0.420;
  sheet.height_m = 0.297;
  sheet.entities.emplace_back(RasterImage2D{{0.38, 0.03},
                                            0.02,
                                            0.01,
                                            1u,
                                            1u,
                                            {0, 0, 0, 255},
                                            "Contents/SketchBitmap0",
                                            {}});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("<image x=\"380\" y=\"-40\" width=\"20\""),
            std::string::npos);
  EXPECT_NE(result.value().find("href=\"data:image/png;base64,iVBORw0KGgo"),
            std::string::npos);
  EXPECT_NE(result.value().find("Contents/SketchBitmap0"), std::string::npos);

  // A stored PNG file is embedded unchanged.
  RasterImage2D stored;
  stored.png = {1, 2, 3};
  sheet.entities = {stored};
  result = SvgWriter::WriteSheet(sheet);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("href=\"data:image/png;base64,AQID\""),
            std::string::npos);
}

TEST(SvgWriterTest, WritesLinearDimensionWithRotatedText) {
  DrawingSheetGeometry sheet{"List1", {}};
  sheet.width_m = 0.420;
  sheet.height_m = 0.297;
  sheet.entities.emplace_back(
      Dimension{"1462",
                {0.03, 0.12},
                1.462,
                0.1462,
                DimensionOrientation::kVertical,
                123u,
                "Contents/Definition/moDimBackupDef_c/RD1"});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find(">1462</text>"), std::string::npos);
  EXPECT_NE(result.value().find("rotate(-90 30 -120)"), std::string::npos);
  EXPECT_NE(result.value().find(
                "font-family=\"osifont, 'DejaVu Sans', Arial, sans-serif\""),
            std::string::npos);
  EXPECT_NE(result.value().find("<path d=\"M 30 -193.1"), std::string::npos);
  EXPECT_NE(result.value().find("moDimBackupDef_c/RD1"), std::string::npos);
}

TEST(SvgWriterTest, WritesBomBalloonTextLeaderAndArrow) {
  DrawingSheetGeometry sheet{"List1", {}};
  sheet.width_m = 0.420;
  sheet.height_m = 0.297;
  sheet.entities.emplace_back(
      BomBalloon{"3",
                 {0.349, 0.248},
                 {0.334, 0.223},
                 456u,
                  "Contents/Definition/moDisplayBalloonNote_c",
                  false,
                  {},
                  0.00573480845333});

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find(">3</text>"), std::string::npos);
  EXPECT_NE(result.value().find("<line x1=\"334\" y1=\"-223\""),
            std::string::npos);
  EXPECT_NE(result.value().find("<path d=\"M 334 -223"), std::string::npos);
  EXPECT_NE(
      result.value().find(
          "font-family=\"SWTxt, 'Century Gothic', 'DejaVu Sans', Arial, "
          "sans-serif\""),
      std::string::npos);
  EXPECT_NE(result.value().find("font-size=\"5.73480845333\""),
            std::string::npos);
  EXPECT_NE(result.value().find("moDisplayBalloonNote_c"), std::string::npos);
}

TEST(SvgWriterTest, DoesNotDuplicateCachedBomBalloonLeader) {
  DrawingSheetGeometry sheet{"List1", {}};
  sheet.width_m = 0.420;
  sheet.height_m = 0.297;
  BomBalloon balloon{"3",
                     {0.349, 0.248},
                     {0.334, 0.223},
                     456u,
                     "Contents/Definition/moDisplayBalloonNote_c",
                     false,
                     {}};
  balloon.has_cached_leader = true;
  balloon.cached_leader_point = {0.342, 0.230};
  sheet.entities.emplace_back(balloon);

  auto result = SvgWriter::WriteSheet(sheet);

  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().find("<line x1=\"334\" y1=\"-223\""),
            std::string::npos);
  EXPECT_NE(result.value().find("<path d=\"M 334 -223"), std::string::npos);
  EXPECT_NE(result.value().find(">3</text>"), std::string::npos);
}

TEST(SvgWriterTest, KeepsXmlEmSizeAndProvidesSansSerifFallback) {
  DrawingSheetGeometry sheet{"A", {}};
  TextAnnotation text{"TABLE", {0.02, 0.02}, 0, 0.003, 0, "Arial", "table"};
  text.height_is_cap_height = false;
  sheet.entities.emplace_back(text);
  auto result = SvgWriter::WriteSheet(sheet);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_NE(result.value().find("font-size=\"3\""), std::string::npos);
  EXPECT_NE(result.value().find("font-family=\"Arial, sans-serif\""),
            std::string::npos);
}

} // namespace
} // namespace openswx
