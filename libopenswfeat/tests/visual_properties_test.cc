// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "visual_properties.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "modern_file_builder.h"
#include "openswfeat/feature_tree.h"
#include "stream_writer.h"

namespace openswfeat::internal {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr Colour kOrange{255, 128, 0};
constexpr Colour kTeal{0, 128, 129};
constexpr VisualLayout kNewest{true, true, true, true, true};

struct Look {
  bool has_light = false;
  bool has_appearance = false;
};

// A stream "Contents/Config-N".
class ColourWriter : public ObjectWriter {
 public:
  explicit ColourWriter(const VisualLayout& layout = kNewest)
      : ObjectWriter(2), layout_(layout) {}

  void Visual(Colour colour, const Look& look = {}) {
    Object("moVisualProperties_c");
    out.insert(out.end(), {colour.red, colour.green, colour.blue, 0});
    AppendZeros(out, 8);
    Text(0);
    Text(0);
    AppendZeros(out, 48);
    AppendU32(out, look.has_light ? 1 : 0);
    if (look.has_light) {
      Text(104);
      AppendZeros(out, layout_.has_long_light ? 46 : 42);
    } else {
      AppendZeros(out, 20);
    }
    Text(0);
    AppendZeros(out, 4);
    AppendU32(out, look.has_appearance ? 1 : 0);
    if (look.has_appearance) Appearance();
    Text(0);
    Text(layout_.has_second_number ? 8 : 4);
    Text(8);
    AppendZeros(out, layout_.has_end ? 24 : 20);
  }
  void Part(Colour colour) {
    Object("moPart_c");
    Visual(colour);
    Object("moUnitsTable_c");
    AppendZeros(out, 8);
  }
  // The number of colours that follow.
  void Features(uint32_t count, bool has_size = true) {
    Object("moTransRefPlaneData_c");
    AppendZeros(out, 24);
    out.push_back(has_size ? 1 : 0);
    if (has_size) AppendZeros(out, 80);
    AppendU32(out, 0);
    AppendU32(out, count);
  }
  void Feature(uint32_t id, Colour colour, const Look& look = {}) {
    AppendU32(out, id);
    Visual(colour, look);
  }

 private:
  // A text behind other fields.
  void Text(std::size_t size) {
    AppendZeros(out, size);
    AppendText(out, "x");
  }
  void Appearance() {
    for (const std::size_t size : {8, 81, 12}) Text(size);
    AppendZeros(out, 76);
    if (layout_.has_first_addition) {
      Text(0);
      AppendZeros(out, 4);
    }
    if (layout_.has_second_addition) {
      for (int i = 0; i < 3; ++i) Text(0);
      AppendZeros(out, 92);
    }
  }

