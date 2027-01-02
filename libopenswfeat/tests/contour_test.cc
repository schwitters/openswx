// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/contour_selection.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kSketch = 30;
constexpr uint32_t kNewForm = 0xffffffff;
constexpr const char* kChooserClass = "moContourChooser_c";

/// How the fields in front of the selection are stored.
enum class PlacementForm { kShort, kLong };

class ContourWriter : public SketchWriter {
 public:
  // A square with the curve numbers 11 to 14 and a circle with 15.
  ContourWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moProfileFeature_c", kSketch, "Sketch1");
    Count(5);
    Point(0, 0);
    Point(4, 0);
    Point(4, 4);
    Point(0, 4);
    Point(1, 1);
    Count(4);
    Line(0, 1, {.curve_number = 11});
    Line(1, 2, {.curve_number = 12});
    Line(2, 3, {.curve_number = 13});
    Line(3, 0, {.curve_number = 14});
    Count(1);
    Arc({.start = 0, .end = 0, .center = 4}, {.curve_number = 15});
  }

  // Replaces what the placement of the base class has behind its number one.
  void PlacementOf(PlacementForm placement_form = PlacementForm::kShort,
                   uint32_t form_number = kNewForm) {
    constexpr std::size_t kBehindOne = 71;
    Placement(2, {}, {0, 0, -5});
    out.resize(out.size() - kBehindOne);
    out.push_back(0);
    if (placement_form == PlacementForm::kLong) {
      AppendU16(out, 1);
      out.push_back(0);
      AppendZeros(out, 32);
      out.push_back(0);
    } else {
      AppendU16(out, 0);
    }
    AppendU32(out, 4);
    AppendU32(out, form_number);
    AppendU32(out, 0);
    AppendU32(out, 105);
    AppendU16(out, 3);
  }
  void Chooser(uint32_t areas) {
    Object(kChooserClass);
    AppendU16(out, areas);
  }
  // Each edge has the curve of the previous one, that of the next one and its
  // own one.
  void Area(const std::vector<std::array<uint32_t, 3>>& edges,
            uint32_t sketch = kSketch, uint32_t boxes = 1) {
    Object("moOneContour_c");
    AppendU16(out, edges.size());
    for (const auto& edge : edges) Edge(edge, sketch);
    AppendU16(out, boxes);
    Object("moBBoxCenterData_c");
    AppendU32(out, 1);
    AppendZeros(out, 24);
    AppendU32(out, 0);  // the number -1
    AppendU32(out, 0xbff00000);
    AppendU32(out, 1);
    ObjectNumber();
    AppendU16(out, 1);
    AppendZeros(out, 18);
  }
  void Arrays(uint32_t count) {
    AppendU32(out, 1);
    ObjectNumber();
    AppendU32(out, 0);
    AppendU32(out, count > 0 ? 2 : 1);
    AppendU16(out, count);
  }
  void Array(const std::vector<std::vector<uint32_t>>& chains) {
    Object("suObArray");
    AppendU16(out, chains.size());
    for (std::size_t i = 0; i < chains.size(); ++i) {
      Object("moSketchChain_c");
      AppendU16(out, chains[i].size());
      for (const uint32_t curve : chains[i]) AppendU32(out, curve);
      AppendU32(out, 1);
      AppendU16(out, 0);
      AppendU32(out, 1);
      out.insert(out.end(), 12, 0xff);
      AppendU32(out, 5);
      AppendU32(out, 5);
      AppendText(out, "");
      AppendU16(out, 0);
      AppendU32(out, i + 1);
      AppendZeros(out, 20);
    }
  }

  /// Large files need 32 bits for the numbers of objects.
  bool has_long_numbers = false;

 private:
  void ObjectNumber() {
    if (has_long_numbers) {
      AppendU16(out, 0x7fff);
      AppendU32(out, 0x8123);
    } else {
      AppendU16(out, 0x123);
    }
  }
  void Entry(const std::string& class_name, uint32_t sketch,
             const std::vector<uint32_t>& numbers) {
    Object(class_name);
    AppendU16(out, 0);
    Tag(kFeatureTag);
    AppendU16(out, 7);
    AppendU32(out, sketch);
    AppendU32(out, 0x6b33861f);
    for (const uint32_t number : numbers) AppendU32(out, number);
  }
  void Edge(const std::array<uint32_t, 3>& curves, uint32_t sketch) {
    Tag(kOtherTag);
    AppendU32(out, 1);
    AppendU32(out, 0);
    AppendU32(out, 5);
    AppendU32(out, 0x304);
    AppendU32(out, 0);
    for (int i = 0; i < 2; ++i)
      out.insert(out.end(), {0x7d, 0xc3, 0x94, 0x25, 0xad, 0x49, 0xb2, 0x54});
    AppendU16(out, 0);
    Entry("moSimpleSurfIdRep_c", sketch, {0});
    AppendU16(out, 0);
    for (const uint32_t curve : curves)
      Entry("moSegmLeftTrimEdgeIdRep_c", sketch, {curve, 0});
    AppendZeros(out, 12);
  }
};

