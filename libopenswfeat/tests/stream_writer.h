// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_TESTS_STREAM_WRITER_H_
#define OPENSWFEAT_TESTS_STREAM_WRITER_H_

// Writers for artificial object streams.
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "modern_file_builder.h"

namespace openswfeat::test {

using openswx::test::AppendU16;
using openswx::test::AppendU32;
using openswx::test::Bytes;

inline constexpr uint32_t kStart =
    100;  // number of the first class of a stream
inline constexpr uint32_t kNameTag =
    4;  // class of the names, known from elsewhere
inline constexpr uint32_t kFeatureTag = 6;  // moFR_c, known from elsewhere
inline constexpr uint32_t kOtherTag = 7;  // any other class from elsewhere

inline void AppendText(Bytes& out, std::string_view text) {
  out.insert(out.end(), {0xff, 0xfe, 0xff, static_cast<uint8_t>(text.size())});
  for (const char c : text) AppendU16(out, static_cast<uint8_t>(c));
}
inline void AppendZeros(Bytes& out, std::size_t size) {
  out.insert(out.end(), size, 0);
}

// Writes objects and counts them as SolidWorks does.
class ObjectWriter {
 public:
  explicit ObjectWriter(uint32_t next) : next_(next) {}

  void Object(const std::string& name) {
    if (const auto known = classes_.find(name); known != classes_.end()) {
      Tag(known->second);
      return;
    }
    AppendU16(out, 0xffff);
    AppendU16(out, 1);
    AppendU16(out, name.size());
    out.insert(out.end(), name.begin(), name.end());
    classes_[name] = next_;
    next_ += 2;
  }
  void Tag(uint32_t number) {
    if (number < 0x7fff) {
      AppendU16(out, 0x8000 | number);
    } else {
      AppendU16(out, 0x7fff);
      AppendU32(out, 0x80000000 | number);
    }
    ++next_;
  }
  [[nodiscard]] uint32_t next() const { return next_; }

  Bytes out;

 private:
  std::map<std::string, uint32_t> classes_;
  uint32_t next_;
};

class FeatureWriter : public ObjectWriter {
 public:
  explicit FeatureWriter(uint32_t start = kStart) : ObjectWriter(start) {
    AppendU32(out, start);
    AppendU16(out, 25);
  }
  void Feature(const std::string& class_name, uint32_t id,
               std::string_view name, bool suppressed = false,
               uint32_t state = 0, const Bytes& inputs = {0, 0},
               const Bytes& reference = {0, 0}) {
    Object(class_name);
    Tag(kNameTag);
    AppendText(out, name);
    AppendU32(out, state);
    AppendU32(out, 0xc0000000);
    AppendU32(out, id);
    AppendU32(out, 0);
    AppendText(out, "");
    AppendU32(out, 0);
    openswx::test::AppendAll(out, reference);
    openswx::test::AppendAll(out, inputs);
    AppendU32(out, 0);
    AppendU16(out, suppressed ? 1 : 0);
    AppendZeros(out, 20);
  }
  /// Marks the last feature as a copy that is not the current one. Nothing may
  /// be behind its own fields yet.
  void MarkAsOtherCopy() {
    constexpr std::size_t kFlagsToEnd = 47;
    constexpr uint8_t kFlags = 0x40;
    out.at(out.size() - kFlagsToEnd) = kFlags;
  }
  /// A sketch that several features use.
  ///
  /// @param use One for the first further use.
  /// @param original The object number of the sketch with the geometry.
  void FurtherUse(const std::string& class_name, uint32_t id,
                  std::string_view name, uint32_t use, uint32_t original) {
    Feature(class_name, id, name);
    AppendZeros(out, 21);
    AppendText(out, name);
    AppendZeros(out, 60);
    out.push_back(1);
    AppendZeros(out, 13);
    AppendU32(out, use);
    AppendU16(out, original);
  }
  /// The features that it contains have to follow.
  void FeatureWithParts(const std::string& class_name, uint32_t id,
                        std::string_view name, uint32_t count) {
    Object(class_name);
    Tag(kNameTag);
    AppendText(out, name);
    AppendU32(out, 0);
    AppendU32(out, 0xc0000000);
    AppendU32(out, id);
    AppendU32(out, 0);
    AppendText(out, "");
    AppendU32(out, 0);
    AppendU16(out, 0);
    AppendU16(out, count);
  }
  /// Bytes that look like objects, but only some of them are. The numbers
  /// behind them are not certain.
  void BytesLikeObjects(uint32_t count, uint32_t objects = 0) {
    for (uint32_t i = 0; i < count; ++i)
      if (i < objects)
        Tag(kOtherTag);
      else
        AppendU16(out, 0x8000 | kOtherTag);
  }
  void OtherObjects(uint32_t count) {
    for (; count > 0; --count) {
      Tag(kOtherTag);
      AppendZeros(out, 4);
    }
  }
};

/// How a step stores the document of its feature.
enum class StoredDocument {
  kNumber,
  kNew,
  kNewWithKnownPath,
  /// Has the further fields without the value 8 in front.
  kNewWithoutMark,
  kOlder,
  kOldest
};

/// A step of a face in a reference.
struct StoredStep {
  /// Its number, if the class is declared in another stream.
  std::variant<std::string, uint32_t> class_name;
  uint32_t feature = 0;
  std::vector<uint32_t> numbers;
  StoredDocument document = StoredDocument::kNumber;
  uint16_t object = 0;
  uint32_t time = 0x6b33861f;
};

struct StoredReferenceFields {
  uint32_t feature = 0;
  /// A face or a vertex, and not a plane or a sketch.
  bool is_on_body = true;
  /// The first field of all references.
  uint32_t flags = 2;
  std::optional<std::array<double, 3>> point;
  /// Zero leaves it out, as in older files.
  uint16_t version = 18000;
  /// Replaces the face with `feature`. Each step has the next one inside.
  std::vector<StoredStep> face = {};
  /// Replaces the neighbour behind the face.
  std::vector<StoredStep> other_face = {};
  /// Class and number in front of the list of faces.
  std::string list_class = {};
  uint32_t list_number = 0;
  /// The number of a component is in front of the fields.
  bool is_in_component = false;
};

/// The fields of the drafts in front of the start of an extrusion.
struct StoredDrafts {
  /// Whether each direction has a draft, and then whether it is outward.
  std::array<uint32_t, 4> flags{};
  /// Whether there is a dimension for each direction.
  std::array<bool, 2> has_dimension{};
  /// Behind the flags, and behind the dimensions.
  uint32_t translates_surface = 0;
  uint32_t offset_reversed = 0;
};

struct StoredWall {
  uint32_t type = 0;
  bool has_caps = false;
  double cap_thickness = 0.0007;
  /// Only extrusions show a radius behind the fields.
  bool has_radius = true;
};

struct StoredExtrusion {
  uint32_t end = 0;
  uint32_t second_end = 0;
  bool is_single = true;
  bool cuts_outside = false;
  bool is_reversed = false;
  std::optional<uint32_t> start;
  std::vector<uint32_t> start_flags{1, 0, 0};
  /// Written between the ends and the start.
  std::vector<StoredReferenceFields> end_references;
  std::optional<StoredReferenceFields> start_reference;
  std::optional<StoredDrafts> drafts = {};
  std::optional<StoredWall> wall = {};
  /// Written behind the dimension of the offset.
  std::optional<uint32_t> offset_direction;
  /// The number of characters in the last text of this dimension.
  uint8_t offset_text_size = 0;
  std::optional<StoredReferenceFields> direction = {};
  /// How often the last field of the direction is there. Only one is certain.
  uint32_t direction_ends = 1;
};

class ExtrusionWriter : public FeatureWriter {
 public:
  using FeatureWriter::FeatureWriter;

