// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/used_sketch.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

const std::string kSketch = "moProfileFeature_c";

class SketchUseWriter : public FeatureWriter {
 public:
  explicit SketchUseWriter(uint32_t start = kStart) : FeatureWriter(start) {
    Feature("moSensorFolder_c", 22, "Sensors");
  }

  /// @param inputs The bytes of the number of inputs and the inputs.
  /// @return The number that other objects refer to it with.
  uint32_t Add(const std::string& class_name, uint32_t id,
               const Bytes& inputs = {0, 0}) {
    Feature(class_name, id, class_name + std::to_string(id), false, 0, inputs);
    return next() - 2;  // The name is an object, too.
  }
  // The objects of the inputs have to follow.
  void AddWithObjects(const std::string& class_name, uint32_t id,
                      uint32_t count) {
    Object(class_name);
    Tag(kNameTag);
    AppendText(out, class_name + std::to_string(id));
    AppendU32(out, 0);
    AppendU32(out, 0xc0000000);
    AppendU32(out, id);
    AppendU32(out, 0);
    AppendText(out, "");
    AppendU32(out, 0);
    AppendU16(out, 0);
    AppendU16(out, count);
  }
};

Bytes InputNumber(uint32_t number) {
  Bytes result;
  AppendU16(result, 1);
  if (number < 0x7fff) {
    AppendU16(result, number);
  } else {
    AppendU16(result, 0x7fff);
    AppendU32(result, number);
  }
  return result;
}

// Role, number and index.
using Use = std::tuple<SketchRole, uint32_t, std::size_t>;

std::vector<Use> Uses(const internal::FeatureStream& stream,
                      std::size_t index) {
  std::vector<Use> result;
  for (const auto& sketch : stream.features[index].sketches)
    result.emplace_back(sketch.role, sketch.id.value, sketch.index);
  return result;
}

const std::vector<Use> kNone;

TEST(UsedSketchTest, IsTheFirstInput) {
  for (const std::string name :
       {"moExtrusion_c", "moExtruThin_c", "moBoss_c", "moCut_c", "moICE_c",
        "moRevolution_c", "moRevCut_c", "moRib_c", "moSMBaseFlange_c",
        "moHelix_c"}) {
    SketchUseWriter in;
    const uint32_t first = in.Add(kSketch, 30);
    in.Add(name, 31, InputNumber(first));
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream) << name;
    EXPECT_EQ(Uses(*stream, 2),
              (std::vector<Use>{{SketchRole::kProfile, 30, 1}}))
        << name;
    EXPECT_EQ(stream->unreadable_sketch_uses, 0) << name;
  }
}

TEST(UsedSketchTest, CanHaveALongNumber) {
  SketchUseWriter in(0x9000);
  const uint32_t first = in.Add(kSketch, 30);
  in.Add("moICE_c", 31, InputNumber(first));
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 2),
            (std::vector<Use>{{SketchRole::kProfile, 30, 1}}));
}

TEST(UsedSketchTest, CanBeUsedAgain) {
  SketchUseWriter in;
  const uint32_t first = in.Add(kSketch, 30);
  in.Add("moICE_c", 31, InputNumber(first));
  in.Add(kSketch, 32);
  in.Add("moICE_c", 33, InputNumber(first));
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 4),
            (std::vector<Use>{{SketchRole::kProfile, 30, 1}}));
}

TEST(UsedSketchTest, AbsentIfItIsNotCertain) {
  SketchUseWriter in;
  in.Add(kSketch, 30);
  const uint32_t second = in.Add(kSketch, 31);
  in.Add(kSketch, 32);
  in.Add("moICE_c", 33, InputNumber(second));
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 4), kNone);
  EXPECT_EQ(stream->unreadable_sketch_uses, 1);
}

TEST(UsedSketchTest, IsNeverTheOriginOrAnotherFeature) {
  for (const std::string name :
       {"moOriginProfileFeature_c", "moRefPlane_c", "moCut_c"}) {
    SketchUseWriter in;
    const uint32_t other = in.Add(name, 30);
    in.Add("moICE_c", 31, InputNumber(other));
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(Uses(*stream, 2), kNone) << name;
  }
}

TEST(UsedSketchTest, AbsentIfTheNumberIsFromAnotherStream) {
  SketchUseWriter in;
  in.Add(kSketch, 30);
  in.Add("moICE_c", 31, InputNumber(kStart - 1));
  in.Add("moICE_c", 32);  // without inputs
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 2), kNone);
  EXPECT_EQ(Uses(*stream, 3), kNone);
  EXPECT_EQ(stream->unreadable_sketch_uses, 2);
}

TEST(UsedSketchTest, IsInFrontOfTheFeature) {
  SketchUseWriter in;
  in.Add(kSketch, 30);
  in.Add("moICE_c", 31, InputNumber(in.next() + 5));
  in.Add(kSketch, 32);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_NE(Uses(*stream, 2),
            (std::vector<Use>{{SketchRole::kProfile, 32, 3}}));
}

TEST(UsedSketchTest, CanBeStoredInsideTheFeature) {
  SketchUseWriter in;
  in.AddWithObjects("moSketchHole", 30, 1);
  in.Add(kSketch, 31);
  in.AddWithObjects("moHoleWzd_c", 32, 2);
  in.Add(kSketch, 33);
  in.Add(kSketch, 34);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 1),
            (std::vector<Use>{{SketchRole::kProfile, 31, 2}}));
  EXPECT_EQ(Uses(*stream, 3),
            (std::vector<Use>{{SketchRole::kPosition, 33, 4},
                              {SketchRole::kProfile, 34, 5}}));
  EXPECT_EQ(stream->unreadable_sketch_uses, 0);
}

TEST(UsedSketchTest, WizardHolesNeedTwoSketches) {
  for (const auto& [count, second] :
       {std::tuple{1, kSketch}, std::tuple{2, std::string("moCut_c")}}) {
    SketchUseWriter in;
    in.AddWithObjects("moHoleWzd_c", 30, static_cast<uint32_t>(count));
    in.Add(kSketch, 31);
    in.Add(second, 32);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(Uses(*stream, 1), kNone) << count;
  }
}

TEST(UsedSketchTest, AbsentIfTheStoredFeaturesDisagree) {
  SketchUseWriter in;
  const uint32_t first = in.Add(kSketch, 30);
  in.Add("moICE_c", 31, InputNumber(first));
  in.Add("moICE_c", 31);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 2), kNone);
  EXPECT_EQ(stream->unreadable_sketch_uses, 1);
}

TEST(UsedSketchTest, SurvivesTruncation) {
  SketchUseWriter in;
  const uint32_t first = in.Add(kSketch, 30);
  const std::size_t begin = in.out.size();
  in.Add("moICE_c", 31, InputNumber(first));
  for (std::size_t size = begin; size < in.out.size(); ++size) {
    const auto stream =
        internal::ReadFeatureStream(std::span(in.out).first(size));
    ASSERT_TRUE(stream);
    if (stream->features.size() < 3) continue;
    const auto uses = Uses(*stream, 2);
    EXPECT_TRUE(uses.empty() || uses.size() == 1) << size;
  }
}

TEST(UsedSketchTest, RolesHaveNames) {
  EXPECT_STREQ(ToString(SketchRole::kProfile), "profile");
  EXPECT_STREQ(ToString(SketchRole::kPosition), "position");
}

}  // namespace
}  // namespace openswfeat
