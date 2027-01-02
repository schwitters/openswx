// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "sketch_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "class_numbers.h"
#include "object_stream.h"
#include "sketch_curve_stream.h"

// A sketch stores a list of points and then one or more lists of curves, which
// refer to the points by their position. In front of each entry are:
//
//   u16 one if the entry belongs to another object, u32 number of the curve,
//   u32 number
//
// and in front of the first entry of a list also the u32 number of entries. The
// u16 is missing for texts. An entry starts with a head of 64 bytes, or 56 in
// older files:
//
//   ffff, u16, u8, u32 colour or -1, u16 line width, u16 line style, f32 -1,
//   u32, u16 zero, 4 bytes, u16,
//   u16 state, f32 -1, object or none, u16 flags, 9 bytes, f64 one,
//   8 zeros (not in older files)
//
// The oldest ones start with two small u16, mostly one and zero, instead of
// ffff and the u16.
//
// A point continues with
//
//   u16 mask, f64 x, f64 y, f64 z unless bit 4 of the mask is set, u16 kind
//
// and a curve with
//
//   u16 start, u16 end, u32, f64 -1, then depending on the curve
//   line:     u16 zero
//   arc:      i32 1 or -1, u16 centre, i32 -2
//   ellipse:  i32 1 or -1, u16 centre, 4 u16 ends of the axes
// and for the others see sketch_curve_stream.cc.
//
// An arc of a 3D sketch has a u32 point on its axis behind the centre.
//
// Entries of slots follow behind the curves. They repeat what the curves
// describe. A further list of points starts another sketch, such as the one of
// a note.
//
// The object of an entry that belongs to another one can bring its own feature
// with it. All lists of that sketch are then inside of the list, directly
// behind the entry.
//
// The placement is at the end of the sketch:
//
//   u32 feature, u32 time, u16 unknown, u32 principal plane or zero,
//   u8 one if a rotation of 9 f64 follows, 3 f64 translation, f64 one, u8 zero,
//   u16 that is one if u8, 4 f64 and u8 zero follow
//
// All of these fields are zero, except for the f64 one, if the sketch is on a
// face in the front plane. Such a placement only counts without another one.
//
// The plane of the sketch can be in front, with the same transform:
//
//   tag, 3 f64 point, 3 f64 normal, u8 one if a rotation follows, rotation,
//   3 f64 translation, f64 one, u8 zero, 4 f64, 6 zeros, u32 between 1 and 8,
//   i32
//
// If the sketch has been moved within its plane later, only the placement at
// the end is right.
//
// See contour_stream.cc for what is behind it.
//
// The object of an entry that belongs to another one stands between the state
// and the flags. It ends with the text that SolidWorks shows for the other one,
// such as "Edge" or "Line1@Sketch1".

namespace openswfeat::internal {
namespace {

constexpr std::size_t kCountOffset = 10;  // in front of the number
constexpr std::size_t kColourAt = 5;
constexpr std::size_t kHeadSize = 64, kOldHeadSize = 56;
constexpr std::size_t kObjectAt = 35, kFlagsAt = 37, kStateAt = 29, kOneAt = 48;
constexpr uint32_t kDeleted = 1;  // bits of the flags
constexpr uint32_t kIsVisible = 4;
constexpr uint32_t kIsPlane = 1 << 4;  // bit of the mask of a point
constexpr uint32_t kMaxMask = 0x7f;

// Zero if the value is not within the data.
uint32_t U32Or0(std::span<const uint8_t> data, std::size_t at) {
  return at + 4 <= data.size() ? U32At(data, at) : 0;
}

double F64Or0(std::span<const uint8_t> data, std::size_t at) {
  Cursor in(data, std::min(at, data.size()));
  return in.F64();
}

bool HasZeros(std::span<const uint8_t> data, std::size_t at, std::size_t size) {
  Cursor in(data, std::min(at, data.size()));
  in.Zeros(size);
  return in.ok();
}

struct Entry {
  std::size_t begin = 0;
  std::size_t body = 0;  // behind the head
  /// By which a selection of contours refers to a curve.
  uint32_t curve_number = 0;
  /// Number of entries, only valid for the first one of a list.
  uint32_t count = 0;
  uint32_t state = 0;
  bool is_deleted = false;
  /// Helper of a feature or of another curve that SolidWorks does not show.
  bool is_hidden = false;
  /// The entry is a copy of something outside of the sketch.
  bool is_external = false;

