// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "drawing_metafile.h"
#include "internal/compound_file.h"
#include "internal/record_reader.h"
#include "openswx/drawing_geometry.h"

namespace openswx {
namespace {

using Bytes = std::span<const uint8_t>;
using internal::RecordReader;

using Entities = std::optional<std::vector<DrawingEntity>>;

struct Picture {
  internal::PictureFrame frame;
  std::string source;
};

Entities ReadBitmapFile(Bytes data, const Picture& picture) {
  constexpr std::size_t kFileHeaderBytes = 14;
  RecordReader file(data);
  const Bytes magic = file.Take(2);
  file.Take(8);
  const std::size_t pixel_offset = file.U32();
  if (!file.ok() || magic[0] != 'B' || magic[1] != 'M' ||
      pixel_offset <= kFileHeaderBytes)
    return std::nullopt;
  auto image =
      internal::ReadBitmap(file.rest(), pixel_offset - kFileHeaderBytes);
  if (!image) return std::nullopt;
  image->bottom_left = picture.frame.bottom_left;
  image->width = picture.frame.width;
  image->height = picture.frame.height;
  image->source_table = picture.source;
  return std::vector<DrawingEntity>{std::move(*image)};
}

/// Whether the content of the object is an enhanced metafile itself. The size
/// of its header is in front of it.
bool IsEnhancedMetafile(Bytes contents) {
  constexpr uint32_t kHeaderRecord = 1;
  constexpr uint32_t kSignature = 0x464D4520;  // " EMF"
  RecordReader reader(contents);
  reader.Take(4);
  const bool is_header = reader.U32() == kHeaderRecord;
  reader.Take(36);  // size, bounds and frame
  return is_header && reader.U32() == kSignature && reader.ok();
}

/// The metafile that a program stored as the picture of its object.
///
/// @param any_aspect Whether the picture is right for every purpose.
Entities ReadPresentation(Bytes stream, const Picture& picture,
                          bool any_aspect) {
  constexpr uint32_t kStandardFormat = 0xFFFFFFFF;
  constexpr uint32_t kMetafile = 3;
  constexpr uint32_t kContentAspect = 1;
  RecordReader reader(stream);
  if (reader.U32() != kStandardFormat || reader.U32() != kMetafile)
    return std::nullopt;
  // The target device is empty: its size includes the size itself.
  if (reader.U32() != 4) return std::nullopt;
  // Pictures for other purposes, such as icons, can be outdated.
  if (reader.U32() != kContentAspect && !any_aspect) return std::nullopt;
  reader.Take(20);  // index, flags, reserved, width and height
  const Bytes metafile = reader.Take(reader.U32());
  if (!reader.ok()) return std::nullopt;
  return internal::ReadMetafile(metafile, picture.frame, picture.source);
}

/// A static picture: a bitmap file or a metafile with a placeable header.
Entities ReadStaticPicture(Bytes stream, const Picture& picture) {
  constexpr uint32_t kPlaceableKey = 0x9AC6CDD7;
  constexpr std::size_t kPlaceableHeaderBytes = 22;
  if (RecordReader(stream).U32() == kPlaceableKey &&
      stream.size() > kPlaceableHeaderBytes)
    return internal::ReadMetafile(stream.subspan(kPlaceableHeaderBytes),
                                  picture.frame, picture.source);
  return ReadBitmapFile(stream, picture);
}

Entities ReadObject(const EmbeddedObject& object, const Picture& picture) {
  // The first four bytes of a native object are its size.
  if (object.native.size() > 4) {
    if (auto entities = ReadBitmapFile(object.native.subspan(4), picture))
      return entities;
  }
  // An enhanced metafile is stored as a simple one, too. That is no icon, even
  // if it is called so.
  if (auto entities = ReadPresentation(object.presentation, picture,
                                       IsEnhancedMetafile(object.contents)))
    return entities;
  return ReadStaticPicture(object.contents, picture);
}

Entities ReadObject(Bytes compound_file, const Picture& picture) {
  const auto root = internal::ReadCompoundFile(compound_file);
  if (!root) return std::nullopt;
  const auto find = [&](std::u16string_view name) {
    const auto entry = std::find_if(
        root->children.begin(), root->children.end(), [&](const auto& child) {
          return !child.is_storage && child.name == name;
        });
    return entry != root->children.end() ? Bytes(entry->data) : Bytes();
  };
  EmbeddedObject object;
  object.native = find(u"\u0001Ole10Native");
  object.presentation = find(u"\u0002OlePres000");
  object.contents = find(u"CONTENTS");
  return ReadObject(object, picture);
}

bool IsPlausible(Vec2 point) {
  constexpr double kMaximum = 5.0;  // metres
  return std::isfinite(point.x) && std::isfinite(point.y) &&
         std::abs(point.x) <= kMaximum && std::abs(point.y) <= kMaximum;
}

/// The table behind a parts list and the design journal are not on the sheet.
enum class ItemClass { kPicture, kNotOnSheet };

/// The class of each item. The first item of a class has its name, the others
/// refer to it by its number, which counts classes and items.
class ItemClasses {
 public:
  std::optional<ItemClass> Read(RecordReader& reader) {
    const uint32_t tag = reader.U16();
    std::optional<ItemClass> result;
    if (tag == kNewClass) {
      reader.Take(2);
      const Bytes name = reader.Take(reader.U16());
      if (Equals(name, "CRectItem"))
        result = ItemClass::kPicture;
      else if (Equals(name, "CEditBomItem") || Equals(name, "CWordRectItem"))
        result = ItemClass::kNotOnSheet;
      if (result) known_.emplace_back(kReference | next_++, *result);
    } else {
      result = Find(tag);
    }
    ++next_;
    return reader.ok() ? result : std::nullopt;
  }

