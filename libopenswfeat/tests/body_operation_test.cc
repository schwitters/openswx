// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/body_operation.h"

#include <gtest/gtest.h>

#include <array>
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

using Ids = std::vector<uint32_t>;

// Each block makes one body. Its number is that of the list of results.
constexpr uint32_t kFirstBlock = 32, kSecondBlock = 40, kOperation = 48;
constexpr uint32_t kFirstNumber = 1, kSecondNumber = 2, kNewNumber = 3;
constexpr uint32_t kFirstId = 101, kSecondId = 102, kNewId = 103;
constexpr uint32_t kUnknownId = 999;
constexpr uint32_t kUsualMark = 0xffffffff;
constexpr BodyReference kFirstBody{FeatureId{kFirstBlock}, 1, 0};
constexpr BodyReference kSecondBody{FeatureId{kSecondBlock}, 2, 0};

struct StoredMove {
  /// Row by row for a point as a row.
  std::array<double, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};
  std::array<double, 3> translation{0.001, 0.052, 0.003};
  double unit = 1;
  uint32_t is_copy = 0;
  uint32_t copies = 1;
};

class OperationWriter : public EdgeWriter {
 public:
  OperationWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moICE_c", kFirstBlock, "First");
    Bodies({kFirstNumber}, {}, {kFirstId});
    Feature("moICE_c", kSecondBlock, "Second");
    Bodies({kSecondNumber}, {}, {kSecondId});
  }

  void Bodies(const Ids& results, const Ids& changed, const Ids& ids) {
    AppendZeros(out, 10);
    AppendU32(out, 1);
    Numbers(results);
    AppendU32(out, changed.empty() ? 0 : 1);
    if (!changed.empty()) Numbers(changed);
    AppendU16(out, 0);
    AppendU32(out, static_cast<uint32_t>(ids.size()));
    for (const uint32_t id : ids) AppendU32(out, id);
    AppendU32(out, 3);
    AppendU32(out, 0);
    AppendU16(out, 0xffff);
  }

  void Selected(const std::vector<Ids>& bodies, uint32_t mark = kUsualMark,
                uint16_t more = 0, uint32_t flags = 2) {
    AppendU16(out, static_cast<uint32_t>(bodies.size()) + more);
    for (const auto& ids : bodies) {
      Body(flags);
      AppendU32(out, static_cast<uint32_t>(ids.size()));
      for (const uint32_t id : ids) AppendU32(out, id);
      AppendU32(out, mark);
      AppendU32(out, 0x66);
      AppendU32(out, 0x5a);
    }
  }

  void Combined(uint32_t operation) {
    Body();
    for (int i = 0; i < 3; ++i) AppendU32(out, 0xffffcfc7);
    AppendU32(out, 0);
    AppendU16(out, 18000);
    AppendZeros(out, 14);
    AppendU32(out, kUsualMark);
    AppendU32(out, 0x74);
    AppendU32(out, 0);
    AppendU32(out, operation);
    AppendZeros(out, 8);
  }

  void Move(const StoredMove& move) {
    for (const double value : move.rotation) Number(value);
    AppendU32(out, 1);
    AppendU32(out, 0);
    for (const double value : move.translation) Number(value);
    Number(move.unit);
    AppendZeros(out, 8);
    for (int i = 0; i < 3; ++i) Number(0.04);  // centre
    AppendZeros(out, 4);
    for (int i = 0; i < 6; ++i) Number(0.5);  // angles and distances
    AppendU32(out, move.is_copy);
    AppendU32(out, move.copies);
    AppendZeros(out, 20);
  }
  /// The component that mates move instead of an inserted part.
  void Component(const StoredMove& move) {
    for (const double value : move.rotation) Number(value);
    AppendZeros(out, 8);
    for (const double value : move.translation) Number(value);
    Number(1);
    AppendZeros(out, 8);
    for (const uint32_t value : {6598709U, 1U, 4U, 16U, 1U, 1U})
      AppendU32(out, value);
    AppendZeros(out, 20);
  }

 private:
  void Numbers(const Ids& numbers) {
    AppendU16(out, static_cast<uint32_t>(numbers.size()));
    for (const uint32_t number : numbers) AppendU16(out, number);
  }
  void Body(uint32_t flags = 2) {
    Object("moCompSolidBody_c");
    Tag(kOtherTag);
    ReferenceFields(
        {.flags = flags,
         .face = {{"moEndFace3IntSurfIdRep_c", kFirstBlock, {1, 0, 0}}},
         .list_class = "moFaceRef_c",
         .list_number = 1});
  }
};