ContourSelection Read(ContourWriter in) {
  AppendZeros(in.out, 60);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || stream->features.size() != 2 || !stream->features[1].sketch) {
    ADD_FAILURE() << "The stream must have a folder and a sketch";
    return {};
  }
  EXPECT_TRUE(stream->features[1].sketch->placement);
  return stream->features[1].sketch->selection;
}

ContourSelection Contours(std::vector<SelectedContour> contours) {
  return {ContourSelectionType::kContours, std::move(contours)};
}

const ContourSelection kWhole{ContourSelectionType::kWholeSketch, {}};
const ContourSelection kUnknown{};

TEST(ContourTest, SketchWithoutSelectionIsUsedAsAWhole) {
  ContourWriter in;
  in.PlacementOf();
  EXPECT_EQ(Read(in), kWhole);

  // The class is known, but not used here.
  AppendU16(in.out, 0);
  in.Object(kChooserClass);
  EXPECT_EQ(Read(in), kWhole);
}

TEST(ContourTest, OlderFieldsWithoutObjectMeanTheWholeSketch) {
  constexpr uint32_t kOlderForm = 0xfffffff9;
  ContourWriter in;
  in.PlacementOf(PlacementForm::kShort, kOlderForm);
  AppendU16(in.out, 0);
  in.Object(kChooserClass);
  EXPECT_EQ(Read(in), kWhole);

  ContourWriter other;
  other.PlacementOf(PlacementForm::kShort, kOlderForm);
  other.Chooser(0);
  other.Arrays(1);
  other.Array({{15}});
  EXPECT_EQ(Read(other), kUnknown);
}

TEST(ContourTest, EmptySelectionMeansTheWholeSketch) {
  ContourWriter in;
  in.PlacementOf();
  in.Chooser(0);
  in.Arrays(0);
  EXPECT_EQ(Read(in), kWhole);
}

TEST(ContourTest, ReadsChains) {
  for (const auto form : {PlacementForm::kShort, PlacementForm::kLong}) {
    ContourWriter in;
    in.PlacementOf(form);
    in.Chooser(0);
    in.Arrays(2);
    in.Array({{12, 13, 14, 11}, {15}});
    in.Array({{11}});
    EXPECT_EQ(Read(in), Contours({{{1, 2, 3, 0}}, {{4}}, {{0}}}));
  }
}

TEST(ContourTest, ReadsAreas) {
  ContourWriter in;
  in.PlacementOf();
  in.Chooser(2);
  in.Area(
      {{11, 13, 12}, {12, 14, 13}, {13, 11, 14}, {14, 12, 11}, {15, 15, 15}});
  in.Area({{15, 15, 15}});
  in.Arrays(0);
  EXPECT_EQ(Read(in), Contours({{{1, 2, 3, 0, 4}}, {{4}}}));
}

TEST(ContourTest, ReadsAreasAndChainsTogether) {
  ContourWriter in;
  in.has_long_numbers = true;
  in.PlacementOf(PlacementForm::kLong);
  in.Chooser(1);
  in.Area({{15, 15, 15}});
  in.Arrays(1);
  in.Array({{11, 12, 13, 14}});
  EXPECT_EQ(Read(in), Contours({{{4}}, {{0, 1, 2, 3}}}));
}