  /// Whether an item can begin here.
  [[nodiscard]] bool CanRead(RecordReader reader) const {
    const uint32_t tag = reader.U16();
    return reader.ok() && (tag == kNewClass || Find(tag));
  }

 private:
  static constexpr uint32_t kNewClass = 0xFFFF;
  static constexpr uint32_t kReference = 0x8000;

  static bool Equals(Bytes bytes, std::string_view text) {
    return std::equal(bytes.begin(), bytes.end(), text.begin(), text.end());
  }

  [[nodiscard]] std::optional<ItemClass> Find(uint32_t tag) const {
    for (const auto& [reference, item_class] : known_) {
      if (reference == tag) return item_class;
    }
    return std::nullopt;
  }

  std::vector<std::pair<uint32_t, ItemClass>> known_;
  uint32_t next_ = 1;
};

/// The bytes at the end of an item depend on the version.
enum class ItemEnd { kNothing, kNameAnd4Bytes, kNameAnd12Bytes };

std::optional<ItemEnd> SkipItemEnd(RecordReader& reader,
                                   const ItemClasses& classes, bool is_last) {
  constexpr std::array<uint8_t, 3> kStringMarker = {0xFF, 0xFE, 0xFF};
  const auto is_end = [&](const RecordReader& end) {
    return end.ok() && (is_last ? end.rest().empty() : classes.CanRead(end));
  };
  RecordReader name = reader;
  const Bytes marker = name.Take(kStringMarker.size());
  if (name.ok() && std::equal(marker.begin(), marker.end(),
                              kStringMarker.begin(), kStringMarker.end())) {
    name.Take(name.U8() * std::size_t{2});
    for (const auto& [size, item_end] :
         {std::pair(12u, ItemEnd::kNameAnd12Bytes),
          std::pair(4u, ItemEnd::kNameAnd4Bytes)}) {
      RecordReader end = name;
      end.Take(size);
      if (is_end(end)) {
        reader = end;
        return item_end;
      }
    }
  }
  if (is_end(reader)) return ItemEnd::kNothing;
  return std::nullopt;
}

}  // namespace

Result<OleItems> DrawingGeometryReader::ReadOleItems(
    Bytes stream, std::span<const EmbeddedObject> embedded) {
  const auto error = [] {
    return Result<OleItems>::Err("OLE items have an unknown layout");
  };
  OleItems items;
  if (stream.empty()) return Result<OleItems>::Ok(std::move(items));
  RecordReader reader(stream);
  const uint32_t count = reader.U32();
  if (!reader.ok()) return error();
  ItemClasses classes;
  std::optional<ItemEnd> first_end;
  for (uint32_t index = 0; index < count; ++index) {
    const auto item_class = classes.Read(reader);
    if (!item_class) return error();
    // An item that never had an object begins with the flags of the rectangle.
    constexpr uint32_t kRectangleFlags = 0x5500;
    uint32_t number = 0;
    if (RecordReader(reader).U16() != kRectangleFlags) {
      reader.Take(4);
      number = reader.U32();
    }
    // An item without an object has only the rectangle.
    Bytes object;
    bool has_storage = false;
    RecordReader ahead = reader;
    const bool known_flags = ahead.U32() <= 1 && ahead.U16() <= 1;
    if (ahead.U32() == 1 && known_flags && ahead.ok()) {
      // The size of the object follows. If it has its own storage, the next
      // fields give a size beyond the end.
      RecordReader inside = ahead;
      object = inside.Take(inside.U32());
      has_storage = !inside.ok();
      reader = has_storage ? ahead : inside;
    }
    // Flags, two opposite corners in sheet metres, the size in 0.01 mm, more
    // flags, two scales and a name.
    reader.Take(2);
    std::array<double, 6> corners{};
    for (double& value : corners) value = reader.F64();
    reader.Take(54);
    if (!reader.ok()) return error();
    const auto item_end = SkipItemEnd(reader, classes, index + 1 == count);
    if (!item_end || (index > 0 && item_end != first_end)) return error();
    first_end = item_end;
    if (*item_class == ItemClass::kNotOnSheet) continue;
    if (object.empty() && !has_storage) continue;

    const Vec2 first = {corners[0], corners[1]};
    const Vec2 second = {corners[3], corners[4]};
    Picture picture;
    picture.frame.bottom_left = {std::min(first.x, second.x),
                                 std::min(first.y, second.y)};
    picture.frame.width = std::abs(first.x - second.x);
    picture.frame.height = std::abs(first.y - second.y);
    picture.source = "Contents/OleItems/" + std::to_string(number);
    const bool placed = IsPlausible(first) && IsPlausible(second) &&
                        first.x != second.x && first.y != second.y;
    Entities entities;
    if (placed && has_storage) {
      const auto found =
          std::find_if(embedded.begin(), embedded.end(),
                       [&](const auto& item) { return item.number == number; });
      if (found != embedded.end()) entities = ReadObject(*found, picture);
    } else if (placed) {
      entities = ReadObject(object, picture);
    }
    if (!entities) {
      items.unsupported.push_back(number);
      continue;
    }
    std::move(entities->begin(), entities->end(),
              std::back_inserter(items.entities));
  }
  return Result<OleItems>::Ok(std::move(items));
}

}  // namespace openswx
