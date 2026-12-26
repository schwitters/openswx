// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_face_edges.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

namespace openswx::internal {
namespace {

FaceTessellation Face(std::vector<Vec3> vertices,
                      std::vector<std::array<uint32_t, 3>> triangles) {
  FaceTessellation face;
  face.vertices = std::move(vertices);
  face.triangles = std::move(triangles);
  return face;
}

TEST(DrawingFaceEdgesTest, ReturnsBorderWithoutDiagonal) {
  const std::vector<FaceTessellation> faces = {Face(
      {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}, {{0, 1, 2}, {0, 2, 3}})};
  EXPECT_EQ(FindFaceEdges(faces, {0, 0, 1}).size(), 4u);
}

TEST(DrawingFaceEdgesTest, ReturnsCommonBorderOnce) {
  const std::vector<FaceTessellation> faces = {
      Face({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}}, {{0, 1, 2}}),
      Face({{0, 0, 0}, {1, 1, 0}, {0, 1, 0}}, {{0, 1, 2}})};
  EXPECT_EQ(FindFaceEdges(faces, {0, 0, 1}).size(), 5u);
}

TEST(DrawingFaceEdgesTest, ReturnsSilhouetteOnlyWhereTheFaceTurnsAway) {
  // A roof with its ridge along y.
  const std::vector<FaceTessellation> faces = {
      Face({{0, 0, 0}, {1, 0, 1}, {1, 1, 1}, {0, 1, 0}, {2, 0, 0}, {2, 1, 0}},
           {{0, 1, 2}, {0, 2, 3}, {1, 4, 5}, {1, 5, 2}})};
  EXPECT_EQ(FindFaceEdges(faces, {0, 0, 1}).size(), 6u);
  EXPECT_EQ(FindFaceEdges(faces, {1, 0, 0}).size(), 7u);
}

TEST(DrawingFaceEdgesTest, OmitsSeamOfClosedFace) {
  // A triangular tube; its first and last points are stored twice.
  const std::vector<FaceTessellation> faces = {
      Face({{0, 0, 0},
            {0, 0, 1},
            {1, 0, 0},
            {1, 0, 1},
            {0, 1, 0},
            {0, 1, 1},
            {0, 0, 0},
            {0, 0, 1}},
           {{0, 2, 1}, {1, 2, 3}, {2, 4, 3}, {3, 4, 5}, {4, 6, 5}, {5, 6, 7}})};
  const auto lines = FindFaceEdges(faces, {0, 0, 1});
  EXPECT_EQ(lines.size(), 6u);
  for (const Line3D& line : lines) EXPECT_EQ(line.start.z, line.end.z);
}

TEST(DrawingFaceEdgesTest, IgnoresInvalidIndices) {
  const std::vector<FaceTessellation> faces = {
      Face({{0, 0, 0}, {1, 0, 0}}, {{0, 1, 2}})};
  EXPECT_TRUE(FindFaceEdges(faces, {0, 0, 1}).empty());
}

}  // namespace
}  // namespace openswx::internal
