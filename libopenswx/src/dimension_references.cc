// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswx/dimension_references.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "internal/placed_references.h"
#include "internal/utf16.h"

namespace openswx {
namespace {
// Contents/Definition is an MFC archive whose objects have no length, so the
// dimensions and their references are found by fixed parts of their records.
// From there on, the references are read completely. A reference to an edge
// lists the faces beside the edge and those at its ends, one to a vertex the
// faces around it. One to a silhouette lists the curved face and the two at its
// ends, and then refers to each of these faces. This is not used. A reference
// to a face lists the face, and for each of its loops the faces beside it in
// their order and a null behind them. So its number of faces can be that of an
// edge, but an edge never has a null only at its end.
//
// The archive declares a class by its name once, and gives its number later.
// The numbers count classes and objects in the order of their appearance, so
// they are only known relative to the start of a reference. A later number of
// an object in the reference tells the absolute ones.
constexpr int kOldestVersion = 10000;
constexpr int kVersionInReferences = 14000;
constexpr int kLongDocuments = 17000;
constexpr uint32_t kFacesOfEdge = 4;
constexpr uint32_t kFacesOfSilhouette = 3;
constexpr uint32_t kMinFacesOfFace = 3, kMaxFacesOfFace = 256;
constexpr uint32_t kMinFacesOfVertex = 3, kMaxFacesOfVertex = 16;
constexpr std::string_view kSilhouetteEdge = "moSilhEdgeRef_c";
constexpr std::string_view kSilhouetteVertex = "moSilhVertexRef_c";
// Section views show the cut in a document of their own, such as
// "part-SectionPart-1". It is never saved and has this time instead.
constexpr uint32_t kTimeOfSection = 0x37480902;

// Behind the name of every object in the feature tree.
constexpr std::array<uint8_t, 16> kNameFlags = {
    0, 0, 0, 0, 0, 0, 0, 0x40, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0};
constexpr std::array<uint8_t, 16> kReferenceMark = {
    0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49, 0xb2, 0x54,
    0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49, 0xb2, 0x54};
constexpr std::array<uint8_t, 3> kTextMark = {0xff, 0xfe, 0xff};

// What follows the common part of a step.
struct Shape {
  bool wraps = false;  // another step
  uint32_t numbers = 0;
  friend auto operator<=>(const Shape&, const Shape&) = default;
};
constexpr std::array kShapes = {
    Shape{false, 0}, Shape{false, 1}, Shape{false, 2}, Shape{false, 3},
    Shape{true, 0},  Shape{true, 1},  Shape{true, 2}};
struct KnownClass {
  std::string_view name;
  Shape shape;
};
constexpr std::array kClasses = {
    KnownClass{"moSimpleSurfIdRep_c", {false, 1}},
    KnownClass{"moFromSktEntSurfIdRep_c", {false, 1}},
    KnownClass{"moFromSktTopSurfIdRep_c", {false, 1}},
    KnownClass{"moFilletSurfIdRep_c", {false, 1}},
    KnownClass{"moThinOffsetSurfIdRep_c", {false, 1}},
    KnownClass{"moEndFaceSurfIdRep_c", {false, 2}},
    KnownClass{"moThinClosingSurfIdRep_c", {false, 2}},
    KnownClass{"moUnBendSurfIdRep_c", {false, 2}},
    KnownClass{"moBendEndSurfIdRep_c", {false, 2}},
    KnownClass{"moRadiateSurfIdRep_c", {false, 2}},
    KnownClass{"moWzdHoleSurfIdRep_c", {false, 2}},
    KnownClass{"moSweepSideSurfIdRep_c", {false, 2}},
    KnownClass{"moFromSktEnt3IntSurfIdRep_c", {false, 3}},
    KnownClass{"moEndFace3IntSurfIdRep_c", {false, 3}},
    KnownClass{"moSideFace3IntSurfIdRep_c", {false, 3}},
    KnownClass{"moPenetratedFace3IntSurfIdRep_c", {false, 3}},
    KnownClass{"moCornerRelief3IntSurfIdRep_c", {false, 3}},
    KnownClass{"moSurfaceIdRep_c", {false, 0}},
    KnownClass{"moIndirectSurfIdRep_c", {false, 0}},
    KnownClass{"moMirPatternSurfIdRep_c", {true, 0}},
    KnownClass{"moShellSurfIdRep_c", {true, 0}},
    KnownClass{"moMirPatternSurfIdRep2_c", {true, 1}},
    KnownClass{"moDerivedSurfIdRep_c", {true, 1}},
    KnownClass{"moCopySurfIdRep_c", {true, 1}},
    KnownClass{"moIndirectSurfIdRep2_c", {true, 1}},
    KnownClass{"moLPatternSurfIdRep_c", {true, 2}},
    KnownClass{"moCirPatternSurfIdRep_c", {true, 2}},
    KnownClass{"moCirPatternSurfIdRep2_c", {true, 2}}};
std::optional<Shape> KnownShape(std::string_view name) {
  for (const auto& known : kClasses)
    if (known.name == name) return known.shape;
  return std::nullopt;
}

bool IsIdentifier(std::string_view text) {
  return std::all_of(text.begin(), text.end(), [](char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9') || ch == '_';
  });
}
bool IsNumber(std::string_view text) {
  return !text.empty() && std::all_of(text.begin(), text.end(), [](char ch) {
    return ch >= '0' && ch <= '9';
  });
}
bool IsDimensionName(std::string_view name) {
  if (name.starts_with('R')) name.remove_prefix(1);
  return name.starts_with('D') && IsNumber(name.substr(1));
}

// Reads in sequence. Behind the end, everything is zero and `ok` is false.
class Cursor {
 public:
  Cursor(std::span<const uint8_t> data, std::size_t at)
      : data_(data), at_(at) {}
  bool ok = true;
  [[nodiscard]] std::size_t at() const { return at_; }
  uint8_t U8() {
    if (at_ >= data_.size()) {
      ok = false;
      return 0;
    }
    return data_[at_++];
  }
  uint32_t U16() {
    const uint32_t low = U8();
    return low | static_cast<uint32_t>(U8()) << 8;
  }
  uint32_t U32() {
    const uint32_t low = U16();
    return low | U16() << 16;
  }
  double F64() {
    const uint64_t low = U32();
    return std::bit_cast<double>(low | static_cast<uint64_t>(U32()) << 32);
  }
  void Skip(std::size_t count) {
    if (count > data_.size() - at_) {
      ok = false;
      at_ = data_.size();
    } else {
      at_ += count;
    }
  }
  [[nodiscard]] bool HasText(std::size_t distance = 0) const {
    return distance <= data_.size() - at_ &&
           kTextMark.size() <= data_.size() - at_ - distance &&
           std::equal(
               kTextMark.begin(), kTextMark.end(),
               data_.begin() + static_cast<std::ptrdiff_t>(at_ + distance));
  }
  std::string Text() {
    if (!HasText()) {
      ok = false;
      return {};
    }
    Skip(kTextMark.size());
    std::size_t units = U8();
    if (units == 0xff) units = U16();
    if (units > (data_.size() - at_) / 2) {
      ok = false;
      return {};
    }
    std::u16string text(units, u'\0');
    for (auto& unit : text) unit = static_cast<char16_t>(U16());
    return internal::ToUtf8(text);
  }
  std::string_view Characters(std::size_t count) {
    if (count > data_.size() - at_) {
      ok = false;
      return {};
    }
    const std::string_view text{
        reinterpret_cast<const char*>(data_.data()) + at_, count};
    at_ += count;
    return text;
  }

