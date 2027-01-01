// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/thread.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"
#include "thread_stream.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

const std::string kThread = "moCosmeticThread_c";
constexpr double kTolerance = 1e-12;

ThreadWriter Start() {
  ThreadWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  return in;
}

std::optional<Thread> Read(const StoredThread& thread) {
  ThreadWriter in;
  in.Thread(thread);
  return internal::ReadThread(in.out, 0, in.out.size());
}

TEST(ThreadTest, KnowsTheClasses) {
  EXPECT_TRUE(internal::IsThreadClass(kThread));
  EXPECT_FALSE(internal::IsThreadClass("moHoleWzd_c"));
  EXPECT_FALSE(internal::IsThreadClass(""));
}

// The cylinder is the core of an internal and the outside of an external one.
TEST(ThreadTest, ReadsBothSides) {
  const auto internal = Read({});
  ASSERT_TRUE(internal);
  EXPECT_EQ(internal->side, ThreadSide::kInternal);
  EXPECT_NEAR(internal->minor_diameter, 0.005, kTolerance);
  EXPECT_NEAR(internal->major_diameter, 0.006, kTolerance);
  EXPECT_EQ(internal->length, 0.01);
  const auto external = Read({.internal = 0});
  ASSERT_TRUE(external);
  EXPECT_EQ(external->side, ThreadSide::kExternal);
  EXPECT_NEAR(external->major_diameter, 0.005, kTolerance);
  EXPECT_NEAR(external->minor_diameter, 0.004, kTolerance);
}

TEST(ThreadTest, ReadsTheEnd) {
  EXPECT_EQ(Read({.end = 0})->end, ThreadEnd::kBlind);
  EXPECT_EQ(Read({.end = 1})->end, ThreadEnd::kUpToNext);
  EXPECT_EQ(Read({.end = 2})->end, ThreadEnd::kThrough);
  EXPECT_EQ(Read({.end = 3})->end, ThreadEnd::kTwoDiameters);
  EXPECT_FALSE(Read({.end = 4}));
}

TEST(ThreadTest, NeedsKnownFlags) {
  EXPECT_TRUE(Read({.flags = {1, 1, 0}}));
  EXPECT_TRUE(Read({.flags = {0, 1, 0}}));
  EXPECT_FALSE(Read({.flags = {0, 0, 0}}));
  EXPECT_FALSE(Read({.flags = {1, 2, 0}}));
  EXPECT_FALSE(Read({.flags = {1, 0, 1}}));
}

TEST(ThreadTest, NeedsPlausibleFields) {
  EXPECT_FALSE(Read({.depth = 0}));
  EXPECT_FALSE(Read({.length = -1}));
  EXPECT_FALSE(Read({.internal = 2}));
  EXPECT_FALSE(Read({.direction = {0, 0, 2}}));
  EXPECT_FALSE(Read({.radius = 0}));
  // Nothing would be left of the shaft.
  EXPECT_FALSE(Read({.depth = 0.0025, .internal = 0}));
}

// A quarter turn from the x to the y axis, which is not its own inverse.
TEST(ThreadTest, MovesCopies) {
  const StoredTransform moved{.translation = {0, 0, 0.5}};
  const StoredTransform turned{
      .rotation = std::array<double, 9>{0, 1, 0, -1, 0, 0, 0, 0, 1},
      .translation = {0, 0, 0.5}};
  const auto thread = Read({.start = {0.1, 0, 0},
                            .direction = {1, 0, 0},
                            .copies = {moved, turned}});
  ASSERT_TRUE(thread);
  EXPECT_EQ(thread->placements,
            (std::vector<ThreadPlacement>{{{0.1, 0, 0}, {1, 0, 0}},
                                          {{0.1, 0, 0.5}, {1, 0, 0}},
                                          {{0, 0.1, 0.5}, {0, 1, 0}}}));
}

TEST(ThreadTest, DoesNotReadUnknownTransforms) {
  EXPECT_FALSE(Read({.copies = {{.scale = 2}}}));
  EXPECT_FALSE(Read({.copies = {{.rotation = std::array<double, 9>{
                                     1, 1, 0, 0, 1, 0, 0, 0, 1}}}}));
}

