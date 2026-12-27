// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_metafile.h"

#include <gtest/gtest.h>

#include <initializer_list>
#include <string_view>
#include <variant>

namespace openswx::internal {
namespace {

/// Builds a metafile whose window has 100 x 50 units.
class Metafile {
 public:
  Metafile() : data_(18) {
    Record(0x0103, {8});
    Record(0x020B, {0, 0});
    Record(0x020C, {50, 100});
  }

  Metafile& Record(uint32_t function, std::initializer_list<int> words,
                   std::string_view text = {},
                   std::initializer_list<int> more = {}) {
    const std::size_t size =
        3 + words.size() + (text.size() + 1) / 2 + more.size();
    Word(static_cast<int>(size));
    Word(0);
    Word(static_cast<int>(function));
    for (const int word : words) Word(word);
    data_.insert(data_.end(), text.begin(), text.end());
    if (text.size() % 2 != 0) data_.push_back(0);
    for (const int word : more) Word(word);
    return *this;
  }

  /// Draws into a frame of 200 x 100 mm at (1, 2) m.
  std::optional<std::vector<DrawingEntity>> Draw() {
    Record(0, {});
    return ReadMetafile(data_, {{1, 2}, 0.2, 0.1}, "source");
  }

 private:
  void Word(int value) {
    data_.push_back(static_cast<uint8_t>(value));
    data_.push_back(static_cast<uint8_t>(value >> 8));
  }

