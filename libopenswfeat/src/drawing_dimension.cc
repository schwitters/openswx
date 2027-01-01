// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/drawing_dimension.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "class_numbers.h"
#include "feature_stream.h"
#include "internal/placed_references.h"
#include "object_stream.h"
#include "sketch_relation_stream.h"
#include "sketch_stream.h"

// Contents/Definition starts with some fields, followed by objects as in the
// streams of a part. The sketches have the same format, too. Most of them
// belong to a view and have no name. They follow each other behind a named
// feature.
//
// Points and curves that are attached to the model are copies, and the object
// of such an entry has the reference to the edge, vertex or face. It can name
// the model, which looks like a feature in the middle of the sketch.

namespace openswfeat {
namespace {

using openswx::internal::DimensionEnd;
using openswx::internal::PlacedDimension;

constexpr std::string_view kStreamName = "Contents/Definition";

// Whether the object could be a model that a view or a reference names.
bool CanBeModel(const internal::StreamClasses& classes,
                const internal::KnownObject& object) {
  return std::ranges::any_of(
      internal::PossibleClasses(classes, object),
      [](std::string_view name) { return name.starts_with("moReference"); });
}

// The features and the end of the stream, in ascending order.
std::vector<std::size_t> FindSections(const internal::NamedStream& stream,
                                      std::size_t size) {
  const std::vector<internal::ClassDeclaration> none;
  const internal::StreamClasses classes{stream.declarations, stream.classes,
                                        none};
  std::vector<std::size_t> result{0};
  for (const auto& feature : stream.features)
    if (!CanBeModel(classes, feature)) result.push_back(feature.begin);
  result.push_back(size);
  std::ranges::sort(result);
  return result;
}

class Reader {
 public:
  /// @param objects The stream from the first object on.
  /// @param offset Position of the first object in the stream.
  Reader(std::span<const uint8_t> objects, std::size_t offset,
         const internal::NamedStream& stream)
      : objects_(objects), offset_(offset), stream_(stream) {}

  [[nodiscard]] std::vector<PlacedDimension> Read() {
    const auto sections = FindSections(stream_, objects_.size());
    for (std::size_t i = 0; i + 1 < sections.size(); ++i)
      ReadSection(sections[i], sections[i + 1]);
    return std::move(dimensions_);
  }

 private:
  // Reads the sketches up to the first one that cannot be read, because it is
  // not certain where that one ends.
  void ReadSection(std::size_t begin, std::size_t end) {
    while (begin < end) {
      const auto sketch =
          internal::ReadSketch(objects_, begin, end, SketchKind::kPlane);
      if (!sketch.sketch) return;
      AddDimensions(begin, sketch.layout);
      if (sketch.layout.end <= begin) return;
      begin = sketch.layout.end;
    }
  }

  void AddDimensions(std::size_t sketch, const internal::SketchLayout& layout) {
    for (const auto& found : internal::ReadPlacedSketchDimensions(
             objects_, stream_.declarations, stream_.classes,
             stream_.parameters, layout)) {
      const auto& parameter = stream_.parameters[found.parameter];
      internal::Cursor value(objects_, parameter.value_at);
      PlacedDimension dimension;
      dimension.name = parameter.name;
      dimension.value = value.F64();
      dimension.source_offset = offset_ +
                                parameter.object.name_object.value_or(0) +
                                internal::kTagSize;
      dimension.sketch = offset_ + sketch;
      for (const auto& entry : found.entries)
        dimension.ends.push_back(EndOf(entry));
      if (value.ok()) dimensions_.push_back(std::move(dimension));
    }
  }

  [[nodiscard]] DimensionEnd EndOf(
      const std::optional<internal::SketchEntry>& entry) const {
    if (!entry) return {};
    DimensionEnd result{DimensionEnd::Kind::kDrawn,
                        offset_ + entry->place.begin,
                        offset_ + entry->place.end,
                        {}};
    if (!entry->is_external) return result;
    // The entry can also have the edge that the curve was made from.
    auto name = internal::ReadExternalName(objects_, entry->place);
    const bool is_in_sketch = name.find('@') != std::string::npos;
    result.kind = is_in_sketch ? DimensionEnd::Kind::kModelSketch
                               : DimensionEnd::Kind::kModel;
    if (is_in_sketch) result.name = std::move(name);
    return result;
  }

  std::span<const uint8_t> objects_;
  std::size_t offset_;
  const internal::NamedStream& stream_;
  std::vector<PlacedDimension> dimensions_;
};

// Nothing if there are no objects.
std::vector<PlacedDimension> ReadDimensions(
    std::span<const uint8_t> definition) {
  // There were always 36 bytes in front of the first object.
  constexpr std::size_t kMaxFirst = 256;
  const auto start = internal::FindDeclarations(
      definition.first(std::min(definition.size(), kMaxFirst)));
  if (start.empty()) return {};
  const std::size_t offset = start.front().begin;
  const auto objects = definition.subspan(offset);
  const auto stream = internal::ReadNamedStream(objects);
  if (!stream) return {};
  return Reader(objects, offset, *stream).Read();
}

}  // namespace

openswx::Result<std::vector<openswx::DimensionReferences>>
ParseSketchDimensionReferences(std::span<const uint8_t> definition,
                               int version) {
  return openswx::internal::ReadPlacedReferences(definition, version,
                                                 ReadDimensions(definition));
}

openswx::Result<std::vector<openswx::DimensionReferences>>
ReadSketchDimensionReferences(const openswx::ContainerInspection& inspection,
                              const openswx::Document& document) {
  using Return = openswx::Result<std::vector<openswx::DimensionReferences>>;
  for (const auto& stream : inspection.streams) {
    if (stream.name != kStreamName || !stream.selected_as_primary) continue;
    if (stream.status != openswx::StreamDecodeStatus::kDecoded)
      return Return::Err("The definition of the drawing cannot be decoded");
    return ParseSketchDimensionReferences(stream.decoded_data,
                                          document.version);
  }
  return Return::Err("The file has no definition of a drawing");
}

}  // namespace openswfeat