  [[nodiscard]] bool IsUsed() const { return !is_deleted && !is_external; }
};

// Sketches of drawings often set a colour, those of parts hardly ever.
bool IsColour(uint32_t value) {
  constexpr uint32_t kDefault = 0xffffffff, kMax = 0xffffff;
  return value == kDefault || value <= kMax;
}

// An entry that the user has renamed has its name in the head.
//
// @param begin Of the head.
// @return The size of the name, zero if there is none.
std::size_t NameSize(std::span<const uint8_t> data, std::size_t begin) {
  constexpr std::size_t kHasNameAt = 41, kReserved = 2;
  Cursor in(data, begin + kHasNameAt);
  const bool has_name = in.U32() == 1;
  in.Zeros(kReserved);
  const bool is_text = in.U8() == 1 && HasTextAt(data, in.at());
  if (!in.ok() || !has_name || !is_text) return 0;
  const std::size_t text = in.at();
  static_cast<void>(in.Text());
  return in.ok() ? in.at() - text : 0;
}

// Finds the head of which the colour is at `at`.
std::optional<Entry> ReadHead(std::span<const uint8_t> data, std::size_t at) {
  constexpr uint32_t kVersion = 0x1f, kOldVersion = 0x07;
  constexpr uint32_t kMinusOne = 0xbf800000;  // as f32
  constexpr uint32_t kMaxOldestNumber = 64;   // more than 3 has not been seen
  constexpr std::size_t kNumberOffset = 4, kCurveNumberOffset = 8;
  if (at < kColourAt + kNumberOffset + kCountOffset ||
      at - kColourAt + kOldHeadSize > data.size() || !IsColour(U32At(data, at)))
    return {};
  Entry result;
  result.begin = at - kColourAt;
  const std::size_t begin = result.begin;
  if (U32At(data, begin + 13) != kMinusOne || U16At(data, begin + 21) != 0 ||
      U32At(data, begin + 31) != kMinusOne)
    return {};
  const uint32_t version = U16At(data, begin + 2);
  const uint32_t first = U16At(data, begin);
  const bool is_new =
      first == kNewClass && (version == kVersion || version == kOldVersion);
  const bool is_oldest =
      first > 0 && first <= kMaxOldestNumber && version <= kMaxOldestNumber;
  if (!is_new && !is_oldest) return {};
  // Texts have no field between the count and the number.
  const std::size_t count_at = begin - kNumberOffset - kCountOffset;
  result.count = U16At(data, count_at) != 0 ? U32At(data, count_at)
                                            : U32At(data, count_at + 2);
  result.curve_number = U32At(data, begin - kCurveNumberOffset);
  result.state = U16At(data, begin + kStateAt);
  result.is_external = U16At(data, begin + kObjectAt) != 0;
  // In front of a point, the count is a u16 and the field with the one follows.
  constexpr uint32_t kExternal = 1;
  if (result.is_external && result.count >> 16 == kExternal)
    result.count &= 0xffff;
  // The flags of the others are behind an object of unknown size.
  if (result.is_external) return result;
  const std::size_t name_size = NameSize(data, begin);
  if (F64Or0(data, begin + kOneAt + name_size) != 1.0) return {};
  const uint32_t flags = U16At(data, begin + kFlagsAt);
  result.is_deleted = (flags & kDeleted) != 0;
  result.is_hidden = (flags & kIsVisible) == 0;
  const std::size_t old_end = begin + kOldHeadSize + name_size;
  const std::size_t added = kHeadSize - kOldHeadSize;
  result.body = old_end + (HasZeros(data, old_end, added) ? added : 0);
  return result;
}

std::vector<Entry> FindEntries(std::span<const uint8_t> data, std::size_t begin,
                               std::size_t end) {
  std::vector<Entry> result;
  for (std::size_t at = begin; at < end; ++at)
    if (const auto entry = ReadHead(data, at)) {
      result.push_back(*entry);
      at += kOldHeadSize - 1;
    }
  return result;
}

// Finds the end of the head of a point with an object of unknown size. Zero if
// it is not certain.
std::size_t FindExternalBody(std::span<const uint8_t> data, std::size_t begin,
                             std::size_t end, SketchKind sketch) {
  std::size_t result = 0;
  for (std::size_t at = begin + kOneAt; at + kHeadSize <= end; ++at) {
    if (F64Or0(data, at) != 1.0) continue;
    std::size_t body = at + sizeof(double);
    if (HasZeros(data, body, kHeadSize - kOldHeadSize))
      body += kHeadSize - kOldHeadSize;
    const uint32_t mask = U16At(data, body);
    const bool is_plane = (mask & kIsPlane) != 0;
    if (mask == 0 || mask > kMaxMask ||
        is_plane != (sketch == SketchKind::kPlane))
      continue;
    if (result != 0) return 0;
    result = body;
  }
  return result;
}

struct ExternalEnd {
  std::string name;
  std::size_t body = 0;  // behind the head of the entry
};

// Finds the end of the object of an external entry by its name. Nothing if it
// has none.
std::optional<ExternalEnd> FindExternalEnd(std::span<const uint8_t> data,
                                           StreamRange entry) {
  constexpr std::size_t kFlagsToOne = kOneAt - kFlagsAt;
  constexpr uint32_t kTextMark = 0xfffeff;
  const auto part = data.first(std::min(entry.end, data.size()));
  for (std::size_t at = entry.begin; at + sizeof(uint32_t) <= part.size();
       ++at) {
    if ((U32At(part, at) & 0xffffff) != kTextMark) continue;
    Cursor in(part, at);
    ExternalEnd result;
    result.name = in.Text();
    in.Skip(kFlagsToOne);
    if (in.F64() != 1.0 || !in.ok() || result.name.empty()) continue;
    result.body = in.at();
    if (HasZeros(part, result.body, kHeadSize - kOldHeadSize))
      result.body += kHeadSize - kOldHeadSize;
    return result;
  }
  return {};
}

// Nothing if it is neither a line nor an arc or a circle.
std::optional<EntryKind> ReadExternalKind(std::span<const uint8_t> data,
                                          StreamRange entry) {
  constexpr std::size_t kMinusOneAt = 8, kKindAt = 16, kArcEndAt = 22;
  constexpr uint32_t kArcEnd = 0xfffffffe;
  const auto found = FindExternalEnd(data, entry);
  if (!found || F64Or0(data, found->body + kMinusOneAt) != -1.0) return {};
  const std::size_t kind_at = found->body + kKindAt;
  if (kind_at + sizeof(uint32_t) > data.size()) return {};
  const uint32_t sense = U32At(data, kind_at);
  if ((sense == 1 || sense == 0xffffffff) &&
      U32Or0(data, found->body + kArcEndAt) == kArcEnd)
    return EntryKind::kArc;
  if (U16At(data, kind_at) == 0) return EntryKind::kLine;
  return {};
}

bool IsCurve(std::span<const uint8_t> data, const Entry& entry) {
  return F64Or0(data, entry.body + 8) == -1.0;
}

// Nothing if an entry in use is not a point of the sketch.
//
// @param end Where the next entry starts.
std::optional<StoredPoint> ReadPoint(std::span<const uint8_t> data, Entry entry,
                                     std::size_t end, SketchKind sketch) {
  // Metres. Heights that are not zero are only rounding errors.
  constexpr double kMaxSize = 10'000, kMaxHeight = 1e-9;
  StoredPoint result;
  if (entry.is_external) {
    entry.body = FindExternalBody(data, entry.begin, end, sketch);
    if (entry.body == 0) return result;
  }
  Cursor in(data, entry.body);
  const uint32_t mask = in.U16();
  result.position.x = in.F64();
  result.position.y = in.F64();
  const double z = (mask & kIsPlane) != 0 ? 0.0 : in.F64();
  const bool is_plane = sketch == SketchKind::kPlane;
  if (!is_plane) result.position.z = z;
  result.kind = in.U16();
  result.is_known = true;
  if (entry.is_deleted) return result;
  if (!in.ok() || mask > kMaxMask ||
      !(std::abs(z) < (is_plane ? kMaxHeight : kMaxSize)) ||
      !(std::abs(result.position.x) < kMaxSize) ||
      !(std::abs(result.position.y) < kMaxSize))
    return {};
  return result;
}

// Whether the entries start with the points of another sketch.
bool IsPointList(std::span<const uint8_t> data,
                 std::span<const Entry> entries) {
  const uint32_t count = entries.front().count;
  return count > 0 && count <= entries.size() &&
         std::ranges::none_of(entries.first(count), [&](const Entry& entry) {
           return entry.IsUsed() && IsCurve(data, entry);
         });
}

// Finds the ends of sketches that are stored inside of an entry.
class NestedSketches {
 public:
  NestedSketches(std::span<const uint8_t> data, std::span<const Entry> entries)
      : data_(data), entries_(entries) {}

