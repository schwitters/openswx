// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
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
    FeatureWithParts(class_name, id, class_name + std::to_string(id), count);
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

TEST(UsedSketchTest, SketchesThatWereFoundHelpToFindOthers) {
  SketchUseWriter in;
  const uint32_t first = in.Add(kSketch, 30);
  in.Add("moICE_c", 31, InputNumber(first));
  const uint32_t second = in.Add(kSketch, 32);
  in.Add("moICE_c", 33, InputNumber(second));
  const uint32_t third = in.Add(kSketch, 34);
  in.Add("moICE_c", 35, InputNumber(third));
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 4),
            (std::vector<Use>{{SketchRole::kProfile, 32, 3}}));
  EXPECT_EQ(Uses(*stream, 6),
            (std::vector<Use>{{SketchRole::kProfile, 34, 5}}));
  EXPECT_EQ(stream->unreadable_sketch_uses, 0);
}

TEST(UsedSketchTest, AbsentIfItIsNotCertain) {
  SketchUseWriter in;
  in.Add(kSketch, 30);
  in.BytesLikeObjects(5, 3);
  const uint32_t second = in.Add(kSketch, 31);
  in.Add(kSketch, 32);
  in.Add("moRefPlane_c", 33);
  in.Add("moICE_c", 34, InputNumber(second));
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 5), kNone);
  EXPECT_EQ(stream->unreadable_sketch_uses, 1);
}

TEST(UsedSketchTest, IsTheOneInFrontIfSeveralFit) {
  SketchUseWriter in;
  in.Add(kSketch, 30);
  in.BytesLikeObjects(5, 3);
  in.Add(kSketch, 31);
  const uint32_t third = in.Add(kSketch, 32);
  in.Add("moICE_c", 33, InputNumber(third));
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 4),
            (std::vector<Use>{{SketchRole::kProfile, 32, 3}}));
  EXPECT_EQ(stream->unreadable_sketch_uses, 0);
}

TEST(UsedSketchTest, AbsentIfTheOneInFrontDoesNotFit) {
  SketchUseWriter in;
  in.Add(kSketch, 30);
  in.BytesLikeObjects(5, 3);
  const uint32_t second = in.Add(kSketch, 31);
  in.Add(kSketch, 32);
  in.OtherObjects(20);
  in.Add(kSketch, 33);
  in.Add("moICE_c", 34, InputNumber(second));
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 5), kNone);
  EXPECT_EQ(stream->unreadable_sketch_uses, 1);
}

TEST(UsedSketchTest, IsFoundByWhatIsStoredInBetween) {
  SketchUseWriter in;
  in.Add(kSketch, 30);
  in.OtherObjects(3);
  const uint32_t second = in.Add(kSketch, 31);
  in.OtherObjects(3);
  const uint32_t third = in.Add(kSketch, 32);
  in.BytesLikeObjects(2);
  in.Add("moICE_c", 33, InputNumber(second));
  in.Add("moICE_c", 34, InputNumber(third));
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 4),
            (std::vector<Use>{{SketchRole::kProfile, 31, 2}}));
  EXPECT_EQ(Uses(*stream, 5),
            (std::vector<Use>{{SketchRole::kProfile, 32, 3}}));
  EXPECT_EQ(stream->unreadable_sketch_uses, 0);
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

