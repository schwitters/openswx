// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/shell.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using StoredFace = std::vector<StoredStep>;

constexpr uint32_t kBlockId = 32, kShellId = 34, kUnknownId = 77;
constexpr uint32_t kListTag = 9;
constexpr uint32_t kListTagWithZero = 0x100;
constexpr uint32_t kNoNumber = 0xffffffff;
constexpr uint8_t kInward = 0, kOutward = 1, kOutwardByApi = 0xff;
const StoredFace kTop{{"moEndFace3IntSurfIdRep_c", kBlockId, {1, 0, 0}}};

StoredFace SideFace(uint32_t entity) {
  return {{"moFromSktEnt3IntSurfIdRep_c", kBlockId, {entity, kNoNumber, 0}}};
}

struct StoredWallFace {
  StoredFace face;
  double thickness = 0;
};

struct StoredShell {
  std::vector<StoredFace> removed{kTop};
  uint8_t direction = kInward;
  double thickness = 0.002;
  std::vector<StoredWallFace> walls = {};
  uint32_t list_tag = kListTag;
  /// Older files leave out the last list if it is empty.
  bool has_last_list = true;
  /// In front of the first list.
  std::size_t zeros = 52;
  /// Added to the number of faces in front of each list.
  uint16_t more_removed = 0;
  uint16_t more_walls = 0;
  std::string component_class = "moCompFace_c";
  std::string face_class = "moFaceRef_c";
};

class ShellWriter : public DimensionWriter {
 public:
  ShellWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moICE_c", kBlockId, "Block");
    Extrusion({.start = 0});
  }

  void Shell(const StoredShell& shell) {
    Feature("moShell_c", kShellId, "Shell");
    AppendU32(out, 1);
    AppendZeros(out, shell.zeros);
    List(shell, shell.removed.size() + shell.more_removed);
    for (const auto& face : shell.removed) Face(shell, face);
    Length("D1", shell.thickness);
    AppendU32(out, 1);
    AppendZeros(out, 20);
    out.push_back(shell.direction);
    List(shell, shell.walls.size() + shell.more_walls);
    for (const auto& wall : shell.walls) Face(shell, wall.face);
    if (shell.has_last_list)
      List(shell, shell.walls.size());
    else
      AppendU16(out, 0);
    for (std::size_t i = 0; i < shell.walls.size(); ++i)
      Length("D" + std::to_string(i + 2), shell.walls[i].thickness);
    AppendZeros(out, 20);
  }

 private:
  void List(const StoredShell& shell, std::size_t count) {
    Tag(shell.list_tag);
    AppendU16(out, count);
  }
  void Face(const StoredShell& shell, const StoredFace& face) {
    Object(shell.component_class);
    Tag(kOtherTag);
    ReferenceFields(
        {.face = face, .list_class = shell.face_class, .list_number = 1});
    AppendZeros(out, 20);
  }
  void Length(const std::string& name, double value) {
    Dimension("ThreeDRadiusDim_c", "moLengthParameter_c", name, value, 1);
  }
};

struct Result {
  Shell shell;
  std::size_t incomplete = 0;
};

std::optional<Result> Read(const std::vector<StoredShell>& shells) {
  ShellWriter in;
  for (const auto& shell : shells) in.Shell(shell);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || !stream->features.back().shell) return std::nullopt;
  return Result{*stream->features.back().shell, stream->incomplete_shells};
}
std::optional<Result> Read(const StoredShell& shell) {
  return Read(std::vector{shell});
}

TEST(ShellTest, ReadsAnInwardShell) {
  const auto result = Read(StoredShell{.removed = {kTop, SideFace(2)}});
  ASSERT_TRUE(result);
  const auto& shell = result->shell;
  EXPECT_EQ(result->incomplete, 0);
  EXPECT_EQ(shell.thickness, 0.002);
  EXPECT_EQ(shell.direction, ShellDirection::kInward);
  ASSERT_TRUE(shell.removed_faces);
  ASSERT_EQ(shell.removed_faces->size(), 2);
  const auto& top = shell.removed_faces->front();
  EXPECT_EQ(top.type, ParentType::kFace);
  EXPECT_EQ(top.feature_id, FeatureId{kBlockId});
  ASSERT_EQ(top.face.size(), 1);
  EXPECT_EQ(top.face[0].feature_index, 1);
  EXPECT_NE(top.face, shell.removed_faces->back().face);
  EXPECT_TRUE(shell.walls && shell.walls->empty());
}

TEST(ShellTest, ReadsBothFormsOfTheOutwardFlag) {
  for (const uint8_t direction : {kOutward, kOutwardByApi}) {
    const auto result = Read(StoredShell{.direction = direction});
    ASSERT_TRUE(result);
    EXPECT_EQ(result->shell.direction, ShellDirection::kOutward);
    EXPECT_EQ(result->incomplete, 0);
  }
}