  void Face(const std::vector<StoredStep>& steps) {
    for (const auto& step : steps) {
      if (const auto* name = std::get_if<std::string>(&step.class_name))
        Object(*name);
      else
        Tag(std::get<uint32_t>(step.class_name));
      AppendU16(out, step.object);
      Tag(kFeatureTag);
      Document(step.document);
      AppendU32(out, step.feature);
      AppendU32(out, step.time);
    }
    for (auto step = steps.rbegin(); step != steps.rend(); ++step)
      for (const uint32_t number : step->numbers) AppendU32(out, number);
  }

  void Document(StoredDocument document) {
    if (document == StoredDocument::kNumber) {
      AppendU16(out, 7);
      return;
    }
    Tag(kOtherTag);
    if (document == StoredDocument::kNewWithKnownPath) {
      AppendU16(out, 8);
    } else {
      Tag(kOtherTag);
      AppendText(out, "C:\\parts\\part.sldprt");
    }
    Tag(kOtherTag);
    AppendText(out, "part");
    AppendU16(out, 2);
    AppendZeros(out, 1);
    AppendU32(out, 0x5f000000);
    const bool is_oldest = document == StoredDocument::kOldest;
    if (!is_oldest)
      for (int i = 0; i < 3; ++i) AppendText(out, "");
    const bool is_new = document == StoredDocument::kNew ||
                        document == StoredDocument::kNewWithKnownPath;
    AppendZeros(out, 1);
    if (!is_oldest) out.push_back(is_new ? 8 : 0);
    AppendZeros(out, 16);
    AppendText(out, "Default");
    const bool has_more = is_new || document == StoredDocument::kNewWithoutMark;
    AppendZeros(out, has_more ? 16 : 12);
  }

  void Reference(const StoredReferenceFields& reference) {
    AppendU16(out, 0x8103);
    AppendU16(out, 0x8104);
    AppendU16(out, 0x8105);
    ReferenceFields(reference);
  }

  /// What follows the tags of a reference.
  void ReferenceFields(const StoredReferenceFields& reference) {
    const auto face = [this](uint32_t feature) {
      AppendU16(out, 0x8101);
      AppendU16(out, 0);
      AppendU16(out, 0x8102);
      AppendU16(out, 7);
      AppendU32(out, feature);
      AppendU32(out, 0x6b33861f);
      AppendU32(out, 1);
    };
    if (reference.is_in_component) {
      AppendZeros(out, 40);
    } else {
      AppendU32(out, reference.flags);
      AppendZeros(out, 39);
    }
    out.insert(out.end(), 16, 0xff);
    AppendZeros(out, 20);
    if (reference.version != 0) {
      AppendU16(out, reference.version);
      AppendU16(out, 0);
    }
    if (reference.is_on_body) {
      if (!reference.list_class.empty()) Object(reference.list_class);
      AppendU32(out, reference.list_number);
      AppendZeros(out, 16);
      for (int i = 0; i < 2; ++i)
        out.insert(out.end(), {0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49, 0xb2, 0x54});
      AppendU16(out, 0);
      if (reference.face.empty())
        face(reference.feature);
      else
        Face(reference.face);
      // A neighbour, which must not be taken.
      if (reference.other_face.empty())
        face(reference.feature + 1);
      else
        Face(reference.other_face);
    } else {
      AppendU32(out, reference.feature);
      AppendU32(out, 0x6b33861f);
    }
    AppendZeros(out, 12);
    if (!reference.point) return;
    for (int i = 0; i < 3; ++i) AppendU32(out, 0xffffcfc7);
    AppendU32(out, 0);
    AppendU16(out, reference.version);
    AppendZeros(out, 14);
    AppendU32(out, 0xffffffff);
    for (const double value : *reference.point) {
      const auto bits = std::bit_cast<uint64_t>(value);
      AppendU32(out, static_cast<uint32_t>(bits));
      AppendU32(out, static_cast<uint32_t>(bits >> 32));
    }
  }

  void Number(double value) {
    const auto bits = std::bit_cast<uint64_t>(value);
    AppendU32(out, static_cast<uint32_t>(bits));
    AppendU32(out, static_cast<uint32_t>(bits >> 32));
  }

  /// The start of an object that shows a dimension.
  void ShownDimension() {
    Object("moDisplayDistanceDim_c");
    AppendZeros(out, 16);
    AppendU16(out, 0xffff);
    AppendU16(out, 0);
    out.push_back(3);
    AppendU32(out, 0xffffffff);
    AppendZeros(out, 40);
  }