 private:
  std::span<const uint8_t> data_;
  std::size_t at_ = 0;
};

struct Pointer {
  enum class Kind { kNull, kNewObject, kOldObject } kind = Kind::kNull;
  // Class of a new object, by its name or else by its number.
  std::string_view declared;
  uint32_t number = 0;  // of the class or of the old object
};
struct DocumentUse {
  bool in_place = false;
  // Counted from the start of the reference, if the document is in place.
  uint32_t number = 0;
};
struct Declared {
  uint32_t relative = 0;
  std::string_view name;
};
struct StoredDocument {
  uint32_t relative = 0;
  std::string name;
  std::string configuration;
  bool is_section = false;
};
struct Face {
  std::vector<FaceIdentityStep> steps;
  DocumentUse document;
};
struct OldNumber {
  uint32_t number = 0;
  uint32_t relative = 0;  // number of the next object
  bool is_document = false;
};
enum class ReferenceKind {
  kEdge,
  kFace,
  kVertex,
  // Of an edge or of its end.
  kSilhouette,
  // Something else with the same mark, such as a piece of an edge.
  kOther
};
struct Reference {
  ReferenceKind kind = ReferenceKind::kEdge;
  std::vector<std::optional<Face>> faces;
  uint32_t children = 0;
  std::size_t end = 0;
  bool readable = false;
  bool has_tail = false;
  // Number of the class that stopped the reading, if this was the reason.
  std::optional<uint32_t> unknown_class;
  std::vector<Declared> declared;
  std::vector<StoredDocument> documents;
  std::vector<OldNumber> numbers;
};
struct Classes {
  std::map<uint32_t, std::string_view> names;
  std::map<uint32_t, Shape> shapes;
};

// Whether this is a face with its loops, each of them with a null at its end.
bool IsFaceWithLoops(const std::vector<std::optional<Face>>& faces) {
  if (faces.size() < kMinFacesOfFace || !faces[0] || !faces[1] || faces.back())
    return false;
  return std::ranges::adjacent_find(faces, [](const auto& a, const auto& b) {
           return !a && !b;
         }) == faces.end();
}

class ReferenceReader {
 public:
  // The number of the faces stands before the mark.
  ReferenceReader(std::span<const uint8_t> data, int version, std::size_t mark,
                  ReferenceKind kind, uint32_t face_count,
                  const Classes& classes)
      : in_(data, mark + kReferenceMark.size()),
        version_(version),
        face_count_(face_count),
        classes_(classes) {
    out_.kind = kind;
  }

