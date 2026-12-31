// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_FACE_READER_H_
#define OPENSWFEAT_SRC_FACE_READER_H_

// Reads the faces of a body that a feature refers to.
//
// A face has these fields for each step of its history:
//
//   tag, u16, tag, document, u32 feature number, u32 time, numbers
//
// The u16 is zero or the number of an object. The document is the one that the
// feature belongs to. It is mostly the number of an object, but the first step
// with it has the object itself. The first tag is the class of the step, which
// tells how the numbers continue. A pattern, a mirror, a shell or the like
// first has the next step as an object of the same form, and then its own
// numbers.

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "class_numbers.h"
#include "face_numbers.h"
#include "object_stream.h"
#include "openswfeat/face_step.h"

namespace openswfeat::internal {

/// These bytes are in front of every list of faces. A u16 zero follows them.
inline constexpr std::array<uint8_t, 16> kFacesMark{
    0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49, 0xb2, 0x54,
    0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49, 0xb2, 0x54};
/// From the end of the mark to the first face.
inline constexpr std::size_t kFacesOffset = 2;

/// The kind that the attribute of a face has for a class of steps. Nothing if
/// the class is not known.
[[nodiscard]] std::optional<uint32_t> FindStepKind(std::string_view class_name);

/// Skips the tag of an object with a known class.
[[nodiscard]] bool SkipTag(Cursor& in);
/// Skips the tag of an object, also of one that declares its class.
///
/// @param objects If given, the object is added to it.
[[nodiscard]] bool SkipClass(Cursor& in, std::span<const uint8_t> data,
                             StoredObjects* objects = nullptr);

/// Skips an entry of a list that is empty or that refers to an object stored
/// earlier. Does nothing if there is a new object.
/// @return Whether there was such an entry.
bool SkipOtherEntry(Cursor& in);

struct SketchCurveNumber {
  FeatureId sketch;
  uint32_t number = 0;
};

/// Knows the classes of the steps in a stream. A number means the same class
/// everywhere, so that all faces of the stream together tell which one it is.
class FaceReader {
 public:
  /// The parameters have to outlive the reader.
  ///
  /// @param configuration_data The stream of the configuration, or nothing. It
  /// has faces that this one refers to.
  FaceReader(std::span<const uint8_t> data, const StreamClasses& classes,
             std::span<const uint8_t> configuration_data = {});

  /// Reads the face with its first tag at the cursor and moves the cursor
  /// behind it. The number of a face that is stored already can be there
  /// instead.
  ///
  /// @return The steps without FaceStep::feature_index. Empty if they cannot be
  /// read for certain. The cursor has no useful position then.
  [[nodiscard]] std::vector<FaceStep> Read(Cursor& in) const;

  /// Finds the numbers of the edges that directly follow each other.
  ///
  /// @param marks Position of kFacesMark of each edge.
  /// @param used Numbers that some of these edges have, among them the last.
  /// @return Nothing if they contradict each other.
  [[nodiscard]] std::optional<std::vector<uint32_t>> FindEdgeNumbers(
      const std::vector<std::size_t>& marks,
      std::span<const uint32_t> used) const;

  /// Reads the faces of an edge that is a curve of a sketch.
  ///
  /// @param in Has the first face at the cursor.
  /// @return Nothing if this is another edge. The cursor has no useful position
  /// then.
  [[nodiscard]] std::optional<SketchCurveNumber> ReadSketchEdge(
      Cursor& in) const;

 private:
  /// A class of a step that a stream declares.
  struct DeclaredStep {
    std::string_view name;
    std::size_t begin = 0;
    /// The stream of the configuration declares it.
    bool is_earlier = false;
    ClassNumberRange range;
  };
  /// Positions in `declared_`, in ascending order. The numbers of the classes
  /// have the same order.
  using Candidates = std::vector<std::size_t>;

  /// The fields of a step behind its time.
  struct Layout {
    std::size_t numbers = 0;
    bool has_next = false;
    bool operator==(const Layout&) const = default;
  };

  void CollectDeclarations(const StreamClasses& classes);
  void FindFaces(const StreamClasses& classes,
                 std::span<const uint8_t> configuration_data);
  void UseClassesOfConfiguration();
  [[nodiscard]] FaceList ReadList(std::size_t at) const;
  [[nodiscard]] bool ReadObjects(Cursor& in, FaceList& list) const;
  /// Where an object is that is stored already.
  struct StoredFace {
    const FaceReader* reader = nullptr;
    std::size_t begin = 0;
  };
  [[nodiscard]] std::optional<StoredFace> FindStored(uint32_t number) const;
  [[nodiscard]] std::optional<SketchCurveNumber> ReadSketchCurve(
      Cursor& in) const;
  void Survey();
  void SurveyFaces(Cursor in, uint32_t count);
  void Order();
  [[nodiscard]] std::optional<Layout> CommonLayout(
      const Candidates& candidates) const;
  [[nodiscard]] Candidates FindClasses(uint32_t number, std::size_t at) const;
  [[nodiscard]] Candidates ReadClass(Cursor& in, uint32_t& number) const;
  [[nodiscard]] bool IsStep(std::size_t at) const;
  void RemoveUnfit(Candidates& candidates, std::size_t at,
                   std::size_t outer_numbers) const;

  std::span<const uint8_t> data_;
  std::vector<DeclaredStep> declared_;
  /// What each class number can mean.
  std::map<uint32_t, Candidates> by_number_;
  bool has_contradiction_ = false;
  /// Positions of the lists, behind their marks.
  std::vector<std::size_t> lists_;
  KnownNumbers known_;
  /// Faces of the configuration, and the first number that is not from there.
  std::unique_ptr<const FaceReader> configuration_;
  int64_t first_number_ = 0;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_FACE_READER_H_