  void Drafts(const StoredDrafts& drafts) {
    out.insert(out.end(), {0, 1, 0, 0});
    Number(0.25);
    for (const uint32_t flag : drafts.flags) AppendU32(out, flag);
    AppendU32(out, drafts.translates_surface);
    AppendZeros(out, 4);
    for (const bool has_dimension : drafts.has_dimension) {
      if (has_dimension)
        ShownDimension();
      else
        AppendU16(out, 0);
    }
    AppendU32(out, drafts.offset_reversed);
    AppendZeros(out, 16);
  }

  void Wall(const StoredWall& wall) {
    AppendU32(out, 0xffffffff);
    Object("moThinSpec_c");
    ShownDimension();
    ShownDimension();
    AppendU32(out, wall.has_caps ? 1 : 0);
    Number(wall.cap_thickness);
    Number(-2.0);
    AppendU32(out, wall.type);
    AppendU32(out, wall.has_radius ? 0 : 1);
    if (wall.has_radius)
      ShownDimension();
    else
      AppendZeros(out, 10);
  }

  void Extrusion(const StoredExtrusion& extrusion) {
    Object("moEndSpec_c");
    if (extrusion.direction) {
      Object("moDirectionSpec_c");
      AppendU32(out, 1);
      AppendU16(out, 1);
      Reference(*extrusion.direction);
      for (uint32_t i = 1; i < extrusion.direction_ends; ++i) {
        AppendU32(out, 3);
        AppendU32(out, 1);
        AppendZeros(out, 18);
      }
      AppendU32(out, 3);
    } else {
      AppendU16(out, 0);
    }
    AppendU32(out, extrusion.is_single ? 1 : 0);
    AppendU32(out, extrusion.cuts_outside ? 1 : 0);
    AppendU32(out, extrusion.is_reversed ? 1 : 0);
    AppendU16(out, 0);
    AppendU32(out, extrusion.end);
    AppendU32(out, extrusion.second_end);
    AppendZeros(out, 8);
    for (const auto& reference : extrusion.end_references) Reference(reference);
    AppendZeros(out, 8);
    if (!extrusion.start) return;
    if (extrusion.drafts) Drafts(*extrusion.drafts);
    for (const uint32_t flag : extrusion.start_flags) AppendU32(out, flag);
    Object("moFromEndSpec_c");
    AppendU32(out, *extrusion.start);
    if (extrusion.start_reference) Reference(*extrusion.start_reference);
    AppendZeros(out, 28);
    if (extrusion.wall) Wall(*extrusion.wall);
    if (!extrusion.offset_direction) return;
    const auto text = [&](uint8_t size) {
      out.insert(out.end(), {0xff, 0xfe, 0xff, size});
      for (; size > 0; --size) AppendU16(out, 'x');
    };
    for (const uint32_t value : {8, 16, 1, 1}) AppendU32(out, value);
    AppendZeros(out, 328);
    text(0);
    text(0);
    AppendU32(out, 0xffffffff);
    AppendZeros(out, 8);
    text(0);
    AppendZeros(out, 40);
    text(extrusion.offset_text_size);
    AppendZeros(out, 54);
    AppendU32(out, *extrusion.offset_direction);
  }
};

struct StoredEdge {
  /// Those next to the edge, and then those at its ends.
  std::vector<std::vector<StoredStep>> faces;
  /// Numbers of objects that take the place of the first faces. Zero stands for
  /// an empty entry.
  std::vector<uint16_t> known_faces = {};
  /// It is behind the fields of a reference.
  bool is_selected = false;
  /// Of the edge itself. Empty if it is declared in another stream.
  std::string class_name = {};
};

class EdgeWriter : public ExtrusionWriter {
 public:
  using ExtrusionWriter::ExtrusionWriter;

  void EdgeCount(std::size_t count) { AppendU16(out, count); }

  void Edge(const StoredEdge& edge) {
    if (edge.is_selected) {
      AppendU16(out, 0x8105);
      AppendU32(out, 2);
      AppendZeros(out, 39);
      out.insert(out.end(), 16, 0xff);
      AppendZeros(out, 20);
      AppendU16(out, 18000);
      AppendU16(out, 0);
    }
    if (edge.class_name.empty())
      Tag(kOtherTag);
    else
      Object(edge.class_name);
    AppendU32(out, 1);
    AppendU32(out, 0);
    AppendU32(out, static_cast<uint32_t>(edge.known_faces.size() +
                                         edge.faces.size()));
    AppendU32(out, 0x200);
    AppendU32(out, 0x001e3934);
    for (int i = 0; i < 2; ++i)
      out.insert(out.end(), {0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49, 0xb2, 0x54});
    AppendU16(out, 0);
    for (const uint16_t number : edge.known_faces) AppendU16(out, number);
    for (const auto& face : edge.faces) Face(face);
    AppendZeros(out, 8);
  }
};

/// The line of an axis.
struct StoredAxis {
  uint32_t feature = 0;
  std::array<double, 3> origin{};
  std::array<double, 3> direction{0.0, 0.0, 1.0};
  /// Newer files have more fields.
  bool is_newer = true;
};

struct StoredRevolution {
  uint32_t end = 0;
  uint32_t second_end = 0;
  bool is_single = true;
  bool is_reversed = false;
  bool has_axis = true;
  uint32_t merges_result = 1;
  /// In older files, an empty text can take the place of the zeros in front.
  bool has_text = false;
  std::optional<StoredAxis> axis = {};
  std::optional<StoredWall> wall = {};
  bool reaches_object = false;
  /// What it reaches, if the fields are needed.
  std::optional<StoredReferenceFields> reference = {};
  /// In front of the reference.
  std::size_t gap = 0;
};

class RevolutionWriter : public ExtrusionWriter {
 public:
  using ExtrusionWriter::ExtrusionWriter;

