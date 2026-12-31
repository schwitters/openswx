// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "face_numbers.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "stream_writer.h"

namespace openswfeat::internal {
namespace {

using Faces = std::map<uint32_t, std::size_t>;

constexpr std::size_t kListSize = 40;

// Two faces of two objects each, 10 and 20 bytes behind the start of the list.
FaceList TwoFaces(std::size_t begin, std::vector<uint32_t> references = {}) {
  FaceList list;
  list.begin = begin;
  list.end = begin + kListSize;
  list.is_complete = true;
  list.objects.count = 4;
  list.steps = {{0, begin + 10}, {2, begin + 20}};
  list.references = std::move(references);
  return list;
}

// Without any tags between the lists.
class FaceNumbersTest : public testing::Test {
 protected:
  [[nodiscard]] Faces Find(const std::vector<FaceList>& lists) const {
    return FindFaceNumbers(data_, declarations_, ranges_, lists).faces;
  }
  void Declare(std::size_t begin, int64_t low, int64_t high) {
    declarations_.push_back({.begin = begin, .end = begin, .name = "moAny_c"});
    ranges_.push_back({low, high});
  }
  // A tag takes two bytes.
  void PutTags(std::size_t begin, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) data_[begin + 2 * i + 1] = 0x80;
    for (std::size_t i = 0; i < count; ++i) data_[begin + 2 * i] = 1;
  }

  test::Bytes data_ = test::Bytes(400);

 private:
  std::vector<ClassDeclaration> declarations_;
  std::vector<ClassNumberRange> ranges_;
};

TEST_F(FaceNumbersTest, AClassInTheListTellsTheNumbers) {
  auto list = TwoFaces(100);
  list.objects.classes = {{105, 1}};
  Declare(105, 51, 51);
  EXPECT_EQ(Find({list}), (Faces{{50, 110}, {52, 120}}));
}

TEST_F(FaceNumbersTest, NothingWithoutACertainNumber) {
  EXPECT_EQ(Find({TwoFaces(100)}), Faces{});
  auto list = TwoFaces(100);
  list.objects.classes = {{105, 1}};
  Declare(105, 51, 52);
  EXPECT_EQ(Find({list}), Faces{});
}

TEST_F(FaceNumbersTest, BytesWithoutTagsHaveNoObjects) {
  Declare(50, 10, 10);
  // The class and its object are behind the declaration.
  data_[50] = data_[51] = 0xff;
  data_[52] = 1;
  EXPECT_EQ(Find({TwoFaces(100), TwoFaces(200)}),
            (Faces{{12, 110}, {14, 120}, {16, 210}, {18, 220}}));
}

TEST_F(FaceNumbersTest, ReferencesHaveToBeToFaces) {
  Declare(50, 10, 10);
  data_[50] = data_[51] = 0xff;
  data_[52] = 1;
  PutTags(60, 2);  // The list starts with 12, 13 or 14.
  EXPECT_EQ(Find({TwoFaces(100)}), Faces{});
  EXPECT_EQ(Find({TwoFaces(100), TwoFaces(200, {14})}).size(), 0);
  const auto faces = Find({TwoFaces(100), TwoFaces(200, {13, 15})});
  EXPECT_EQ(faces.at(13), 110);
  EXPECT_EQ(faces.at(15), 120);
}

TEST_F(FaceNumbersTest, UnknownFacesLeaveAReferenceOpen) {
  Declare(50, 10, 10);
  data_[50] = data_[51] = 0xff;
  data_[52] = 1;
  PutTags(60, 2);
  auto incomplete = TwoFaces(100);
  incomplete.is_complete = false;
  PutTags(150, 9);
  EXPECT_EQ(Find({incomplete, TwoFaces(200, {17})}), Faces{});
}

TEST_F(FaceNumbersTest, NothingIfTheNumbersContradictEachOther) {
  auto list = TwoFaces(100);
  list.objects.classes = {{105, 1}};
  Declare(105, 51, 51);
  EXPECT_EQ(Find({list}).size(), 2);
  EXPECT_EQ(Find({list, TwoFaces(200, {51})}), Faces{});
  Declare(300, 40, 40);
  EXPECT_EQ(Find({list}), Faces{});
}

// Three lists in the second block, whose first object has a number up to 130.
KnownNumbers ThreeLists() {
  KnownNumbers known;
  known.lists = {{100, {1, -1}}, {200, {1, 8}}, {300, {1, 17}}, {400, {0, 0}}};
  known.blocks = {{1, 1, {}}, {121, 130, {}}};
  return known;
}

using Numbers = std::vector<uint32_t>;

TEST(ListNumbersTest, TheLastListHasTheGreatestNumberThatIsUsed) {
  const std::vector<std::size_t> lists{100, 200, 300};
  EXPECT_EQ(FindListNumbers(ThreeLists(), lists, Numbers{143}),
            (Numbers{125, 134, 143}));
  EXPECT_EQ(FindListNumbers(ThreeLists(), lists, Numbers{125, 143}),
            (Numbers{125, 134, 143}));
}

TEST(ListNumbersTest, NothingIfTheNumbersContradictEachOther) {
  const std::vector<std::size_t> lists{100, 200, 300};
  auto known = ThreeLists();
  EXPECT_FALSE(FindListNumbers(known, lists, Numbers{}));
  EXPECT_FALSE(FindListNumbers(known, lists, Numbers{143, 133}));
  EXPECT_FALSE(FindListNumbers(known, lists, Numbers{137}));  // too small
  EXPECT_FALSE(FindListNumbers(known, lists, Numbers{148}));  // too large
  EXPECT_FALSE(FindListNumbers(known, std::vector<std::size_t>{}, Numbers{1}));
  EXPECT_FALSE(
      FindListNumbers(known, std::vector<std::size_t>{101}, Numbers{143}));
  EXPECT_FALSE(
      FindListNumbers(known, std::vector<std::size_t>{100, 400}, Numbers{143}));
  known.blocks[1].possible = {121, 127};
  EXPECT_FALSE(FindListNumbers(known, lists, Numbers{143}));
}

}  // namespace
}  // namespace openswfeat::internal
