// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/wrap.h"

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

constexpr uint32_t kPlaneId = 23, kBaseId = 32, kSketchId = 40, kWrapId = 50;
constexpr uint32_t kOtherSketchId = 60;

struct StoredWrap {
  /// The sketch is stored behind the name of the wrap.
  bool has_sketch_inside = false;
  double thickness = 0.0012;
  uint8_t type = 0;
  uint8_t behind_type = 0;
  bool has_pull_direction = false;
  bool has_dimension = true;
  uint32_t reversed = 0;
  uint32_t faces = 1;
  /// The number in front of the faces if it is not theirs.
  std::optional<uint32_t> count;
  uint32_t version = 18000;
  uint32_t method = 0;
  uint32_t mesh_factor = 5;
  /// How often the settings are there.
  int copies = 1;
  /// Instead of that of the sketch.
  std::optional<uint32_t> sketch_number;
};

class WrapWriter : public ExtrusionWriter {
 public:
  WrapWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moRefPlane_c", kPlaneId, "Plane");
    Feature("moICE_c", kBaseId, "Base");
  }

  void Wrap(const StoredWrap& wrap) {
    if (!wrap.has_sketch_inside) Sketch(kSketchId);
    Feature("moEmboss_c", kWrapId, "Wrap");
    AppendZeros(out, 30);
    if (wrap.has_sketch_inside) Sketch(kSketchId);
    for (int i = 0; i < wrap.copies; ++i) Settings(wrap);
    References(wrap);
  }
  void Sketch(uint32_t id) {
    Feature("moProfileFeature_c", id, "Sketch" + std::to_string(id));
    sketch_ = next() - 2;  // The name is an object, too.
  }

 private:
  void Settings(const StoredWrap& wrap) {
    AppendU16(out, wrap.sketch_number.value_or(sketch_));
    AppendU32(out, 1);
    Number(wrap.thickness);
    out.push_back(wrap.type);
    out.push_back(wrap.behind_type);
    AppendZeros(out, 4);
  }
  void References(const StoredWrap& wrap) {
    if (wrap.has_pull_direction) {
      Object("moPlaneRef_w");
      Object("moCompRefPlane_c");
      Tag(kOtherTag);
      ReferenceFields({.feature = kPlaneId, .is_on_body = false});
    } else {
      AppendU16(out, 0);
    }
    if (wrap.has_dimension) Tag(kOtherTag);
    AppendZeros(out, 30);
    AppendU32(out, wrap.reversed);
    AppendZeros(out, 8);
    AppendU32(out, wrap.count.value_or(wrap.faces));
    for (uint32_t i = 0; i < wrap.faces; ++i) {
      Object("moCompFace_c");
      Tag(kOtherTag);
      ReferenceFields(
          {.feature = kBaseId,
           .face = {{"moFromSktEnt3IntSurfIdRep_c",
                     kBaseId,
                     {i + 1, std::numeric_limits<uint32_t>::max(), 0}}},
           .list_class = "moFaceRef_c",
           .list_number = 1});
    }
    AppendU32(out, wrap.version);
    AppendZeros(out, 10);
    AppendU32(out, wrap.method);
    AppendU32(out, wrap.mesh_factor);
    AppendU32(out, 0);
  }

  uint32_t sketch_ = 0;
};

struct Result {
  std::optional<Wrap> wrap;
  std::vector<UsedSketch> sketches;
  std::size_t incomplete = 0;
};

Result Read(const WrapWriter& in) {
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream) return {};
  for (const auto& feature : stream->features)
    if (feature.id == FeatureId{kWrapId})
      return {feature.wrap, feature.sketches, stream->incomplete_wraps};
  return {};
}
Result Read(const StoredWrap& stored) {
  WrapWriter in;
  in.Wrap(stored);
  return Read(in);
}

TEST(WrapTest, HasItsSketchThicknessAndFace) {
  const auto read = Read(StoredWrap{});
  ASSERT_TRUE(read.wrap);
  EXPECT_EQ(read.wrap->type, WrapType::kEmboss);
  EXPECT_EQ(read.wrap->thickness, 0.0012);
  EXPECT_EQ(read.wrap->is_reversed, false);
  EXPECT_EQ(read.wrap->method, WrapMethod::kAnalytical);
  EXPECT_FALSE(read.wrap->pull_direction);
  ASSERT_EQ(read.wrap->faces.size(), 1);
  EXPECT_EQ(read.wrap->faces[0].type, ParentType::kFace);
  EXPECT_EQ(read.wrap->faces[0].feature_id, FeatureId{kBaseId});
  ASSERT_EQ(read.sketches.size(), 1);
  EXPECT_EQ(read.sketches[0].id, FeatureId{kSketchId});
  EXPECT_EQ(read.incomplete, 0);
}