// The threads of a hole are inputs, too.
TEST(UsedSketchTest, ThreadsCanBeBetweenTheSketchesOfWizardHoles) {
  for (const uint32_t inputs : {2U, 3U, 4U}) {
    SketchUseWriter in;
    in.AddWithObjects("moHoleWzd_c", 30, inputs);
    in.Add(kSketch, 31);
    in.Add("moAlignGroup_c", 32);
    in.Add("moCosmeticThread_c", 33);
    in.Add("moCosmeticThread_c", 34);
    in.Add(kSketch, 35);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const std::vector<Use> both{{SketchRole::kPosition, 31, 2},
                                {SketchRole::kProfile, 35, 6}};
    EXPECT_EQ(Uses(*stream, 1), inputs == 4 ? both : kNone) << inputs;
  }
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

// References to whole features, as sweeps and lofts have them.
class ReferenceWriter : public SketchUseWriter {
 public:
  enum class Behind { kNumber, kBodyAndNumber, kUnknown };

  void Reference(uint32_t id, uint16_t guides = 0,
                 Behind behind = Behind::kNumber, uint16_t center_lines = 0) {
    constexpr uint32_t kTime = 0x5f000000, kMark = 0xffffcfc7;
    AppendU32(out, id);
    AppendU32(out, kTime);
    for (int i = 0; i < 3; ++i) {
      AppendU32(out, 3);
      AppendU32(out, 0);
    }
    AppendU32(out, kMark);
    AppendU32(out, kMark);
    if (behind == Behind::kUnknown) return;
    constexpr uint32_t kBodySize = 100;
    AppendZeros(out, 36);
    AppendZeros(out, 6);  // f64 one
    AppendU16(out, 0x3ff0);
    if (behind == Behind::kBodyAndNumber) {
      AppendU16(out, 1);
      AppendU32(out, kBodySize);
      out.insert(out.end(), kBodySize, 0x55);
    } else {
      AppendZeros(out, 1);
    }
    out.insert(out.end(), 8, 0xff);
    AppendZeros(out, 6);
    AppendU16(out, guides);
    if (guides == 0) AppendU16(out, center_lines);
  }
  void Contact() {
    AppendZeros(out, 3 * sizeof(double));
    AppendU32(out, 0);
    AppendU32(out, 1);
    AppendU32(out, 0xffffffff);
    AppendU16(out, 2);
    AppendZeros(out, 3 * sizeof(double));
  }
  void SectionCount(uint32_t count) {
    AppendU32(out, count);
    AppendU16(out, count);
    AppendU16(out, 0x8000 | kOtherTag);
  }
};

TEST(UsedSketchTest, SweepsHaveAProfileAndAPath) {
  for (const std::string name : {"moSweep_c", "moSweepCut_c"})
    for (const std::string path : {kSketch, std::string("moHelix_c")}) {
      ReferenceWriter in;
      in.Add(kSketch, 30);
      in.Add(path, 31);
      in.Add(name, 32);
      in.Reference(30);
      in.Contact();
      in.Reference(31);
      const auto stream = internal::ReadFeatureStream(in.out);
      ASSERT_TRUE(stream);
      EXPECT_EQ(Uses(*stream, 3),
                (std::vector<Use>{{SketchRole::kProfile, 30, 1},
                                  {SketchRole::kPath, 31, 2}}))
          << name << path;
    }
}

TEST(UsedSketchTest, SweepsOfACircleHaveOnlyAPath) {
  ReferenceWriter in;
  in.Add(kSketch, 30);
  in.Add("moSweep_c", 31);
  in.Contact();
  in.Reference(30);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 2), (std::vector<Use>{{SketchRole::kPath, 30, 1}}));
  EXPECT_EQ(stream->unreadable_sketch_uses, 0);
}

TEST(UsedSketchTest, PathsThatAreNotFeaturesAreReported) {
  ReferenceWriter in;
  in.Add(kSketch, 30);
  in.Add("moSweep_c", 31);
  in.Reference(30);
  in.Contact();
  in.Reference(99);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 2),
            (std::vector<Use>{{SketchRole::kProfile, 30, 1}}));
  EXPECT_EQ(stream->unreadable_sketch_uses, 1);
}

TEST(UsedSketchTest, SweepsNeedOneContact) {
  for (const int contacts : {0, 2}) {
    ReferenceWriter in;
    in.Add(kSketch, 30);
    in.Add(kSketch, 31);
    in.Add("moSweep_c", 32);
    in.Reference(30);
    for (int i = 0; i < contacts; ++i) in.Contact();
    in.Reference(31);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(Uses(*stream, 3), kNone) << contacts;
    EXPECT_EQ(stream->unreadable_sketch_uses, 1) << contacts;
  }
}

TEST(UsedSketchTest, LoftsHaveTheirSectionsInOrder) {
  for (const std::string name : {"moBlend_c", "moBlendCut_c"}) {
    ReferenceWriter in;
    in.Add(kSketch, 30);
    in.Add(kSketch, 31);
    in.Add(kSketch, 32);
    in.Add(name, 33);
    in.SectionCount(2);
    in.Reference(31);
    in.Reference(30);
    in.Reference(32);  // such as the direction of an end
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(Uses(*stream, 4),
              (std::vector<Use>{{SketchRole::kProfile, 31, 2},
                                {SketchRole::kProfile, 30, 1}}))
        << name;
    EXPECT_EQ(stream->unreadable_sketch_uses, 0);
  }
}

using Behind = ReferenceWriter::Behind;

TEST(UsedSketchTest, SweepsCanHaveGuideCurves) {
  for (const Behind behind : {Behind::kNumber, Behind::kBodyAndNumber}) {
    ReferenceWriter in;
    for (const uint32_t id : {30, 31, 32}) in.Add(kSketch, id);
    in.Add("moHelix_c", 33);
    in.Add("moSweep_c", 34);
    in.Reference(30);
    in.Contact();
    in.Reference(31, 2, behind);
    in.Reference(33);
    in.Reference(32);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(Uses(*stream, 5),
              (std::vector<Use>{{SketchRole::kProfile, 30, 1},
                                {SketchRole::kPath, 31, 2},
                                {SketchRole::kGuide, 33, 4},
                                {SketchRole::kGuide, 32, 3}}));
  }
}

// An edge as a guide curve has no such reference.
TEST(UsedSketchTest, SweepsWithOtherNumbersOfGuideCurvesAreReported) {
  for (const uint16_t guides : {0, 2}) {
    ReferenceWriter in;
    for (const uint32_t id : {30, 31, 32}) in.Add(kSketch, id);
    in.Add("moSweep_c", 33);
    in.Reference(30);
    in.Contact();
    in.Reference(31, guides);
    in.Reference(32);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(Uses(*stream, 4), (std::vector<Use>{{SketchRole::kProfile, 30, 1},
                                                  {SketchRole::kPath, 31, 2}}))
        << guides;
    EXPECT_EQ(stream->unreadable_sketch_uses, 1) << guides;
  }
}