  /// @param begin Behind an external entry that is not the last of its list.
  /// @return The next entry of the list.
  [[nodiscard]] std::size_t FindEnd(std::size_t begin, int depth = 0) const {
    constexpr int kMaxDepth = 16;
    if (depth > kMaxDepth || begin >= entries_.size() ||
        !IsPointList(data_, entries_.subspan(begin)))
      return begin;
    std::size_t next = begin;
    while (next < entries_.size() && entries_[next].count > 0 &&
           entries_[next].count <= entries_.size() - next)
      next = SkipList(next, depth);
    return next;
  }

 private:
  [[nodiscard]] std::size_t SkipList(std::size_t next, int depth) const {
    for (uint32_t left = entries_[next].count;
         left > 0 && next < entries_.size(); --left) {
      const bool is_external = entries_[next].is_external;
      ++next;
      if (is_external && left > 1) next = FindEnd(next, depth + 1);
    }
    return next;
  }

  std::span<const uint8_t> data_;
  std::span<const Entry> entries_;
};

// Removes the sketch that is stored inside of an external entry.
void RemoveNestedSketch(std::span<const uint8_t> data, std::size_t external,
                        std::vector<Entry>& entries) {
  const std::size_t begin = external + 1;
  const std::size_t end = NestedSketches(data, entries).FindEnd(begin);
  entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(begin),
                entries.begin() + static_cast<std::ptrdiff_t>(end));
}

// Nothing if the points do not have right angles, or if they do not have the
// same distance from the centre.
//
// @param axis A point above the centre.
std::optional<Direction> NormalOf(const SketchArc& arc,
                                  const SketchPoint& axis) {
  constexpr double kMaxCosine = 1e-6;
  const auto& center = arc.center;
  const double radius = Distance(center, arc.start);
  const double length = Distance(center, axis);
  if (!(length > 0) || !(radius > 0)) return {};
  const Direction result{(axis.x - center.x) / length,
                         (axis.y - center.y) / length,
                         (axis.z - center.z) / length};
  for (const auto& point : {arc.start, arc.end}) {
    const double height = (point.x - center.x) * result.x +
                          (point.y - center.y) * result.y +
                          (point.z - center.z) * result.z;
    if (std::abs(height) > kMaxCosine * radius) return {};
  }
  return result;
}

// Nothing if the fields contradict each other.
std::optional<SketchCurve> ReadRound(std::span<const uint8_t> data,
                                     std::size_t body, const Points& points,
                                     uint32_t start_index, uint32_t end_index,
                                     SketchKind sketch) {
  constexpr std::size_t kSenseAt = 16;
  constexpr double kTolerance = 1e-6;  // metres
  Cursor in(data, body + kSenseAt);
  const bool is_clockwise = in.U32() != 1;
  const auto center = PointAt(points, in.U16());
  const auto start = PointAt(points, start_index);
  const auto end = PointAt(points, end_index);
  if (!center || !start || !end) return {};
  const bool is_closed = start_index == end_index;
  SketchArc arc{*center, *start, *end, is_clockwise};
  SketchCurve result;
  if (sketch == SketchKind::kSpatial) {
    // Other curves than arcs have not been seen.
    const auto axis = PointAt(points, in.U32());
    if (U32Or0(data, in.at()) != kNone) {
      result.geometry = UnreadCurve::kOther;
      return result;
    }
    const auto normal = axis ? NormalOf(arc, *axis) : std::nullopt;
    if (!normal) return {};
    arc.normal = *normal;
  }
  if (U32Or0(data, in.at()) == kNone) {
    const double radius = Distance(*center, *start);
    if (!(radius > 0) || std::abs(radius - Distance(*center, *end)) >
                             std::max(kTolerance, kTolerance * radius))
      return {};
    if (is_closed)
      result.geometry = SketchCircle{*center, radius, arc.normal};
    else
      result.geometry = arc;
    return result;
  }
  const auto first = PointAt(points, in.U16());
  const auto second = PointAt(points, in.U16());
  if (!in.ok() || !first || !second) return {};
  SketchEllipse ellipse{*center, *first, *second, {}};
  if (!is_closed) ellipse.arc = arc;
  result.geometry = ellipse;
  return result;
}

// Nothing if the fields contradict each other.
std::optional<SketchCurve> ReadCurve(std::span<const uint8_t> data,
                                     const Entry& entry, const Points& points,
                                     SketchKind sketch) {
  constexpr std::size_t kKindAt = 16, kCenterAt = 20;
  constexpr uint32_t kNoCenter = 0xffff;
  constexpr uint32_t kSpline = 2, kStyleSpline = 0x40;
  constexpr uint32_t kNormal = 1;  // state
  if (entry.body + kCenterAt + 2 > data.size()) return {};
  const uint32_t start = U16At(data, entry.body);
  const uint32_t end = U16At(data, entry.body + 2);
  const uint32_t kind = U16At(data, entry.body + kKindAt);
  const uint32_t sense = U32At(data, entry.body + kKindAt);
  std::optional<SketchCurve> result = SketchCurve{};
  const bool is_round = sense == 1 || sense == 0xffffffff;
  const std::size_t fields = entry.body + kKindAt;
  if (!IsCurve(data, entry)) {
    result->geometry = UnreadCurve::kOther;
  } else if (IsConic(data, fields)) {
    if (auto conic = ReadConic(data, fields, points, start, end))
      result->geometry = std::move(*conic);
    else
      result->geometry = UnreadCurve::kOther;
  } else if (is_round && U16At(data, entry.body + kCenterAt) == kNoCenter) {
    // Has a list of points, but neither knots nor poles.
    result->geometry = UnreadCurve::kSpline;
  } else if (is_round) {
    result = ReadRound(data, entry.body, points, start, end, sketch);
  } else if (auto spline =
                 ReadSpline(data, fields, points, start, end, sketch)) {
    result->geometry = std::move(*spline);
  } else if (kind == kSpline || kind == kStyleSpline) {
    result->geometry = UnreadCurve::kSpline;
  } else if (kind == 0) {
    const auto a = PointAt(points, start), b = PointAt(points, end);
    if (!a || !b) return {};
    result->geometry = SketchLine{*a, *b};
  } else if (auto text = ReadText(data, fields)) {
    result->geometry = std::move(*text);
  } else {
    result->geometry = UnreadCurve::kOther;
  }
  if (result) result->is_construction = entry.state != kNormal;
  return result;
}

// Nothing if the kind is not read.
std::optional<EntryKind> KindOf(const SketchCurve& curve) {
  struct Kind {
    std::optional<EntryKind> operator()(UnreadCurve curve) const {
      if (curve == UnreadCurve::kSpline) return EntryKind::kSpline;
      return {};
    }
    std::optional<EntryKind> operator()(const SketchLine&) const {
      return EntryKind::kLine;
    }
    std::optional<EntryKind> operator()(const SketchCircle&) const {
      return EntryKind::kArc;
    }
    std::optional<EntryKind> operator()(const SketchArc&) const {
      return EntryKind::kArc;
    }
    std::optional<EntryKind> operator()(const SketchEllipse&) const {
      return EntryKind::kEllipse;
    }
    std::optional<EntryKind> operator()(const SketchParabola&) const {
      return EntryKind::kParabola;
    }
    std::optional<EntryKind> operator()(const SketchConic&) const {
      return EntryKind::kConic;
    }
    std::optional<EntryKind> operator()(const SketchSpline&) const {
      return EntryKind::kSpline;
    }
    std::optional<EntryKind> operator()(const SketchText&) const {
      return EntryKind::kText;
    }
  };
  return std::visit(Kind{}, curve.geometry);
}

struct Rotation {
  std::array<double, 9> rows{1, 0, 0, 0, 1, 0, 0, 0, 1};
};

bool IsRotation(const Rotation& rotation) {
  constexpr double kTolerance = 1e-9;
  const auto& r = rotation.rows;
  for (std::size_t i = 0; i < 3; ++i)
    for (std::size_t j = i; j < 3; ++j) {
      const double product = r[3 * i] * r[3 * j] + r[3 * i + 1] * r[3 * j + 1] +
                             r[3 * i + 2] * r[3 * j + 2];
      if (!(std::abs(product - (i == j ? 1 : 0)) < kTolerance)) return false;
    }
  const double determinant = r[0] * (r[4] * r[8] - r[5] * r[7]) -
                             r[1] * (r[3] * r[8] - r[5] * r[6]) +
                             r[2] * (r[3] * r[7] - r[4] * r[6]);
  return determinant > 0;
}

// Bytes that are not a number often look like a very small one.
bool IsPlausible(double value) {
  constexpr double kMin = 1e-300, kMax = 10'000;
  return value == 0 || (std::abs(value) > kMin && std::abs(value) < kMax);
}

// A placement, and whether all of its fields are zero.
struct StoredPlacement {
  SketchPlacement placement;
  bool is_zero = false;
};

SketchPlacement ToPlacement(const Rotation& rotation,
                            const std::array<double, 3>& t) {
  const auto& r = rotation.rows;
  // Avoids negative zeros.
  const auto origin = [&](std::size_t i) {
    return 0.0 - (r[3 * i] * t[0] + r[3 * i + 1] * t[1] + r[3 * i + 2] * t[2]);
  };
  return {{origin(0), origin(1), origin(2)},
          {r[0] + 0.0, r[3] + 0.0, r[6] + 0.0},
          {r[1] + 0.0, r[4] + 0.0, r[7] + 0.0}};
}

// Reads the placement that ends with the number one at `one_at`.
std::optional<StoredPlacement> ReadPlacement(std::span<const uint8_t> data,
                                             std::size_t begin,
                                             std::size_t one_at,
                                             bool has_rotation) {
  constexpr std::size_t kFieldsSize = 15, kNumberSize = 8;
  constexpr uint32_t kMaxPlane = 3, kMaxId = 100'000'000;
  // Instead of a feature, for sketches inside of form tools and library
  // features. The time is then always the same.
  constexpr uint32_t kNoFeature = 0xffffffff, kNoTime = 2'592'000;
  const std::size_t size = kFieldsSize + kNumberSize * (has_rotation ? 12 : 3);
  if (one_at < begin + size) return {};
  Cursor in(data, one_at - size);
  const uint32_t feature = in.U32();
  const uint32_t time = in.U32();
  const uint32_t unknown = in.U16();
  const uint32_t plane = in.U32();
  const uint32_t flag = in.U8();
  const bool has_no_feature = feature == kNoFeature && time == kNoTime;
  if (!in.ok() || (feature > kMaxId && !has_no_feature) || plane > kMaxPlane ||
      flag != (has_rotation ? 1U : 0U))
    return {};
  // A face has neither. Without this check, the end of a rotation that is not
  // valid would look like a face.
  if (feature == 0 && !has_rotation && (time != 0 || unknown != 0)) return {};
  Rotation rotation;
  if (has_rotation)
    for (double& value : rotation.rows) value = in.F64();
  std::array<double, 3> t{};
  for (double& value : t) value = in.F64();
  if (!in.ok() || !std::ranges::all_of(t, IsPlausible) || !IsRotation(rotation))
    return {};
  // The number is zero for a face. Without a rotation and a translation, the
  // face is in the front plane.
  const bool is_zero = feature == 0 && plane == 0 && !has_rotation &&
                       t == std::array<double, 3>{};
  return StoredPlacement{ToPlacement(rotation, t), is_zero};
}

// Reads the transform behind the plane of a sketch. It ends with the number one
// at `one_at`.
std::optional<SketchPlacement> ReadPlaneTransform(std::span<const uint8_t> data,
                                                  std::size_t begin,
                                                  std::size_t one_at,
                                                  bool has_rotation) {
  constexpr std::size_t kNumberSize = 8, kZeros = 6;
  constexpr std::size_t kNormalSize = 3 * kNumberSize;
  constexpr uint32_t kMaxFirst = 8;
  constexpr int32_t kMaxSecond = 16;
  constexpr double kTolerance = 1e-9;
  const std::size_t size =
      kNormalSize + 1 + kNumberSize * (has_rotation ? 12 : 3);
  if (one_at < begin + size) return {};
  Cursor behind(data, one_at + kNumberSize);
  behind.Zeros(1);
  for (int i = 0; i < 4; ++i)
    if (!IsPlausible(behind.F64())) return {};
  behind.Zeros(kZeros);
  const uint32_t first = behind.U32();
  const auto second = static_cast<int32_t>(behind.U32());
  if (!behind.ok() || first < 1 || first > kMaxFirst || second < -kMaxSecond ||
      second > kMaxSecond)
    return {};

  Cursor in(data, one_at - size);
  double length = 0;
  for (int i = 0; i < 3; ++i) {
    const double value = in.F64();
    length += value * value;
  }
  // The comparisons also exclude numbers that are not finite.
  if (!(std::abs(length - 1) <= kTolerance)) return {};
  if (in.U8() != (has_rotation ? 1U : 0U)) return {};
  Rotation rotation;
  if (has_rotation)
    for (double& value : rotation.rows) value = in.F64();
  std::array<double, 3> t{};
  for (double& value : t) value = in.F64();
  if (!in.ok() || !std::ranges::all_of(t, IsPlausible) || !IsRotation(rotation))
    return {};
  return ToPlacement(rotation, t);
}

bool AreNear(const SketchPlacement& a, const SketchPlacement& b) {
  constexpr double kTolerance = 1e-9;
  const auto are_near = [](const auto& p, const auto& q) {
    return std::abs(p.x - q.x) <= kTolerance &&
           std::abs(p.y - q.y) <= kTolerance &&
           std::abs(p.z - q.z) <= kTolerance;
  };
  return are_near(a.origin, b.origin) && are_near(a.x_axis, b.x_axis) &&
         are_near(a.y_axis, b.y_axis);
}

}  // namespace