class ThreadTextTest : public testing::TestWithParam<StoredThreadText> {};

TEST_P(ThreadTextTest, ReadsTheTexts) {
  const auto thread = Read({.selected = {"DIN", "Tapped hole", "M6x0.5"},
                            .choices = {4, 0, 12},
                            .callout = "M6x0.5 Tapped hole",
                            .text = GetParam(),
                            .pitch = 0.0005});
  ASSERT_TRUE(thread);
  EXPECT_EQ(thread->standard, "DIN");
  EXPECT_EQ(thread->type, "Tapped hole");
  EXPECT_EQ(thread->size, "M6x0.5");
  EXPECT_EQ(thread->callout, "M6x0.5 Tapped hole");
  const bool has_pitch = GetParam() == StoredThreadText::kPoint ||
                         GetParam() == StoredThreadText::kPointAndNumber;
  EXPECT_EQ(thread->pitch,
            has_pitch ? std::optional<double>(0.0005) : std::nullopt);
}
INSTANTIATE_TEST_SUITE_P(Values, ThreadTextTest,
                         testing::Values(StoredThreadText::kNone,
                                         StoredThreadText::kPoint,
                                         StoredThreadText::kPointAndNumber,
                                         StoredThreadText::kOldVersion));

TEST(ThreadTest, LeavesOutAPitchOfZero) {
  const auto thread = Read({.callout = "M6"});
  ASSERT_TRUE(thread);
  EXPECT_FALSE(thread->pitch);
  EXPECT_EQ(thread->callout, "M6");
}

std::string Designation(double major_diameter, const std::string& callout,
                        const std::string& size = "") {
  Thread thread;
  thread.major_diameter = major_diameter;
  thread.callout = callout;
  thread.size = size;
  return ThreadDesignation(thread);
}

TEST(ThreadDesignationTest, UsesTheSizeOrTheCallout) {
  EXPECT_EQ(Designation(0.006, "other", "M6"), "M6");
  EXPECT_EQ(Designation(0.006, "M6 Tapped hole"), "M6");
  EXPECT_EQ(Designation(0.012, "M12x1.5"), "M12x1.5");
  EXPECT_EQ(Designation(0.03, "M30x2\r\nleft"), "M30x2");
  EXPECT_EQ(Designation(0.0035, "M3,5x0,35 fine"), "M3.5x0.35");
}

TEST(ThreadDesignationTest, DoesNotTrustOtherCallouts) {
  // Another diameter than that of the thread
  EXPECT_EQ(Designation(0.008, "M6 Tapped hole"), "");
  for (const char* callout :
       {"", "M", "Mx1", "G1/4", "M6x", "M6x0", "M6left", "M6x1left"})
    EXPECT_EQ(Designation(0.006, callout), "") << callout;
}

TEST(ThreadTest, BelongsToItsFeature) {
  auto in = Start();
  in.Feature(kThread, 30, "Thread1");
  in.Thread({.callout = "M6"});
  in.Feature("moExtrusion_c", 40, "Boss");
  in.Feature(kThread, 50, "Thread2");
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 4);
  ASSERT_TRUE(stream->features[1].thread);
  EXPECT_EQ(stream->features[1].thread->callout, "M6");
  EXPECT_FALSE(stream->features[2].thread);
  EXPECT_FALSE(stream->features[3].thread);
  EXPECT_EQ(stream->unreadable_threads, 1);
}

// Its edge can refer to a chamfer that is stored inside the thread.
TEST(ThreadTest, CanHaveOtherFeaturesInside) {
  struct Case {
    std::string inside = "Chamfer_c";
    std::optional<double> diameter = 0.006;
    bool is_read = false;
  };
  for (const auto& [inside, diameter, is_read] :
       {Case{.is_read = true}, Case{.diameter = 0.008},
        Case{.diameter = std::nullopt}, Case{.inside = kThread}}) {
    auto in = Start();
    in.Feature(kThread, 30, "Thread");
    in.Feature(inside, 40, "Inside");
    in.Thread({});
    if (diameter)
      in.Dimension("ThreeDdiameterDim_c", "moLengthParameter_c", "D2",
                   *diameter, 28);
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(stream->features.at(1).thread.has_value(), is_read) << inside;
    EXPECT_EQ(stream->unreadable_threads, is_read ? 0 : 1) << inside;
  }
}

