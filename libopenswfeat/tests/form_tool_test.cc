// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/form_tool.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kToolId = 50, kPositionId = 51, kOrientationId = 53;
constexpr uint32_t kOtherSketchId = 60, kBlockId = 61;
constexpr uint32_t kMinusOne = 0xffffffff;
constexpr uint16_t kNameTag = 0x8009;

struct StoredFormTool {
  std::vector<uint32_t> sketches{kPositionId, kOrientationId};
  std::string path = "C:\\folder\\louver.sldprt";
  std::string name = "louver";
  int files = 1;
  std::string configuration = "Small";
  uint32_t reference = kMinusOne;
  uint32_t is_overridden = 0;
  uint32_t punch = 1;
  uint32_t profile = 0;
  uint32_t center = 0;
  double x = 0.25;
  double angle = 0.5;
  uint32_t is_linked = 0;
  uint32_t last = 2;
  /// The older layout, which has no configuration, point and angle.
  bool is_old = false;
  /// The document of the tool has a sketch and another feature.
  bool has_features = false;
  /// How often the settings are there.
  int copies = 1;
};

class FormToolWriter : public ExtrusionWriter {
 public:
  FormToolWriter() { Feature("moSensorFolder_c", 22, "Sensors"); }

  void FormTool(const StoredFormTool& tool) {
    Feature("moFormToolInstance_c", kToolId, "Louver");
    AppendZeros(out, 30);
    for (const uint32_t id : tool.sketches) Sketch(id);
    AppendZeros(out, 30);
    for (int i = 0; i < tool.files; ++i) File(tool);
    if (tool.has_features) {
      Sketch(kOtherSketchId);
      Feature("moICE_c", kBlockId, "Block");
    }
    AppendZeros(out, 30);
    for (int i = 0; i < tool.copies; ++i) Settings(tool);
    AppendZeros(out, 30);
  }
  void Sketch(uint32_t id) {
    Feature("moProfileFeature_c", id, "Sketch" + std::to_string(id));
    AppendZeros(out, 30);
  }

 private:
  void File(const StoredFormTool& tool) {
    AppendU16(out, 0);
    AppendU32(out, 77);
    AppendU16(out, kNameTag);
    AppendU16(out, kNameTag);
    AppendText(out, tool.path);
    AppendU16(out, kNameTag);
    AppendText(out, tool.name);
  }
  void Settings(const StoredFormTool& tool) {
    AppendText(out, tool.is_old ? "" : tool.configuration);
    AppendU32(out, tool.reference);
    AppendZeros(out, tool.is_old ? 2 : 12);
    AppendText(out, "");
    AppendU32(out, tool.is_overridden);
    AppendU32(out, tool.punch);
    AppendU32(out, tool.profile);
    AppendU32(out, tool.center);
    AppendZeros(out, 12);
    for (const double value : {tool.x, 0.125, -0.5, tool.angle}) Number(value);
    AppendZeros(out, 4);
    AppendU16(out, 0x130);
    AppendU32(out, tool.is_linked);
    AppendU32(out, tool.last);
  }
};

struct Result {
  std::optional<FormTool> tool;
  std::vector<UsedSketch> sketches;
  std::size_t incomplete = 0;
};

Result Read(const FormToolWriter& in) {
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream) return {};
  for (const auto& feature : stream->features)
    if (feature.id == FeatureId{kToolId})
      return {feature.form_tool, feature.sketches,
              stream->incomplete_form_tools};
  return {};
}
Result Read(const StoredFormTool& stored) {
  FormToolWriter in;
  in.FormTool(stored);
  return Read(in);
}

TEST(FormToolTest, HasItsFileSettingsAndSketches) {
  const auto read = Read(StoredFormTool{});
  ASSERT_TRUE(read.tool);
  EXPECT_EQ(read.tool->file_name, "louver.sldprt");
  ASSERT_TRUE(read.tool->settings);
  const auto& settings = *read.tool->settings;
  EXPECT_EQ(settings.configuration, "Small");
  EXPECT_EQ(settings.angle, 0.5);
  EXPECT_EQ(settings.pick_point, (Point{0.25, 0.125, -0.5}));
  EXPECT_FALSE(settings.display);
  EXPECT_EQ(settings.is_linked, false);
  ASSERT_EQ(read.sketches.size(), 2);
  EXPECT_EQ(read.sketches[0].id, FeatureId{kPositionId});
  EXPECT_EQ(read.sketches[0].role, SketchRole::kPosition);
  EXPECT_EQ(read.sketches[1].id, FeatureId{kOrientationId});
  EXPECT_EQ(read.sketches[1].role, SketchRole::kOrientation);
  EXPECT_EQ(read.incomplete, 0);
}