  Reference Read() {
    if (!ReadFaces(face_count_, out_.faces)) return std::move(out_);
    if (out_.kind != ReferenceKind::kVertex && IsFaceWithLoops(out_.faces)) {
      out_.kind = ReferenceKind::kFace;
      out_.readable = out_.has_tail = true;
      out_.end = in_.at();
      return std::move(out_);
    }
    if (out_.kind == ReferenceKind::kFace) return std::move(out_);
    if (out_.kind == ReferenceKind::kEdge) {
      out_.readable = true;
      if (in_.U16() == 0) ReadTail();
      return std::move(out_);
    }
    // Only a silhouette goes on with an object. The others have a small number
    // here.
    if (NextIsObject()) {
      out_.kind = ReferenceKind::kSilhouette;
      if (face_count_ != kFacesOfSilhouette || !ReadInnerEdges())
        return std::move(out_);
    }
    out_.readable = true;
    if (out_.kind == ReferenceKind::kVertex &&
        version_ < kVersionInReferences) {
      out_.end = in_.at();
      out_.has_tail = in_.ok;
      return std::move(out_);
    }
    ReadTail();
    return std::move(out_);
  }

 private:
  bool ReadFaces(uint32_t count, std::vector<std::optional<Face>>& faces) {
    if (in_.U16() != 0) return false;
    for (uint32_t i = 0; i < count; ++i) {
      Face face;
      bool is_null = false;
      if (!ReadStep(face, 0, is_null)) return false;
      faces.push_back(is_null ? std::nullopt : std::optional(std::move(face)));
    }
    if (in_.U32() != 0 || in_.U32() != 0) return false;
    if (version_ >= kVersionInReferences) in_.Skip(8);
    return in_.ok;
  }
  [[nodiscard]] bool NextIsObject() const {
    Cursor next = in_;
    return next.U16() >= 0x7fff;
  }
  bool ReadInnerEdges() {
    constexpr uint32_t kMaxFaces = 64;
    for (uint32_t i = 0; i < kFacesOfSilhouette; ++i) {
      if (ReadPointer().kind != Pointer::Kind::kNewObject || in_.U32() != 1 ||
          in_.U32() != 0)
        return false;
      const uint32_t count = in_.U32();
      in_.Skip(8);
      for (const uint8_t byte : kReferenceMark)
        if (in_.U8() != byte) return false;
      std::vector<std::optional<Face>> unused;
      if (!in_.ok || count > kMaxFaces || !ReadFaces(count, unused) ||
          in_.U32() != 0)
        return false;
    }
    return in_.ok;
  }
  Pointer ReadPointer() {
    using Kind = Pointer::Kind;
    uint32_t value = in_.U16();
    if (value == 0) return {};
    if (value == 0xffff) {
      in_.U16();  // version of the class
      const uint32_t size = in_.U16();
      const auto name = in_.Characters(size);
      if (size < 4 || size > 64 || !IsIdentifier(name)) in_.ok = false;
      out_.declared.push_back({count_, name});
      count_ += 2;  // the class and its object
      return {Kind::kNewObject, name, 0};
    }
    bool is_class = (value & 0x8000) != 0;
    value &= 0x7fff;
    if (!is_class && value == 0x7fff) {
      value = in_.U32();
      is_class = (value & 0x80000000) != 0;
      value &= 0x7fffffff;
    }
    out_.numbers.push_back({value, count_, false});
    if (is_class) ++count_;
    return {is_class ? Kind::kNewObject : Kind::kOldObject, {}, value};
  }
  bool ReadDocument(DocumentUse& use) {
    const auto pointer = ReadPointer();
    if (pointer.kind == Pointer::Kind::kOldObject) {
      out_.numbers.back().is_document = true;
      use = {false, pointer.number};
      return in_.ok;
    }
    if (pointer.kind != Pointer::Kind::kNewObject) return false;
    StoredDocument document;
    document.relative = count_ - 1;
    use = {true, document.relative};
    // The path and the name, each as an object of its own.
    for (int i = 0; i < 2; ++i)
      if (ReadPointer().kind == Pointer::Kind::kNewObject)
        document.name = in_.Text();
      else
        document.name.clear();
    in_.Skip(3);
    document.is_section = in_.U32() == kTimeOfSection;
    for (int i = 0; i < 3 && in_.HasText(); ++i) in_.Text();
    if (!in_.HasText(17) && !in_.HasText(18)) return false;
    in_.Skip(in_.HasText(17) ? 17 : 18);
    document.configuration = in_.Text();
    in_.Skip(version_ >= kLongDocuments ? 16 : 12);
    out_.documents.push_back(std::move(document));
    return in_.ok;
  }
  bool ReadStep(Face& face, int depth, bool& is_null) {
    constexpr int kMaxDepth = 8;
    if (depth > kMaxDepth) return false;
    const auto pointer = ReadPointer();
    if (pointer.kind == Pointer::Kind::kNull && depth == 0) {
      is_null = true;
      return in_.ok;
    }
    if (pointer.kind != Pointer::Kind::kNewObject) return false;
    FaceIdentityStep step;
    auto name = pointer.declared;
    if (name.empty())
      if (const auto known = classes_.names.find(pointer.number);
          known != classes_.names.end())
        name = known->second;
    step.class_name = name;
    if (in_.U16() != 0) return false;
    const auto feature = ReadPointer();
    if (feature.kind != Pointer::Kind::kNewObject ||
        (!feature.declared.empty() && feature.declared != "moFR_c"))
      return false;
    DocumentUse document;
    if (!ReadDocument(document)) return false;
    if (depth == 0) face.document = document;
    step.feature = in_.U32();
    step.time_stamp = in_.U32();
    if (!in_.ok || step.feature == 0 || step.feature >> 24 != 0) return false;
    auto shape = KnownShape(name);
    if (!shape && pointer.declared.empty())
      if (const auto known = classes_.shapes.find(pointer.number);
          known != classes_.shapes.end())
        shape = known->second;
    if (!shape) {
      if (pointer.declared.empty()) out_.unknown_class = pointer.number;
      return false;
    }
    const std::size_t position = face.steps.size();
    face.steps.push_back(std::move(step));
    if (shape->wraps && !ReadStep(face, depth + 1, is_null)) return false;
    for (uint32_t i = 0; i < shape->numbers; ++i)
      face.steps[position].numbers.push_back(in_.U32());
    return in_.ok;
  }
  // Two points, whose meaning is not certain, or that of a vertex, and the
  // number of the edges that belong to this one.
  void ReadTail() {
    constexpr uint32_t kMaxKind = 0x20, kMaxChildren = 256;
    const uint32_t kind = in_.U32();
    std::array<double, 6> values{};
    const std::size_t count = out_.kind == ReferenceKind::kVertex ? 3 : 6;
    for (std::size_t i = 0; i < count; ++i) values[i] = in_.F64();
    in_.U32();
    const uint32_t children = in_.U32();
    out_.end = in_.at();
    const bool finite =
        std::all_of(values.begin(), values.end(), [](double value) {
          return std::isfinite(value) && std::abs(value) < 1e6;
        });
    if (!in_.ok || kind > kMaxKind || children > kMaxChildren || !finite)
      return;
    out_.has_tail = true;
    out_.children = children;
  }