// Behind the name are:
//
//   16 bytes, text with the comment, 55 bytes, text, 60 bytes, u8 one,
//   13 zeros, u32 use, number of the feature with the original
//
// The use is one for "Sketch1<2>", two for "Sketch1<3>" and so on. It is zero
// for a sketch with its own geometry, which then follows.
std::optional<StoredUse> FindUse(std::span<const uint8_t> data,
                                 std::size_t name_text) {
  constexpr std::size_t kBeforeComment = 16, kBeforeText = 55;
  constexpr std::size_t kBehindText = 60, kZeros = 13;
  constexpr uint32_t kMaxUse = 1000;
  Cursor in(data, name_text);
  static_cast<void>(in.Text());
  in.Skip(kBeforeComment);
  static_cast<void>(in.Text());
  in.Skip(kBeforeText);
  static_cast<void>(in.Text());
  in.Skip(kBehindText);
  if (in.U8() != 1) return std::nullopt;
  in.Zeros(kZeros);
  const uint32_t use = in.U32();
  if (!in.ok() || use == 0 || use > kMaxUse) return std::nullopt;
  StoredUse result;
  result.begin = in.at();
  const auto original = ReadNumber(in);
  if (!original) return std::nullopt;
  result.end = in.at();
  result.original = *original;
  return result;
}