  void Revolution(const StoredRevolution& revolution) {
    AppendU16(out, 1);
    AppendZeros(out, 30);
    if (revolution.has_text) {
      AppendText(out, "");
      AppendZeros(out, 1);
    }
    AppendU32(out, revolution.is_reversed ? 1 : 0);
    AppendZeros(out, 3);
    Tag(kOtherTag);
    AppendU16(out, 0);
    AppendU32(out, 3);
    AppendU32(out, revolution.merges_result);
    Object(revolution.has_axis ? "moLineRef_w" : "moEdgeRef_w");
    if (revolution.axis)
      Axis(*revolution.axis);
    else
      out.insert(out.end(), 20, 0xff);
    Object("moRevEndSpec_c");
    AppendU32(out, revolution.is_single ? 1 : 0);
    AppendZeros(out, 8);
    AppendU32(out, revolution.end);
    AppendU32(out, revolution.second_end);
    if (revolution.reference) {
      AppendZeros(out, revolution.gap);
      Reference(*revolution.reference);
      return;
    }
    if (revolution.reaches_object) {
      Tag(kOtherTag);
      out.insert(out.end(), 20, 0xff);
      return;
    }
    AppendZeros(out, 8);
    for (int i = 0; i < 2; ++i) {
      AppendU32(out, 0x47ae147b);
      AppendU32(out, 0x3f847ae1);
    }
    AppendZeros(out, 12);
    if (revolution.wall) Wall(*revolution.wall);
  }

 private:
  void Axis(const StoredAxis& axis) {
    const uint16_t version = axis.is_newer ? 18000 : 0;
    AppendU16(out, 0x8104);
    AppendU16(out, 0x8105);
    AppendU32(out, 2);
    AppendZeros(out, 39);
    out.insert(out.end(), 16, 0xff);
    AppendZeros(out, 20);
    if (axis.is_newer) AppendU32(out, version);
    AppendU32(out, axis.feature);
    AppendU32(out, 0x6b33861f);
    AppendU16(out, 0x8106);
    AppendU16(out, 5);
    AppendU32(out, 0xffffffff);
    for (int i = 0; i < 3; ++i) AppendU32(out, 0xffffcfc7);
    AppendU32(out, 0);
    AppendU16(out, version);
    AppendZeros(out, 14);
    if (axis.is_newer) AppendU32(out, 0xffffffff);
    Number(0.0);
    Number(0.017);
    for (const double value : axis.origin) Number(value);
    for (const double value : axis.direction) Number(value);
    AppendZeros(out, 1);
  }
};

enum class StoredReference { kNone, kFace, kVertex };

struct StoredHole {
  uint32_t end = 0;
  StoredReference reference = StoredReference::kNone;
  std::size_t zeros = 30;  // in front of the end
  uint32_t type = 230;
  std::vector<std::string> names{"Hole Dia.", "Hole Depth"};
  /// The fields of the reference, if they are needed.
  std::optional<StoredReferenceFields> fields = {};
  /// What follows behind the type.
  Bytes specification = Bytes(8);
  /// In an assembly, the number of the component with the reference.
  std::optional<uint16_t> component = {};
  /// In an assembly, the options of the components in front of the end.
  std::optional<std::pair<uint32_t, uint32_t>> options = {};
  /// Size of the packed shape in the reference.
  std::size_t packed_size = 0;
  /// Of an entry that some holes have in front of the zeros.
  std::string text_in_front = {};
};

class HoleWriter : public ExtrusionWriter {
 public:
  using ExtrusionWriter::ExtrusionWriter;

  void Hole(const StoredHole& hole) {
    AppendU16(out, 1);
    if (hole.options) {
      AppendU32(out, hole.options->first);
      AppendU32(out, hole.options->second);
      AppendZeros(out, 10);
    } else {
      if (!hole.text_in_front.empty()) AppendText(out, hole.text_in_front);
      AppendZeros(out, hole.zeros);
    }
    AppendU32(out, hole.end);
    switch (hole.reference) {
      case StoredReference::kNone:
        AppendU16(out, 0);
        break;
      case StoredReference::kFace:
        Object("moSingleFaceRef_w");
        Tag(kOtherTag);
        HoleReference(hole);
        break;
      case StoredReference::kVertex:
        Object("moPointRef_w");
        Object("moCompVertex_c");
        HoleReference(hole);
        break;
    }
    AppendZeros(out, 8);
    AppendU32(out, 1);
    for (const auto& name : hole.names) AppendText(out, name);
    AppendU32(out, hole.type);
    out.insert(out.end(), hole.specification.begin(), hole.specification.end());
  }

 private:
  // Ends with zeros, so that it looks like a blind end without a reference.
  void HoleReference(const StoredHole& hole) {
    Tag(kOtherTag);
    if (hole.fields) {
      ReferenceFields(*hole.fields);
      return;
    }
    AppendU16(out, 2);
    AppendU16(out, hole.component.value_or(0));
    if (hole.component) AppendU32(out, 205);
    out.insert(out.end(), 40, 0xff);
    out.insert(out.end(), hole.packed_size, 0xab);
    AppendZeros(out, 8);
  }
};

/// Writes the stream "Contents/CMgrHdr2".
inline Bytes ConfigurationList(
    const std::vector<std::pair<std::string, uint32_t>>& configurations) {
  ObjectWriter in(1);
  in.Object("dmConfigMgrHeader_c");
  AppendU16(in.out, configurations.size());
  for (const auto& [name, index] : configurations) {
    in.Object("dmConfigHeader_c");
    AppendU32(in.out, 0);
    AppendText(in.out, name);
    AppendU32(in.out, index);
    AppendU32(in.out, 0);
    AppendText(in.out, name);
    AppendU32(in.out, 0xffffffff);
    AppendU32(in.out, 0);
    AppendText(in.out, "");
    AppendText(in.out, "");
    AppendZeros(in.out, 16);
  }
  return in.out;
}

struct StoredTransform {
  std::optional<std::array<double, 9>> rotation;
  std::array<double, 3> translation{};
  double scale = 1;
};

/// The fields between the last two texts of a thread.
enum class StoredThreadText { kNone, kPoint, kPointAndNumber, kOldVersion };

struct StoredThread {
  uint8_t end = 0;
  double depth = 0.0005;
  double length = 0.01;
  uint32_t internal = 1;
  std::array<double, 3> start{};
  std::array<double, 3> direction{0, 0, 1};
  double radius = 0.0025;
  std::vector<StoredTransform> copies = {};
  /// Standard, type and size.
  std::array<std::string, 3> selected = {};
  std::array<uint32_t, 3> choices{0xfffffffe, 0xfffffffe, 0xfffffffe};
  std::string callout = {};
  StoredThreadText text = StoredThreadText::kPointAndNumber;
  double pitch = 0;
  std::array<uint32_t, 3> flags{1, 0, 0};
};

struct StoredTolerance {
  uint32_t type = 0;
  double upper = 0;
  double lower = 0;
  uint32_t flag = 0;
};

struct SharedDimension {
  std::string parameter_class;
  std::string name;
  double value = 0;
};

class DimensionWriter : public EdgeWriter {
 public:
  using EdgeWriter::EdgeWriter;