  VisualLayout layout_;
};

using Colours = std::vector<FeatureColour>;

class FeatureColourTest : public testing::TestWithParam<VisualLayout> {};

TEST_P(FeatureColourTest, ReadsAllLayouts) {
  for (const bool has_size : {false, true}) {
    ColourWriter in(GetParam());
    in.Part(kTeal);
    in.Features(3, has_size);
    in.Feature(40, kOrange, {.has_light = true, .has_appearance = true});
    in.Feature(47, kTeal, {.has_appearance = true});
    in.Feature(54, kOrange);
    AppendZeros(in.out, 40);
    EXPECT_EQ(ReadFeatureColours(in.out), (Colours{{FeatureId{40}, kOrange},
                                                   {FeatureId{47}, kTeal},
                                                   {FeatureId{54}, kOrange}}));
  }
}
INSTANTIATE_TEST_SUITE_P(Layouts, FeatureColourTest,
                         testing::ValuesIn(VisualLayouts()));

TEST(FeatureColourTest, IsEmptyWithoutColours) {
  ColourWriter in;
  in.Part(kTeal);
  in.Features(0);
  AppendZeros(in.out, 40);
  EXPECT_EQ(ReadFeatureColours(in.out), Colours{});
}

TEST(FeatureColourTest, OtherFieldsCanFollow) {
  for (const auto& [first, second] :
       {std::pair{0U, 1U}, {1U, 0U}, {2U, 0U}, {0U, 2U}}) {
    ColourWriter in;
    in.Part(kTeal);
    in.Features(1);
    in.Feature(40, kOrange);
    AppendU32(in.out, first);
    AppendU32(in.out, second);
    AppendZeros(in.out, 8);
    EXPECT_EQ(ReadFeatureColours(in.out).has_value(), first < 2 && second < 2)
        << first << " " << second;
  }
}

TEST(FeatureColourTest, NeedsTheWholeList) {
  ColourWriter in;
  in.Part(kTeal);
  EXPECT_FALSE(ReadFeatureColours(in.out));
  in.Features(2);
  in.Feature(40, kOrange);
  const auto one = in.out;
  in.Feature(47, kTeal);
  AppendZeros(in.out, 16);
  ASSERT_TRUE(ReadFeatureColours(in.out));
  for (std::size_t size = 0; size < in.out.size(); ++size)
    EXPECT_FALSE(ReadFeatureColours(std::span(in.out).first(size))) << size;
  auto zeros = one;
  AppendZeros(zeros, 400);
  EXPECT_FALSE(ReadFeatureColours(zeros));
}

TEST(PartColourTest, IsTheFirstColour) {
  ColourWriter in;
  in.Part(kOrange);
  in.Features(1);
  in.Feature(40, kTeal);
  EXPECT_EQ(ReadPartColour(in.out), kOrange);
}

TEST(PartColourTest, NeedsItsPlace) {
  EXPECT_FALSE(ReadPartColour({}));
  ColourWriter in;
  in.Object("moPart_c");
  in.Object("moUnitsTable_c");
  in.Visual(kTeal);
  EXPECT_FALSE(ReadPartColour(in.out));
}

// The colours of the tree with the features 22 and 32, and the numbers of the
// configurations with unreadable ones.
struct TreeColours {
  std::optional<Colour> part;
  std::vector<std::optional<Colour>> features;
  std::vector<std::optional<uint32_t>> unreadable;
};
TreeColours ReadTree(const Bytes& configuration_data) {
  FeatureWriter features;
  features.Feature("moSensorFolder_c", 22, "Sensors");
  features.Feature("moExtrusion_c", 32, "Boss");
  const auto file = openswx::test::MakeModernFile(
      {{"_MO_VERSION_18000/History", {0}},
       {"Contents/CMgrHdr2", ConfigurationList({{"A", 0}})},
       {"Contents/Config-0", configuration_data},
       {"Contents/Config-0-ResolvedFeatures", features.out}});
  const auto inspection = openswx::InspectContainer(file);
  EXPECT_TRUE(inspection.ok());
  const auto tree = ReadFeatureTree(inspection.value());
  EXPECT_TRUE(tree.ok());
  TreeColours result;
  const auto& configuration = tree.value().configurations.at(0);
  result.part = configuration.colour;
  for (const auto& feature : configuration.features.value())
    result.features.push_back(feature.colour);
  for (const auto& limitation : tree.value().limitations)
    if (limitation.code == LimitationCode::kUnreadableColours)
      result.unreadable.push_back(limitation.configuration_index);
  return result;
}

TEST(TreeColourTest, BelongToTheirFeatures) {
  ColourWriter in;
  in.Part(kTeal);
  in.Features(2);
  in.Feature(32, kOrange);
  in.Feature(99, kTeal);  // not in the tree
  AppendZeros(in.out, 40);
  const auto colours = ReadTree(in.out);
  EXPECT_EQ(colours.part, kTeal);
  EXPECT_EQ(colours.features,
            (std::vector<std::optional<Colour>>{std::nullopt, kOrange}));
  EXPECT_TRUE(colours.unreadable.empty());
}

TEST(TreeColourTest, ReportsUnreadableOnes) {
  ColourWriter in;
  in.Part(kTeal);
  in.Features(2);
  in.Feature(32, kOrange);
  AppendZeros(in.out, 400);
  const auto colours = ReadTree(in.out);
  EXPECT_EQ(colours.part, kTeal);
  EXPECT_EQ(colours.features, (std::vector<std::optional<Colour>>(2)));
  EXPECT_EQ(colours.unreadable, (std::vector<std::optional<uint32_t>>{0}));
}

}  // namespace
}  // namespace openswfeat::internal
