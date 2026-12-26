// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_section_hatch.h"

#include <cmath>
#include <cstring>
#include <numbers>
#include <string_view>

#include <gtest/gtest.h>

namespace openswx::internal {
namespace {

template <typename T> void Append(std::vector<uint8_t> &data, T value) {
  const std::size_t offset = data.size();
  data.resize(offset + sizeof(value));
  std::memcpy(data.data() + offset, &value, sizeof(value));
}

void AppendHatch(std::vector<uint8_t> &data, std::string_view name,
                 double angle, double scale, uint32_t pattern) {
  data.insert(data.end(),
              {0xFF, 0xFE, 0xFF, static_cast<uint8_t>(name.size())});
  for (const char character : name)
    data.insert(data.end(), {static_cast<uint8_t>(character), 0u});
  Append(data, angle);
  Append(data, scale);
  Append(data, uint32_t{0});
  Append(data, uint32_t{0});
  Append(data, pattern);
  Append(data, int32_t{-1});
}

TEST(DrawingSectionHatchTest, ReadsThePatternOfOneView) {
  std::vector<uint8_t> data(7u, 0u);
  AppendHatch(data, "ISO (Stahl)", 0.25, 2.0, 55u);
  const std::size_t end = data.size();
  AppendHatch(data, "ANSI37 (Blei)", 0.0, 1.0, 7u);

  const auto hatch = ReadSectionHatch(data, 0u, end);
  ASSERT_TRUE(hatch);
  EXPECT_EQ(hatch->pattern_id, 55u);
  EXPECT_DOUBLE_EQ(hatch->angle, 0.25);
  EXPECT_DOUBLE_EQ(hatch->scale, 2.0);
  EXPECT_FALSE(ReadSectionHatch(data, 0u, end - 1u));
  // Two patterns: which face has which one is not resolved.
  EXPECT_FALSE(ReadSectionHatch(data, 0u, data.size()));
}

TEST(DrawingSectionHatchTest, RejectsPatternsItCannotDraw) {
  std::vector<uint8_t> dashed;
  AppendHatch(dashed, "ISO (Bronze)", 0.0, 1.0, 57u);
  EXPECT_FALSE(ReadSectionHatch(dashed, 0u, dashed.size()));
  std::vector<uint8_t> contradictory;
  AppendHatch(contradictory, "ANSI34 (Plastik)", 0.0, 1.0, 55u);
  EXPECT_FALSE(ReadSectionHatch(contradictory, 0u, contradictory.size()));
}

TEST(DrawingSectionHatchTest, DrawsContinuousLinesThroughTheOrigin) {
  // A 10 mm square of two triangles, and a separate one 20 mm to the right.
  std::vector<std::array<Vec2, 3>> triangles;
  for (const double x : {0.0, 0.03}) {
    triangles.push_back({Vec2{x, 0.0}, {x + 0.01, 0.0}, {x + 0.01, 0.01}});
    triangles.push_back({Vec2{x, 0.0}, {x + 0.01, 0.01}, {x, 0.01}});
  }
  const Vec2 origin{0.0, 0.002};
  const auto lines = HatchTriangles({55u, 0.0, 1.0}, origin, triangles);

  // 1/8 inch between lines; the diagonal of a square is 14.14 mm.
  ASSERT_FALSE(lines.empty());
  double total = 0.0;
  for (const auto &[start, end] : lines) {
    const double length = std::hypot(end.x - start.x, end.y - start.y);
    total += length;
    EXPECT_NEAR(end.x - start.x, end.y - start.y, 1e-12);
    const double number = ((start.y - origin.y) - (start.x - origin.x)) /
                          std::numbers::sqrt2 / 0.003175;
    EXPECT_NEAR(number, std::round(number), 1e-6);
    EXPECT_TRUE(end.x <= 0.01 + 1e-9 || start.x >= 0.03 - 1e-9);
    for (const auto &[other, unused] : lines) {
      if (&other != &start) {
        EXPECT_GT(std::hypot(other.x - start.x, other.y - start.y), 1e-4);
      }
    }
  }
  // Hatched area / spacing is the expected length of all lines.
  EXPECT_NEAR(total, 2e-4 / 0.003175, 0.01);

  // Scale widens, angle turns.
  const auto wide =
      HatchTriangles({55u, std::numbers::pi / 2.0, 2.0}, origin, triangles);
  ASSERT_FALSE(wide.empty());
  EXPECT_LT(wide.size(), lines.size());
  EXPECT_NEAR(wide[0][1].x - wide[0][0].x, wide[0][0].y - wide[0][1].y, 1e-12);
  // Crossed patterns have both directions.
  EXPECT_GT(HatchTriangles({58u, 0.0, 1.0}, origin, triangles).size(),
            lines.size());
}

} // namespace
} // namespace openswx::internal