  Cursor in_;
  int version_;
  uint32_t face_count_;
  const Classes& classes_;
  uint32_t count_ = 0;
  Reference out_;
};

template <std::size_t N>
std::vector<std::size_t> FindAll(std::span<const uint8_t> data,
                                 const std::array<uint8_t, N>& pattern) {
  std::vector<std::size_t> result;
  for (auto at = data.begin();; ++at) {
    at = std::search(at, data.end(), pattern.begin(), pattern.end());
    if (at == data.end()) return result;
    result.push_back(static_cast<std::size_t>(at - data.begin()));
  }
}

struct NamedObject {
  std::string name;
  std::size_t start = 0;
  std::size_t end = 0;               // of the name
  std::vector<std::size_t> marks{};  // of the references that can belong to it
};

class Reader {
 public:
  Reader(std::span<const uint8_t> data, int version)
      : data_(data), version_(version) {}

  std::vector<DimensionReferences> Read() {
    Prepare({});
    std::vector<DimensionReferences> result;
    for (const auto& dimension : dimensions_)
      if (auto references = ReadDimension(dimension))
        result.push_back(std::move(*references));
    return result;
  }

  std::vector<DimensionReferences> Read(
      std::span<const internal::PlacedDimension> dimensions) {
    Prepare(dimensions);
    std::vector<DimensionReferences> result;
    for (const auto& dimension : dimensions)
      result.push_back(ReadPlaced(dimension));
    return result;
  }