struct Result {
  Feature feature;
  std::size_t incomplete = 0;
};

std::optional<Result> Read(const OperationWriter& in) {
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream) return std::nullopt;
  for (const auto& feature : stream->features)
    if (feature.id == FeatureId{kOperation})
      return Result{feature, stream->incomplete_body_operations};
  return std::nullopt;
}

std::optional<Result> ReadCombine(uint32_t operation, const Ids& changed) {
  OperationWriter in;
  in.Feature("moCombineBodies_c", kOperation, "Combined");
  in.Bodies({kNewNumber}, changed, {kNewId});
  in.Combined(operation);
  auto result = Read(in);
  return result && result->feature.combine_bodies ? result : std::nullopt;
}

std::optional<Result> ReadMove(const StoredMove& move,
                               const std::vector<Ids>& bodies = {{kSecondId}},
                               const Ids& changed = {}, bool has_mate = false) {
  OperationWriter in;
  in.Feature("moMoveCopyBody_c", kOperation, "Moved");
  if (has_mate) in.Feature("moMateCoincident", 49, "Mate");
  in.Bodies({kNewNumber}, changed, {kNewId});
  in.Selected(bodies);
  in.Move(move);
  auto result = Read(in);
  return result && result->feature.move_copy_bodies ? result : std::nullopt;
}

struct StoredDeletion {
  std::vector<Ids> bodies{{kSecondId}, {kFirstId}};
  uint32_t mode = 0;
  uint32_t mark = kUsualMark;
  uint16_t more_bodies = 0;
  uint32_t flags = 2;
  std::size_t zeros_behind = 20;
};

std::optional<Result> ReadDeletion(const StoredDeletion& deletion) {
  OperationWriter in;
  in.Feature("moDeleteBody_c", kOperation, "Deleted");
  in.Selected(deletion.bodies, deletion.mark, deletion.more_bodies,
              deletion.flags);
  AppendU32(in.out, deletion.mode);
  AppendZeros(in.out, deletion.zeros_behind);
  auto result = Read(in);
  return result && result->feature.delete_bodies ? result : std::nullopt;
}

TEST(BodyOperationTest, ReadsBodiesThatAreAdded) {
  const auto result = ReadCombine(0, {kSecondNumber, kFirstNumber});
  ASSERT_TRUE(result);
  const auto& combine = *result->feature.combine_bodies;
  EXPECT_EQ(combine.operation, CombineOperation::kAdd);
  EXPECT_FALSE(combine.target);
  EXPECT_EQ(combine.tools, (SelectedBodies{{kSecondBody, kFirstBody}, 0}));
  EXPECT_EQ(result->incomplete, 0);
}

TEST(BodyOperationTest, ReadsTheTargetOfASubtraction) {
  const auto result = ReadCombine(1, {kSecondNumber, kFirstNumber});
  ASSERT_TRUE(result);
  const auto& combine = *result->feature.combine_bodies;
  EXPECT_EQ(combine.operation, CombineOperation::kSubtract);
  EXPECT_EQ(combine.target, kSecondBody);
  EXPECT_EQ(combine.tools, (SelectedBodies{{kFirstBody}, 0}));
  EXPECT_EQ(result->incomplete, 0);
}

TEST(BodyOperationTest, ReadsWhatBodiesHaveInCommon) {
  const auto result = ReadCombine(2, {kFirstNumber, kSecondNumber});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->feature.combine_bodies->operation,
            CombineOperation::kCommon);
  EXPECT_EQ(result->incomplete, 0);
}

TEST(BodyOperationTest, ReportsAnUnknownOperation) {
  const auto result = ReadCombine(3, {kFirstNumber, kSecondNumber});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->feature.combine_bodies->operation,
            CombineOperation::kUnknown);
  EXPECT_EQ(result->incomplete, 1);
}