  // Of the parameters that follow. Its meaning is not known.
  uint32_t state = 0;

  void Dimension(const std::string& dimension_class,
                 const std::string& parameter_class, std::string_view name,
                 double value, uint32_t number) {
    Begin(dimension_class, parameter_class, name);
    AppendF64(value);
    End({}, number);
  }
  void Count(std::string_view name, uint32_t value, uint32_t number) {
    Begin("moNumberDim_c", "moIntegerParameter_c", name);
    AppendU32(out, value);
    End({}, number);
  }
  void WithTolerance(std::string_view name, double value,
                     const StoredTolerance& tolerance, uint32_t number) {
    Begin("ParallelPlaneDistanceDim_c", "moLengthParameter_c", name);
    AppendF64(value);
    End(tolerance, number);
  }
  void OfSketch(const std::string& parameter_class, std::string_view name,
                double value, uint32_t number) {
    AppendU32(out, 0);
    Parameter([&] { Object(parameter_class); }, name);
    AppendF64(value);
    End({}, number);
  }
  void Shared(const SharedDimension& dimension) {
    Parameter([&] { Object(dimension.parameter_class); }, dimension.name);
    AppendF64(dimension.value);
    AppendZeros(out, 1);
  }
  // A count or a length. Another stream declares both of its classes.
  void WithTags(uint32_t dimension_tag, uint32_t parameter_tag,
                std::string_view name,
                const std::variant<uint32_t, double>& value, uint32_t number) {
    Tag(dimension_tag);
    AppendU32(out, 1);
    Parameter([&] { Tag(parameter_tag); }, name);
    if (const auto* count = std::get_if<uint32_t>(&value))
      AppendU32(out, *count);
    else
      AppendF64(std::get<double>(value));
    End({}, number);
  }
  // The object that shows the dimension that follows.
  void Shown() {
    Object("moDisplayDistanceDim_c");
    AppendZeros(out, 16);
    AppendU16(out, 0xffff);
    AppendU16(out, 0);
    out.push_back(3);
    AppendU32(out, 0xffffffff);
    AppendZeros(out, 6);
    AppendU16(out, 0xbf80);
    AppendZeros(out, 40);
  }
  // With a class that another stream declares.
  void WithTag(uint32_t tag, std::string_view name, double value,
               uint32_t number) {
    Object("ParallelPlaneDistanceDim_c");
    AppendU32(out, 1);
    Parameter([&] { Tag(tag); }, name);
    AppendF64(value);
    End({}, number);
  }

 protected:
  void AppendF64(double value) {
    const auto bits = std::bit_cast<uint64_t>(value);
    AppendU32(out, static_cast<uint32_t>(bits));
    AppendU32(out, static_cast<uint32_t>(bits >> 32));
  }

 private:
  void Begin(const std::string& dimension_class,
             const std::string& parameter_class, std::string_view name) {
    Object(dimension_class);
    AppendU32(out, 1);
    Parameter([&] { Object(parameter_class); }, name);
  }
  template <typename AppendObject>
  void Parameter(AppendObject append_object, std::string_view name) {
    append_object();
    Tag(kNameTag);
    AppendText(out, name);
    AppendU32(out, 0);
    AppendU32(out, 0x40000000);
    AppendU32(out, 0xffffffff);
    AppendU32(out, state);
    AppendText(out, "");
    AppendU16(out, 0);
  }
  void End(const std::optional<StoredTolerance>& tolerance, uint32_t number) {
    AppendZeros(out, 1);
    if (tolerance) {
      Object("moDimTolerance_c");
      AppendU32(out, tolerance->type);
      AppendU32(out, tolerance->flag);
      AppendF64(tolerance->upper);
      AppendF64(tolerance->lower);
      AppendZeros(out, 25);
      AppendText(out, "H7");
      AppendText(out, "g6");
      AppendZeros(out, 36);
      for (int i = 0; i < 3; ++i) AppendText(out, "");
      AppendU32(out, 0);
    } else {
      AppendU16(out, 0);
    }
    AppendU32(out, number);
    AppendZeros(out, 8);
  }
};

// A list with entries that the stream already has. They are in front of the
// others and only have a number.
inline Bytes SharedDimensionsWithEarlier(
    const SharedDimension& earlier, const std::vector<uint16_t>& numbers,
    const std::vector<SharedDimension>& dimensions) {
  DimensionWriter in;
  in.Object("moConfiguration_c");
  AppendZeros(in.out, 8);
  in.Shared(earlier);
  AppendZeros(in.out, 8);
  AppendU16(in.out, numbers.size() + dimensions.size());
  for (const uint16_t number : numbers) AppendU16(in.out, number);
  for (const auto& dimension : dimensions) in.Shared(dimension);
  in.Object("moEnvFolder_c");
  AppendZeros(in.out, 8);
  return in.out;
}

// The part of the stream Contents/Config-N that lists the shared dimensions.
inline Bytes SharedDimensions(const std::vector<SharedDimension>& dimensions,
                              std::size_t count) {
  DimensionWriter in;
  in.Object("moConfiguration_c");
  AppendZeros(in.out, 8);
  AppendU16(in.out, count);
  for (const auto& dimension : dimensions) in.Shared(dimension);
  in.Object("moEnvFolder_c");
  AppendZeros(in.out, 8);
  return in.out;
}

class ThreadWriter : public DimensionWriter {
 public:
  using DimensionWriter::DimensionWriter;

