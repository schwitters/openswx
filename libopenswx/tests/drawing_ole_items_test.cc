// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "internal/compound_file.h"
#include "openswx/drawing_geometry.h"

namespace openswx {
namespace {

using ByteVector = std::vector<uint8_t>;

void Append(ByteVector& data, uint64_t value, int bytes) {
  for (int index = 0; index < bytes; ++index)
    data.push_back(static_cast<uint8_t>(value >> 8 * index));
}

void AppendF64(ByteVector& data, double value) {
  uint64_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  Append(data, bits, 8);
}

void Append(ByteVector& data, const ByteVector& more) {
  data.insert(data.end(), more.begin(), more.end());
}

ByteVector BitmapHeader(uint32_t width, uint32_t height, int bits,
                        uint32_t compression = 0) {
  ByteVector data;
  Append(data, 40, 4);
  Append(data, width, 4);
  Append(data, height, 4);
  Append(data, 1, 2);
  Append(data, static_cast<uint64_t>(bits), 2);
  Append(data, compression, 4);
  data.resize(40);
  return data;
}

/// Two rows of three pixels with a red and a blue palette entry.
ByteVector PaletteBitmap(uint32_t height = 2) {
  ByteVector data = BitmapHeader(3, height, 1);
  Append(data, 0x00FF0000, 4);
  Append(data, 0x000000FF, 4);
  Append(data, 0xA0, 4);  // blue, red, blue
  Append(data, 0x00, 4);
  return data;
}

ByteVector Native(const ByteVector& bitmap, uint32_t pixel_offset) {
  ByteVector data;
  Append(data, bitmap.size() + 14, 4);
  data.insert(data.end(), {'B', 'M'});
  Append(data, 0, 8);
  Append(data, pixel_offset, 4);
  Append(data, bitmap);
  return data;
}

void AppendRecord(ByteVector& metafile, uint32_t function,
                  const ByteVector& parameters) {
  Append(metafile, (parameters.size() + 6) / 2, 4);
  Append(metafile, function, 2);
  Append(metafile, parameters);
}

/// The header and the size of the window.
ByteVector BeginMetafile(uint32_t window_width) {
  ByteVector metafile(18);
  ByteVector window;
  Append(window, 2, 2);
  Append(window, window_width, 2);
  AppendRecord(metafile, 0x020C, window);
  return metafile;
}

/// Draws a bitmap of three by two pixels in its size.
void AppendStretch(ByteVector& metafile, uint32_t operation,
                   const ByteVector& bitmap) {
  ByteVector stretch;
  Append(stretch, operation, 4);
  Append(stretch, 0, 2);
  for (const uint64_t value : {2, 3, 0, 0, 2, 3, 0, 0})
    Append(stretch, value, 2);
  Append(stretch, bitmap);
  AppendRecord(metafile, 0x0F43, stretch);
}

ByteVector PresentationOf(ByteVector metafile, uint32_t aspect = 1) {
  AppendRecord(metafile, 0, {});
  ByteVector data;
  for (const uint64_t value :
       {0xFFFFFFFF, 3u, 4u, aspect, 0xFFFFFFFF, 2u, 0u, 0u, 0u})
    Append(data, value, 4);
  Append(data, metafile.size(), 4);
  Append(data, metafile);
  return data;
}

ByteVector Presentation(uint32_t window_width, uint32_t other_record = 0x1E,
                        uint32_t aspect = 1) {
  ByteVector metafile = BeginMetafile(window_width);
  AppendRecord(metafile, other_record, {});
  AppendStretch(metafile, 0x00CC0020, PaletteBitmap());
  return PresentationOf(std::move(metafile), aspect);
}

ByteVector Object(std::u16string name, ByteVector stream) {
  internal::CompoundEntry entry;
  entry.name = std::move(name);
  entry.data = std::move(stream);
  internal::CompoundEntry root;
  root.is_storage = true;
  root.children.push_back(std::move(entry));
  auto file = internal::WriteCompoundFile(root);
  EXPECT_TRUE(file.has_value());
  return file.value_or(ByteVector{});
}

ByteVector BitmapObject(const ByteVector& bitmap, uint32_t pixel_offset) {
  return Object(u"\u0001Ole10Native", Native(bitmap, pixel_offset));
}

/// Items without content have only a rectangle.
ByteVector Items(const std::vector<ByteVector>& objects) {
  ByteVector data;
  Append(data, objects.size(), 4);
  for (std::size_t index = 0; index < objects.size(); ++index) {
    if (index == 0) {
      constexpr std::string_view kName = "CRectItem";
      Append(data, 0xFFFF, 4);
      Append(data, kName.size(), 2);
      data.insert(data.end(), kName.begin(), kName.end());
    } else {
      Append(data, 0x8001, 2);
    }
    Append(data, 0x100, 4);
    Append(data, index + 7, 4);
    if (!objects[index].empty()) {
      Append(data, index == 0 ? 0 : 1, 4);
      Append(data, index == 0 ? 1 : 0, 2);
      Append(data, 1, 4);
      Append(data, objects[index].size(), 4);
      Append(data, objects[index]);
    }
    Append(data, 0x5500, 2);
    for (const double value : {0.1, 0.05, 0.0, 0.3, 0.01, 0.0})
      AppendF64(data, value);
    data.resize(data.size() + 54);
    data.insert(data.end(), {0xFF, 0xFE, 0xFF, 0});
    data.resize(data.size() + 12);
  }
  return data;
}

struct StoredItem {
  std::string_view item_class;
  /// 0x8000 and the number of the class, 0 if the class has its name here.
  uint32_t reference = 0;
  uint32_t number = 0;
};

/// Items of older versions, whose objects have their own storages.
ByteVector ItemsWithStorages(const std::vector<StoredItem>& items,
                             bool has_name, std::size_t end_size) {
  ByteVector data;
  Append(data, items.size(), 4);
  for (const StoredItem& item : items) {
    if (item.reference == 0) {
      Append(data, 0xFFFF, 4);
      Append(data, item.item_class.size(), 2);
      data.insert(data.end(), item.item_class.begin(), item.item_class.end());
    } else {
      Append(data, item.reference, 2);
    }
    Append(data, 0x100, 4);
    Append(data, item.number, 4);
    Append(data, 1, 4);
    Append(data, 0, 2);
    Append(data, 1, 4);
    Append(data, 0x5500, 2);
    for (const double value : {0.1, 0.05, 0.0, 0.3, 0.01, 0.0})
      AppendF64(data, value);
    data.resize(data.size() + 54);
    if (has_name) data.insert(data.end(), {0xFF, 0xFE, 0xFF, 1, 'N', 0});
    data.resize(data.size() + end_size);
  }
  return data;
}

RasterImage2D Image(const OleItems& items, std::size_t index) {
  const auto* image = std::get_if<RasterImage2D>(&items.entities[index]);
  EXPECT_NE(image, nullptr);
  return image != nullptr ? *image : RasterImage2D{};
}

TEST(DrawingOleItemsTest, ReadsBitmapWithPlacement) {
  const ByteVector object = BitmapObject(PaletteBitmap(), 14 + 40 + 8);
  const auto result =
      DrawingGeometryReader::ReadOleItems(Items({object, {}, object}));
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().unsupported.empty());
  ASSERT_EQ(result.value().entities.size(), 2u);
  const RasterImage2D image = Image(result.value(), 0);
  EXPECT_DOUBLE_EQ(image.bottom_left.x, 0.1);
  EXPECT_DOUBLE_EQ(image.bottom_left.y, 0.01);
  EXPECT_DOUBLE_EQ(image.width, 0.3 - 0.1);
  EXPECT_DOUBLE_EQ(image.height, 0.05 - 0.01);
  EXPECT_EQ(image.pixel_width, 3u);
  EXPECT_EQ(image.pixel_height, 2u);
  // The last row of the file is the top one.
  const ByteVector red = {0xFF, 0, 0, 0xFF};
  const ByteVector blue = {0, 0, 0xFF, 0xFF};
  ByteVector expected;
  for (const ByteVector& color : {red, red, red, blue, red, blue})
    Append(expected, color);
  EXPECT_EQ(image.rgba, expected);
  EXPECT_EQ(image.source_table, "Contents/OleItems/7");
  EXPECT_EQ(Image(result.value(), 1).source_table, "Contents/OleItems/9");
}

TEST(DrawingOleItemsTest, ReadsRowsFromTheTopDown) {
  const auto result = DrawingGeometryReader::ReadOleItems(
      Items({BitmapObject(PaletteBitmap(0u - 2u), 14 + 40 + 8)}));
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 1u);
  const RasterImage2D image = Image(result.value(), 0);
  EXPECT_EQ(image.pixel_height, 2u);
  EXPECT_EQ(image.rgba[0], 0u);
  EXPECT_EQ(image.rgba[2], 0xFFu);
}