TEST(BodyOperationTest, DoesNotGuessTheTarget) {
  constexpr uint32_t kUnknownNumber = 9;
  const auto result = ReadCombine(1, {kUnknownNumber, kFirstNumber});
  ASSERT_TRUE(result);
  const auto& combine = *result->feature.combine_bodies;
  EXPECT_FALSE(combine.target);
  EXPECT_EQ(combine.tools, (SelectedBodies{{}, 2}));
  EXPECT_EQ(result->incomplete, 1);
}

TEST(BodyOperationTest, ReadsMovedBodies) {
  const auto result = ReadMove({}, {{kSecondId}, {kFirstId}});
  ASSERT_TRUE(result);
  const auto& move = *result->feature.move_copy_bodies;
  ASSERT_TRUE(move.transform);
  EXPECT_EQ(move.transform->translation, (Point{0.001, 0.052, 0.003}));
  EXPECT_FALSE(move.copies);
  EXPECT_EQ(move.bodies, (SelectedBodies{{kSecondBody, kFirstBody}, 0}));
  EXPECT_EQ(result->incomplete, 0);
}

TEST(BodyOperationTest, TurnsARotationIntoOneForColumns) {
  const auto result = ReadMove({.rotation = {0, 1, 0, -1, 0, 0, 0, 0, 1}});
  ASSERT_TRUE(result && result->feature.move_copy_bodies->transform);
  const std::array<std::array<double, 3>, 3> expected{
      {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}};
  EXPECT_EQ(result->feature.move_copy_bodies->transform->rotation, expected);
}

TEST(BodyOperationTest, ReadsTheNumberOfCopies) {
  const auto result = ReadMove({.is_copy = 1, .copies = 3});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->feature.move_copy_bodies->copies, 3);
  EXPECT_EQ(result->incomplete, 0);
}

TEST(BodyOperationTest, TakesTheFirstIdOfABody) {
  const auto result = ReadMove({}, {{kFirstId, kUnknownId, kSecondId}});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->feature.move_copy_bodies->bodies,
            (SelectedBodies{{kFirstBody}, 0}));
}

TEST(BodyOperationTest, TakesTheChangedBodiesForUnknownIds) {
  const auto result = ReadMove({}, {{kUnknownId}}, {kSecondNumber});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->feature.move_copy_bodies->bodies,
            (SelectedBodies{{kSecondBody}, 0}));
  EXPECT_EQ(result->incomplete, 0);
}

TEST(BodyOperationTest, ReportsUnknownIds) {
  const auto result = ReadMove({}, {{kUnknownId}, {kFirstId}});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->feature.move_copy_bodies->bodies,
            (SelectedBodies{{kFirstBody}, 1}));
  EXPECT_EQ(result->incomplete, 1);
}

TEST(BodyOperationTest, ReadsAPlaceByMates) {
  const auto result = ReadMove({}, {{kSecondId}}, {}, true);
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->feature.move_copy_bodies->transform);
  EXPECT_EQ(result->incomplete, 0);
}

TEST(BodyOperationTest, ReportsMatesThatMoveNothing) {
  const StoredMove nothing{.translation = {0, 0, 0}};
  const auto by_mates = ReadMove(nothing, {{kSecondId}}, {}, true);
  ASSERT_TRUE(by_mates);
  EXPECT_FALSE(by_mates->feature.move_copy_bodies->transform);
  EXPECT_EQ(by_mates->feature.move_copy_bodies->bodies,
            (SelectedBodies{{kSecondBody}, 0}));
  EXPECT_EQ(by_mates->incomplete, 1);

  const auto by_user = ReadMove(nothing);
  ASSERT_TRUE(by_user);
  EXPECT_TRUE(by_user->feature.move_copy_bodies->transform);
}

constexpr uint32_t kPart = 44;
constexpr StoredMove kNothing{.translation = {0, 0, 0}};

struct StoredPartMove {
  StoredMove move;
  std::vector<StoredMove> components;
  bool has_mate = true;
  /// How often the movement is there.
  int copies = 1;
  std::string part_class = "moStock_c";
  std::string class_between = "moFtrFolder_c";
};