  void Thread(const StoredThread& thread) {
    for (const uint32_t flag : thread.flags) AppendU32(out, flag);
    out.push_back(thread.end);
    for (const double value : {thread.depth, thread.length, 0.006})
      AppendF64(value);
    AppendU32(out, thread.internal);
    AppendF64(0.02);
    for (int i = 0; i < 4; ++i) Point(thread.start);
    Point(thread.direction);
    AppendF64(thread.radius);
    AppendZeros(out, 52);
    AppendU32(out, static_cast<uint32_t>(thread.copies.size()));
    for (const auto& copy : thread.copies) {
      out.push_back(copy.rotation ? 1 : 0);
      if (copy.rotation)
        for (const double value : *copy.rotation) AppendF64(value);
      Point(copy.translation);
      AppendF64(copy.scale);
      out.push_back(0);
    }
    AppendZeros(out, 12);
    for (std::size_t i = 0; i < thread.selected.size(); ++i) {
      AppendText(out, thread.selected[i]);
      AppendU32(out, thread.choices[i]);
    }
    if (thread.text != StoredThreadText::kOldVersion) AppendText(out, "");
    if (thread.text == StoredThreadText::kPoint ||
        thread.text == StoredThreadText::kPointAndNumber) {
      AppendF64(thread.pitch);
      Point({0.1, 0.2, 0.3});
    }
    if (thread.text == StoredThreadText::kPointAndNumber) AppendU32(out, 0);
    AppendText(out, thread.callout);
  }

 private:
  void Point(const std::array<double, 3>& point) {
    for (const double value : point) AppendF64(value);
  }
};

struct StoredHead {
  bool is_construction = false;
  bool is_deleted = false;
  /// A copy of geometry outside of the sketch.
  bool is_external = false;
  bool is_hidden = false;
  /// By which a selection of contours refers to a curve.
  uint32_t curve_number = 0;
  uint32_t colour = 0xffffffff;
  /// What an external entry shows as its name. Empty for an entry that ends
  /// with something unknown.
  std::string external_name = {};
  /// Writes the object of an external entry up to this name.
  std::function<void()> append_object = {};
  /// That the user has given to the entry.
  std::string name = {};
};

struct StoredArc {
  uint16_t start = 0;
  uint16_t end = 0;
  uint16_t center = 0;
  bool is_clockwise = false;
  /// Only for ellipses.
  std::optional<std::array<uint16_t, 2>> axis_ends;
  /// Only in 3D sketches.
  std::optional<uint16_t> axis;
};

struct StoredLink {
  uint32_t type = 0;
  /// The class of each reference and the position in the list of its kind.
  std::vector<std::pair<std::string, uint16_t>> references;
  uint16_t state = 2;
  bool is_outdated = false;
  /// In front of the references, only for dimensions.
  bool has_plane = false;
  /// Of each reference. It has another value in a block.
  uint32_t block = 0xffffffff;
  bool is_driven = false;  // only for dimensions
};

struct StoredSpline {
  uint16_t order = 0;
  std::vector<uint16_t> points;
  std::vector<double> knots;
  std::vector<std::array<double, 3>> poles;
  double begin = 0;
  double end = 1;
  std::vector<double> weights;
  uint32_t dimension = 2;
};

/// The entry of a block in the sketch.
struct StoredBlock {
  uint32_t instance = 0;
  std::array<double, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
  double scale = 1;
  uint32_t count = 1;
};

enum class HeadForm { kNew, kOld, kOldest, kOldestWithOtherNumbers };

class SketchWriter : public FeatureWriter {
 public:
  using FeatureWriter::FeatureWriter;

  HeadForm form = HeadForm::kNew;
  /// Of the dimensions that follow.
  uint32_t parameter_number = 77;

