// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/sketch.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using Geometry = decltype(SketchCurve::geometry);
constexpr uint32_t kNoPoint = 0xfffffffe;

// A sketch with some points, to which a single curve can be added.
SketchWriter Start() {
  SketchWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moProfileFeature_c", 30, "Sketch1");
  in.Count(6);
  in.Point(-2, 1);
  in.Point(2, 1);
  in.Point(0, 1);
  in.Point(0, 0);
  in.Point(0, 3);
  in.Point(0, 2.5);
  in.Count(1);
  return in;
}

std::optional<Geometry> Read(SketchWriter in) {
  AppendZeros(in.out, 40);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || stream->features.size() != 2 || !stream->features[1].sketch ||
      stream->features[1].sketch->curves.size() != 1) {
    ADD_FAILURE() << "The stream must have a sketch with one curve";
    return {};
  }
  return stream->features[1].sketch->curves[0].geometry;
}

std::optional<Geometry> ReadSpline(const StoredSpline& spline) {
  auto in = Start();
  in.Spline(spline);
  return Read(std::move(in));
}

TEST(SketchCurveTest, ReadsParabolas) {
  auto in = Start();
  in.Conic(0, 1, {2, 3, kNoPoint, kNoPoint}, 0.5);
  EXPECT_EQ(Read(std::move(in)),
            Geometry(SketchParabola{{0, 1}, {0, 0}, {-2, 1}, {2, 1}}));
}

TEST(SketchCurveTest, ReadsConics) {
  auto in = Start();
  in.Conic(0, 1, {kNoPoint, kNoPoint, 5, 4}, 0.75);
  EXPECT_EQ(Read(std::move(in)),
            Geometry(SketchConic{{-2, 1}, {2, 1}, {0, 3}, 0.75}));
}

TEST(SketchCurveTest, ConicsThatDoNotFitAreUnread) {
  const auto read = [](const std::array<uint32_t, 4>& positions, double rho) {
    auto in = Start();
    in.Conic(0, 1, positions, rho);
    return Read(std::move(in));
  };
  const Geometry unread = UnreadCurve::kOther;
  EXPECT_EQ(read({3, 2, kNoPoint, kNoPoint}, 0.5), unread);
  EXPECT_EQ(read({2, 2, kNoPoint, kNoPoint}, 0.5), unread);
  EXPECT_EQ(read({2, 9, kNoPoint, kNoPoint}, 0.5), unread);
  EXPECT_EQ(read({kNoPoint, kNoPoint, 5, 4}, 0.5), unread);
  EXPECT_EQ(read({kNoPoint, kNoPoint, 5, 9}, 0.75), unread);
  EXPECT_EQ(read({kNoPoint, kNoPoint, 4, 4}, 1), unread);
}

TEST(SketchCurveTest, ReadsSplines) {
  const StoredSpline stored{.order = 3,
                            .points = {0, 5, 1},
                            .knots = {0, 0, 0, 1, 1, 1},
                            .poles = {{-2, 1, 0}, {0, 4, 0}, {2, 1, 0}}};
  EXPECT_EQ(ReadSpline(stored),
            Geometry(SketchSpline{2,
                                  {0, 0, 0, 1, 1, 1},
                                  {{{-2, 1}}, {{0, 4}}, {{2, 1}}},
                                  {{-2, 1}, {0, 2.5}, {2, 1}}}));
}

TEST(SketchCurveTest, ReadsWeights) {
  const StoredSpline stored{.order = 3,
                            .points = {0, 1},
                            .knots = {0, 0, 0, 1, 1, 1},
                            .poles = {{-2, 1, 0}, {0, 3, 0}, {2, 1, 0}},
                            .weights = {1, 0.5, 1}};
  EXPECT_EQ(ReadSpline(stored),
            Geometry(SketchSpline{2,
                                  {0, 0, 0, 1, 1, 1},
                                  {{{-2, 1}}, {{0, 3}, 0.5}, {{2, 1}}},
                                  {{-2, 1}, {2, 1}}}));
}