std::optional<Result> ReadPartMove(const StoredPartMove& stored) {
  OperationWriter in;
  in.Feature(stored.part_class, kPart, "Inserted");
  in.Feature(stored.class_between, 45, "Folder");
  in.Feature("moMoveCopyBody_c", kOperation, "Moved");
  if (stored.has_mate) in.Feature("moMateCoincident", 49, "Mate");
  for (int i = 0; i < stored.copies; ++i) {
    in.Object("moMoveCopyBodyData_c");
    AppendZeros(in.out, 16);
    in.Move(stored.move);
  }
  for (const auto& component : stored.components) in.Component(component);
  auto result = Read(in);
  return result && result->feature.move_copy_bodies ? result : std::nullopt;
}

TEST(BodyOperationTest, MovesAnInsertedPart) {
  for (const std::string between :
       {"moFtrFolder_c", "moFeatSolidBodyFolder_c", "moCosmeticThread_c"}) {
    const auto result =
        ReadPartMove({.components = {{}}, .class_between = between});
    ASSERT_TRUE(result);
    const auto& move = *result->feature.move_copy_bodies;
    EXPECT_EQ(move.inserted_part, FeatureId{kPart});
    EXPECT_EQ(move.bodies, SelectedBodies{});
    ASSERT_TRUE(move.transform);
    EXPECT_EQ(move.transform->translation, (Point{0.001, 0.052, 0.003}));
    EXPECT_EQ(result->incomplete, 0);
  }
}

TEST(BodyOperationTest, TakesTheResultOfMatesFromTheComponent) {
  const StoredMove turned{.rotation = {0, 1, 0, -1, 0, 0, 0, 0, 1}};
  const auto result =
      ReadPartMove({.move = kNothing, .components = {turned, turned}});
  ASSERT_TRUE(result && result->feature.move_copy_bodies->transform);
  const auto& transform = *result->feature.move_copy_bodies->transform;
  EXPECT_EQ(transform.translation, (Point{0.001, 0.052, 0.003}));
  EXPECT_EQ(transform.rotation[0], (std::array<double, 3>{0, -1, 0}));
  EXPECT_EQ(result->incomplete, 0);
}

TEST(BodyOperationTest, AnInsertedPartCanStayWhereItIs) {
  for (const auto& stored :
       {StoredPartMove{.move = kNothing, .has_mate = false},
        StoredPartMove{.move = kNothing, .components = {kNothing}}}) {
    const auto result = ReadPartMove(stored);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->feature.move_copy_bodies->transform);
    EXPECT_EQ(result->incomplete, 0);
  }
}

TEST(BodyOperationTest, ReportsAnUncertainPlaceOfAnInsertedPart) {
  const StoredMove other{.translation = {1, 0, 0}};
  const std::vector<StoredPartMove> uncertain{
      {.move = kNothing},
      {.move = kNothing, .components = {{}, other}},
      {.components = {other}},
      {.copies = 2}};
  for (std::size_t i = 0; i < uncertain.size(); ++i) {
    const auto result = ReadPartMove(uncertain[i]);
    ASSERT_TRUE(result) << i;
    EXPECT_FALSE(result->feature.move_copy_bodies->transform) << i;
    EXPECT_EQ(result->incomplete, 1) << i;
  }
}

TEST(BodyOperationTest, ReportsAMissingInsertedPart) {
  for (const auto& stored : {StoredPartMove{.part_class = "moICE_c"},
                             StoredPartMove{.class_between = "moICE_c"}}) {
    const auto result = ReadPartMove(stored);
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->feature.move_copy_bodies->transform);
    EXPECT_FALSE(result->feature.move_copy_bodies->inserted_part);
    EXPECT_EQ(result->incomplete, 1);
  }
}

TEST(BodyOperationTest, RejectsWhatIsNoTransform) {
  const std::vector<StoredMove> invalid{
      {.rotation = {2, 0, 0, 0, 1, 0, 0, 0, 1}},
      {.translation = {1e5, 0, 0}},
      {.unit = 2},
      {.is_copy = 2},
      {.is_copy = 1, .copies = 0}};
  for (std::size_t i = 0; i < invalid.size(); ++i) {
    SCOPED_TRACE(i);
    const auto result = ReadMove(invalid[i]);
    ASSERT_TRUE(result);
    EXPECT_EQ(*result->feature.move_copy_bodies, MoveCopyBodies{});
    EXPECT_EQ(result->incomplete, 1);
  }
}