  std::vector<uint8_t> data_;
};

void ExpectPoint(Vec2 point, double x, double y) {
  EXPECT_NEAR(point.x, x, 1e-12);
  EXPECT_NEAR(point.y, y, 1e-12);
}

TEST(DrawingMetafileTest, DrawsPolygonsWithBrushAndPen) {
  Metafile file;
  file.Record(0x02FC, {0, 0x2010, 0x30, 0})  // brush 0
      .Record(0x02FA, {5, 0, 0, 0, 0})       // pen 1, invisible
      .Record(0x012D, {0})
      .Record(0x012D, {1})
      .Record(0x0106, {2})
      .Record(0x0324, {3, 0, 0, 50, 0, 0, 50});
  const auto entities = file.Draw();
  ASSERT_TRUE(entities.has_value());
  ASSERT_EQ(entities->size(), 1u);
  const auto* region = std::get_if<FilledRegion2D>(&entities->front());
  ASSERT_NE(region, nullptr);
  EXPECT_EQ(region->rgb, 0x102030u);
  EXPECT_TRUE(region->winding);
  EXPECT_EQ(region->source_table, "source");
  ASSERT_EQ(region->loops.size(), 1u);
  ASSERT_EQ(region->loops[0].size(), 3u);
  ExpectPoint(region->loops[0][0], 1, 2.1);
  ExpectPoint(region->loops[0][1], 1.1, 2.1);
  ExpectPoint(region->loops[0][2], 1, 2);
}

TEST(DrawingMetafileTest, CutsAtTheWindow) {
  Metafile file;
  // A box from the left of the window to its middle, and one outside.
  file.Record(0x0324, {4, -100, 10, 50, 10, 50, 20, -100, 20})
      .Record(0x0324, {4, -100, 10, -50, 10, -50, 20, -100, 20});
  const auto entities = file.Draw();
  ASSERT_TRUE(entities.has_value());
  // The area is below its visible outline: three of four sides.
  ASSERT_EQ(entities->size(), 4u);
  const auto* region = std::get_if<FilledRegion2D>(&entities->front());
  ASSERT_NE(region, nullptr);
  ASSERT_EQ(region->loops.size(), 1u);
  for (const Vec2 point : region->loops[0]) {
    EXPECT_GE(point.x, 1 - 1e-12);
    EXPECT_LE(point.x, 1.1 + 1e-12);
  }
  const auto* line = std::get_if<Line2D>(&(*entities)[1]);
  ASSERT_NE(line, nullptr);
  ExpectPoint(line->start, 1, 2.08);
  ExpectPoint(line->end, 1.1, 2.08);
}

TEST(DrawingMetafileTest, DrawsLinesAndBoxesInsideTheClipBox) {
  Metafile file;
  file.Record(0x001E, {})
      .Record(0x0416, {40, 60, 10, 20})  // bottom, right, top, left
      .Record(0x0214, {20, 0})
      .Record(0x0213, {20, 100})
      .Record(0x0213, {0, 100})
      .Record(0x02FC, {0, 0, 0, 0})
      .Record(0x012D, {0})
      .Record(0x0940, {0x21, 0xF0, 0, 0, 0, 100, 10, -10, 50})
      .Record(0x0127, {-1})
      .Record(0x0214, {20, 0})
      .Record(0x0213, {20, 100});
  const auto entities = file.Draw();
  ASSERT_TRUE(entities.has_value());
  ASSERT_EQ(entities->size(), 3u);
  const auto* line = std::get_if<Line2D>(&(*entities)[0]);
  ASSERT_NE(line, nullptr);
  ExpectPoint(line->start, 1.04, 2.06);
  ExpectPoint(line->end, 1.12, 2.06);
  const auto* box = std::get_if<FilledRegion2D>(&(*entities)[1]);
  ASSERT_NE(box, nullptr);
  ExpectPoint(box->loops[0][0], 1.1, 2.08);
  ExpectPoint(box->loops[0][2], 1.12, 2.02);
  line = std::get_if<Line2D>(&(*entities)[2]);
  ASSERT_NE(line, nullptr);
  ExpectPoint(line->end, 1.2, 2.06);
}

TEST(DrawingMetafileTest, DrawsTexts) {
  Metafile file;
  file.Record(0x02FB, {-10, 0, 0, 0, 700, 0, 0, 0, 0}, "Arial\0")
      .Record(0x012D, {0})
      .Record(0x0102, {1})
      .Record(0x0209, {0x00FF, 0})
      .Record(0x0A32, {5, 20, 3, 0}, "\xD8 5", {8, 3, 6})
      .Record(0x0A32, {5, 20, 1, 0}, " ", {8})
      .Record(0x0A32, {60, 20, 1, 0}, "x", {8})  // outside
      .Record(0x012E, {24})
      .Record(0x0A32, {5, 20, 1, 0}, "y");
  const auto entities = file.Draw();
  ASSERT_TRUE(entities.has_value());
  ASSERT_EQ(entities->size(), 2u);
  const auto* text = std::get_if<TextAnnotation>(&(*entities)[0]);
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->text, "\u00D8 5");
  EXPECT_EQ(text->font_family, "Arial");
  EXPECT_TRUE(text->bold);
  EXPECT_FALSE(text->height_is_cap_height);
  EXPECT_NEAR(text->height, 0.02, 1e-12);
  EXPECT_NEAR(text->rendered_width, 0.034, 1e-12);
  EXPECT_EQ(text->rgb, 0xFF0000u);
  ExpectPoint(text->origin, 1.04, 2.09 - 0.905 * 0.02);
  text = std::get_if<TextAnnotation>(&(*entities)[1]);
  ASSERT_NE(text, nullptr);
  ExpectPoint(text->origin, 1.04, 2.09);
  EXPECT_EQ(text->rendered_width, 0.0);
}

TEST(DrawingMetafileTest, RejectsUnsupportedRecords) {
  EXPECT_TRUE(Metafile().Draw().has_value());
  EXPECT_FALSE(Metafile().Record(0x0418, {9, 9, 0, 0}).Draw());  // ellipse
  EXPECT_FALSE(Metafile().Record(0x0103, {1}).Draw());           // fixed scale
  EXPECT_FALSE(Metafile().Record(0x0104, {7}).Draw());           // XOR
  EXPECT_FALSE(Metafile().Record(0x02FA, {1, 0, 0, 0, 0}).Draw());  // dashes
  EXPECT_FALSE(Metafile().Record(0x02FC, {2, 0, 0, 0}).Draw());     // hatch
  EXPECT_FALSE(Metafile().Record(0x012D, {0}).Draw());  // missing object
  EXPECT_FALSE(Metafile().Record(0x01F0, {0}).Draw());
  EXPECT_FALSE(Metafile().Record(0x0127, {-1}).Draw());  // nothing saved
  EXPECT_FALSE(Metafile().Record(0x020C, {0, 100}).Draw());
  // More points than the record has, and a text without a font.
  EXPECT_FALSE(Metafile().Record(0x0324, {3, 0, 0, 1, 1}).Draw());
  EXPECT_FALSE(Metafile().Record(0x0538, {2, 3, 3, 0, 0}).Draw());
  EXPECT_FALSE(Metafile().Record(0x0A32, {5, 5, 1, 0}, "x").Draw());
  // The end is missing.
  EXPECT_FALSE(
      ReadMetafile(std::vector<uint8_t>(18), {{0, 0}, 1, 1}, "").has_value());
}

}  // namespace
}  // namespace openswx::internal