TEST(ContourTest, CurveThatIsNotThereMakesTheSelectionUnknown) {
  for (const uint32_t curve : {0U, 99U}) {
    ContourWriter in;
    in.PlacementOf();
    in.Chooser(0);
    in.Arrays(1);
    in.Array({{15}, {11, curve}});
    EXPECT_EQ(Read(in), kUnknown);
  }
}

TEST(ContourTest, NumberOfSeveralCurvesMakesTheSelectionUnknown) {
  ContourWriter in;
  in.Count(1);
  in.Line(0, 2, {.curve_number = 11});
  in.PlacementOf();
  in.Chooser(0);
  in.Arrays(1);
  in.Array({{11}});
  EXPECT_EQ(Read(in), kUnknown);
}

TEST(ContourTest, EdgeOfAnotherSketchMakesTheSelectionUnknown) {
  ContourWriter in;
  in.PlacementOf();
  in.Chooser(1);
  in.Area({{15, 15, 15}}, kSketch + 1);
  in.Arrays(0);
  EXPECT_EQ(Read(in), kUnknown);
}

TEST(ContourTest, DamagedFieldsMakeTheSelectionUnknown) {
  ContourWriter other_object;
  other_object.PlacementOf();
  other_object.Object("moOther_c");
  other_object.Object(kChooserClass);
  EXPECT_EQ(Read(other_object), kUnknown);

  ContourWriter without_edges;
  without_edges.PlacementOf();
  without_edges.Chooser(1);
  without_edges.Area({});
  without_edges.Arrays(0);
  EXPECT_EQ(Read(without_edges), kUnknown);

  ContourWriter without_box;
  without_box.PlacementOf();
  without_box.Chooser(1);
  without_box.Area({{15, 15, 15}}, kSketch, 0);
  without_box.Arrays(0);
  EXPECT_EQ(Read(without_box), kUnknown);

  ContourWriter without_chains;
  without_chains.PlacementOf();
  without_chains.Chooser(0);
  without_chains.Arrays(1);
  without_chains.Array({{}});
  EXPECT_EQ(Read(without_chains), kUnknown);
}

TEST(ContourTest, EndOfTheDataMakesTheSelectionUnknown) {
  ContourWriter in;
  in.PlacementOf();
  in.Chooser(1);
  const std::size_t begin = in.out.size();
  in.Area({{15, 15, 15}});
  in.Arrays(1);
  in.Array({{11, 12, 13, 14}});
  for (std::size_t size = begin; size < in.out.size(); ++size) {
    const Bytes part(in.out.begin(),
                     in.out.begin() + static_cast<std::ptrdiff_t>(size));
    const auto stream = internal::ReadFeatureStream(part);
    ASSERT_TRUE(stream && stream->features[1].sketch);
    EXPECT_EQ(stream->features[1].sketch->selection, kUnknown) << size;
  }
}

// Each use of a sketch has its own selection.
TEST(ContourTest, FurtherUseHasItsOwnSelection) {
  constexpr uint32_t kUse = 31, kNumberOfSketch = 104;
  ContourWriter in;
  in.PlacementOf();
  AppendU16(in.out, 0);
  in.FurtherUse("moProfileFeature_c", kUse, "Sketch1<2>", 1, kNumberOfSketch);
  in.Chooser(0);
  in.Arrays(1);
  in.Array({{15}});
  AppendZeros(in.out, 60);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 3);
  ASSERT_TRUE(stream->features[1].sketch);
  EXPECT_EQ(stream->features[1].sketch->selection, kWhole);
  ASSERT_TRUE(stream->features[2].sketch);
  EXPECT_EQ(stream->features[2].sketch->selection, Contours({{{4}}}));
}

TEST(ContourTest, NamesTheTypes) {
  EXPECT_STREQ(ToString(ContourSelectionType::kUnknown), "unknown");
  EXPECT_STREQ(ToString(ContourSelectionType::kWholeSketch), "whole sketch");
  EXPECT_STREQ(ToString(ContourSelectionType::kContours), "contours");
}

}  // namespace
}  // namespace openswfeat
