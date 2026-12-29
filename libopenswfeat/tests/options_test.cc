// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "options.h"

#include <gtest/gtest.h>

#include <vector>

namespace swx_features {
namespace {

openswx::Result<Options> Parse(std::vector<std::string_view> arguments,
                               std::optional<std::string_view> faces = {},
                               std::optional<std::string_view> dimensions = {},
                               std::optional<std::string_view> sketches = {},
                               std::optional<std::string_view> json = {}) {
  return ParseOptions(arguments, {faces, dimensions, sketches, json});
}

TEST(OptionsTest, FilesAndDefaults) {
  const auto options = Parse({"a.SLDPRT", "b.SLDPRT"});
  ASSERT_TRUE(options.ok());
  EXPECT_FALSE(options.value().faces);
  EXPECT_FALSE(options.value().dimensions);
  EXPECT_FALSE(options.value().help);
  EXPECT_EQ(options.value().files.size(), 2);
}

TEST(OptionsTest, ArgumentsWinOverTheEnvironment) {
  EXPECT_TRUE(Parse({"a"}, "1").value().faces);
  EXPECT_FALSE(Parse({"a"}, "0").value().faces);
  EXPECT_TRUE(Parse({"--faces", "a"}, "0").value().faces);
  EXPECT_FALSE(Parse({"--faces=0", "a"}, "1").value().faces);
}

TEST(OptionsTest, SwitchesAreIndependent) {
  const auto options = Parse({"--dimensions", "a"}, "0").value();
  EXPECT_TRUE(options.dimensions);
  EXPECT_FALSE(options.faces);
  EXPECT_TRUE(Parse({"a"}, {}, "1").value().dimensions);
  EXPECT_FALSE(Parse({"--dimensions=0", "a"}, {}, "1").value().dimensions);
  EXPECT_FALSE(options.sketches);
  EXPECT_TRUE(Parse({"--sketches", "a"}).value().sketches);
  EXPECT_TRUE(Parse({"a"}, {}, {}, "1").value().sketches);
  EXPECT_FALSE(Parse({"--sketches=0", "a"}, {}, {}, "1").value().sketches);
}

TEST(OptionsTest, Json) {
  EXPECT_FALSE(Parse({"a"}).value().json);
  EXPECT_TRUE(Parse({"--json", "a"}).value().json);
  EXPECT_TRUE(Parse({"a"}, {}, {}, {}, "1").value().json);
  EXPECT_FALSE(Parse({"--json=0", "a"}, {}, {}, {}, "1").value().json);
  EXPECT_FALSE(Parse({"a"}, {}, {}, {}, "yes").ok());
}

TEST(OptionsTest, Errors) {
  EXPECT_FALSE(Parse({}).ok());
  EXPECT_FALSE(Parse({"--faces"}).ok());
  EXPECT_FALSE(Parse({"--faces=yes", "a"}).ok());
  EXPECT_FALSE(Parse({"--face", "a"}).ok());
  EXPECT_FALSE(Parse({"a"}, "yes").ok());
  EXPECT_FALSE(Parse({"a"}, "").ok());
  EXPECT_FALSE(Parse({"--dimensions=", "a"}).ok());
  EXPECT_FALSE(Parse({"a"}, {}, "2").ok());
  EXPECT_TRUE(Parse({"--help"}).ok());
}

}  // namespace
}  // namespace swx_features