TEST(FormToolTest, CanBeLinkedAndHaveItsOwnDisplay) {
  for (const uint32_t yes : {1U, kMinusOne}) {
    const auto read = Read(StoredFormTool{.reference = 0,
                                          .is_overridden = yes,
                                          .punch = 0,
                                          .profile = yes,
                                          .center = 0,
                                          .is_linked = yes});
    ASSERT_TRUE(read.tool && read.tool->settings);
    EXPECT_EQ(read.tool->settings->is_linked, true);
    EXPECT_EQ(read.tool->settings->display,
              (FormToolDisplay{.punch = false, .profile = true}));
    EXPECT_EQ(read.incomplete, 0);
  }
}

TEST(FormToolTest, FilesCanHaveOtherFoldersAndExtensions) {
  const auto read =
      Read(StoredFormTool{.path = "/folder/a.b.sldftp", .name = "a.b"});
  ASSERT_TRUE(read.tool);
  EXPECT_EQ(read.tool->file_name, "a.b.sldftp");
}

TEST(FormToolTest, OlderFilesHaveOneSketch) {
  const auto read = Read(StoredFormTool{.sketches = {kOrientationId}});
  ASSERT_EQ(read.sketches.size(), 1);
  EXPECT_EQ(read.sketches[0].role, SketchRole::kOrientation);
  EXPECT_EQ(read.incomplete, 0);
}

TEST(FormToolTest, TheSketchOfTheNextFeatureIsNotItsOwn) {
  FormToolWriter in;
  in.FormTool({});
  in.Sketch(kOtherSketchId);
  const auto read = Read(in);
  EXPECT_TRUE(read.tool);
  EXPECT_EQ(read.sketches.size(), 2);
}

TEST(FormToolTest, OlderSettingsAreReported) {
  const auto read = Read(StoredFormTool{.x = 0, .angle = 0, .is_old = true});
  ASSERT_TRUE(read.tool);
  EXPECT_EQ(read.tool->file_name, "louver.sldprt");
  EXPECT_FALSE(read.tool->settings);
  EXPECT_EQ(read.sketches.size(), 2);
  EXPECT_EQ(read.incomplete, 1);
}

TEST(FormToolTest, FeaturesOfTheToolAreNotOfThePart) {
  for (const bool is_old : {false, true}) {
    FormToolWriter in;
    in.Sketch(kOtherSketchId);
    in.FormTool({.is_old = is_old, .has_features = true});
    in.Feature("moICE_c", kBlockId + 1, "Cut");
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    std::vector<uint32_t> ids;
    for (const auto& feature : stream->features)
      ids.push_back(feature.id.value);
    EXPECT_EQ(ids,
              (std::vector<uint32_t>{22, kOtherSketchId, kToolId, kPositionId,
                                     kOrientationId, kBlockId + 1}));
  }
}

TEST(FormToolTest, UncertainSketchesAreReported) {
  const std::vector<std::vector<uint32_t>> cases{{}, {51, 52, 53}};
  for (const auto& sketches : cases) {
    const auto read = Read(StoredFormTool{.sketches = sketches});
    EXPECT_TRUE(read.tool);
    EXPECT_TRUE(read.sketches.empty());
    EXPECT_EQ(read.incomplete, 1);
  }
}

TEST(FormToolTest, UncertainFilesAreReported) {
  const std::vector<StoredFormTool> tools{
      {.path = "louver.sldprt"}, {.name = "other"}, {.files = 0}, {.files = 2}};
  for (std::size_t i = 0; i < tools.size(); ++i) {
    const auto read = Read(tools[i]);
    EXPECT_FALSE(read.tool) << i;
    EXPECT_TRUE(read.sketches.empty()) << i;
    EXPECT_EQ(read.incomplete, 1) << i;
  }
}

TEST(FormToolTest, UncertainSettingsAreAbsent) {
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  const std::vector<StoredFormTool> tools{{.configuration = ""},
                                          {.is_overridden = 2},
                                          {.punch = 2},
                                          {.profile = 2},
                                          {.center = 2},
                                          {.x = kNan},
                                          {.x = 1e6},
                                          {.angle = kNan},
                                          {.angle = 7},
                                          {.is_linked = 2},
                                          {.last = 3},
                                          {.copies = 0},
                                          {.copies = 2}};
  for (std::size_t i = 0; i < tools.size(); ++i) {
    const auto read = Read(tools[i]);
    ASSERT_TRUE(read.tool) << i;
    EXPECT_FALSE(read.tool->settings) << i;
    EXPECT_EQ(read.sketches.size(), 2) << i;
    EXPECT_EQ(read.incomplete, 1) << i;
  }
}

TEST(FormToolTest, ALinkMustAgreeWithItsReference) {
  for (const auto& stored : {StoredFormTool{.reference = 0, .is_linked = 0},
                             StoredFormTool{.is_linked = 1}}) {
    const auto read = Read(stored);
    ASSERT_TRUE(read.tool && read.tool->settings);
    EXPECT_FALSE(read.tool->settings->is_linked);
    EXPECT_EQ(read.incomplete, 1);
  }
}

}  // namespace
}  // namespace openswfeat
