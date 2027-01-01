// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>

#include "drawing_writer.h"
#include "modern_file_builder.h"
#include "record_database_builder.h"
#include "reference_writer.h"

namespace {
using nlohmann::json;
using openswx::test::Bytes;
using openswx::test::List;
using openswx::test::Map;
using openswx::test::Real;
using openswx::test::Small;
using openswx::test::Text;
namespace fs = std::filesystem;

class AnnotationsCliTest : public testing::Test {
 protected:
  void SetUp() override {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    root_ = fs::path(testing::TempDir()) /
            ("swx_annotations_" + std::to_string(now.count()));
    fs::create_directories(root_);
  }
  void TearDown() override {
    std::error_code error;
    fs::remove_all(root_, error);
  }
  void Write(const Bytes& database) {
    WriteStreams({{"Contents/PMISemanticDataDB", database}});
  }
  void WriteStreams(const openswx::test::Streams& streams) {
    const Bytes file = openswx::test::MakeModernFile(streams);
    std::ofstream out(root_ / "input.SLDDRW", std::ios::binary);
    out.write(reinterpret_cast<const char*>(file.data()),
              static_cast<std::streamsize>(file.size()));
    ASSERT_TRUE(out.good());
  }
  // Returns the exit status.
  int Run(const std::string& options, const std::string& environment = "") {
    const std::string command = environment + " '" SWX_DUMP_EXECUTABLE "' " +
                                options + " '" +
                                (root_ / "input.SLDDRW").string() + "' > '" +
                                (root_ / "out.json").string() + "' 2> '" +
                                (root_ / "error.txt").string() + "'";
    return std::system(command.c_str());
  }
  json Output() {
    std::ifstream in(root_ / "out.json");
    return json::parse(in, nullptr, false);
  }
  fs::path root_;
};

TEST_F(AnnotationsCliTest, PrintsAnnotations) {
  Write(openswx::test::MakeDatabase(
      {Map({{"annoType", Small(1)},
            {"iDString", Text("<objID=7>")},
            {"cadText", Text("RD1")},
            {"dimItems", List({Map({{"dimSubType", Text("Linear")},
                                    {"value", Real(0.5)}})})}}),
       Map({{"annoType", Small(6)}, {"label", Text("A")}})}));
  ASSERT_EQ(Run("--drawing-annotations"), 0);
  const json out = Output();
  EXPECT_EQ(out["stored"], true);
  EXPECT_EQ(out["unreadable"], 0);
  ASSERT_EQ(out["annotations"].size(), 2u);
  const json& dimension = out["annotations"][0];
  EXPECT_EQ(dimension["type"], "dimension");
  EXPECT_EQ(dimension["number"], 7);
  EXPECT_EQ(dimension["values"][0]["value"], 0.5);
  EXPECT_FALSE(dimension.contains("edges"));
  EXPECT_EQ(out["annotations"][1]["label"], "A");

  ASSERT_EQ(Run("", "SWX_DUMP_DRAWING_ANNOTATIONS=1"), 0);
  EXPECT_EQ(Output(), out);
  // Another option comes first.
  ASSERT_EQ(Run("--list-streams", "SWX_DUMP_DRAWING_ANNOTATIONS=1"), 0);
  EXPECT_NE(Output(), out);
}

// Writes the head that all annotations have.
void AppendHead(Bytes& out, uint32_t number) {
  using openswx::test::AppendAll;
  AppendAll(out, {0xff, 0xff, 5, 0});
  out.insert(out.end(), 9, uint8_t{1});
  AppendAll(out, {0, 0, 0x80, 0xbf, 0, 0, 0, 0});
  openswx::test::AppendU32(out, number);
  out.insert(out.end(), 6, uint8_t{0});
  openswx::test::AppendU16(out, openswfeat::test::kDrawingVersion);
  out.insert(out.end(), 500, uint8_t{1});
}
// Writes the link to the first dimension of a sketch.
void AppendSketchLink(Bytes& out) {
  constexpr uint32_t kSketch = 40, kDimension = 1;
  openswx::test::AppendU32(out, 0);
  for (const uint32_t value : {kSketch, kDimension, 0U, 1U, 1U, 0U})
    openswx::test::AppendU16(out, value);
  for (int i = 0; i < 4; ++i)
    openswx::test::AppendAll(out, {0xff, 0xfe, 0xff, 0});
}

TEST_F(AnnotationsCliTest, LinksDimensionsInSketches) {
  openswfeat::test::DrawingWriter in;
  in.Lines(41);
  in.Dimension(1, "D1", 0.5, {1, {{"sgLineHandle", 0}, {"sgLineHandle", 1}}});
  in.Dimension(0, "D2", 0.5, {1, {{"sgPointHandle", 0}, {"sgPointHandle", 1}}});
  AppendHead(in.out, 7);
  AppendSketchLink(in.out);
  WriteStreams(
      {{"Contents/PMISemanticDataDB",
        openswx::test::MakeDatabase(
            {Map({{"annoType", Small(1)},
                  {"iDString", Text("<objID=7>")},
                  {"cadText", Text("D1")},
                  {"dimItems", List({Map({{"dimSubType", Text("Ordinate")},
                                          {"value", Real(0.5)}})})}})})},
       {"Contents/Definition", in.out},
       {"_MO_VERSION_" + std::to_string(openswfeat::test::kDrawingVersion) +
            "/History",
        {1}}});
  ASSERT_EQ(Run("--drawing-annotations"), 0);
  const json out = Output();
  ASSERT_EQ(out["annotations"].size(), 1u);
  const json& dimension = out["annotations"][0];
  EXPECT_EQ(dimension["link"], "linked");
  EXPECT_EQ(dimension["in_sketch"], true);
  EXPECT_EQ(dimension["drawn_ends"], 1);
  EXPECT_EQ(dimension["complete"], true);
  ASSERT_EQ(dimension["edges"].size(), 1u);
  EXPECT_EQ(dimension["edges"][0]["faces"][0]["steps"][0]["feature"], 41);

  // D2 does not refer to the model.
  ASSERT_EQ(Run("--dimension-references"), 0);
  const json listed = Output();
  ASSERT_EQ(listed["dimensions"].size(), 1u);
  EXPECT_EQ(listed["dimensions"][0]["name"], "D1");
  EXPECT_EQ(listed["dimensions"][0]["in_sketch"], true);
}

TEST_F(AnnotationsCliTest, LinksSymbols) {
  openswfeat::test::DrawingWriter in;
  AppendHead(in.out, 7);
  openswx::test::AppendText(in.out, "Detail1");
  openswx::test::AppendAll(in.out,
                           {0,    0,    0, 0, 0, 0, 0,    0x40, 0xff, 0xff,
                            0xff, 0xff, 0, 0, 0, 0, 0xff, 0xfe, 0xff, 0});
  for (const uint32_t value : {0U, 20U, 1U})
    openswx::test::AppendU16(in.out, value);
  in.Tag(openswfeat::test::kFirstDrawingClass);  // of the point
  for (const double value : {0.1, 0.2, 0.3})
    openswx::test::AppendF64(in.out, value);
  in.Edge(41);
  const auto symbol = [](const std::string& number) {
    return Map({{"annoType", Small(8)}, {"iDString", Text(number)}});
  };
  WriteStreams(
      {{"Contents/PMISemanticDataDB",
        openswx::test::MakeDatabase({symbol("<objID=7>"), symbol("")})},
       {"Contents/Definition", in.out},
       {"_MO_VERSION_" + std::to_string(openswfeat::test::kDrawingVersion) +
            "/History",
        {1}}});
  ASSERT_EQ(Run("--drawing-annotations"), 0);
  const json out = Output();
  ASSERT_EQ(out["annotations"].size(), 2u);
  const json& linked = out["annotations"][0];
  EXPECT_EQ(linked["link"], "linked");
  EXPECT_EQ(linked["complete"], true);
  ASSERT_EQ(linked["edges"].size(), 1u);
  EXPECT_EQ(linked["edges"][0]["faces"][0]["steps"][0]["feature"], 41);
  EXPECT_EQ(out["annotations"][1]["link"], "no number");
  EXPECT_FALSE(out["annotations"][1].contains("edges"));
}

TEST_F(AnnotationsCliTest, LinksSymbolsToDimensions) {
  openswfeat::test::DrawingWriter in;
  AppendHead(in.out, 7);
  const Bytes name_flags = {0,    0,    0,    0,    0, 0, 0, 0x40,
                            0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0};
  openswx::test::AppendText(in.out, "Detail1");
  in.out.insert(in.out.end(), name_flags.begin(), name_flags.end());
  openswx::test::AppendText(in.out, "");
  for (const uint32_t value : {0U, 20U, 1U})
    openswx::test::AppendU16(in.out, value);
  in.Tag(openswfeat::test::kFirstDrawingClass);  // of the point
  for (const double value : {0.1, 0.2, 0.3, 0.4})
    openswx::test::AppendF64(in.out, value);
  in.out.resize(in.out.size() + 300, uint8_t{1});
  openswx::test::AppendText(in.out, "RD1");
  in.out.insert(in.out.end(), name_flags.begin(), name_flags.end());
  openswx::test::AppendText(in.out, "");
  openswx::test::AppendU16(in.out, 0);
  openswx::test::AppendF64(in.out, 0.5);
  in.Edge(41);
  WriteStreams(
      {{"Contents/PMISemanticDataDB",
        openswx::test::MakeDatabase(
            {Map({{"annoType", Small(8)}, {"iDString", Text("<objID=7>")}})})},
       {"Contents/Definition", in.out},
       {"_MO_VERSION_" + std::to_string(openswfeat::test::kDrawingVersion) +
            "/History",
        {1}}});
  ASSERT_EQ(Run("--drawing-annotations"), 0);
  const json out = Output();
  ASSERT_EQ(out["annotations"].size(), 1u);
  const json& symbol = out["annotations"][0];
  EXPECT_EQ(symbol["link"], "linked");
  EXPECT_FALSE(symbol.contains("edges"));
  EXPECT_EQ(symbol["dimension"]["name"], "RD1");
  EXPECT_EQ(symbol["dimension"]["value"], 0.5);
  EXPECT_EQ(symbol["dimension"]["edges"].size(), 1u);
}

TEST_F(AnnotationsCliTest, ReportsErrors) {
  Write({1, 2, 3});
  EXPECT_NE(Run("--drawing-annotations"), 0);
  EXPECT_NE(Run("--drawing-annotations --mates"), 0);
  EXPECT_NE(Run("--list-streams", "SWX_DUMP_DRAWING_ANNOTATIONS=yes"), 0);
}
}  // namespace