TEST(DrawingOleItemsTest, ReadsTrueColorBitmap) {
  ByteVector bitmap = BitmapHeader(1, 1, 24);
  Append(bitmap, 0x00332211, 4);
  const auto result = DrawingGeometryReader::ReadOleItems(
      Items({BitmapObject(bitmap, 14 + 40)}));
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 1u);
  EXPECT_EQ(Image(result.value(), 0).rgba,
            (ByteVector{0x33, 0x22, 0x11, 0xFF}));
}

TEST(DrawingOleItemsTest, ReadsMetafileWithOneBitmap) {
  const std::u16string name = u"\u0002OlePres000";
  // Bitmaps as large as the picture, in a half of it, and beside an ellipse.
  const auto result = DrawingGeometryReader::ReadOleItems(
      Items({Object(name, Presentation(3)), Object(name, Presentation(6)),
             Object(name, Presentation(3, 0x0418)),
             Object(name, Presentation(3, 0x1E, 4))}));
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 2u);
  EXPECT_EQ(Image(result.value(), 0).pixel_width, 3u);
  EXPECT_DOUBLE_EQ(Image(result.value(), 0).width, 0.3 - 0.1);
  EXPECT_DOUBLE_EQ(Image(result.value(), 1).width, (0.3 - 0.1) / 2);
  // The last one is an icon, not the content.
  EXPECT_EQ(result.value().unsupported, (std::vector<uint32_t>{9, 10}));
}