  // The number of entries of the list that follows.
  void Count(uint32_t count) {
    out.resize(out.size() - 4);
    AppendU32(out, count);
  }
  // The other form of it that points have.
  void ShortCount(uint16_t count) {
    out.resize(out.size() - 2);
    AppendU16(out, count);
  }
  void Point(double x, double y, uint16_t kind = 0, const StoredHead& head = {},
             std::optional<double> z = {}) {
    Head(head);
    AppendU16(out, z ? 0x0e : 0x1e);
    AppendF64(x);
    AppendF64(y);
    if (z) AppendF64(*z);
    AppendU16(out, kind);
    AppendZeros(out, 60);
  }
  void Line(uint16_t start, uint16_t end, const StoredHead& head = {}) {
    Curve(start, end, 0, head);
    AppendZeros(out, 40);
  }
  void Conic(uint16_t start, uint16_t end,
             const std::array<uint32_t, 4>& positions, double rho) {
    Curve(start, end, positions[0], {});
    for (std::size_t i = 1; i < positions.size(); ++i)
      AppendU32(out, positions[i]);
    AppendF64(1);
    AppendF64(rho);
    AppendZeros(out, 40);
  }
  void Spline(const StoredSpline& spline) {
    Curve(spline.points.front(), spline.points.back(), 2, {});
    AppendU16(out, spline.order);
    Object("modifSplineList_c");
    AppendU16(out, static_cast<uint32_t>(spline.points.size()));
    for (const uint16_t position : spline.points) {
      Object("sgPointHandle");
      AppendU16(out, position);
      AppendU32(out, 0xffffffff);
      AppendU32(out, 0);
    }
    AppendZeros(out, 86);
    AppendU32(out, static_cast<uint32_t>(spline.knots.size()));
    for (const double knot : spline.knots) AppendF64(knot);
    AppendU32(out, static_cast<uint32_t>(spline.poles.size()));
    for (const auto& pole : spline.poles)
      for (const double value : pole) AppendF64(value);
    AppendU32(out, 0);
    if (!spline.weights.empty())
      for (const uint32_t value : {0xffffffff, 1U, 1U}) AppendU32(out, value);
    AppendU32(out, static_cast<uint32_t>(spline.weights.size()));
    AppendU32(out, spline.dimension);
    AppendF64(spline.begin);
    AppendF64(spline.end);
    for (const double weight : spline.weights) AppendF64(weight);
    AppendZeros(out, 40);
  }
  // Without a font, the text has the format of the document.
  void Text(std::string_view text, double x, double y, std::string_view font,
            double height, uint32_t size_in_points) {
    Head({});
    AppendU32(out, 0);
    AppendU32(out, 1);
    AppendF64(-1);
    Object("moDimText_c");
    AppendText(out, text);
    AppendF64(x);
    AppendF64(y);
    AppendF64(0);
    AppendU32(out, font.empty() ? 3 : 1);
    if (font.empty()) {
      AppendU16(out, 0);
    } else {
      Object("utCharFormat_c");
      AppendText(out, font);
      AppendF64(height);
      AppendU32(out, size_in_points);
      AppendZeros(out, 12);
      AppendF64(0.001);
      AppendF64(0.8);
      AppendZeros(out, 16);
      AppendF64(1.2);
    }
    AppendZeros(out, 60);
  }
  // A curve with fields that depend on its kind.
  void Other(uint32_t kind, const Bytes& fields) {
    Curve(0, 1, kind, {});
    openswx::test::AppendAll(out, fields);
    AppendZeros(out, 40);
  }
  void Arc(const StoredArc& arc, const StoredHead& head = {}) {
    Curve(arc.start, arc.end, arc.is_clockwise ? 0xffffffff : 1, head);
    AppendU16(out, arc.center);
    if (arc.axis) AppendU32(out, *arc.axis);
    if (arc.axis_ends)
      for (int i = 0; i < 2; ++i)
        for (const uint16_t index : *arc.axis_ends) AppendU16(out, index);
    for (int i = 0; i < 4; ++i) AppendU32(out, kNoObject);
    AppendZeros(out, 40);
  }
  void Relation(uint32_t count, const StoredLink& link) {
    if (count != 0) Count32At10(count);
    AppendU32(out, 0xffffffff);
    AppendZeros(out, GapSize());
    Link(link);
    AppendU16(out, 0);
    References(link);
    AppendZeros(out, 40);
  }
  void Dimension(uint16_t count, std::string_view name, double value,
                 const StoredLink& link) {
    BeginDimension(count, "moLengthParameter_c", name);
    AppendF64(value);
    EndDimension(link);
  }
  // Another stream declares the class of the parameter.
  void DimensionWithTag(uint16_t count, uint32_t parameter_tag,
                        std::string_view name, double value,
                        const StoredLink& link) {
    BeginDimension(count, [&] { Tag(parameter_tag); }, name);
    AppendF64(value);
    EndDimension(link);
  }
  // Only has the number of a parameter in another stream.
  void SharedDimension(uint16_t count, uint16_t number,
                       const StoredLink& link) {
    AppendU16(out, count);
    Object("sgLLDist");
    AppendU32(out, 0);
    AppendU16(out, number);
    AppendU16(out, 0);
    AppendU32(out, parameter_number);
    DimensionGap(link);
    Link(link);
    References(link);
    AppendZeros(out, 40);
  }
  // The parameter has no object with a name.
  void UnnamedDimension(uint16_t count, double value, const StoredLink& link) {
    AppendU16(out, count);
    Object("sgLLDist");
    AppendU32(out, 0);
    Object("moLengthParameter_c");
    AppendU16(out, 0);
    ParameterHead();
    AppendU16(out, 0);
    AppendF64(value);
    EndDimension(link);
  }
  // An object with a text, which has the class of the names unless another tag
  // is given, precedes the value.
  void DimensionWithText(uint16_t count, std::string_view name,
                         std::string_view text, double value,
                         const StoredLink& link, uint32_t text_tag = kNameTag) {
    AppendU16(out, count);
    Object("sgLLDist");
    AppendU32(out, 0);
    Object("moLengthParameter_c");
    Tag(kNameTag);
    AppendText(out, name);
    ParameterHead();
    Tag(text_tag);
    AppendText(out, text);
    AppendF64(value);
    EndDimension(link);
  }
  void PatternCount(std::string_view name, uint32_t value,
                    const StoredLink& link) {
    BeginDimension(0, "moIntegerParameter_c", name);
    AppendU32(out, value);
    EndDimension(link);
  }
  // The origin of the block is at (10, 20) in the sketch.
  void Block(const StoredBlock& block) {
    AppendU32(out, block.count);
    AppendU32(out, block.instance);
    Object("sgBlock");
    AppendU32(out, 0);
    AppendU32(out, block.instance);
    AppendZeros(out, 48);
    AppendF64(1);
    AppendZeros(out, 8);
    for (const double value : block.rotation) AppendF64(value);
    out.push_back(1);
    AppendZeros(out, 7);
    for (const double value : {10.0, 20.0, 0.0, block.scale}) AppendF64(value);
  }
  // An entry that is neither a point nor a curve.
  void Slot() {
    Head({});
    AppendZeros(out, 80);
  }
  /// The plane or the feature with the face that the sketches are on.
  struct PlacedOn {
    uint32_t feature = 20;
    uint32_t time = 0x6b33861f;
  };
  PlacedOn placed_on;
  void Placement(uint32_t plane,
                 const std::optional<std::array<double, 9>>& rotation,
                 const std::array<double, 3>& translation,
                 bool is_marked = true, uint16_t unknown = 0) {
    AppendZeros(out, 30);
    AppendU32(out, placed_on.feature);
    AppendU32(out, placed_on.time);
    AppendU16(out, unknown);
    AppendU32(out, plane);
    out.push_back(rotation ? 1 : 0);
    if (rotation)
      for (const double value : *rotation) AppendF64(value);
    for (const double value : translation) AppendF64(value);
    AppendF64(1);
    if (is_marked) {
      AppendZeros(out, 3);
      AppendU32(out, 4);
      AppendU32(out, 0xfffffffd);
    } else {
      out.insert(out.end(), 11, 0xee);
    }
    AppendZeros(out, 60);
  }
  /// The plane of the sketch with the transform, which are in front of the
  /// placement.
  void Plane(const std::array<double, 3>& normal,
             const std::optional<std::array<double, 9>>& rotation,
             const std::array<double, 3>& translation) {
    AppendZeros(out, 30);
    Tag(kOtherTag);
    AppendZeros(out, 24);
    for (const double value : normal) AppendF64(value);
    out.push_back(rotation ? 1 : 0);
    if (rotation)
      for (const double value : *rotation) AppendF64(value);
    for (const double value : translation) AppendF64(value);
    AppendF64(1);
    AppendZeros(out, 1);
    for (int i = 0; i < 4; ++i) AppendF64(0.05);
    AppendZeros(out, 6);
    AppendU32(out, 1);
    AppendU32(out, 2);
    AppendZeros(out, 40);
  }
  // That of a sketch on a face in the front plane.
  void EmptyPlacement() {
    AppendZeros(out, 30 + 4 + 4 + 2 + 4 + 1 + 24);
    AppendF64(1);
    AppendZeros(out, 3);
    AppendU32(out, 4);
    AppendU32(out, 0xfffffffd);
    AppendZeros(out, 60);
  }