TEST(UsedSketchTest, PathsOfSeveralCurvesAreReported) {
  ReferenceWriter in;
  for (const uint32_t id : {30, 31, 32}) in.Add(kSketch, id);
  in.Add("moSweep_c", 33);
  in.Reference(30);
  in.Contact();
  in.Reference(31, 0, Behind::kUnknown);
  in.Reference(32);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_EQ(Uses(*stream, 4),
            (std::vector<Use>{{SketchRole::kProfile, 30, 1}}));
  EXPECT_EQ(stream->unreadable_sketch_uses, 1);
}

TEST(UsedSketchTest, LoftsCanHaveGuideCurves) {
  // The number of guide curves, and whether the second one is an edge
  for (const auto& [guides, has_edge] :
       {std::pair{2, false}, {2, true}, {1, false}}) {
    ReferenceWriter in;
    for (const uint32_t id : {30, 31, 32, 33}) in.Add(kSketch, id);
    in.Add("moBlend_c", 34);
    in.SectionCount(2);
    in.Reference(30);
    in.Reference(31, static_cast<uint16_t>(guides));
    in.Contact();
    in.Reference(33);
    in.Contact();
    if (!has_edge) in.Reference(32);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    std::vector<Use> expected{{SketchRole::kProfile, 30, 1},
                              {SketchRole::kProfile, 31, 2}};
    if (guides == 2) expected.push_back({SketchRole::kGuide, 33, 4});
    if (guides == 2 && !has_edge)
      expected.push_back({SketchRole::kGuide, 32, 3});
    EXPECT_EQ(Uses(*stream, 5), expected);
    EXPECT_EQ(stream->unreadable_sketch_uses, expected.size() == 4 ? 0 : 1);
  }
}

TEST(UsedSketchTest, LoftsCanHaveACenterLine) {
  // Number of center lines and the feature of the first one, which can be
  // unknown
  for (const auto& [count, line] : {std::pair{1, 32}, {1, 99}, {2, 32}}) {
    ReferenceWriter in;
    for (const uint32_t id : {30, 31, 32}) in.Add(kSketch, id);
    in.Add("moBlend_c", 33);
    in.SectionCount(2);
    in.Reference(30);
    in.Reference(31, 0, Behind::kNumber, static_cast<uint16_t>(count));
    in.Reference(static_cast<uint32_t>(line));
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const bool is_known = count == 1 && line == 32;
    std::vector<Use> expected{{SketchRole::kProfile, 30, 1},
                              {SketchRole::kProfile, 31, 2}};
    if (is_known) expected.push_back({SketchRole::kCenterLine, 32, 3});
    EXPECT_EQ(Uses(*stream, 4), expected) << count << ' ' << line;
    EXPECT_EQ(stream->unreadable_sketch_uses, is_known ? 0 : 1);
  }
}

TEST(UsedSketchTest, GuideCurvesSurviveTruncation) {
  ReferenceWriter in;
  for (const uint32_t id : {30, 31, 32}) in.Add(kSketch, id);
  in.Add("moSweep_c", 33);
  const std::size_t begin = in.out.size();
  in.Reference(30);
  in.Contact();
  in.Reference(31, 1, Behind::kBodyAndNumber);
  in.Reference(32);
  for (std::size_t size = begin; size < in.out.size(); ++size) {
    const auto stream =
        internal::ReadFeatureStream(std::span(in.out).first(size));
    ASSERT_TRUE(stream);
    EXPECT_LE(Uses(*stream, 4).size(), 3) << size;
  }
}

TEST(UsedSketchTest, LoftsWithUncertainSectionsAreReported) {
  // Number of sections and their sketches: too few, the same twice, not a
  // sketch, and no number of sections.
  for (const auto& [count, second] :
       {std::pair{3, 31}, {2, 30}, {2, 32}, {0, 31}}) {
    ReferenceWriter in;
    in.Add(kSketch, 30);
    in.Add(kSketch, 31);
    in.Add("moCut_c", 32);
    in.Add("moBlend_c", 33);
    if (count > 0) in.SectionCount(static_cast<uint32_t>(count));
    in.Reference(30);
    in.Reference(static_cast<uint32_t>(second));
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(Uses(*stream, 4), kNone) << count << ' ' << second;
    EXPECT_GE(stream->unreadable_sketch_uses, 1);
  }
}

TEST(UsedSketchTest, RolesHaveNames) {
  EXPECT_STREQ(ToString(SketchRole::kProfile), "profile");
  EXPECT_STREQ(ToString(SketchRole::kPosition), "position");
  EXPECT_STREQ(ToString(SketchRole::kPath), "path");
  EXPECT_STREQ(ToString(SketchRole::kCenterLine), "center line");
}

}  // namespace
}  // namespace openswfeat