// The fields behind the name always have the same size if the sketch has no
// comment. They end with
//
//   u8 one, 17 zeros, tag of an object, u32 number of points
//
// Without points, four more zeros follow.
bool IsEmptySketch(std::span<const uint8_t> data, std::size_t name_text) {
  constexpr std::size_t kFieldsSize = 139, kZeros = 17;
  constexpr std::size_t kNumbersSize = 8;
  Cursor in(data, name_text);
  static_cast<void>(in.Text());
  in.Skip(kFieldsSize);
  if (in.U8() != 1) return false;
  in.Zeros(kZeros);
  const uint32_t tag = in.U16();
  in.Zeros(kNumbersSize);
  return in.ok() && tag != 0 && tag != kNewClass;
}

namespace {

constexpr std::array<uint8_t, 8> kOne{0, 0, 0, 0, 0, 0, 0xf0, 0x3f};

// @return The next number one from `at` on, or the size of the data.
std::size_t FindOne(std::span<const uint8_t> data, std::size_t at) {
  const auto found = std::ranges::search(data.subspan(at), kOne);
  return found.empty() ? data.size()
                       : at + static_cast<std::size_t>(
                                  found.begin() - data.subspan(at).begin());
}

// Finds the placement of a sketch by its plane, which is stored from `begin` to
// `end`. It only counts if the same one follows, even behind `end`.
std::optional<FoundPlacement> FindPlacementOfPlane(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end) {
  constexpr std::size_t kZeros = 3;
  std::optional<SketchPlacement> plane;
  std::size_t at = FindOne(data, begin);
  for (; at < end && !plane; at = FindOne(data, at + 1)) {
    plane = ReadPlaneTransform(data, begin, at, true);
    if (!plane) plane = ReadPlaneTransform(data, begin, at, false);
  }
  if (!plane) return std::nullopt;
  for (; at < data.size(); at = FindOne(data, at + 1)) {
    Cursor behind(data, at + kOne.size());
    behind.Zeros(kZeros);
    if (!behind.ok()) continue;
    auto placement = ReadPlacement(data, begin, at, true);
    if (!placement) placement = ReadPlacement(data, begin, at, false);
    if (placement && !placement->is_zero &&
        AreNear(placement->placement, *plane))
      return FoundPlacement{placement->placement, std::nullopt};
  }
  return std::nullopt;
}

}  // namespace