/// Two rows of three pixels. The first color is the left one at the bottom.
ByteVector ColorBitmap(const std::array<uint32_t, 6>& colors) {
  ByteVector data = BitmapHeader(3, 2, 32);
  for (const uint32_t color : colors) Append(data, color, 4);
  return data;
}

TEST(DrawingOleItemsTest, ReadsMetafileWithMaskedBitmap) {
  constexpr uint32_t kPaint = 0x00EE0086, kAnd = 0x008800C6;
  constexpr uint32_t kWhite = 0xFFFFFF, kGreen = 0x00FF00;
  const ByteVector mask = ColorBitmap({0, kWhite, 0, kWhite, kWhite, 0});
  const ByteVector colors =
      ColorBitmap({kWhite, kGreen, kWhite, kWhite, 0, kWhite});
  const auto object = [](ByteVector metafile) {
    return Object(u"\u0002OlePres000", PresentationOf(std::move(metafile)));
  };
  ByteVector good = BeginMetafile(3);
  AppendStretch(good, kPaint, mask);
  AppendStretch(good, kAnd, colors);
  // A command that keeps the picture.
  ByteVector keep;
  Append(keep, 0x00AA0029, 4);
  keep.resize(18);
  AppendRecord(good, 0x0940, keep);

  // The same mask in black and white, but without a palette.
  ByteVector bits = BitmapHeader(3, 2, 1);
  Append(bits, 0x40, 4);
  Append(bits, 0xC0, 4);
  ByteVector no_palette = BeginMetafile(3);
  AppendStretch(no_palette, kPaint, bits);
  AppendStretch(no_palette, kAnd, colors);

  ByteVector only_mask = BeginMetafile(3);
  AppendStretch(only_mask, kPaint, mask);
  ByteVector only_colors = BeginMetafile(3);
  AppendStretch(only_colors, kAnd, colors);
  // The green pixel would mix with the picture below.
  ByteVector mixed = BeginMetafile(3);
  AppendStretch(mixed, kPaint, ColorBitmap({0, 0, 0, 0, 0, 0}));
  AppendStretch(mixed, kAnd, colors);
  ByteVector between = BeginMetafile(3);
  AppendStretch(between, kPaint, mask);
  AppendStretch(between, 0x00CC0020, colors);
  AppendStretch(between, kAnd, colors);

  const auto result = DrawingGeometryReader::ReadOleItems(
      Items({object(good), object(only_mask), object(only_colors),
             object(mixed), object(between), object(no_palette)}));

  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 2u);
  EXPECT_EQ(result.value().unsupported, (std::vector<uint32_t>{8, 9, 10, 11}));
  EXPECT_EQ(Image(result.value(), 0).rgba, Image(result.value(), 1).rgba);
  const ByteVector rgba = Image(result.value(), 0).rgba;
  ASSERT_EQ(rgba.size(), 24u);
  // The top row is the last one.
  ByteVector alpha;
  for (std::size_t index = 3; index < rgba.size(); index += 4)
    alpha.push_back(rgba[index]);
  EXPECT_EQ(alpha, (ByteVector{0xFF, 0xFF, 0, 0, 0xFF, 0}));
  EXPECT_EQ(rgba[4], 0u);
  EXPECT_EQ(rgba[17], 0xFFu);
  EXPECT_EQ(rgba[16], 0u);
}

