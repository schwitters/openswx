// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_hidden_line_geometry.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <numbers>
#include <vector>

namespace openswx {
namespace {

constexpr std::array<double, 9> kIdentity = {1, 0, 0, 0, 1, 0, 0, 0, 1};
constexpr std::size_t kSides = 8u;

// A point of the lower half of a cylinder along Y with the radius 1, or of the
// upper one if `side` is 1. The viewer is at +Z.
Vec3 PointAt(double step, double y, double side, double radius = 1.0) {
  const double angle = std::numbers::pi * step / kSides;
  return {radius * std::cos(angle), y, side * radius * std::sin(angle)};
}

// The coarse mesh of the half from y = 0 to 1, whose normals face the viewer.
FaceTessellation HalfCylinder(double side) {
  FaceTessellation face;
  for (std::size_t step = 0u; step <= kSides; ++step) {
    for (const double y : {0.0, 1.0}) {
      const Vec3 point = PointAt(static_cast<double>(step), y, side);
      face.vertices.push_back(point);
      face.normals.push_back({side * point.x, 0.0, side * point.z});
    }
  }
  for (uint32_t corner = 0u; corner < 2u * kSides; ++corner)
    face.triangles.push_back({corner, corner + 1u, corner + 2u});
  return face;
}

std::vector<Line3D> Arc(double first, double step, std::size_t count, double y,
                        double side, double radius = 1.0) {
  std::vector<Line3D> lines;
  for (std::size_t index = 0u; index < count; ++index) {
    const double at = first + step * static_cast<double>(index);
    lines.push_back({PointAt(at, y, side, radius),
                     PointAt(at + step, y, side, radius), 1u, 0x21u});
  }
  return lines;
}

double HiddenPart(const FaceTessellation &face, const std::vector<Line3D> &edge,
                  bool with_curve) {
  const std::array faces = {face};
  FaceOccluder occluder(faces, kIdentity);
  double hidden = 0.0;
  for (const Line3D &line : edge) {
    const auto spans =
        with_curve ? occluder.Split(line, edge) : occluder.Split(line);
    for (const LineVisibilitySpan &span : spans) {
      if (span.hidden)
        hidden += span.end_fraction - span.start_fraction;
    }
  }
  return hidden / static_cast<double>(edge.size());
}

TEST(DrawingHiddenLineGeometryTest, HollowFaceDoesNotHideItsOwnEdge) {
  const FaceTessellation face = HalfCylinder(-1.0);
  const auto edge = Arc(0.0, 0.1, 80u, 0.0, -1.0);
  EXPECT_GT(HiddenPart(face, edge, false), 0.9);
  EXPECT_NEAR(HiddenPart(face, edge, true), 0.0, 1e-6);
}

TEST(DrawingHiddenLineGeometryTest, HollowFaceHidesEdgeCloselyBehindIt) {
  // Closer than the mesh is to the face, but not an edge of it.
  const auto edge = Arc(0.0, 0.1, 80u, 0.5, -1.0, 1.005);
  EXPECT_GT(HiddenPart(HalfCylinder(-1.0), edge, true), 0.9);
}

TEST(DrawingHiddenLineGeometryTest, TestsLongEdgesAgainstManyFacesQuickly) {
  constexpr std::size_t kLines = 20000u;
  const std::vector<FaceTessellation> faces(1000u, HalfCylinder(-1.0));
  // One edge belongs to all the faces, the other one is closely behind them.
  const auto own = Arc(0.0, 8.0 / kLines, kLines, 0.0, -1.0);
  const auto behind = Arc(0.0, 8.0 / kLines, kLines, 0.5, -1.0, 1.005);
  FaceOccluder occluder(faces, kIdentity);
  const auto start = std::chrono::steady_clock::now();
  for (std::size_t index = 1000u; index < kLines; index += 1000u) {
    const auto visible = occluder.Split(own[index], own);
    ASSERT_EQ(visible.size(), 1u);
    EXPECT_FALSE(visible.front().hidden);
    const auto hidden = occluder.Split(behind[index], behind);
    ASSERT_EQ(hidden.size(), 1u);
    EXPECT_TRUE(hidden.front().hidden);
  }
  // Comparing each corner with each line would take minutes.
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(10));
}

TEST(DrawingHiddenLineGeometryTest, BulgingFaceDoesNotHideCoarseEdge) {
  // The chords of the edge are below the corners of the mesh.
  const FaceTessellation face = HalfCylinder(1.0);
  const auto edge = Arc(0.5, 1.0, kSides - 1u, 0.0, 1.0);
  EXPECT_GT(HiddenPart(face, edge, false), 0.3);
  EXPECT_NEAR(HiddenPart(face, edge, true), 0.0, 1e-6);
}

TEST(DrawingHiddenLineGeometryTest, PlaneFaceHidesWithoutTolerance) {
  FaceTessellation face;
  face.vertices = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  face.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
  face.triangles = {{0u, 1u, 2u}};
  // The ends of the edge are corners of the face.
  const std::vector<Line3D> edge = {{{0, 0, 0}, {0.5, 0.2, -1e-5}, 1u, 0x21u},
                                    {{0.5, 0.2, -1e-5}, {1, 0, 0}, 1u, 0x21u}};
  EXPECT_GT(HiddenPart(face, edge, true), 0.9);
}

// The result does not depend on how the faces are sorted into the tree.
TEST(DrawingHiddenLineGeometryTest, FindsPartsHiddenByManySlantedFaces) {
  // Strips from one side to the other, each with a gap of the same width.
  constexpr int kStrips = 200;
  constexpr double kPitch = 1.0 / kStrips;
  FaceTessellation face;
  for (int strip = 0; strip < kStrips; ++strip) {
    const double y = strip * kPitch;
    const auto first = static_cast<uint32_t>(face.vertices.size());
    for (const Vec3 &corner :
         {Vec3{0, y, 0}, Vec3{1, y + 1, 0}, Vec3{0, y + kPitch / 2, 0},
          Vec3{1, y + 1 + kPitch / 2, 0}}) {
      face.vertices.push_back(corner);
      face.normals.push_back({0, 0, 1});
    }
    face.triangles.push_back({first, first + 1u, first + 2u});
    face.triangles.push_back({first + 1u, first + 3u, first + 2u});
  }
  const std::array faces = {face};
  FaceOccluder occluder(faces, kIdentity);
  const auto hidden_parts = [&](const Line3D &line) {
    std::size_t parts = 0u;
    double length = 0.0;
    for (const LineVisibilitySpan &span : occluder.Split(line)) {
      if (!span.hidden)
        continue;
      ++parts;
      length += span.end_fraction - span.start_fraction;
    }
    return std::pair{parts, length};
  };
  // Straight up behind all strips.
  const auto [parts, length] =
      hidden_parts({{0.5, 0.5, -0.1}, {0.5, 1.5, -0.1}, 1u, 0x21u});
  EXPECT_EQ(parts, static_cast<std::size_t>(kStrips));
  EXPECT_NEAR(length, 0.5, 1e-3);
  // In front of them.
  EXPECT_EQ(
      hidden_parts({{0.5, 0.5, 0.1}, {0.5, 1.5, 0.1}, 1u, 0x21u}).first, 0u);
}

TEST(DrawingHiddenLineGeometryTest, JoinsPartsHiddenByNeighbouringFaces) {
  FaceTessellation face;
  face.vertices = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}};
  face.normals.assign(4u, {0, 0, 1});
  face.triangles = {{0u, 1u, 2u}, {1u, 3u, 2u}};
  const std::array faces = {face};
  FaceOccluder occluder(faces, kIdentity);
  const auto spans =
      occluder.Split({{0.1, 0.2, -0.1}, {0.9, 0.8, -0.1}, 1u, 0x21u});
  ASSERT_EQ(spans.size(), 1u);
  EXPECT_TRUE(spans[0].hidden);
  EXPECT_EQ(spans[0].start_fraction, 0.0);
  EXPECT_EQ(spans[0].end_fraction, 1.0);
}

} // namespace
} // namespace openswx