// The knots of a closed curve continue on both sides of it.
TEST(SketchCurveTest, ReadsClosedSplines) {
  const StoredSpline stored{
      .order = 3,
      .points = {2, 5, 2},
      .knots = {-0.5, -0.25, 0, 0.25, 0.5, 0.75, 1, 1.25, 1.5},
      .poles = {
          {-1, 1, 0}, {1, 1, 0}, {1, 3, 0}, {-1, 3, 0}, {-1, 1, 0}, {1, 1, 0}}};
  const auto curve = ReadSpline(stored);
  ASSERT_TRUE(curve && std::holds_alternative<SketchSpline>(*curve));
  EXPECT_EQ(std::get<SketchSpline>(*curve).knots, stored.knots);
}

TEST(SketchCurveTest, SplinesThatDoNotFitAreUnread) {
  const StoredSpline good{.order = 2,
                          .points = {0, 1},
                          .knots = {0, 0, 1, 1},
                          .poles = {{-2, 1, 0}, {2, 1, 0}}};
  const Geometry unread = UnreadCurve::kSpline;
  const auto changed = [&](auto change) {
    auto spline = good;
    change(spline);
    return ReadSpline(spline);
  };
  EXPECT_NE(ReadSpline(good), unread);
  EXPECT_EQ(changed([](auto& s) { s.order = 3; }), unread);
  EXPECT_EQ(changed([](auto& s) { s.order = 0; }), unread);
  EXPECT_EQ(changed([](auto& s) { s.points = {0, 9}; }), unread);
  // The curve must connect its first and last point.
  EXPECT_EQ(changed([](auto& s) { s.points = {0, 2}; }), unread);
  EXPECT_EQ(changed([](auto& s) { s.points = {2, 1}; }), unread);
  EXPECT_EQ(changed([](auto& s) { s.knots = {0, 1, 0, 1}; }), unread);
  EXPECT_EQ(changed([](auto& s) { s.knots = {0, 0, 0, 0}; }), unread);
  EXPECT_EQ(changed([](auto& s) { s.poles[1][2] = 1; }), unread);
  EXPECT_EQ(changed([](auto& s) { s.end = 2; }), unread);
  EXPECT_EQ(changed([](auto& s) { s.weights = {1, 0}; }), unread);
  EXPECT_EQ(changed([](auto& s) { s.weights = {1}; }), unread);
}

TEST(SketchCurveTest, ReadsTexts) {
  auto length = Start();
  length.Text("Top", 3, 4, "Arial", 0.007, 0);
  EXPECT_EQ(
      Read(std::move(length)),
      Geometry(SketchText{
          "Top", {3, 4}, SketchTextFormat{"Arial", Length{0.007}, 0.8, 1.2}}));
  auto points = Start();
  points.Text("Top", 0, 0, "Arial", -1, 24);
  EXPECT_EQ(
      Read(std::move(points)),
      Geometry(SketchText{
          "Top", {0, 0}, SketchTextFormat{"Arial", FontPoints{24}, 0.8, 1.2}}));
  auto document = Start();
  document.Text("Top", 3, 4, "", 0, 0);
  EXPECT_EQ(Read(std::move(document)), Geometry(SketchText{"Top", {3, 4}, {}}));
}

TEST(SketchCurveTest, TextsWithoutHeightAreUnread) {
  auto in = Start();
  in.Text("Top", 3, 4, "Arial", 0, 0);
  EXPECT_EQ(Read(std::move(in)), Geometry(UnreadCurve::kOther));
}

// No part of a curve may be read behind the end of the data.
TEST(SketchCurveTest, CutStreams) {
  auto spline = Start();
  spline.Spline({.order = 3,
                 .points = {0, 1},
                 .knots = {0, 0, 0, 1, 1, 1},
                 .poles = {{-2, 1, 0}, {0, 1.5, 0}, {2, 1, 0}},
                 .weights = {1, 0.5, 1}});
  auto text = Start();
  text.Text("Top", 3, 4, "Arial", 0.007, 0);
  auto conic = Start();
  conic.Conic(0, 1, {kNoPoint, kNoPoint, 5, 4}, 0.75);
  for (const auto& in : {spline, text, conic})
    for (std::size_t size = 0; size < in.out.size(); ++size) {
      const Bytes cut(in.out.begin(),
                      in.out.begin() + static_cast<std::ptrdiff_t>(size));
      const auto stream = internal::ReadFeatureStream(cut);
      if (stream) EXPECT_LE(stream->features.size(), 2);
    }
}

}  // namespace
}  // namespace openswfeat
