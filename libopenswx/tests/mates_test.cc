// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswx/mates.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mate_faces.h"
#include "modern_file_builder.h"

namespace openswx {
namespace {
using test::AppendAll;
using test::AppendU16;
using test::AppendU32;
using test::Bytes;
using Names = std::vector<std::vector<std::string>>;

// The three layouts of a mate.
enum class Layout { k2005, k2010, k2020 };

struct Class {
  std::string declared;  // or else
  uint32_t number = 0;
};

void AppendZeros(Bytes& out, std::size_t count) {
  out.insert(out.end(), count, uint8_t{0});
}
void AppendDeclaration(Bytes& out, std::string_view name) {
  AppendU32(out, 0x0001ffff);
  AppendU16(out, name.size());
  out.insert(out.end(), name.begin(), name.end());
}
void AppendClass(Bytes& out, const Class& value) {
  if (value.declared.empty())
    AppendU16(out, 0x8000 | value.number);
  else
    AppendDeclaration(out, value.declared);
}
void AppendText(Bytes& out, std::string_view text) {
  AppendAll(out, {0xff, 0xfe, 0xff, static_cast<uint8_t>(text.size())});
  for (const char ch : text) AppendU16(out, static_cast<uint8_t>(ch));
}

struct Side {
  std::string component;
  std::string faces;  // or else
  uint32_t feature = 0;
  std::string feature_name;
};

struct MateData {
  Class type;
  std::string name;
  uint32_t id = 0;
  bool suppressed = false;
  uint32_t alignment = 1;
  std::vector<std::string> components;
  std::optional<double> value;
  std::vector<Side> sides = {};
  Class name_class{"", 5};
  // Numbers of the selected features, or 0 for a face.
  std::vector<uint32_t> selected = {};
  uint32_t operands = 2;
  Class tolerance_class;
  uint32_t tolerance_kind = 0;
  double upper = 0, lower = 0;  // deviations
};

void AppendF64(Bytes& out, double value) {
  const auto bits = std::bit_cast<uint64_t>(value);
  AppendU32(out, static_cast<uint32_t>(bits));
  AppendU32(out, static_cast<uint32_t>(bits >> 32));
}

void AppendSelected(Bytes& out, uint32_t feature, Layout layout) {
  constexpr uint32_t kVersion = 18000, kTime = 0x68f1769b;
  out.push_back(1);
  out.insert(out.end(), 16, uint8_t{0xff});
  AppendZeros(out, 20);
  if (layout == Layout::k2020) AppendU32(out, kVersion);
  AppendU32(out, feature == 0 ? 0x81490000 : feature);
  AppendU32(out, feature == 0 ? 1 : kTime);
}

void AppendMate(Bytes& out, const MateData& mate, Layout layout) {
  AppendClass(out, mate.type);
  AppendClass(out, mate.name_class);
  AppendText(out, mate.name);
  const auto start = out.size();
  const auto fill = [&](std::size_t offset) {
    AppendZeros(out, start + offset - out.size());
  };
  AppendAll(out, {0, 1, 0, 0, 0, 0, 0, 0x40});
  AppendU32(out, mate.id);
  std::size_t flag = 24, head = 139;
  if (layout == Layout::k2010) flag = 28, head = 143;
  if (layout == Layout::k2020) {
    flag = 32, head = 163;
    fill(16);
    AppendAll(out, {0xff, 0xfe, 0xff, 0});
  }
  fill(flag);
  AppendU32(out, mate.suppressed ? 1 : 0);
  fill(flag + 8);
  AppendU32(out, 101);
  fill(head);
  AppendU16(out, mate.alignment);
  out.push_back(1);
  AppendZeros(out, layout == Layout::k2020 ? 2 : 4);
  AppendU32(out, mate.operands);
  if (layout == Layout::k2020) AppendZeros(out, 4);
  AppendU16(out, 0x8009);
  AppendZeros(out, 20);
  for (const auto& component : mate.components) {
    AppendText(out, component);
    AppendZeros(out, 9);
  }
  for (const auto& side : mate.sides) {
    AppendU32(out, 0xffffffff);
    AppendU32(out, side.feature);
    AppendU32(out, 0);
    if (!side.faces.empty()) AppendText(out, side.faces);
    AppendU32(out, 1);
    AppendText(out, side.component);
    AppendZeros(out, 46);
    if (!side.feature_name.empty())
      AppendText(out, side.feature_name + "@" + side.component);
    AppendZeros(out, 9);
  }
  for (const auto feature : mate.selected) AppendSelected(out, feature, layout);
  if (mate.value) {
    AppendU16(out, 0x800b);
    AppendU16(out, 0x8005);
    AppendText(out, "D1");
    AppendAll(out, {0, 0, 0, 0, 0, 0, 0, 0x40});
    AppendU32(out, 0xffffffff);
    AppendZeros(out, layout == Layout::k2005 ? 2 : layout == Layout::k2010 ? 6
                                                                           : 4);
    if (layout == Layout::k2020) {
      AppendAll(out, {0xff, 0xfe, 0xff, 0});
      AppendZeros(out, 2);
    }
    AppendF64(out, *mate.value);
    out.push_back(0);
    if (mate.tolerance_kind != 0) {
      AppendClass(out, mate.tolerance_class);
      AppendU32(out, mate.tolerance_kind);
      AppendU32(out, 0);
      AppendF64(out, mate.upper);
      AppendF64(out, mate.lower);
    }
  }
  AppendZeros(out, 30);
}

Bytes MakeList(const std::vector<MateData>& mates, Layout layout,
               uint32_t first_class = 3000) {
  Bytes out;
  if (layout == Layout::k2020) AppendU32(out, first_class);
  AppendU16(out, mates.size());
  for (const auto& mate : mates) AppendMate(out, mate, layout);
  return out;
}

std::vector<Mate> Parse(const Bytes& data) {
  const auto result = ParseMates(data);
  EXPECT_TRUE(result.ok()) << result.error();
  return result.ok() ? result.value() : std::vector<Mate>{};
}

TEST(MatesTest, ReadsEveryLayout) {
  for (const auto layout : {Layout::k2005, Layout::k2010, Layout::k2020}) {
    SCOPED_TRACE(static_cast<int>(layout));
    const auto mates = Parse(MakeList(
        {{{"moMateCoincident"}, "Coincident1", 20, false, 2, {}, {}},
         {{"moMateDistanceDim_c"}, "Distance1", 21, true, 1, {}, 0.025},
         {{"", 3000}, "Coincident2", 22, true, 0, {}, {}}},
        layout));
    ASSERT_EQ(mates.size(), 3u);
    EXPECT_EQ(mates[0].id, 20u);
    EXPECT_EQ(mates[0].name, "Coincident1");
    EXPECT_EQ(mates[0].type, MateType::kCoincident);
    EXPECT_EQ(mates[0].class_name, "moMateCoincident");
    EXPECT_EQ(mates[0].suppressed, false);
    EXPECT_EQ(mates[0].alignment, MateAlignment::kAntiAligned);
    EXPECT_FALSE(mates[0].value);
    EXPECT_EQ(mates[1].type, MateType::kDistance);
    EXPECT_FALSE(mates[1].has_limits);
    EXPECT_EQ(mates[1].suppressed, true);
    EXPECT_EQ(mates[1].alignment, MateAlignment::kAligned);
    EXPECT_EQ(mates[1].value, 0.025);
    EXPECT_EQ(mates[2].type, MateType::kCoincident);
    EXPECT_EQ(mates[2].alignment, MateAlignment::kNone);
  }
}

TEST(MatesTest, ReadsComponentPaths) {
  const auto mates = Parse(MakeList(
      {{{"moMateConcentric"},
        "Concentric1",
        7,
        false,
        1,
        {"block-1@top", "Front Plane@block-1@top", "sub-2@top/pin-1-3@sub",
         "Origin", "no-number@top"},
        {}}},
      Layout::k2020));
  ASSERT_EQ(mates.size(), 1u);
  EXPECT_EQ(mates[0].components, (Names{{"block-1"}, {"sub-2", "pin-1-3"}}));
}

std::vector<MateReference> ReadSides(const std::vector<Side>& sides,
                                     Layout layout = Layout::k2020) {
  MateData mate{{"moMateCoincident"}, "Coincident1", 7, false, 1, {}, {}};
  mate.sides = sides;
  const auto mates = Parse(MakeList({mate}, layout));
  return mates.size() == 1 ? mates[0].references
                           : std::vector<MateReference>{};
}

TEST(MateReferenceTest, ReadsFaces) {
  const std::vector<std::string> block{"block-1"}, pin{"sub-2", "pin-1"};
  for (const auto layout : {Layout::k2010, Layout::k2020}) {
    const auto references = ReadSides(
        {{"block-1@top", "moEndFaceSurfIdRep_c,32,1,0, \n"},
         {"sub-2@top/pin-1@sub",
          "moFromSktEnt3IntSurfIdRep_c,40,5,-1,0, \n"
          "moLPatternSurfIdRep_c,50,2,0,<moDerivedSurfIdRep_c,41,"
          "<moFromSktEntSurfIdRep_c,32,7>>, \n"}},
        layout);
    ASSERT_EQ(references.size(), 2u);
    EXPECT_EQ(references[0],
              (MateReference{
                  block, {{{"moEndFaceSurfIdRep_c", 32, {1, 0}}}}, {}, ""}));
    EXPECT_EQ(references[1],
              (MateReference{
                  pin,
                  {{{"moFromSktEnt3IntSurfIdRep_c", 40, {5, 0xffffffff, 0}}},
                   {{"moLPatternSurfIdRep_c", 50, {2, 0}},
                    {"moDerivedSurfIdRep_c", 41, {}},
                    {"moFromSktEntSurfIdRep_c", 32, {7}}}},
                  {},
                  ""}));
  }
}

TEST(MateReferenceTest, ReadsFeatures) {
  const std::vector<std::string> block{"block-1"};
  const auto references =
      ReadSides({{"block-1@top", "", 2, "Front Plane"},
                 {"block-1@top", "", 175},
                 {"block-1@top", "", 0},  // the component as a whole
                 {"block-1@top", "", 0xffffffff}});
  ASSERT_EQ(references.size(), 4u);
  EXPECT_EQ(references[0], (MateReference{block, {}, 2, "Front Plane"}));
  EXPECT_EQ(references[1], (MateReference{block, {}, 175, ""}));
  EXPECT_EQ(references[2], (MateReference{block, {}, {}, ""}));
  EXPECT_EQ(references[3], (MateReference{block, {}, {}, ""}));
}

TEST(MateReferenceTest, UnknownFacesAreLeftOut) {
  for (const std::string text :
       {"moEndFaceSurfIdRep_c,32,1,0", "moEndFaceSurfIdRep_c, \n", ", \n",
        "32,1,0, \n", "moEndFaceSurfIdRep_c,x, \n",
        "moEndFaceSurfIdRep_c,32,1x, \n", "moEndFaceSurfIdRep_c,32,,0, \n",
        "moEndFaceSurfIdRep_c,32,99999999999, \n",
        "moShellSurfIdRep_c,1,<moEndFaceSurfIdRep_c,32,1,0, \n",
        "moShellSurfIdRep_c,1,<>, \n", "moShellSurfIdRep_c,1,<, \n",
        "moEndFaceSurfIdRep_c,32,1,0, \nother, \n", "moOther,32,1, \n"}) {
    const auto references = ReadSides({{"block-1@top", text}});
    ASSERT_EQ(references.size(), 1u) << text;
    EXPECT_TRUE(references[0].faces.empty()) << text;
    EXPECT_FALSE(references[0].feature_id) << text;
  }
}

MateData OwnSideMate(const Side& side, std::vector<uint32_t> selected) {
  MateData mate{{"moMateCoincident"}, "Coincident1", 7, false, 1, {}, {}};
  mate.sides = {side};
  mate.selected = std::move(selected);
  return mate;
}
const Side kFaceSide{"block-1@top", "moEndFaceSurfIdRep_c,32,1,0, \n"};
const Side kPlaneSide{"block-1@top", "", 2, "Front Plane"};

TEST(MateReferenceTest, FindsTheSideOfTheAssembly) {
  struct Case {
    Side side;
    std::vector<uint32_t> selected;
    std::size_t own;
    uint32_t feature;
  };
  for (const auto layout : {Layout::k2010, Layout::k2020})
    for (const auto& value : std::vector<Case>{{kFaceSide, {0, 3}, 1, 3},
                                               {kFaceSide, {3, 0}, 0, 3},
                                               {kPlaneSide, {2, 4}, 1, 4},
                                               {kPlaneSide, {4, 2}, 0, 4},
                                               {kPlaneSide, {2, 2}, 1, 2}}) {
      const auto mates =
          Parse(MakeList({OwnSideMate(value.side, value.selected)}, layout));
      ASSERT_EQ(mates.size(), 1u);
      const auto& references = mates[0].references;
      ASSERT_EQ(references.size(), 2u);
      EXPECT_EQ(references[value.own],
                (MateReference{{}, {}, value.feature, ""}));
      EXPECT_EQ(references[1 - value.own].component, Names{{"block-1"}}[0]);
      EXPECT_EQ(mates[0].components, (Names{{"block-1"}}));
    }
}

TEST(MateReferenceTest, IgnoresTheDimensionOfTheMate) {
  auto mate = OwnSideMate(kFaceSide, {0, 3, 0});
  mate.type = {"moMateDistanceDim_c"};
  mate.value = 0.025;
  auto mates = Parse(MakeList({mate}, Layout::k2020));
  ASSERT_EQ(mates.size(), 1u);
  ASSERT_EQ(mates[0].references.size(), 2u);
  EXPECT_EQ(mates[0].references[1].feature_id, 3u);
  mate.value.reset();
  mates = Parse(MakeList({mate}, Layout::k2020));
  ASSERT_EQ(mates.size(), 1u);
  EXPECT_EQ(mates[0].references.size(), 1u);
}

TEST(MateReferenceTest, UncertainSideOfTheAssemblyIsMissing) {
  const Side whole{"block-1@top", ""};
  for (const auto& mate :
       {OwnSideMate(kFaceSide, {}), OwnSideMate(kFaceSide, {3}),
        OwnSideMate(kFaceSide, {0, 0}), OwnSideMate(kFaceSide, {3, 4}),
        OwnSideMate(kFaceSide, {0, 3, 4}), OwnSideMate(kPlaneSide, {0, 2}),
        OwnSideMate(kPlaneSide, {3, 4}), OwnSideMate(whole, {0, 3})}) {
    const auto mates = Parse(MakeList({mate}, Layout::k2020));
    ASSERT_EQ(mates.size(), 1u);
    EXPECT_EQ(mates[0].references.size(), 1u);
  }
}

TEST(MateReferenceTest, NamesTheFeatureOfTheAssembly) {
  Bytes tree;
  const auto append = [&](uint32_t id, std::string_view name) {
    AppendText(tree, name);
    AppendAll(tree, {0, 1, 0, 0, 0, 0, 0, 0x40});
    AppendU32(tree, id);
    AppendZeros(tree, 30);
  };
  append(3, "Front Plane");
  append(3, "Front Plane");
  append(4, "Top Plane");
  append(4, "Other");
  const auto list = MakeList({OwnSideMate(kFaceSide, {0, 3}),
                              OwnSideMate(kFaceSide, {0, 4}),
                              OwnSideMate(kFaceSide, {0, 5})},
                             Layout::k2020);
  const auto file =
      test::MakeModernFile({{"Contents/Config-0-MatesList", list},
                            {"Contents/Config-0-ResolvedFeatures", tree}});
  const auto inspection = InspectContainer(std::span<const uint8_t>(file));
  ASSERT_TRUE(inspection.ok()) << inspection.error();
  const auto mates = ReadMates(inspection.value(), 0);
  ASSERT_TRUE(mates.ok()) << mates.error();
  ASSERT_EQ(mates.value().size(), 3u);
  const std::vector<std::string> names{"Front Plane", "", ""};
  for (std::size_t i = 0; i < names.size(); ++i) {
    const auto& references = mates.value()[i].references;
    ASSERT_EQ(references.size(), 2u);
    EXPECT_EQ(references[1].feature_name, names[i]);
    EXPECT_EQ(references[1].feature_id, 3 + i);
  }
}

TEST(MateReferenceTest, LimitsTheDepthOfAFace) {
  const auto nested = [](std::size_t depth) {
    std::string text;
    for (std::size_t i = 0; i < depth; ++i) text += "moShellSurfIdRep_c,1,<";
    return text + "moEndFaceSurfIdRep_c,1,1,0" + std::string(depth, '>') +
           ", \n";
  };
  const auto faces = internal::ParseMateFaces(nested(5));
  ASSERT_TRUE(faces);
  EXPECT_EQ(faces->front().size(), 6u);
  EXPECT_FALSE(internal::ParseMateFaces(nested(100000)));
  EXPECT_FALSE(internal::ParseMateFaces(""));
}

TEST(MatesTest, ReadsLimits) {
  MateData distance{{"moMateLimitDistanceDim_c"}, "Distance1", 7, false, 1,
                    {}, 0.5};
  distance.tolerance_class = {"moDimTolerance_c"};
  distance.tolerance_kind = 3;
  distance.upper = 0.25;
  distance.lower = -0.125;
  MateData angle = distance;
  angle.type = {"moMateLimitPlanarAngleDim_c"};
  angle.id = 8;
  angle.tolerance_class = {"", 12};
  MateData other = angle;  // another kind of tolerance
  other.type = {"", 3000};
  other.id = 9;
  other.tolerance_kind = 2;
  for (const auto layout : {Layout::k2005, Layout::k2010, Layout::k2020}) {
    SCOPED_TRACE(static_cast<int>(layout));
    const auto mates = Parse(MakeList({distance, angle, other}, layout));
    ASSERT_EQ(mates.size(), 3u);
    EXPECT_EQ(mates[0].type, MateType::kDistance);
    EXPECT_EQ(mates[1].type, MateType::kAngle);
    for (const std::size_t i : {0u, 1u}) {
      EXPECT_TRUE(mates[i].has_limits);
      EXPECT_EQ(mates[i].value, 0.5);
      EXPECT_EQ(mates[i].minimum, 0.375);
      EXPECT_EQ(mates[i].maximum, 0.75);
    }
    EXPECT_FALSE(mates[2].minimum);
    EXPECT_FALSE(mates[2].maximum);
  }
}

TEST(MatesTest, OmitsToleranceOfPlainMate) {
  MateData mate{{"moMateDistanceDim_c"}, "Distance1", 7, false, 1, {}, 0.5};
  mate.tolerance_class = {"moDimTolerance_c"};
  mate.tolerance_kind = 3;
  mate.upper = 0.25;
  const auto mates = Parse(MakeList({mate}, Layout::k2020));
  ASSERT_EQ(mates.size(), 1u);
  EXPECT_FALSE(mates[0].has_limits);
  EXPECT_FALSE(mates[0].minimum);
}

TEST(MatesTest, LeavesAmbiguousClassUnknown) {
  // The number can belong to the second or to the third class.
  const auto mates = Parse(MakeList({{{"moMateCoincident"}, "A", 1},
                                     {{"moMateConcentric"}, "B", 2},
                                     {{"moMateParallel"}, "C", 3},
                                     {{"", 3050}, "D", 4},
                                     {{"", 3000}, "E", 5}},
                                    Layout::k2020));
  ASSERT_EQ(mates.size(), 5u);
  EXPECT_EQ(mates[3].type, MateType::kUnknown);
  EXPECT_EQ(mates[3].class_name, "");
  EXPECT_EQ(mates[4].type, MateType::kCoincident);
}

TEST(MatesTest, UsesDimensionToFindClass) {
  // As above, but only one of the classes has a dimension.
  const auto mates = Parse(
      MakeList({{{"moMateCoincident"}, "A", 1},
                {{"moMateDistanceDim_c"}, "B", 2, false, 1, {}, 0.1},
                {{"moMateParallel"}, "C", 3},
                {{"", 3050}, "D", 4, false, 1, {}, 0.2}},
               Layout::k2020));
  ASSERT_EQ(mates.size(), 4u);
  EXPECT_EQ(mates[3].type, MateType::kDistance);
}

TEST(MatesTest, KeepsUnknownClassName) {
  const auto mates =
      Parse(MakeList({{{"moMateGearDim_c"}, "Gear1", 1}}, Layout::k2020));
  ASSERT_EQ(mates.size(), 1u);
  EXPECT_EQ(mates[0].type, MateType::kUnknown);
  EXPECT_EQ(mates[0].class_name, "moMateGearDim_c");
}

TEST(MatesTest, OmitsPartsOfInPlaceMate) {
  auto data = MakeList({{{"moMateInPlace"}, "InPlace1", 13},
                        {{"moMateCoincident"}, "A", 10},
                        {{"", 3002}, "B", 11},
                        {{"", 3002}, "C", 12},
                        {{"moMateParallel"}, "Parallel1", 14}},
                       Layout::k2020);
  data[4] = 2;  // the parts are not counted
  const auto mates = Parse(data);
  ASSERT_EQ(mates.size(), 2u);
  EXPECT_EQ(mates[0].type, MateType::kInPlace);
  EXPECT_EQ(mates[1].name, "Parallel1");
}

TEST(MatesTest, OmitsValuesAtUnknownPlaces) {
  MateData mate{{"moMateDistanceDim_c"}, "Distance1", 7, false, 1, {}, 0.1};
  mate.operands = 100;
  auto mates = Parse(MakeList({mate}, Layout::k2020));
  ASSERT_EQ(mates.size(), 1u);
  EXPECT_FALSE(mates[0].alignment);
  EXPECT_EQ(mates[0].value, 0.1);

  // Without the word that confirms the layout.
  auto data = MakeList({mate}, Layout::k2010);
  const auto word = std::find(data.begin(), data.end(), uint8_t{101});
  ASSERT_NE(word, data.end());
  // The first 101 can be a letter of the class name.
  for (auto it = word; it != data.end(); ++it)
    if (*it == 101 && it - data.begin() > 60) *it = 0;
  mates = Parse(data);
  ASSERT_EQ(mates.size(), 1u);
  EXPECT_FALSE(mates[0].suppressed);
  EXPECT_FALSE(mates[0].value);
}

TEST(MatesTest, ReadsEmptyLists) {
  EXPECT_TRUE(Parse({0, 0}).empty());
  EXPECT_TRUE(Parse({1, 2, 0, 0, 0, 0}).empty());
}

TEST(MatesTest, RejectsIncompleteLists) {
  EXPECT_FALSE(ParseMates(Bytes{}).ok());
  EXPECT_FALSE(ParseMates(Bytes{1, 0, 0}).ok());
  auto data = MakeList({{{"moMateCoincident"}, "A", 1}}, Layout::k2020);
  data[4] = 2;
  const auto result = ParseMates(data);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().find("2 entries"), std::string::npos);
}

TEST(MatesTest, SurvivesDamagedLists) {
  const auto data = MakeList(
      {{{"moMateCoincident"}, "A", 1, false, 1, {"a-1@t", "b-1@t"}},
       {{"moMateDistanceDim_c"}, "B", 2, false, 1, {"a-1@t"}, 0.1},
       {{"", 3000}, "C", 3}},
      Layout::k2020);
  for (std::size_t size = 0; size < data.size(); ++size)
    (void)ParseMates(std::span(data).first(size));
  for (std::size_t at = 0; at < data.size(); ++at)
    for (const uint8_t value : {0x00, 0x7f, 0x80, 0xff}) {
      auto damaged = data;
      damaged[at] = value;
      (void)ParseMates(damaged);
    }
}

TEST(MatesTest, ReadsListOfConfiguration) {
  const auto file = test::MakeModernFile(
      {{"Contents/Config-0-MatesList",
        MakeList({{{"moMateParallel"}, "A", 1}}, Layout::k2020)},
       {"Contents/Config-3-MatesList",
        MakeList({{{"moMateTangent"}, "B", 2}}, Layout::k2020)}});
  const auto inspection = InspectContainer(std::span<const uint8_t>(file));
  ASSERT_TRUE(inspection.ok()) << inspection.error();
  const auto mates = ReadMates(inspection.value(), 3);
  ASSERT_TRUE(mates.ok()) << mates.error();
  ASSERT_EQ(mates.value().size(), 1u);
  EXPECT_EQ(mates.value()[0].type, MateType::kTangent);
  EXPECT_STREQ(ToString(mates.value()[0].type), "tangent");
  EXPECT_FALSE(ReadMates(inspection.value(), 1).ok());
}
}  // namespace
}  // namespace openswx