TEST(ThreadTest, DoesNotChooseBetweenTwoBlocks) {
  auto in = Start();
  in.Feature(kThread, 30, "Thread");
  in.Thread({});
  in.Thread({});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_FALSE(stream->features.at(1).thread);
  EXPECT_EQ(stream->unreadable_threads, 1);
}

// The same thread can be stored several times.
TEST(ThreadTest, DoesNotChooseBetweenDifferentThreads) {
  for (const double length : {0.01, 0.02}) {
    auto in = Start();
    in.Feature(kThread, 30, "Thread");
    in.Thread({});
    in.Feature(kThread, 30, "Thread");
    in.Thread({.length = length});
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const bool is_same = length == 0.01;
    EXPECT_EQ(stream->features.at(1).thread.has_value(), is_same);
    EXPECT_EQ(stream->unreadable_threads, is_same ? 0 : 1);
  }
}

// D2 is the drawn diameter: the major one of a hole.
TEST(ThreadTest, MustAgreeWithTheDimension) {
  for (const double diameter : {0.006, 0.008}) {
    auto in = Start();
    in.Feature(kThread, 30, "Thread");
    in.Dimension("ThreeDRadiusDim_c", "moLengthParameter_c", "D2", diameter, 1);
    in.Thread({});
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    ASSERT_EQ(stream->features.at(1).dimensions.size(), 1);
    EXPECT_EQ(stream->features[1].thread.has_value(), diameter == 0.006);
  }
}

const std::string kEndFace = "moEndFace3IntSurfIdRep_c";
const std::string kSideFace = "moFromSktEnt3IntSurfIdRep_c";
const std::string kWizardFace = "moWzdHoleSurfIdRep_c";
using StoredFace = std::vector<StoredStep>;

struct EdgeOfThread {
  StoredFace hole;
  StoredFace block;
  StoredThread thread = {};
};

// Adds a block 30, a cut 31, a hole 32 and a pattern 33 in front.
std::vector<Feature> ReadWithEdges(const std::vector<EdgeOfThread>& threads) {
  EdgeWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moOriginProfileFeature_c", 30, "Block");
  in.Feature("moOriginProfileFeature_c", 31, "Cut");
  in.Feature("moOriginProfileFeature_c", 32, "Hole");
  in.Feature("moOriginProfileFeature_c", 33, "Pattern");
  uint32_t id = 40;
  for (const auto& [hole, block, thread] : threads) {
    in.Feature(kThread, id, "Thread" + std::to_string(id));
    ++id;
    if (!hole.empty()) in.Edge({.faces = {hole, block}});
    ThreadWriter data;
    data.Thread(thread);
    in.out.insert(in.out.end(), data.out.begin(), data.out.end());
  }
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || stream->features.size() != threads.size() + 5) return {};
  EXPECT_EQ(stream->unreadable_threads, 0);
  return stream->features;
}

const StoredFace kTop{{kEndFace, 30, {1, 0, 0}}};
const StoredFace kSide{{kSideFace, 30, {1, 0xffffffff, 0}}};
const StoredFace kOtherSide{{kSideFace, 30, {2, 0xffffffff, 0}}};
const StoredFace kCutFace{{kSideFace, 31, {1, 0xffffffff, 0}}};
const StoredFace kOtherCutFace{{kSideFace, 31, {2, 0xffffffff, 0}}};
const StoredThread kNamed{.callout = "M6 Tapped Hole", .pitch = 0.001};

StoredFace Wizard(uint32_t number) { return {{kWizardFace, 32, {2, number}}}; }

StoredFace Repeat(StoredFace face) {
  face.insert(face.begin(), {"moCirPatternSurfIdRep2_c", 33, {1, 0}});
  return face;
}

