// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>

#include "modern_file_builder.h"
#include "record_database_builder.h"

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
    const Bytes file = openswx::test::MakeModernFile(
        {{"Contents/PMISemanticDataDB", database}});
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

TEST_F(AnnotationsCliTest, ReportsErrors) {
  Write({1, 2, 3});
  EXPECT_NE(Run("--drawing-annotations"), 0);
  EXPECT_NE(Run("--drawing-annotations --mates"), 0);
  EXPECT_NE(Run("--list-streams", "SWX_DUMP_DRAWING_ANNOTATIONS=yes"), 0);
}
}  // namespace
