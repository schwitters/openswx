// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "internal/compound_file.h"
#include "openswx/drawing_geometry.h"

namespace openswx {
namespace {

using Bytes = std::span<const uint8_t>;

/// Reads little-endian values and remembers whether the data was too short.
class Reader {
 public:
  explicit Reader(Bytes data) : data_(data) {}

  [[nodiscard]] bool ok() const { return ok_; }
  [[nodiscard]] Bytes rest() const { return data_; }

  Bytes Take(std::size_t count) {
    if (count > data_.size()) {
      ok_ = false;
      data_ = {};
      return {};
    }
    const Bytes taken = data_.first(count);
    data_ = data_.subspan(count);
    return taken;
  }

  uint32_t Unsigned(std::size_t count) {
    uint32_t value = 0;
    const Bytes bytes = Take(count);
    for (std::size_t index = bytes.size(); index-- > 0;)
      value = value << 8 | bytes[index];
    return value;
  }

  uint32_t U16() { return Unsigned(2); }
  uint32_t U32() { return Unsigned(4); }

  double F64() {
    const uint64_t low = U32();
    const uint64_t bits = static_cast<uint64_t>(U32()) << 32 | low;
    double value = 0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
  }

 private:
  Bytes data_;
  bool ok_ = true;
};

/// An uncompressed device-independent bitmap: header, palette and rows of 4n
/// bytes. `pixel_offset` is 0 if the rows follow the palette.
std::optional<RasterImage2D> ReadBitmap(Bytes data, std::size_t pixel_offset) {
  constexpr std::size_t kHeaderBytes = 40;
  constexpr uint32_t kMaximumSide = 16384;
  Reader header(data);
  const std::size_t header_bytes = header.U32();
  const uint32_t width = header.U32();
  const uint32_t stored_height = header.U32();
  header.Take(2);
  const uint32_t bits = header.U16();
  const uint32_t compression = header.U32();
  header.Take(12);
  std::size_t colors = header.U32();
  header.Take(4);
  // Rows from the top down have a negative height.
  const bool top_down = stored_height > 0x7FFFFFFFu;
  const uint32_t height = top_down ? 0u - stored_height : stored_height;
  if (!header.ok() || header_bytes < kHeaderBytes ||
      header_bytes > data.size() || compression != 0 || width == 0 ||
      height == 0 || width > kMaximumSide || height > kMaximumSide)
    return std::nullopt;
  if (bits != 1 && bits != 4 && bits != 8 && bits != 24 && bits != 32)
    return std::nullopt;
  if (colors == 0 && bits <= 8) colors = std::size_t{1} << bits;
  if (colors > 256) return std::nullopt;
  const std::size_t palette_end = header_bytes + colors * 4;
  if (pixel_offset == 0) pixel_offset = palette_end;
  const std::size_t row_bytes =
      (static_cast<std::size_t>(width) * bits + 31) / 32 * 4;
  if (palette_end > data.size() || pixel_offset < palette_end ||
      pixel_offset > data.size() ||
      row_bytes * height > data.size() - pixel_offset)
    return std::nullopt;

  RasterImage2D image;
  image.pixel_width = width;
  image.pixel_height = height;
  image.rgba.reserve(static_cast<std::size_t>(width) * height * 4);
  for (uint32_t row = 0; row < height; ++row) {
    const Bytes source = data.subspan(
        pixel_offset + row_bytes * (top_down ? row : height - 1 - row),
        row_bytes);
    for (std::size_t column = 0; column < width; ++column) {
      Bytes color;
      if (bits <= 8) {
        const std::size_t bit = column * bits;
        const std::size_t index =
            source[bit / 8] >> (8 - bits - bit % 8) & ((1u << bits) - 1);
        if (index >= colors) return std::nullopt;
        color = data.subspan(header_bytes + index * 4, 3);
      } else {
        color = source.subspan(column * bits / 8, 3);
      }
      image.rgba.insert(image.rgba.end(),
                        {color[2], color[1], color[0], uint8_t{0xFF}});
    }
  }
  return image;
}

/// A bitmap file as Paintbrush objects contain it, after its size.
std::optional<RasterImage2D> ReadNativeBitmap(Bytes stream) {
  constexpr std::size_t kFileHeaderBytes = 14;
  Reader reader(stream);
  const std::size_t size = reader.U32();
  Reader file(reader.Take(size));
  const Bytes magic = file.Take(2);
  file.Take(8);
  const std::size_t pixel_offset = file.U32();
  if (!reader.ok() || !file.ok() || magic[0] != 'B' || magic[1] != 'M' ||
      pixel_offset <= kFileHeaderBytes)
    return std::nullopt;
  return ReadBitmap(file.rest(), pixel_offset - kFileHeaderBytes);
}

/// The picture of an object, a metafile. Only a single bitmap that fills the
/// whole picture is supported.
std::optional<RasterImage2D> ReadPresentation(Bytes stream) {
  constexpr uint32_t kStandardFormat = 0xFFFFFFFF;
  constexpr uint32_t kMetafile = 3;
  constexpr std::size_t kMetafileHeaderBytes = 18;
  constexpr uint32_t kSetWindowExtent = 0x020C;
  constexpr uint32_t kStretchBitmap = 0x0F43;
  constexpr uint32_t kCopyPixels = 0x00CC0020;
  // These records only change the state and draw nothing.
  constexpr std::array<uint32_t, 9> kStateRecords = {
      0x001E, 0x0127,          // save and restore
      0x0103, 0x0107,          // map mode, stretch mode
      0x020B,                  // window origin
      0x00F7, 0x0234, 0x0035,  // create, select and realize a palette
      0x01F0};                 // delete an object
  Reader reader(stream);
  if (reader.U32() != kStandardFormat || reader.U32() != kMetafile)
    return std::nullopt;
  // The target device is empty: its size includes the size itself.
  if (reader.U32() != 4) return std::nullopt;
  reader.Take(24);  // aspect, index, flags, reserved, width and height
  const std::size_t size = reader.U32();
  Reader metafile(reader.Take(size));
  metafile.Take(kMetafileHeaderBytes);

  std::array<int, 2> window = {0, 0};
  std::optional<RasterImage2D> image;
  while (metafile.ok()) {
    const std::size_t words = metafile.U32();
    const uint32_t function = metafile.U16();
    if (!metafile.ok() || words < 3) return std::nullopt;
    if (function == 0) return image;
    if (words > metafile.rest().size()) return std::nullopt;
    Reader record(metafile.Take(words * 2 - 6));
    const auto signed_word = [&] {
      return static_cast<int>(static_cast<int16_t>(record.U16()));
    };
    if (function == kSetWindowExtent) {
      for (int& extent : window) extent = signed_word();
    } else if (function == kStretchBitmap) {
      const uint32_t operation = record.U32();
      record.Take(2);
      std::array<int, 8> box{};  // source and target: height, width, y, x
      for (int& value : box) value = signed_word();
      // The bitmap may be one unit larger than the window.
      constexpr int kTolerance = 2;
      if (image || !record.ok() || operation != kCopyPixels || box[2] != 0 ||
          box[3] != 0 || box[6] != 0 || box[7] != 0 || box[4] <= 0 ||
          box[5] <= 0 || std::abs(box[4] - window[0]) > kTolerance ||
          std::abs(box[5] - window[1]) > kTolerance)
        return std::nullopt;
      image = ReadBitmap(record.rest(), 0);
      if (!image || image->pixel_height != static_cast<uint32_t>(box[0]) ||
          image->pixel_width != static_cast<uint32_t>(box[1]))
        return std::nullopt;
    } else if (std::find(kStateRecords.begin(), kStateRecords.end(),
                         function) == kStateRecords.end()) {
      return std::nullopt;
    }
  }
  return std::nullopt;
}

std::optional<RasterImage2D> ReadObject(Bytes compound_file) {
  const auto root = internal::ReadCompoundFile(compound_file);
  if (!root) return std::nullopt;
  const auto find = [&](std::u16string_view name) {
    const auto entry = std::find_if(
        root->children.begin(), root->children.end(), [&](const auto& child) {
          return !child.is_storage && child.name == name;
        });
    return entry != root->children.end() ? Bytes(entry->data) : Bytes();
  };
  if (const Bytes native = find(u"\u0001Ole10Native"); !native.empty()) {
    if (auto image = ReadNativeBitmap(native)) return image;
  }
  return ReadPresentation(find(u"\u0002OlePres000"));
}

bool IsPlausible(Vec2 point) {
  constexpr double kMaximum = 5.0;  // metres
  return std::isfinite(point.x) && std::isfinite(point.y) &&
         std::abs(point.x) <= kMaximum && std::abs(point.y) <= kMaximum;
}

}  // namespace

Result<OleItems> DrawingGeometryReader::ReadOleItems(Bytes stream) {
  constexpr uint32_t kNewClass = 0xFFFF;
  constexpr uint32_t kKnownClass = 0x8001;
  constexpr std::string_view kClassName = "CRectItem";
  constexpr std::array<uint8_t, 3> kStringMarker = {0xFF, 0xFE, 0xFF};
  const auto error = [] {
    return Result<OleItems>::Err("OLE items have an unknown layout");
  };
  OleItems items;
  if (stream.empty()) return Result<OleItems>::Ok(std::move(items));
  Reader reader(stream);
  const uint32_t count = reader.U32();
  if (!reader.ok()) return error();
  for (uint32_t index = 0; index < count; ++index) {
    const uint32_t tag = reader.U16();
    if (tag == kNewClass && index == 0) {
      reader.Take(2);
      const Bytes name = reader.Take(reader.U16());
      if (!std::equal(name.begin(), name.end(), kClassName.begin(),
                      kClassName.end()))
        return error();
    } else if (tag != kKnownClass || index == 0) {
      return error();
    }
    reader.Take(4);
    const uint32_t number = reader.U32();
    // An item without an object has only the rectangle.
    Bytes object;
    Reader ahead = reader;
    const bool known_flags = ahead.U32() <= 1 && ahead.U16() <= 1;
    if (ahead.U32() == 1 && known_flags) {
      object = ahead.Take(ahead.U32());
      reader = ahead;
    }
    // Flags, two opposite corners in sheet metres, the size in 0.01 mm, more
    // flags, two scales and a name.
    reader.Take(2);
    std::array<double, 6> corners{};
    for (double& value : corners) value = reader.F64();
    reader.Take(54);
    const Bytes marker = reader.Take(kStringMarker.size());
    if (!std::equal(marker.begin(), marker.end(), kStringMarker.begin(),
                    kStringMarker.end()))
      return error();
    reader.Take(reader.Unsigned(1) * 2);
    reader.Take(12);
    if (!reader.ok()) return error();
    if (object.empty()) continue;

    const Vec2 first = {corners[0], corners[1]};
    const Vec2 second = {corners[3], corners[4]};
    auto image = ReadObject(object);
    if (!image || !IsPlausible(first) || !IsPlausible(second) ||
        first.x == second.x || first.y == second.y) {
      items.unsupported.push_back(number);
      continue;
    }
    image->bottom_left = {std::min(first.x, second.x),
                          std::min(first.y, second.y)};
    image->width = std::abs(first.x - second.x);
    image->height = std::abs(first.y - second.y);
    image->source_table = "Contents/OleItems/" + std::to_string(number);
    items.images.push_back(std::move(*image));
  }
  return Result<OleItems>::Ok(std::move(items));
}

}  // namespace openswx