TEST(WrapTest, HasItsTypeDirectionAndMethod) {
  const auto deboss = Read(StoredWrap{.type = 1, .reversed = 1, .method = 1});
  ASSERT_TRUE(deboss.wrap);
  EXPECT_EQ(deboss.wrap->type, WrapType::kDeboss);
  EXPECT_EQ(deboss.wrap->is_reversed, true);
  EXPECT_EQ(deboss.wrap->method, WrapMethod::kSplineSurface);
  const auto scribe = Read(StoredWrap{.type = 2, .has_dimension = false});
  ASSERT_TRUE(scribe.wrap);
  EXPECT_EQ(scribe.wrap->type, WrapType::kScribe);
  EXPECT_EQ(scribe.incomplete, 0);
}

TEST(WrapTest, CanHaveSeveralFacesAndAPullDirection) {
  const auto read = Read(StoredWrap{.has_pull_direction = true, .faces = 3});
  ASSERT_TRUE(read.wrap);
  EXPECT_EQ(read.wrap->faces.size(), 3);
  ASSERT_TRUE(read.wrap->pull_direction);
  EXPECT_EQ(read.wrap->pull_direction->type, ParentType::kFeature);
  EXPECT_EQ(read.wrap->pull_direction->feature_id, FeatureId{kPlaneId});
  EXPECT_EQ(read.incomplete, 0);
}

TEST(WrapTest, TheSketchCanBeInside) {
  const auto read = Read(StoredWrap{.has_sketch_inside = true});
  ASSERT_TRUE(read.wrap);
  ASSERT_EQ(read.sketches.size(), 1);
  EXPECT_EQ(read.sketches[0].id, FeatureId{kSketchId});
  EXPECT_EQ(read.incomplete, 0);
}

TEST(WrapTest, TheSketchOfTheNextFeatureIsNotItsOwn) {
  WrapWriter in;
  in.Wrap({});
  in.Sketch(kOtherSketchId);
  const auto read = Read(in);
  ASSERT_TRUE(read.wrap);
  ASSERT_EQ(read.sketches.size(), 1);
  EXPECT_EQ(read.sketches[0].id, FeatureId{kSketchId});
}

TEST(WrapTest, OlderFilesHaveNoVersion) {
  for (const uint32_t method : {0, 1}) {
    const auto read =
        Read(StoredWrap{.version = 0, .method = method, .mesh_factor = 1});
    ASSERT_TRUE(read.wrap);
    EXPECT_EQ(read.wrap->method, method == 0 ? WrapMethod::kAnalytical
                                             : WrapMethod::kSplineSurface);
  }
}

TEST(WrapTest, UncertainSettingsAreReported) {
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  const std::vector<StoredWrap> wraps{
      {.thickness = 0},    {.thickness = -0.001}, {.thickness = kNan},
      {.type = 3},         {.behind_type = 1},    {.copies = 2},
      {.sketch_number = 0}};
  for (std::size_t i = 0; i < wraps.size(); ++i) {
    const auto read = Read(wraps[i]);
    EXPECT_FALSE(read.wrap) << i;
    EXPECT_TRUE(read.sketches.empty()) << i;
    EXPECT_EQ(read.incomplete, 1) << i;
  }
}

TEST(WrapTest, UncertainValuesAreAbsent) {
  const auto count = Read(StoredWrap{.has_pull_direction = true, .count = 2});
  ASSERT_TRUE(count.wrap);
  EXPECT_TRUE(count.wrap->faces.empty());
  EXPECT_FALSE(count.wrap->is_reversed);
  ASSERT_TRUE(count.wrap->pull_direction);
  EXPECT_EQ(count.wrap->pull_direction->type, ParentType::kUnknown);
  EXPECT_EQ(count.incomplete, 1);

  const auto reversed = Read(StoredWrap{.reversed = 2});
  ASSERT_TRUE(reversed.wrap);
  EXPECT_FALSE(reversed.wrap->is_reversed);
  EXPECT_EQ(reversed.incomplete, 1);

  const auto method = Read(StoredWrap{.method = 2});
  ASSERT_TRUE(method.wrap);
  EXPECT_FALSE(method.wrap->method);
  EXPECT_EQ(method.incomplete, 1);

  const auto sketch = Read(StoredWrap{.sketch_number = 5});
  ASSERT_TRUE(sketch.wrap);
  EXPECT_TRUE(sketch.sketches.empty());
  EXPECT_EQ(sketch.incomplete, 1);
}

}  // namespace
}  // namespace openswfeat