TEST(DrawingOleItemsTest, ReadsEnhancedMetafileFromItsPresentation) {
  // The metafile is called an icon.
  const ByteVector presentation = Presentation(3, 0x1E, 4);
  ByteVector contents;
  for (const uint32_t value : {108, 1, 108}) Append(contents, value, 4);
  contents.resize(44);
  Append(contents, 0x464D4520, 4);
  contents.resize(112);
  const auto read = [&](std::span<const uint8_t> content) {
    EmbeddedObject object;
    object.number = 7;
    object.presentation = presentation;
    object.contents = content;
    return DrawingGeometryReader::ReadOleItems(
        ItemsWithStorages({{"CRectItem", 0, 7}}, true, 12),
        std::span(&object, 1));
  };
  const auto result = read(contents);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().entities.size(), 1u);
  const auto truncated = read(std::span(contents).first(47));
  ASSERT_TRUE(truncated.ok()) << truncated.error();
  EXPECT_EQ(truncated.value().unsupported.size(), 1u);
}

TEST(DrawingOleItemsTest, ReadsBitmapWithColorMasks) {
  const auto bitmap = [](uint32_t red) {
    ByteVector data = BitmapHeader(1, 1, 32, 3);
    for (const uint32_t mask : {red, 0x00FF00u, 0x0000FFu})
      Append(data, mask, 4);
    Append(data, 0xFF332211, 4);
    return data;
  };
  const auto result = DrawingGeometryReader::ReadOleItems(
      Items({BitmapObject(bitmap(0xFF0000), 14 + 40 + 12),
             BitmapObject(bitmap(0xFF000000), 14 + 40 + 12),
             BitmapObject(BitmapHeader(1, 1, 32, 3), 14 + 40)}));
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().entities.size(), 1u);
  EXPECT_EQ(Image(result.value(), 0).rgba,
            (ByteVector{0x33, 0x22, 0x11, 0xFF}));
  EXPECT_EQ(result.value().unsupported, (std::vector<uint32_t>{8, 9}));
}

TEST(DrawingOleItemsTest, ReadsStaticPictures) {
  ByteVector metafile;
  Append(metafile, 0x9AC6CDD7, 4);
  metafile.resize(22);
  const ByteVector presentation = Presentation(3);
  metafile.insert(metafile.end(), presentation.begin() + 40,
                  presentation.end());
  ByteVector bitmap = Native(PaletteBitmap(), 14 + 40 + 8);
  bitmap.erase(bitmap.begin(), bitmap.begin() + 4);
  const auto result = DrawingGeometryReader::ReadOleItems(
      Items({Object(u"CONTENTS", metafile), Object(u"CONTENTS", bitmap)}));
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().unsupported.empty());
  ASSERT_EQ(result.value().entities.size(), 2u);
  EXPECT_EQ(Image(result.value(), 0).rgba, Image(result.value(), 1).rgba);
}

TEST(DrawingOleItemsTest, ReportsUnsupportedObjects) {
  ByteVector truncated = PaletteBitmap();
  truncated.pop_back();
  ByteVector compressed = BitmapHeader(1, 1, 8, 1);
  compressed.resize(2000);
  ByteVector huge = BitmapHeader(0x4000, 0x4000, 32);
  const auto result = DrawingGeometryReader::ReadOleItems(Items(
      {BitmapObject(truncated, 14 + 40 + 8),
       BitmapObject(compressed, 14 + 40 + 1024), BitmapObject(huge, 14 + 40),
       Object(u"CONTENTS", ByteVector(100)), ByteVector(600)}));
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_TRUE(result.value().entities.empty());
  EXPECT_EQ(result.value().unsupported,
            (std::vector<uint32_t>{7, 8, 9, 10, 11}));
}