 private:
  // Reads all references, because one can need what others declare.
  void Prepare(std::span<const internal::PlacedDimension> placed) {
    marks_ = FindReferences();
    FindDimensions(marks_);
    FindDeclarations();
    const auto add = [&](std::size_t mark) {
      if (KindOf(mark) != ReferenceKind::kOther) references_[mark];
    };
    for (const auto& dimension : dimensions_)
      for (const auto mark : dimension.marks) add(mark);
    for (const auto& dimension : placed)
      for (const auto& end : dimension.ends)
        if (const auto mark = MarkOf(end)) add(*mark);
    FindClasses();
    FindDocuments();
    FindSections(marks_);
    FindSilhouetteClass();
  }
  // The first reference in the entry of a sketch is its own. Further ones can
  // belong to it or to what follows.
  [[nodiscard]] std::optional<std::size_t> MarkOf(
      const internal::DimensionEnd& end) const {
    if (end.kind != internal::DimensionEnd::Kind::kModel) return {};
    const auto mark = std::ranges::lower_bound(marks_, end.begin);
    if (mark == marks_.end() || *mark >= end.end) return {};
    return *mark;
  }
  [[nodiscard]] DimensionReferences ReadPlaced(
      const internal::PlacedDimension& dimension) const {
    using Kind = internal::DimensionEnd::Kind;
    DimensionReferences result;
    result.name = dimension.name;
    result.value = dimension.value;
    result.source_offset = dimension.source_offset;
    result.sketch = dimension.sketch;
    if (dimension.ends.empty()) result.complete = false;
    for (const auto& end : dimension.ends) {
      if (end.kind == Kind::kDrawn) {
        ++result.drawn_ends;
        continue;
      }
      if (end.kind == Kind::kModelSketch) {
        result.sketch_geometry.push_back(end.name);
        continue;
      }
      const auto mark = MarkOf(end);
      const auto found = mark ? references_.find(*mark) : references_.end();
      if (found == references_.end() || !found->second.readable ||
          !AddReference(found->second, *mark, result))
        result.complete = false;
    }
    return result;
  }
  Reference ReadReference(std::size_t mark, const Classes& classes) const {
    return ReferenceReader(data_, version_, mark, KindOf(mark), U32(mark - 12),
                           classes)
        .Read();
  }
  // A silhouette still counts as a vertex here, and a face with the number of
  // faces of an edge as an edge.
  [[nodiscard]] ReferenceKind KindOf(std::size_t mark) const {
    constexpr uint32_t kNone = 0xffffffff;
    const uint32_t pieces = U32(mark - 20), piece = U32(mark - 16);
    const uint32_t faces = U32(mark - 12);
    if (pieces == 1 && piece == 0 && faces == kFacesOfEdge)
      return ReferenceKind::kEdge;
    if (pieces == 1 && piece == 0 && faces >= kMinFacesOfFace &&
        faces <= kMaxFacesOfFace)
      return ReferenceKind::kFace;
    if (pieces == kNone && piece == kNone && faces >= kMinFacesOfVertex &&
        faces <= kMaxFacesOfVertex)
      return ReferenceKind::kVertex;
    return ReferenceKind::kOther;
  }
  [[nodiscard]] uint32_t U32(std::size_t at) const {
    return Cursor(data_, at).U32();
  }
  std::vector<std::size_t> FindReferences() const {
    auto marks = FindAll(data_, kReferenceMark);
    std::erase_if(marks, [](std::size_t mark) { return mark < 20; });
    return marks;
  }
  void FindDimensions(const std::vector<std::size_t>& marks) {
    // Dimensions between more edges than these do not exist, but an edge can
    // consist of many pieces.
    constexpr std::size_t kMaxDistance = 20000;
    const auto names = FindAll(data_, kNameFlags);
    for (std::size_t i = 0; i < names.size(); ++i) {
      constexpr std::size_t kMaxUnits = 12;
      const std::size_t end = names[i];
      NamedObject object;
      for (std::size_t units = 2; units <= kMaxUnits; ++units) {
        const std::size_t size = kTextMark.size() + 1 + 2 * units;
        if (size > end) break;
        Cursor in(data_, end - size);
        auto name = in.Text();
        if (!in.ok || in.at() != end) continue;
        if (IsDimensionName(name)) object = {std::move(name), end - size, end};
        break;
      }
      if (object.name.empty()) continue;
      const std::size_t limit =
          std::min(i + 1 < names.size() ? names[i + 1] : data_.size(),
                   end + kMaxDistance);
      for (auto mark = std::lower_bound(marks.begin(), marks.end(), end);
           mark != marks.end() && *mark < limit; ++mark)
        object.marks.push_back(*mark);
      if (!object.marks.empty()) dimensions_.push_back(std::move(object));
    }
  }
  void FindDeclarations() {
    constexpr std::array<uint8_t, 4> kDeclaration = {0xff, 0xff, 1, 0};
    for (const auto at : FindAll(data_, kDeclaration)) {
      Cursor in(data_, at + kDeclaration.size());
      const uint32_t size = in.U16();
      if (size < 4 || size > 64) continue;
      const auto name = in.Characters(size);
      if (in.ok && IsIdentifier(name) &&
          name.find("SurfIdRep") != std::string_view::npos)
        declared_.emplace(name, KnownShape(name));
      if (in.ok && name == kSilhouetteVertex) silhouette_vertex_at_ = at;
      if (in.ok && name == kSilhouetteEdge) silhouette_edge_at_ = at;
    }
  }
  // The first new number of a reference, if its objects show it.
  static std::optional<uint32_t> FirstNumber(const Reference& reference,
                                             uint32_t highest) {
    if (reference.documents.size() != 1) return std::nullopt;
    const uint32_t relative = reference.documents.front().relative;
    for (const auto& old : reference.numbers) {
      if (old.relative <= relative) highest = std::max(highest, old.number);
      if (!old.is_document || old.relative <= relative ||
          old.number < relative || old.number - relative <= highest)
        continue;
      return old.number - relative;
    }
    return std::nullopt;
  }
  // References to faces can have parts that are unknown, so they only help with
  // what the others leave open.
  void FindClasses() {
    FindClasses(false);
    FindClasses(true);
    NameClassesByShape();
    for (auto& [mark, reference] : references_)
      reference = ReadReference(mark, classes_);
  }
  void FindClasses(bool with_faces) {
    for (;;) {
      const std::size_t before = classes_.names.size() + classes_.shapes.size();
      uint32_t highest = 0;
      for (auto& [mark, reference] : references_) {
        if (!with_faces && KindOf(mark) == ReferenceKind::kFace) continue;
        reference = ReadReference(mark, classes_);
        if (const auto first = FirstNumber(reference, highest))
          for (const auto& declared : reference.declared)
            classes_.names.emplace(*first + declared.relative, declared.name);
        for (const auto& old : reference.numbers)
          highest = std::max(highest, old.number);
      }
      if (classes_.names.size() + classes_.shapes.size() > before) continue;
      if (!FindShape()) break;
    }
  }
  // Names a class that is the only one of its shape.
  void NameClassesByShape() {
    if (std::any_of(declared_.begin(), declared_.end(),
                    [](const auto& entry) { return !entry.second; }))
      return;
    for (const auto& [number, shape] : classes_.shapes) {
      std::string_view found;
      std::size_t count = 0;
      for (const auto& [name, other] : declared_)
        if (other == shape) {
          found = name;
          ++count;
        }
      if (count == 1) classes_.names.emplace(number, found);
    }
  }
  // Tries all shapes for one unknown class. A wrong one hardly fits any of the
  // references, because every step has fixed parts.
  bool FindShape() {
    constexpr std::size_t kMaxTests = 200;
    std::map<uint32_t, std::vector<std::size_t>> unknown;
    for (const auto& [mark, reference] : references_)
      if (reference.unknown_class)
        if (auto& marks = unknown[*reference.unknown_class];
            marks.size() < kMaxTests)
          marks.push_back(mark);
    const bool any_shape =
        std::any_of(declared_.begin(), declared_.end(),
                    [](const auto& entry) { return !entry.second; });
    for (const auto& [number, marks] : unknown) {
      std::vector<Shape> found, with_tail, frequent;
      bool rivals = false;
      for (const auto& shape : kShapes) {
        if (!any_shape && std::none_of(declared_.begin(), declared_.end(),
                                       [&](const auto& entry) {
                                         return entry.second == shape;
                                       }))
          continue;
        Classes classes = classes_;
        classes.shapes[number] = shape;
        bool fits = true;
        std::size_t good = 0;
        for (const auto mark : marks) {
          const auto reference = ReadReference(mark, classes);
          fits = fits && (reference.readable || reference.unknown_class);
          if (reference.has_tail || reference.unknown_class) ++good;
        }
        if (fits) found.push_back(shape);
        if (fits && good == marks.size()) with_tail.push_back(shape);
        if (marks.size() >= 10 && good * 10 >= marks.size() * 9)
          frequent.push_back(shape);
        else if (good * 2 > marks.size())
          rivals = true;
      }
      // What follows the faces tells the remaining shapes apart.
      if (found.size() > 1) found = with_tail;
      // A few references can contain something else that is unknown.
      if (found.empty() && !rivals) found = frequent;
      if (found.size() != 1) continue;
      classes_.shapes[number] = found.front();
      return true;
    }
    return false;
  }
  void FindDocuments() {
    uint32_t highest = 0;
    for (const auto& [mark, reference] : references_) {
      if (const auto first = FirstNumber(reference, highest)) {
        first_numbers_.emplace(mark, *first);
        for (const auto& document : reference.documents)
          documents_.emplace(*first + document.relative, document);
      }
      for (const auto& old : reference.numbers)
        highest = std::max(highest, old.number);
    }
  }
  using Feature = std::pair<uint32_t, uint32_t>;  // with its time
  static Feature FeatureOf(const Face& face) {
    return {face.steps.front().feature, face.steps.front().time_stamp};
  }
  // Later references only have the number of the document. A cut is a feature
  // of the section's document, so it also shows which number that document has.
  void FindSections(const std::vector<std::size_t>& marks) {
    std::vector<Reference> all;
    for (const auto mark : marks) {
      if (KindOf(mark) != ReferenceKind::kEdge) continue;
      all.push_back(ReadReference(mark, classes_));
      for (const auto& face : all.back().faces) {
        if (!face || !face->document.in_place) continue;
        for (const auto& document : all.back().documents)
          if (document.relative == face->document.number && document.is_section)
            section_features_.insert(FeatureOf(*face));
      }
    }
    for (const auto& reference : all)
      for (const auto& face : reference.faces)
        if (face && !face->document.in_place &&
            section_features_.contains(FeatureOf(*face)))
          section_numbers_.insert(face->document.number);
  }
  FaceIdentity Identity(const Face& face, std::size_t mark) const {
    FaceIdentity result;
    result.steps = face.steps;
    const StoredDocument* document = nullptr;
    if (!face.document.in_place) {
      result.document_number = face.document.number;
    } else {
      for (const auto& stored : references_.at(mark).documents)
        if (stored.relative == face.document.number) document = &stored;
      if (const auto first = first_numbers_.find(mark);
          first != first_numbers_.end())
        result.document_number = first->second + face.document.number;
    }
    if (!document && result.document_number)
      if (const auto stored = documents_.find(*result.document_number);
          stored != documents_.end())
        document = &stored->second;
    if (document) {
      result.document = document->name;
      result.configuration = document->configuration;
      result.is_section_cut = document->is_section;
    }
    if (section_features_.contains(FeatureOf(face)) ||
        (result.document_number &&
         section_numbers_.contains(*result.document_number)))
      result.is_section_cut = true;
    return result;
  }
  // The number of the class of a reference, unless its name stands there.
  [[nodiscard]] std::optional<uint32_t> ClassNumber(std::size_t mark) const {
    constexpr std::size_t kFromClass = 22, kFromLongClass = 26;  // to the mark
    if (mark < kFromLongClass) return std::nullopt;
    const uint32_t number = Cursor(data_, mark - kFromClass).U16();
    if (Cursor(data_, mark - kFromLongClass).U16() == 0x7fff &&
        (number & 0x8000) != 0)
      return U32(mark - kFromLongClass + 2) & 0x7fffffff;
    if ((number & 0x8000) == 0 || IsDeclaredAt(mark)) return std::nullopt;
    return number & 0x7fff;
  }
  [[nodiscard]] bool IsDeclaredAt(std::size_t mark) const {
    return HasClassName(mark, kSilhouetteEdge) ||
           HasClassName(mark, kSilhouetteVertex);
  }
  [[nodiscard]] bool HasClassName(std::size_t mark,
                                  std::string_view name) const {
    constexpr std::size_t kFromName = 20;  // to the mark
    return mark >= kFromName + name.size() &&
           Cursor(data_, mark - kFromName - name.size())
                   .Characters(name.size()) == name;
  }
  // The outlines of a face and their ends look the same except for the class,
  // whose name only stands before the first one of the drawing. If both occur,
  // the class that is declared first has the lower number, and all numbers in
  // front of the second declaration are lower than that of the second class.
  void FindSilhouetteClass() {
    if (!silhouette_edge_at_ || !silhouette_vertex_at_) return;
    const bool edge_is_first = *silhouette_edge_at_ < *silhouette_vertex_at_;
    const std::size_t second =
        std::max(*silhouette_edge_at_, *silhouette_vertex_at_);
    std::set<uint32_t> classes;
    uint32_t highest_before = 0;
    for (const auto& [mark, reference] : references_) {
      const auto number = ClassNumber(mark);
      if (reference.kind == ReferenceKind::kSilhouette && number)
        classes.insert(*number);
      if (mark >= second) continue;
      if (number) highest_before = std::max(highest_before, *number);
      for (const auto& old : reference.numbers)
        highest_before = std::max(highest_before, old.number);
    }
    if (classes.size() == 2)
      silhouette_edge_class_ =
          edge_is_first ? *classes.begin() : *classes.rbegin();
    else if (classes.size() == 1 && edge_is_first &&
             *classes.begin() <= highest_before)
      silhouette_edge_class_ = *classes.begin();
  }
  [[nodiscard]] bool IsSilhouetteEdge(std::size_t mark) const {
    if (!silhouette_vertex_at_ || HasClassName(mark, kSilhouetteEdge))
      return true;
    const auto number = ClassNumber(mark);
    return number && number == silhouette_edge_class_;
  }
  [[nodiscard]] FaceReference ToFace(const Reference& reference,
                                     std::size_t mark) const {
    FaceReference result{Identity(*reference.faces.front(), mark), {}};
    bool is_new_loop = true;
    for (std::size_t i = 1; i < reference.faces.size(); ++i) {
      const auto& face = reference.faces[i];
      if (face && is_new_loop) result.loops.emplace_back();
      if (face) result.loops.back().push_back(Identity(*face, mark));
      is_new_loop = !face;
    }
    return result;
  }
  // Returns false if it is not certain what the reference means.
  [[nodiscard]] bool AddReference(const Reference& reference, std::size_t mark,
                                  DimensionReferences& result) const {
    if (reference.kind == ReferenceKind::kFace) {
      result.faces.push_back(ToFace(reference, mark));
      return true;
    }
    const auto& faces = reference.faces;
    const bool is_vertex = reference.kind == ReferenceKind::kVertex;
    const std::size_t needed =
        is_vertex ? faces.size()
                  : (reference.kind == ReferenceKind::kSilhouette ? 1 : 2);
    if (faces.size() < needed ||
        !std::all_of(faces.begin(),
                     faces.begin() + static_cast<std::ptrdiff_t>(needed),
                     [](const auto& face) { return face.has_value(); }))
      return false;
    std::vector<FaceIdentity> others;
    for (std::size_t i = is_vertex ? 0 : needed; i < faces.size(); ++i)
      if (faces[i]) others.push_back(Identity(*faces[i], mark));
    switch (reference.kind) {
      case ReferenceKind::kEdge:
        result.edges.push_back(
            {{Identity(*faces[0], mark), Identity(*faces[1], mark)},
             std::move(others)});
        return true;
      case ReferenceKind::kVertex:
        result.vertices.push_back({std::move(others)});
        return true;
      case ReferenceKind::kSilhouette:
        if (!IsSilhouetteEdge(mark)) return false;
        result.silhouettes.push_back(
            {Identity(*faces[0], mark), std::move(others)});
        return true;
      case ReferenceKind::kFace:
      case ReferenceKind::kOther:
        break;
    }
    return false;
  }
  [[nodiscard]] std::optional<DimensionReferences> ReadDimension(
      const NamedObject& dimension) const {
    // The first reference follows the text and the tolerance of the dimension,
    // the others follow each other.
    constexpr std::size_t kMaxFirst = 1500, kMaxNext = 200;
    // Those without the R belong to features, such as the cut of a section
    // view, which refers to the faces that it cuts.
    if (!dimension.name.starts_with('R')) return std::nullopt;
    if (dimension.marks.front() > dimension.end + kMaxFirst)
      return std::nullopt;
    DimensionReferences result;
    result.name = dimension.name;
    result.source_offset = dimension.start;
    Cursor in(data_, dimension.end + kNameFlags.size());
    in.Text();
    in.Skip(2);
    result.value = in.F64();
    if (!in.ok || !std::isfinite(result.value)) return std::nullopt;
    std::size_t end = 0;
    uint32_t children = 0;
    for (const auto mark : dimension.marks) {
      if (mark < end) continue;  // an edge inside a silhouette
      if (end != 0 && mark > end + kMaxNext) break;
      const auto found = references_.find(mark);
      if (found == references_.end() || !found->second.readable) {
        result.complete = false;
        break;
      }
      const auto& reference = found->second;
      if (children > 0) {
        --children;
      } else {
        children = reference.children;
        if (!AddReference(reference, mark, result)) {
          result.complete = false;
          break;
        }
      }
      if (!reference.has_tail) {
        result.complete = false;
        break;
      }
      end = reference.end;
    }
    if (children > 0) result.complete = false;
    return result;
  }