// Placements of other objects can be there too. That of the sketch is followed
// by certain fields, of which there are two forms. One with zeros only could
// be something else, and is thus taken if there is no other one.
std::optional<FoundPlacement> FindPlacement(std::span<const uint8_t> data,
                                            std::size_t begin,
                                            std::size_t end) {
  constexpr std::size_t kEndSize = 3, kContinuedEndSize = 37;
  const auto is_end = [&](std::size_t at) {
    constexpr uint32_t kMaxFirst = 8;
    constexpr int32_t kMinSecond = -16;
    Cursor in(data, at);
    in.Zeros(3);
    const uint32_t first = in.U32();
    const auto second = static_cast<int32_t>(in.U32());
    return in.ok() && first >= 1 && first <= kMaxFirst &&
           second >= kMinSecond && second < 0;
  };
  const auto is_continued = [&](std::size_t at) {
    Cursor in(data, at);
    in.Zeros(1);
    const uint32_t flag = in.U16(), other = in.U8();
    const std::array<double, 3> numbers{in.F64(), in.F64(), in.F64()};
    return in.ok() && flag == 1 && other <= 1 &&
           std::ranges::all_of(numbers, IsPlausible);
  };
  std::optional<FoundPlacement> ended, continued, zero;
  for (std::size_t at = begin; at + kOne.size() <= end; ++at) {
    if (!std::equal(kOne.begin(), kOne.end(),
                    data.begin() + static_cast<std::ptrdiff_t>(at)))
      continue;
    const std::size_t next = at + kOne.size();
    const bool first_form = is_end(next);
    if (!first_form && !is_continued(next)) continue;
    auto placement = ReadPlacement(data, begin, at, true);
    if (!placement) placement = ReadPlacement(data, begin, at, false);
    if (!placement) continue;
    const FoundPlacement found{
        placement->placement,
        next + (first_form ? kEndSize : kContinuedEndSize)};
    if (placement->is_zero)
      zero = found;
    else
      (first_form ? ended : continued) = found;
  }
  if (ended) return ended;
  if (continued) return continued;
  return zero ? zero : FindPlacementOfPlane(data, begin, end);
}