TEST(ShellTest, ReadsAClosedShell) {
  const auto result = Read(StoredShell{.removed = {}});
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->shell.removed_faces &&
              result->shell.removed_faces->empty());
  EXPECT_EQ(result->incomplete, 0);
}

TEST(ShellTest, ReadsWallsWithTheirOwnThickness) {
  const auto result =
      Read(StoredShell{.walls = {{SideFace(2), 0.004}, {SideFace(3), 0.005}}});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->incomplete, 0);
  EXPECT_EQ(result->shell.thickness, 0.002);
  ASSERT_TRUE(result->shell.walls);
  const auto& walls = *result->shell.walls;
  ASSERT_EQ(walls.size(), 2);
  EXPECT_EQ(walls[0].thickness, 0.004);
  EXPECT_EQ(walls[1].thickness, 0.005);
  EXPECT_TRUE(IsComplete(walls[0].face));
  EXPECT_NE(walls[0].face, walls[1].face);
}

TEST(ShellTest, ReadsOlderFilesWithoutTheLastList) {
  const auto result =
      Read(StoredShell{.direction = kOutward, .has_last_list = false});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->shell.direction, ShellDirection::kOutward);
  EXPECT_EQ(result->incomplete, 0);
}

TEST(ShellTest, ReadsAListTagThatStartsWithAZero) {
  const auto result = Read(StoredShell{.list_tag = kListTagWithZero});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->incomplete, 0);
}

TEST(ShellTest, ReportsAnUnknownDirection) {
  const auto result = Read(StoredShell{.direction = 2});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->shell.direction, ShellDirection::kUnknown);
  EXPECT_EQ(result->shell.thickness, 0.002);
  EXPECT_EQ(result->incomplete, 1);
}

TEST(ShellTest, ReportsMissingRemovedFaces) {
  const auto result = Read(StoredShell{.more_removed = 1});
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->shell.removed_faces);
  EXPECT_EQ(result->shell.thickness, 0.002);
  EXPECT_EQ(result->incomplete, 1);
}

TEST(ShellTest, ReportsAListThatIsNotWhereItIsExpected) {
  const auto result = Read(StoredShell{.zeros = 10});
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->shell.removed_faces);
  EXPECT_FALSE(result->shell.walls);
  EXPECT_EQ(result->shell.direction, ShellDirection::kUnknown);
  EXPECT_EQ(result->incomplete, 1);
}

TEST(ShellTest, ReportsWallsWithoutTheirFaces) {
  const auto result =
      Read(StoredShell{.walls = {{SideFace(2), 0.004}}, .more_walls = 1});
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->shell.removed_faces);
  EXPECT_FALSE(result->shell.walls);
  EXPECT_EQ(result->incomplete, 1);
}

TEST(ShellTest, ReportsAThicknessThatIsNotPositive) {
  auto result = Read(StoredShell{.thickness = 0});
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->shell.thickness);
  EXPECT_EQ(result->incomplete, 1);
  result = Read(StoredShell{.walls = {{SideFace(2), 0}}});
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->shell.walls);
  EXPECT_EQ(result->incomplete, 1);
}

TEST(ShellTest, ReportsFacesOfUnknownFeatures) {
  const auto result = Read(StoredShell{
      .removed = {{{"moEndFace3IntSurfIdRep_c", kUnknownId, {1, 0, 0}}}}});
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->shell.removed_faces);
  ASSERT_EQ(result->shell.removed_faces->size(), 1);
  EXPECT_FALSE(IsComplete(result->shell.removed_faces->front()));
  EXPECT_EQ(result->incomplete, 1);
}

TEST(ShellTest, DoesNotTakeEdgesForFaces) {
  const auto result = Read(StoredShell{.component_class = "moCompEdge_c",
                                       .face_class = "moEdgeRef_c"});
  ASSERT_TRUE(result);
  EXPECT_FALSE(result->shell.removed_faces);
  EXPECT_EQ(result->incomplete, 1);
}

TEST(ShellTest, AgreesWithItsCopies) {
  auto result = Read({StoredShell{}, StoredShell{}});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->incomplete, 0);
  result = Read({StoredShell{}, StoredShell{.direction = kOutward}});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->shell, Shell{});
  EXPECT_EQ(result->incomplete, 1);
}

TEST(ShellTest, HandlesTruncatedStreams) {
  ShellWriter in;
  in.Shell({.walls = {{SideFace(2), 0.004}}});
  for (std::size_t size = 0; size < in.out.size(); ++size) {
    const Bytes part(in.out.begin(),
                     in.out.begin() + static_cast<std::ptrdiff_t>(size));
    static_cast<void>(internal::ReadFeatureStream(part));
  }
}

TEST(ShellTest, NamesDirections) {
  EXPECT_STREQ(ToString(ShellDirection::kUnknown), "unknown");
  EXPECT_STREQ(ToString(ShellDirection::kInward), "inward");
  EXPECT_STREQ(ToString(ShellDirection::kOutward), "outward");
}

}  // namespace
}  // namespace openswfeat
