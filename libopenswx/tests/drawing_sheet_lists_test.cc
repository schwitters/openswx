// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_sheet_lists.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace openswx::internal {
namespace {

using Bytes = std::vector<uint8_t>;

const std::vector<std::string> kSheets = {"First", "Second"};

void AppendU32(Bytes& data, uint32_t value) {
  for (unsigned shift = 0; shift < 32u; shift += 8u)
    data.push_back(static_cast<uint8_t>(value >> shift));
}

void AppendText(Bytes& data, std::string_view text) {
  data.insert(data.end(),
              {0xFF, 0xFE, 0xFF, static_cast<uint8_t>(text.size())});
  for (const char character : text) {
    data.push_back(static_cast<uint8_t>(character));
    data.push_back(0u);
  }
}

/// The annotations of both sheets, marked with 0xA1 and 0xA2, and the lists of
/// `views` views, marked with 0xB0, 0xB1, …
Bytes DisplayLists(uint8_t views, uint32_t view_count) {
  Bytes data(5u, uint8_t{0xA1});
  AppendText(data, "First");
  data.insert(data.end(), 5u, uint8_t{0xA2});
  AppendText(data, "Second-Active");
  data.insert(data.end(), 42u, uint8_t{0});
  AppendU32(data, view_count);
  for (uint8_t view = 0; view < views; ++view) {
    AppendU32(data, 1u);
    data.insert(data.end(), {0x02, 0x00});
    AppendU32(data, 0x3Cu);
    AppendU32(data, 0x09u);
    data.insert(data.end(), 5u, static_cast<uint8_t>(0xB0u + view));
    AppendText(data, "State");
    data.insert(data.end(), 10u, uint8_t{0});
  }
  return data;
}

/// The marks in the data in their order.
Bytes MarksIn(const Bytes& data) {
  Bytes marks;
  for (const uint8_t byte : data) {
    if (byte >= 0xA0u && byte < 0xC0u &&
        std::find(marks.begin(), marks.end(), byte) == marks.end())
      marks.push_back(byte);
  }
  return marks;
}

TEST(DrawingSheetListsTest, SelectsAnnotationsAndViewsOfSheet) {
  const Bytes data = DisplayLists(3u, 3u);
  const std::vector<bool> on_first = {true, false, true};
  const auto first = SelectListsOfSheet(data, kSheets, "First", on_first);
  ASSERT_TRUE(first);
  EXPECT_EQ(MarksIn(*first), (Bytes{0xA1, 0xB0, 0xB2}));
  const auto second =
      SelectListsOfSheet(data, kSheets, "Second", {false, true, false});
  ASSERT_TRUE(second);
  EXPECT_EQ(MarksIn(*second), (Bytes{0xA2, 0xB1}));
}

TEST(DrawingSheetListsTest, AcceptsViewsWithoutCommands) {
  const Bytes data = DisplayLists(2u, 5u);
  EXPECT_TRUE(SelectListsOfSheet(data, kSheets, "First", {true, false}));
}

TEST(DrawingSheetListsTest, RejectsOtherNumberOfViews) {
  const Bytes data = DisplayLists(2u, 2u);
  EXPECT_FALSE(SelectListsOfSheet(data, kSheets, "First", {true}));
  EXPECT_FALSE(
      SelectListsOfSheet(data, kSheets, "First", {true, false, false}));
  // More lists than the stream tells.
  EXPECT_FALSE(SelectListsOfSheet(DisplayLists(2u, 1u), kSheets, "First",
                                  {true, false}));
}

TEST(DrawingSheetListsTest, RejectsMissingSheets) {
  const Bytes data = DisplayLists(1u, 1u);
  EXPECT_FALSE(SelectListsOfSheet(data, kSheets, "Third", {true}));
  const std::vector<std::string> more = {"First", "Second", "Third"};
  EXPECT_FALSE(SelectListsOfSheet(data, more, "First", {true}));
}

TEST(DrawingSheetListsTest, RejectsObjectIds) {
  Bytes data;
  AppendText(data, "<objID=7>");
  const Bytes lists = DisplayLists(1u, 1u);
  data.insert(data.end(), lists.begin(), lists.end());
  EXPECT_FALSE(SelectListsOfSheet(data, kSheets, "First", {true}));
}

TEST(DrawingSheetListsTest, RejectsTruncatedData) {
  const Bytes data = DisplayLists(1u, 1u);
  // The lists start here.
  const std::size_t views = DisplayLists(0u, 0u).size();
  for (std::size_t size = 0; size < views + 14u; ++size)
    EXPECT_FALSE(SelectListsOfSheet(std::span(data).first(size), kSheets,
                                    "First", {true}))
        << size;
}

}  // namespace
}  // namespace openswx::internal
