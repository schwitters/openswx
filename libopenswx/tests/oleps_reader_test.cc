// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "internal/oleps_reader.h"
#include "oleps_builder.h"

namespace openswx::internal {
namespace {

using test::OlepsBuilder;
using Properties = std::map<std::string, std::string>;

std::vector<uint8_t> U64(uint64_t value) {
  std::vector<uint8_t> out;
  test::AppendU32Le(&out, static_cast<uint32_t>(value));
  test::AppendU32Le(&out, static_cast<uint32_t>(value >> 32));
  return out;
}

TEST(OlepsReaderTest, ReadsNamedPropertiesAndSkipsFormulas) {
  OlepsBuilder set(uint16_t{65001});
  set.AddNames({{2, "Werkstoff"}, {3, "Masse"}});
  set.AddText(2, "Stahl f\xC3\xBCr T\xC3\xBCr");
  set.AddText(3, "12.5");
  set.AddText(0x01000003, "\"SW-Mass@part.SLDPRT\"");
  EXPECT_EQ(ParseOlepsUserDefined(set.Build()),
            (Properties{{"Werkstoff", "Stahl f\xC3\xBCr T\xC3\xBCr"},
                        {"Masse", "12.5"}}));
}

TEST(OlepsReaderTest, KeepsAllNamesOfSharedValue) {
  OlepsBuilder set(std::nullopt);
  set.AddNames({{2, "SW-Blattname(Sheet Name)"}, {2, "SW-Sheet Name"}});
  set.AddText(2, "Blatt1");
  EXPECT_EQ(ParseOlepsUserDefined(set.Build()),
            (Properties{{"SW-Blattname(Sheet Name)", "Blatt1"},
                        {"SW-Sheet Name", "Blatt1"}}));
}

TEST(OlepsReaderTest, TreatsTextWithoutCodePageAsWindows1252) {
  OlepsBuilder set(std::nullopt);
  set.AddNames({{2, "Schl\xFCssel"}});
  set.AddText(2, "5 \x80");
  EXPECT_EQ(ParseOlepsUserDefined(set.Build()),
            (Properties{{"Schl\xC3\xBCssel", "5 \xE2\x82\xAC"}}));
}

TEST(OlepsReaderTest, FallsBackForInvalidUtf8) {
  OlepsBuilder set(uint16_t{65001});
  set.AddNames({{2, "Name"}});
  set.AddText(2, "T\xFCr");
  EXPECT_EQ(ParseOlepsUserDefined(set.Build())["Name"], "T\xC3\xBCr");
}

TEST(OlepsReaderTest, ReadsUtf16NamesAndValues) {
  OlepsBuilder set(uint16_t{1200});
  std::vector<uint8_t> names;
  test::AppendU32Le(&names, 2);
  // "AB" + NUL: three units, padded to eight bytes.
  test::AppendU32Le(&names, 2);
  test::AppendU32Le(&names, 3);
  names.insert(names.end(), {'A', 0, 'B', 0, 0, 0, 0, 0});
  test::AppendU32Le(&names, 3);
  test::AppendU32Le(&names, 2);
  names.insert(names.end(), {'C', 0, 0, 0});
  set.AddRaw(0, names);
  // VT_LPSTR counts bytes even in UTF-16, VT_LPWSTR counts code units.
  set.Add(2, 30, {6, 0, 0, 0, 0xFC, 0, 'x', 0, 0, 0});
  set.Add(3, 31, {3, 0, 0, 0, 0x3D, 0xD8, 0x00, 0xDE, 0, 0});
  EXPECT_EQ(ParseOlepsUserDefined(set.Build()),
            (Properties{{"AB", "\xC3\xBCx"}, {"C", "\xF0\x9F\x98\x80"}}));
}

TEST(OlepsReaderTest, FormatsTypedValues) {
  OlepsBuilder set(uint16_t{65001});
  set.AddNames({{2, "i4"}, {3, "r8"}, {4, "bool"}, {5, "time"}, {6, "blob"}});
  set.Add(2, 3, {0xFE, 0xFF, 0xFF, 0xFF});
  set.Add(3, 5, {0, 0, 0, 0, 0, 0, 0xF8, 0x3F});
  set.Add(4, 11, {0xFF, 0xFF});
  set.Add(5, 64, U64(116444736000000000));
  set.Add(6, 65, {1, 0, 0, 0, 7});
  EXPECT_EQ(ParseOlepsUserDefined(set.Build()),
            (Properties{{"i4", "-2"},
                        {"r8", "1.5"},
                        {"bool", "true"},
                        {"time", "1970-01-01T00:00:00Z"},
                        {"blob", ""}}));
}

TEST(OlepsReaderTest, ReadsSummaryInformation) {
  OlepsBuilder set(std::nullopt);
  set.AddText(2, "");
  set.AddText(4, "M\xFCller");
  set.AddText(8, "editor");
  set.Add(12, 64, U64(129635296290800000));
  set.Add(13, 64, U64(0));
  const auto data = set.Build(/*summary=*/true);
  EXPECT_EQ(ParseOlepsSummaryInformation(data),
            (Properties{{"Author", "M\xC3\xBCller"},
                        {"LastSavedBy", "editor"},
                        {"CreateDateTime", "2011-10-19T20:27:09Z"}}));
  EXPECT_TRUE(ParseOlepsUserDefined(data).empty());
}

TEST(OlepsReaderTest, ToleratesTruncationAndCorruption) {
  OlepsBuilder set(uint16_t{65001});
  set.AddNames({{2, "Name"}, {3, "Number"}});
  set.AddText(2, "value");
  set.Add(3, 3, {1, 0, 0, 0});
  const std::vector<uint8_t> valid = set.Build();
  for (std::size_t size = 0; size < valid.size(); ++size) {
    const std::vector<uint8_t> cut(
        valid.begin(), valid.begin() + static_cast<std::ptrdiff_t>(size));
    EXPECT_TRUE(ParseOlepsUserDefined(cut).empty()) << size;
  }
  for (std::size_t i = 0; i < valid.size(); ++i) {
    auto damaged = valid;
    damaged[i] = 0xFF;
    // Must not read out of bounds; the result depends on the damaged field.
    (void)ParseOlepsUserDefined(damaged);
  }
}

TEST(OlepsReaderTest, LimitsValuesSharingText) {
  constexpr uint32_t kCount = 50;
  OlepsBuilder set(uint16_t{65001});
  std::vector<std::string> names;
  for (uint32_t i = 0; i < kCount; ++i) names.push_back("p" + std::to_string(i));
  std::vector<std::pair<uint32_t, std::string_view>> dictionary;
  for (uint32_t i = 0; i < kCount; ++i) dictionary.emplace_back(i + 2, names[i]);
  set.AddNames(dictionary);
  set.AddText(2, std::string(20000, 'x'));
  for (uint32_t i = 1; i < kCount; ++i) set.AddRaw(i + 2, {});
  auto data = set.Build();
  // Point every property at the value of the first one.
  const std::size_t index = 48 + 8;  // code page, dictionary, values
  for (uint32_t i = 1; i < kCount; ++i)
    for (std::size_t b = 0; b < 4; ++b)
      data[index + (2 + i) * 8 + 4 + b] = data[index + 2 * 8 + 4 + b];

  std::size_t total = 0;
  for (const auto& [name, value] : ParseOlepsUserDefined(data))
    total += value.size();
  EXPECT_GE(total, 20000u);
  EXPECT_LE(total, 4 * data.size());
}

TEST(OlepsReaderTest, ReadsTypesAndFormulas) {
  OlepsBuilder set(uint16_t{65001});
  set.AddNames({{4, "Mass"}, {2, "Count"}, {3, "Ok"}, {5, "Blob"}});
  set.Add(2, 3, {7, 0, 0, 0});
  set.Add(3, 11, {0, 0});
  set.AddText(4, "12.5");
  set.AddText(0x01000004, "\"SW-Mass@part.SLDPRT\"");
  set.Add(5, 65, {1, 0, 0, 0, 7});
  const auto properties = ParseTypedOlepsUserDefined(set.Build());
  ASSERT_EQ(properties.size(), 4u);
  EXPECT_EQ(properties[0].name, "Mass");
  EXPECT_EQ(properties[0].type, PropertyType::kText);
  EXPECT_EQ(properties[0].raw_value, "12.5");
  EXPECT_EQ(properties[0].expression, "\"SW-Mass@part.SLDPRT\"");
  EXPECT_EQ(properties[1].value, PropertyValue(int64_t{7}));
  EXPECT_EQ(properties[1].stored_type, "i4");
  EXPECT_FALSE(properties[1].expression.has_value());
  EXPECT_EQ(properties[2].value, PropertyValue(false));
  EXPECT_EQ(properties[3].type, PropertyType::kUnknown);
  EXPECT_EQ(properties[3].stored_type, "blob");
}

}  // namespace
}  // namespace openswx::internal
