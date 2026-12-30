// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/thread.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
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