  std::span<const uint8_t> data_;
  int version_;
  std::vector<std::size_t> marks_;
  std::vector<NamedObject> dimensions_;
  // The classes of faces in the file, with their shapes if they are known.
  std::map<std::string_view, std::optional<Shape>> declared_;
  Classes classes_;
  std::map<std::size_t, Reference> references_;  // by their mark
  std::map<std::size_t, uint32_t> first_numbers_;
  std::map<uint32_t, StoredDocument> documents_;
  std::set<Feature> section_features_;
  std::set<uint32_t> section_numbers_;
  // Where these classes are declared.
  std::optional<std::size_t> silhouette_edge_at_, silhouette_vertex_at_;
  std::optional<uint32_t> silhouette_edge_class_;
};

std::optional<std::string> CheckVersion(int version) {
  if (version >= kOldestVersion) return {};
  return "The references of dimensions are only known since model version " +
         std::to_string(kOldestVersion);
}
}  // namespace

Result<std::vector<DimensionReferences>> internal::ReadPlacedReferences(
    std::span<const uint8_t> definition, int version,
    std::span<const PlacedDimension> dimensions) {
  using Return = Result<std::vector<DimensionReferences>>;
  if (auto error = CheckVersion(version)) return Return::Err(std::move(*error));
  if (dimensions.empty()) return Return::Ok({});
  return Return::Ok(Reader(definition, version).Read(dimensions));
}

Result<std::vector<DimensionReferences>> ParseDimensionReferences(
    std::span<const uint8_t> definition, int version,
    std::span<const std::string> view_names) {
  using Return = Result<std::vector<DimensionReferences>>;
  if (auto error = CheckVersion(version)) return Return::Err(std::move(*error));
  auto dimensions = Reader(definition, version).Read();
  if (dimensions.empty() || view_names.empty())
    return Return::Ok(std::move(dimensions));
  auto views =
      DrawingGeometryReader::ReadViewPlacements(definition, view_names);
  if (!views.ok()) return Return::Ok(std::move(dimensions));
  auto sorted = std::move(views).value();
  std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
    return a.name_offset < b.name_offset;
  });
  for (auto& dimension : dimensions) {
    const auto next = std::upper_bound(
        sorted.begin(), sorted.end(), dimension.source_offset,
        [](uint64_t at, const auto& view) { return at < view.name_offset; });
    if (next != sorted.begin()) dimension.view = std::prev(next)->name;
  }
  return Return::Ok(std::move(dimensions));
}