TEST(ThreadCopyTest, HasTheOriginalInTheSameHole) {
  const auto features = ReadWithEdges({{Wizard(0), kTop, kNamed},
                                       {Wizard(1), kTop},
                                       {Repeat(Wizard(0)), kTop}});
  ASSERT_EQ(features.size(), 8);
  EXPECT_FALSE(features[5].thread->original);
  for (const std::size_t i : {6, 7}) {
    const auto& copy = *features[i].thread;
    EXPECT_EQ(copy.original, (ThreadOriginal{FeatureId{40}, 5, "M6", 0.001}));
    EXPECT_EQ(ThreadDesignation(copy), "M6");
    EXPECT_EQ(ThreadPitch(copy), 0.001);
    EXPECT_FALSE(copy.pitch);
    EXPECT_EQ(copy.callout, "");
  }
}

TEST(ThreadCopyTest, CanBeInFrontOfTheOriginal) {
  const auto features =
      ReadWithEdges({{Wizard(1), kTop}, {Wizard(0), kTop, kNamed}});
  ASSERT_EQ(features.size(), 7);
  ASSERT_TRUE(features[5].thread->original);
  EXPECT_EQ(features[5].thread->original->index, 6);
}

// Without a hole wizard, the repeated face has to be the same one.
TEST(ThreadCopyTest, OfACutNeedsAPattern) {
  const auto features = ReadWithEdges({{kCutFace, kSide, kNamed},
                                       {Repeat(kCutFace), kSide},
                                       {Repeat(kCutFace), kOtherSide},
                                       {kOtherCutFace, kSide},
                                       {kCutFace, kOtherSide},
                                       {Repeat(kOtherCutFace), kSide},
                                       {Repeat(kOtherCutFace), Repeat(kSide)}});
  ASSERT_EQ(features.size(), 12);
  std::vector<bool> has_original;
  for (std::size_t i = 5; i < features.size(); ++i)
    has_original.push_back(features[i].thread->original.has_value());
  EXPECT_EQ(has_original,
            (std::vector<bool>{false, true, true, false, false, false, false}));
}

TEST(ThreadCopyTest, NeedsTheSameHoleAndSize) {
  auto large = kNamed;
  large.radius = 0.003;
  auto external = kNamed;
  external.internal = 0;
  auto unnamed = kNamed;
  unnamed.callout = "free text";
  const StoredFace other_hole{{kWizardFace, 31, {2, 0}}};
  for (const auto& [hole, thread] : {std::pair{Wizard(0), large},
                                     {Wizard(0), external},
                                     {Wizard(0), unnamed},
                                     {other_hole, kNamed},
                                     {StoredFace{}, kNamed}}) {
    const auto features =
        ReadWithEdges({{hole, kTop, thread}, {Wizard(1), kTop}});
    ASSERT_EQ(features.size(), 7);
    EXPECT_FALSE(features[6].thread->original);
    EXPECT_EQ(ThreadDesignation(*features[6].thread), "");
    EXPECT_FALSE(ThreadPitch(*features[6].thread));
  }
}

TEST(ThreadCopyTest, IsUncertainIfTheOriginalsDisagree) {
  auto fine = kNamed;
  fine.callout = "M6x0.75";
  const auto features = ReadWithEdges(
      {{Wizard(0), kTop, kNamed}, {Wizard(1), kTop, fine}, {Wizard(2), kTop}});
  ASSERT_EQ(features.size(), 8);
  EXPECT_FALSE(features[7].thread->original);
}

TEST(ThreadCopyTest, KeepsItsOwnText) {
  const auto features = ReadWithEdges(
      {{Wizard(0), kTop, kNamed}, {Wizard(1), kTop, {.callout = "free text"}}});
  ASSERT_EQ(features.size(), 7);
  EXPECT_FALSE(features[6].thread->original);
}

TEST(ThreadTest, DamagedStreams) {
  auto in = Start();
  in.Feature(kThread, 30, "Thread");
  in.Thread({.copies = {{}, {.translation = {1, 0, 0}}}, .callout = "M6"});
  for (std::size_t size = 0; size < in.out.size(); ++size)
    if (const auto stream =
            internal::ReadFeatureStream(std::span(in.out).first(size))) {
      EXPECT_LE(stream->features.size(), 2);
    }
  for (std::size_t i = 0; i < in.out.size(); ++i) {
    Bytes data = in.out;
    data[i] ^= 0xff;
    if (const auto stream = internal::ReadFeatureStream(data)) {
      EXPECT_LE(stream->features.size(), 2);
    }
  }
}

}  // namespace
}  // namespace openswfeat