TEST(BodyOperationTest, ReportsCopiesOfAFeatureThatDiffer) {
  OperationWriter in;
  for (const double x : {0.001, 0.002}) {
    in.Feature("moMoveCopyBody_c", kOperation, "Moved");
    in.Selected({{kFirstId}});
    in.Move({.translation = {x, 0, 0}});
  }
  const auto result = Read(in);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->feature.move_copy_bodies, MoveCopyBodies{});
  EXPECT_EQ(result->incomplete, 1);
}

TEST(BodyOperationTest, ReadsDeletedAndKeptBodies) {
  constexpr std::array kModes{DeleteMode::kDelete, DeleteMode::kKeep};
  for (uint32_t i = 0; i < kModes.size(); ++i) {
    const auto result = ReadDeletion({.mode = i});
    ASSERT_TRUE(result);
    const auto& deletion = *result->feature.delete_bodies;
    EXPECT_EQ(deletion.mode, kModes[i]);
    EXPECT_EQ(deletion.bodies, (SelectedBodies{{kSecondBody, kFirstBody}, 0}));
    EXPECT_EQ(result->incomplete, 0);
  }
}

TEST(BodyOperationTest, ReportsAnUnknownMode) {
  const auto result = ReadDeletion({.mode = 2});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->feature.delete_bodies->mode, DeleteMode::kUnknown);
  EXPECT_EQ(result->incomplete, 1);
}

TEST(BodyOperationTest, ReportsADeletionWithoutTheUsualMark) {
  const auto result = ReadDeletion({.mark = 2});
  ASSERT_TRUE(result);
  EXPECT_EQ(*result->feature.delete_bodies, DeleteBodies{});
  EXPECT_EQ(result->incomplete, 1);
}

TEST(BodyOperationTest, ReadsADeletionWithoutTheUsualMarkAtTheEnd) {
  const auto result =
      ReadDeletion({.mode = 1, .mark = 2, .zeros_behind = sizeof(uint32_t)});
  ASSERT_TRUE(result);
  const auto& deletion = *result->feature.delete_bodies;
  EXPECT_EQ(deletion.mode, DeleteMode::kKeep);
  EXPECT_EQ(deletion.bodies, (SelectedBodies{{kSecondBody, kFirstBody}, 0}));
  EXPECT_EQ(result->incomplete, 0);
}

TEST(BodyOperationTest, ReadsReferencesWithTheOtherFlag) {
  const auto result = ReadDeletion({.flags = 0x04000002});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->feature.delete_bodies->bodies,
            (SelectedBodies{{kSecondBody, kFirstBody}, 0}));
  EXPECT_EQ(result->incomplete, 0);

  const auto unknown = ReadDeletion({.flags = 0x08000002});
  ASSERT_TRUE(unknown);
  EXPECT_EQ(*unknown->feature.delete_bodies, DeleteBodies{});
  EXPECT_EQ(unknown->incomplete, 1);
}

TEST(BodyOperationTest, ReportsAWrongNumberOfBodies) {
  const auto result = ReadDeletion({.more_bodies = 1});
  ASSERT_TRUE(result);
  EXPECT_EQ(*result->feature.delete_bodies, DeleteBodies{});
  EXPECT_EQ(result->incomplete, 1);
}

TEST(BodyOperationTest, ReadsTruncatedStreams) {
  OperationWriter in;
  in.Feature("moMoveCopyBody_c", kOperation, "Moved");
  in.Selected({{kFirstId}});
  in.Move({});
  for (std::size_t size = 0; size < in.out.size(); ++size) {
    const Bytes part(in.out.begin(),
                     in.out.begin() + static_cast<std::ptrdiff_t>(size));
    static_cast<void>(internal::ReadFeatureStream(part));
  }
}

TEST(BodyOperationTest, HasATextForEachValue) {
  EXPECT_STREQ(ToString(CombineOperation::kUnknown), "unknown");
  EXPECT_STREQ(ToString(CombineOperation::kAdd), "add");
  EXPECT_STREQ(ToString(CombineOperation::kSubtract), "subtract");
  EXPECT_STREQ(ToString(CombineOperation::kCommon), "common");
  EXPECT_STREQ(ToString(DeleteMode::kUnknown), "unknown");
  EXPECT_STREQ(ToString(DeleteMode::kDelete), "delete");
  EXPECT_STREQ(ToString(DeleteMode::kKeep), "keep");
}

}  // namespace
}  // namespace openswfeat