TEST(DrawingOleItemsTest, ReadsObjectsWithTheirOwnStorages) {
  const ByteVector native = Native(PaletteBitmap(), 14 + 40 + 8);
  const ByteVector presentation = Presentation(3);
  std::vector<EmbeddedObject> embedded(3);
  embedded[0].number = 1;
  embedded[0].native = native;
  embedded[1].number = 5;
  embedded[1].presentation = presentation;
  embedded[2].number = 6;
  embedded[2].native = native;
  // Classes and items have a common number, so the pictures have class 3.
  const std::vector<StoredItem> items = {{"CEditBomItem", 0, 1},
                                         {"CRectItem", 0, 5},
                                         {"CRectItem", 0x8003, 6},
                                         {"CEditBomItem", 0x8001, 7},
                                         {"CWordRectItem", 0, 8},
                                         {"CRectItem", 0x8003, 9}};
  for (const auto& [has_name, end_size] :
       {std::pair(true, 12u), std::pair(true, 4u), std::pair(false, 0u)}) {
    const auto result = DrawingGeometryReader::ReadOleItems(
        ItemsWithStorages(items, has_name, end_size), embedded);
    ASSERT_TRUE(result.ok()) << result.error();
    ASSERT_EQ(result.value().entities.size(), 2u);
    const RasterImage2D image = Image(result.value(), 0);
    EXPECT_NEAR(image.bottom_left.x, 0.1, 1e-12);
    EXPECT_NEAR(image.width, 0.2, 1e-12);
    EXPECT_EQ(image.rgba, Image(result.value(), 1).rgba);
    // The last one has no storage.
    EXPECT_EQ(result.value().unsupported, (std::vector<uint32_t>{9}));
  }
}

TEST(DrawingOleItemsTest, SkipsItemThatNeverHadAnObject) {
  const std::vector<StoredItem> items = {{"CEditBomItem", 0, 1},
                                         {"CRectItem", 0, 5}};
  ByteVector data = ItemsWithStorages(items, true, 12);
  // The fields between the class and the flags of the rectangle are missing.
  const auto begin = data.begin() + 4 + 6 + 12;
  data.erase(begin, begin + 4 + 4 + 10);
  const ByteVector native = Native(PaletteBitmap(), 14 + 40 + 8);
  EmbeddedObject object;
  object.number = 5;
  object.native = native;
  const auto result =
      DrawingGeometryReader::ReadOleItems(data, std::span(&object, 1u));
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value().entities.size(), 1u);
  EXPECT_TRUE(result.value().unsupported.empty());
}

TEST(DrawingOleItemsTest, RejectsUnknownItemsWithStorages) {
  const auto is_ok = [](const std::vector<StoredItem>& items,
                        std::size_t end_size) {
    return DrawingGeometryReader::ReadOleItems(
               ItemsWithStorages(items, true, end_size))
        .ok();
  };
  EXPECT_TRUE(is_ok({{"CRectItem", 0, 1}}, 12));
  EXPECT_FALSE(is_ok({{"CRectItem", 0, 1}}, 8));
  EXPECT_FALSE(is_ok({{"COtherItem", 0, 1}}, 12));
  EXPECT_FALSE(is_ok({{"CRectItem", 0x8001, 1}}, 12));
  // The number of the first item, not of its class.
  EXPECT_FALSE(is_ok({{"CRectItem", 0, 1}, {"CRectItem", 0x8002, 2}}, 12));
}

TEST(DrawingOleItemsTest, RejectsDamagedStreams) {
  EXPECT_TRUE(DrawingGeometryReader::ReadOleItems({}).ok());
  const ByteVector items =
      Items({BitmapObject(PaletteBitmap(), 14 + 40 + 8), {}});
  for (std::size_t size = 1; size < items.size(); ++size) {
    EXPECT_FALSE(
        DrawingGeometryReader::ReadOleItems(std::span(items).first(size)).ok())
        << size;
  }
  ByteVector other_class = items;
  other_class[10] = 'X';
  EXPECT_FALSE(DrawingGeometryReader::ReadOleItems(other_class).ok());
}

}  // namespace
}  // namespace openswx