std::string ReadExternalName(std::span<const uint8_t> data, StreamRange entry) {
  auto found = FindExternalEnd(data, entry);
  return found ? std::move(found->name) : std::string();
}

StoredSketch ReadSketch(std::span<const uint8_t> data, std::size_t begin,
                        std::size_t end, SketchKind sketch) {
  constexpr uint32_t kPlacedPoint = 1;  // kind of a point
  end = std::min(end, data.size());
  if (begin >= end) return {};
  auto entries = FindEntries(data.first(end), begin, end);
  if (entries.empty()) return {};
  const StoredSketch unreadable{
      .has_geometry = true, .sketch = {}, .layout = {}};
  const uint32_t point_count = entries[0].count;
  if (point_count == 0 || point_count > entries.size()) return unreadable;

  Points points;
  points.reserve(point_count);
  Sketch result;
  result.kind = sketch;
  SketchLayout layout;
  layout.end = end;
  const auto place = [&](std::size_t i) {
    return StreamRange{entries[i].begin,
                       i + 1 < entries.size() ? entries[i + 1].begin : end};
  };
  for (std::size_t i = 0; i < point_count; ++i) {
    layout.point_places.push_back(place(i));
    if (entries[i].is_external && i + 1 < point_count)
      RemoveNestedSketch(data, i, entries);
    if (point_count > entries.size()) return unreadable;
    if (entries[i].IsUsed() && IsCurve(data, entries[i])) return unreadable;
    const std::size_t entry_end =
        i + 1 < entries.size() ? entries[i + 1].begin : end;
    const auto point = ReadPoint(data, entries[i], entry_end, sketch);
    if (!point) return unreadable;
    points.push_back(*point);
    if (point->is_known)
      layout.points.emplace_back(point->position);
    else
      layout.points.emplace_back(ExternalReference{});
    if (entries[i].IsUsed() && point->kind == kPlacedPoint)
      result.points.push_back(point->position);
  }
  std::size_t last = point_count - 1;  // entry of the sketch
  std::size_t next = point_count;
  while (next < entries.size()) {
    if (entries[next].IsUsed() && !IsCurve(data, entries[next])) {
      if (IsPointList(data, std::span(entries).subspan(next))) {
        layout.end = entries[next].begin;
        break;
      }
      layout.has_other_entries = true;
      ++next;
      continue;
    }
    const uint32_t count = entries[next].count;
    if (count == 0 || count > entries.size() - next) return unreadable;
    SketchLayout::List list;
    std::set<EntryKind> external_kinds;
    bool is_other = false;
    for (const std::size_t list_end = next + count; next < list_end; ++next) {
      list.places.push_back(place(next));
      if (entries[next].is_external && next + 1 < list_end) {
        RemoveNestedSketch(data, next, entries);
        if (list_end > entries.size()) return unreadable;
      }
      if (!entries[next].IsUsed()) {
        if (entries[next].is_external) {
          list.entries.emplace_back(ExternalReference{});
          if (const auto kind = ReadExternalKind(data, list.places.back()))
            external_kinds.insert(*kind);
        } else {
          list.entries.emplace_back(UnknownReference{});
        }
        continue;
      }
      if (entries[next].is_hidden) {
        list.entries.emplace_back(UnknownReference{});
        continue;
      }
      auto curve = ReadCurve(data, entries[next], points, sketch);
      if (!curve) return unreadable;
      const auto kind = KindOf(*curve);
      is_other = is_other || !kind || (list.kind && list.kind != kind);
      list.kind = kind;
      list.entries.emplace_back(CurveReference{result.curves.size()});
      result.curves.push_back(std::move(*curve));
      layout.curve_numbers.push_back(entries[next].curve_number);
    }
    // All entries of a list have the same kind.
    if (!is_other && !list.kind && external_kinds.size() == 1)
      list.kind = *external_kinds.begin();
    if (is_other)
      layout.has_other_entries = true;
    else
      layout.curves.push_back(std::move(list));
    last = next - 1;
  }
  if (sketch == SketchKind::kSpatial) {
    result.placement = SketchPlacement{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  } else if (const auto found = FindPlacement(data, entries[last].begin, end)) {
    result.placement = found->placement;
    layout.placement_end = found->end;
  }
  layout.curves_end = entries[last].begin + kOldHeadSize;
  return {.has_geometry = true,
          .sketch = std::move(result),
          .layout = std::move(layout)};
}

}  // namespace openswfeat::internal

namespace openswfeat {

Point ToPart(const SketchPlacement& placement, SketchPoint point) noexcept {
  const auto& [origin, x, y] = placement;
  const Direction normal{x.y * y.z - x.z * y.y, x.z * y.x - x.x * y.z,
                         x.x * y.y - x.y * y.x};
  return {origin.x + point.x * x.x + point.y * y.x + point.z * normal.x,
          origin.y + point.x * x.y + point.y * y.y + point.z * normal.y,
          origin.z + point.x * x.z + point.y * y.z + point.z * normal.z};
}

const char* ToString(UnreadCurve curve) noexcept {
  switch (curve) {
    case UnreadCurve::kOther:
      return "other";
    case UnreadCurve::kSpline:
      return "spline";
  }
  return "invalid";
}

}  // namespace openswfeat