Result<std::vector<DimensionReferences>> ReadDimensionReferences(
    const ContainerInspection& inspection, const Document& document) {
  using Return = Result<std::vector<DimensionReferences>>;
  std::vector<std::string> views;
  for (const auto& sheet : document.sheets)
    for (const auto& view : sheet.views) views.push_back(view.name);
  for (const auto& stream : inspection.streams) {
    if (stream.name != "Contents/Definition" || !stream.selected_as_primary)
      continue;
    if (stream.status != StreamDecodeStatus::kDecoded)
      return Return::Err("The definition of the drawing cannot be decoded");
    return ParseDimensionReferences(stream.decoded_data, document.version,
                                    views);
  }
  return Return::Err("The file has no definition of a drawing");
}

bool IsSameFace(const FaceIdentity& identity,
                std::span<const uint32_t> face_id) noexcept {
  // Every step is its class, the feature, the time, zero and the numbers.
  constexpr std::size_t kHead = 4;
  if (identity.steps.empty()) return false;
  for (const auto& step : identity.steps) {
    if (face_id.size() < kHead + step.numbers.size() ||
        face_id[1] != step.feature || face_id[2] != step.time_stamp ||
        face_id[3] != 0 ||
        !std::equal(step.numbers.begin(), step.numbers.end(),
                    face_id.begin() + kHead))
      return false;
    face_id = face_id.subspan(kHead + step.numbers.size());
  }
  return face_id.empty();
}
}  // namespace openswx