 private:
  static constexpr uint32_t kNoObject = 0xfffffffe;

  [[nodiscard]] std::size_t GapSize() const {
    return form == HeadForm::kNew ? 17 : 16;
  }
  void Count32At10(uint32_t count) {
    out.resize(out.size() - 10);
    AppendU32(out, count);
    AppendZeros(out, 6);
  }
  // Relations have two more bytes in front of the references.
  void Link(const StoredLink& link) {
    AppendU32(out, link.type);
    AppendU16(out, link.state);
    AppendU16(out, link.is_outdated ? 1 : 0);
    AppendU16(out, 0);
    AppendU16(out, link.has_plane ? 1 : 0);
    if (link.has_plane) out.insert(out.end(), 120, 0x11);
  }
  void References(const StoredLink& link) {
    for (const auto& [class_name, position] : link.references) {
      Object(class_name);
      AppendU16(out, position);
      AppendU32(out, link.block);
      AppendU32(out, 0);
    }
  }
  void BeginDimension(uint16_t count, const std::string& parameter_class,
                      std::string_view name) {
    BeginDimension(count, [&] { Object(parameter_class); }, name);
  }
  void BeginDimension(uint16_t count,
                      const std::function<void()>& append_parameter,
                      std::string_view name) {
    AppendU16(out, count);
    Object("sgLLDist");
    AppendU32(out, 0);
    append_parameter();
    Tag(kNameTag);
    AppendText(out, name);
    ParameterHead();
    AppendU16(out, 0);
  }
  void ParameterHead() {
    AppendU32(out, 0);
    AppendU32(out, 0x40000000);
    AppendU32(out, 0xffffffff);
    AppendU32(out, 0);
    AppendText(out, "");
  }
  void DimensionGap(const StoredLink& link) {
    constexpr std::size_t kDrivenOffset = 14, kDrivenSize = 2;
    AppendZeros(out, kDrivenOffset);
    AppendU16(out, link.is_driven ? 1 : 0);
    AppendZeros(out, GapSize() - kDrivenOffset - kDrivenSize);
  }
  void EndDimension(const StoredLink& link) {
    AppendZeros(out, 3);
    AppendU32(out, parameter_number);
    DimensionGap(link);
    Link(link);
    References(link);
    AppendZeros(out, 40);
  }

  void AppendF64(double value) {
    const auto bits = std::bit_cast<uint64_t>(value);
    AppendU32(out, static_cast<uint32_t>(bits));
    AppendU32(out, static_cast<uint32_t>(bits >> 32));
  }
  void Head(const StoredHead& head) {
    constexpr uint32_t kMinusOne = 0xbf800000;
    AppendU16(out, head.is_external ? 1 : 0);
    AppendU32(out, head.curve_number);
    AppendU32(out, 1);
    if (form == HeadForm::kOldest) {
      AppendU16(out, 1);
      AppendU16(out, 0);
    } else if (form == HeadForm::kOldestWithOtherNumbers) {
      AppendU16(out, 2);
      AppendU16(out, 3);
    } else {
      AppendU16(out, 0xffff);
      AppendU16(out, form == HeadForm::kOld ? 0x07 : 0x1f);
    }
    out.push_back(3);
    AppendU32(out, head.colour);
    AppendU32(out, 0xffffffff);
    AppendU32(out, kMinusOne);
    AppendZeros(out, 6);
    AppendU32(out, 0x00010005);
    AppendU16(out, 1);
    AppendU16(out, head.is_construction ? 0 : 1);
    AppendU32(out, kMinusOne);
    if (head.is_external) {
      Tag(kFeatureTag);
      if (head.append_object)
        head.append_object();
      else
        out.insert(out.end(), 50, 0xab);
      if (!head.external_name.empty()) AppendText(out, head.external_name);
    } else {
      AppendU16(out, 0);
    }
    AppendU16(out, (head.is_deleted ? 1 : 0) | (head.is_hidden ? 0 : 4));
    AppendZeros(out, 2);
    AppendU32(out, head.name.empty() ? 0 : 1);
    AppendZeros(out, 2);
    out.push_back(head.name.empty() ? 0 : 1);
    if (!head.name.empty()) AppendText(out, head.name);
    AppendF64(1);
    if (form == HeadForm::kNew) AppendZeros(out, 8);
  }
  void Curve(uint16_t start, uint16_t end, uint32_t kind,
             const StoredHead& head) {
    Head(head);
    AppendU16(out, start);
    AppendU16(out, end);
    AppendU32(out, 1);
    AppendF64(-1);
    AppendU32(out, kind);
  }
};

}  // namespace openswfeat::test
#endif  // OPENSWFEAT_TESTS_STREAM_WRITER_H_
