// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/sheet_metal.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kBaseId = 32, kFirstBendId = 41, kSecondBendId = 42;
constexpr uint32_t kFeatureId = 50;
constexpr double kRightAngle = std::numbers::pi / 2;
constexpr uint8_t kTable = 0, kKFactor = 1, kAllowance = 2, kDeduction = 3;

const std::vector<StoredStep> kTop{{"moEndFace3IntSurfIdRep_c", 32, {1, 0, 0}}};
const std::vector<StoredStep> kLeft{
    {"moFromSktEnt3IntSurfIdRep_c", 32, {5, 0xffffffff, 0}}};
const StoredEdge kEdge{.faces = {kTop, kLeft}};

struct StoredBend {
  double radius = 0.0015;
  double factor = 0.42;
  double allowance = 0.0031;
  uint8_t type = kKFactor;
  /// Older files have less bytes in front of the texts.
  std::size_t gap = 62;
};

struct StoredRelief {
  uint32_t type = 0;
  bool uses_ratio = true;
  double ratio = 0.6;
  double width = 0.0011;
  double depth = 0.0013;
  bool rips_sheet = false;
};

struct StoredSheet {
  StoredBend bend;
  double thickness = 0.002;
  bool has_thickness_dimension = false;
  uint32_t has_relief = 1;
  uint32_t relief_type = 0;
  std::optional<double> ratio = 0.5;
  uint32_t follows_folder = 0;
};

struct StoredFlange {
  StoredBend bend;
  bool has_common_allowance = true;
  bool has_common_radius = true;
  bool has_common_relief = true;
  StoredRelief relief;
  double angle = kRightAngle;
  std::optional<double> offset = 0.004;
  bool has_offset = false;
  bool is_offset_reversed = false;
  bool is_length_reversed = false;
  uint32_t position = 1;
  uint32_t length_start = 1;
  bool trims_side_bends = false;
  uint32_t unknown = 0;
  std::optional<double> length = 0.02;
  std::string length_name = "D7";
  /// 20 without a length.
  std::size_t behind_numbers = 60;
  /// Older flanges do not have their own one.
  bool has_allowance = true;
  /// Of the vertex where it ends.
  std::optional<std::array<double, 3>> end_point;
  std::vector<StoredEdge> edges{kEdge};
};

/// An edge that is stored here or the number of one that is stored already.
using ChainEdge = std::variant<StoredEdge, uint32_t>;

struct StoredMiteredFlange {
  StoredBend bend;
  bool has_common_allowance = true;
  bool has_common_radius = true;
  bool has_common_relief = true;
  StoredRelief relief;
  /// Is there twice.
  std::optional<uint32_t> second_relief_type;
  double gap = 0.0005;
  uint32_t position = 0;
  uint32_t trims_side_bends = 0;
  double start_offset = 0.011;
  double end_offset = 0.013;
  /// Those of the dimensions if they differ.
  std::optional<double> other_start, other_end;
  /// Older files have no version in the references.
  bool has_version = true;
  std::vector<ChainEdge> edges{kEdge};
};

struct StoredHem {
  StoredBend bend;
  /// Zeros behind the radius if there are no dimensions of the allowance.
  std::optional<std::size_t> zeros_without_allowance;
  bool has_common_allowance = true;
  double angle = std::numbers::pi;
  bool is_reversed = false;
  uint32_t type = 1;
  uint32_t position = 0;
  std::optional<StoredRelief> relief;
  std::size_t relief_gap = 54;
  std::vector<StoredEdge> edges{kEdge};
};

struct StoredSketchedBend {
  StoredBend bend;
  bool has_common_allowance = true;
  bool has_common_radius = true;
  double angle = kRightAngle;
  bool is_reversed = false;
  uint32_t position = 3;
};

class SheetMetalWriter : public DimensionWriter {
 public:
  SheetMetalWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moSMBaseFlange_c", kBaseId, "Base");
    Extrusion({.start = 0});
  }

  /// @return The number of its object.
  uint32_t Bend(uint32_t id) {
    const uint32_t name = NextNumber("moOneBend_c");
    Feature("moOneBend_c", id, "Bend" + std::to_string(id));
    // A bend has a radius, too.
    Size("D1", 0.009);
    return name;
  }

  void Sheet(const StoredSheet& sheet) {
    BendFields(sheet.bend);
    AppendZeros(out, 26);
    AppendU32(out, 2);
    AppendZeros(out, 8);
    Number(sheet.thickness);
    if (sheet.has_thickness_dimension) {
      Size("Thickness", sheet.thickness);
      AppendZeros(out, 54);
    } else {
      AppendU16(out, 0);
    }
    AppendU32(out, sheet.has_relief);
    if (sheet.ratio)
      Factor("D6", *sheet.ratio);
    else
      AppendU16(out, 0);
    AppendU16(out, 0);
    AppendU32(out, sheet.relief_type);
    AppendU32(out, 0);
    AppendText(out, "");
    AppendZeros(out, 16);
    AppendU32(out, 0x65);
    AppendU32(out, sheet.follows_folder);
    AppendZeros(out, 4);
  }

  void Flange(const StoredFlange& flange) {
    if (flange.has_allowance) {
      BendFields(flange.bend);
      CommonFlags(flange.has_common_allowance, flange.has_common_radius);
    } else {
      OnlyCommonValues(flange);
    }
    if (flange.offset) Size("D6", *flange.offset);
    AppendZeros(out, 54);
    Flag(flange.is_offset_reversed);
    Number(std::numbers::pi - flange.angle);
    Number(flange.relief.ratio);
    Number(flange.relief.width);
    Number(flange.relief.depth);
    Flag(flange.relief.uses_ratio);
    Flag(flange.is_length_reversed);
    AppendU32(out, flange.position);
    AppendU32(out, flange.relief.type);
    AppendU32(out, flange.end_point ? 3 : flange.unknown);
    if (flange.end_point) {
      AppendU16(out, 0);
      Object("moCompVertex_c");
      Tag(kOtherTag);
      ReferenceFields({.face = kTop,
                       .list_class = "moVertexRef_c",
                       .list_number = 0xffffffff});
      AppendZeros(out, 8);
      for (int i = 0; i < 3; ++i) AppendU32(out, 0xffffcfc7);
      AppendZeros(out, 20);
      for (const double value : *flange.end_point) Number(value);
      AppendZeros(out, 8);
    } else {
      AppendZeros(out, 12);
    }
    AppendU32(out, flange.length_start);
    Flag(flange.has_offset);
    Flag(flange.relief.rips_sheet);
    Flag(flange.trims_side_bends);
    Flag(flange.has_common_relief);
    if (flange.length) Size(flange.length_name, *flange.length);
    AppendZeros(out, flange.behind_numbers);
    if (flange.edges.size() > 1) Size("D8", 0.0007);
    if (flange.length) AppendZeros(out, 60);
    EdgeCount(flange.edges.size());
    for (const auto& edge : flange.edges) Edge(edge);
  }

  /// @return The number of the edge that is stored in the bend.
  uint32_t MiterBend(uint32_t id, const StoredEdge& edge) {
    Feature("moSketchBend_c", id, "Miter" + std::to_string(id));
    Size("D1", 0.009);
    const uint32_t number = ChainReference(edge, true);
    AppendZeros(out, 20);
    return number;
  }

  void Mitered(const StoredMiteredFlange& flange) {
    BendFields(flange.bend);
    CommonFlags(flange.has_common_allowance, flange.has_common_radius);
    AppendZeros(out, 40);
    Number(flange.gap);
    Number(flange.relief.ratio);
    Number(flange.relief.width);
    Number(flange.relief.depth);
    Flag(flange.relief.uses_ratio);
    Flag(flange.relief.rips_sheet);
    Flag(flange.has_common_relief);
    AppendU32(out, flange.relief.type);
    AppendU32(out, 2);
    AppendU32(out, static_cast<uint32_t>(flange.edges.size() + 1));
    AppendU32(out, flange.position);
    AppendU32(out, flange.trims_side_bends);
    Number(flange.start_offset);
    Number(flange.end_offset);
    AppendU32(out, flange.second_relief_type.value_or(flange.relief.type));
    Flag(flange.relief.uses_ratio);
    Size("D2", flange.other_start.value_or(flange.start_offset));
    Size("D3", flange.other_end.value_or(flange.end_offset));
    AppendZeros(out, 54);
    Flag(flange.has_common_relief);
    EdgeCount(flange.edges.size());
    for (const auto& edge : flange.edges)
      static_cast<void>(ChainReference(edge, flange.has_version));
    AppendZeros(out, 20);
  }

  void Hem(const StoredHem& hem) {
    if (hem.zeros_without_allowance) {
      Size("D1", hem.bend.radius);
      AppendZeros(out, *hem.zeros_without_allowance);
      Flag(hem.has_common_allowance);
      AppendZeros(out, 12);
      Tag(kOtherTag);
    } else {
      BendFields(hem.bend);
      CommonFlags(hem.has_common_allowance, false);
    }
    AppendZeros(out, 30);
    EdgeCount(hem.edges.size());
    for (const auto& edge : hem.edges) Edge(edge);
    Size("D7", 0.008);
    Size("D8", 0.0011);
    AppendZeros(out, 54);
    Number(hem.angle);
    Flag(hem.is_reversed);
    AppendU32(out, hem.type);
    AppendU32(out, hem.position);
    Size("D9", 0.0006);
    AppendZeros(out, hem.relief_gap);
    Flag(!hem.relief);
    if (hem.relief) {
      Object("moReliefData_c");
      AppendU32(out, hem.relief->type);
      Flag(hem.relief->uses_ratio);
      Number(hem.relief->ratio);
      Number(hem.relief->width);
      Number(hem.relief->depth);
      Flag(hem.relief->rips_sheet);
    } else {
      AppendU16(out, 0);
    }
    AppendZeros(out, 8);
  }

  void Sketched(const StoredSketchedBend& bend) {
    BendFields(bend.bend);
    CommonFlags(bend.has_common_allowance, bend.has_common_radius);
    AppendZeros(out, 12);
    Number(bend.angle);
    Flag(bend.is_reversed);
    for (const double value : {0.01, 0.02, 0.0}) Number(value);
    BendNumbers({kStart});
    FixedFace();
    AppendU32(out, 0);
    AppendU32(out, 1);
    AppendU32(out, bend.position);
    AppendU32(out, 0);
    Object("moCompFeature_c");
    Tag(kOtherTag);
    ReferenceFields({.feature = kBaseId, .is_on_body = false});
  }

  void BendNumbers(const std::vector<uint32_t>& numbers) {
    AppendU16(out, numbers.size());
    for (const uint32_t number : numbers) AppendU16(out, number);
  }
  void FixedFace(const std::vector<StoredStep>& face = kTop) {
    Object("moCompFace_c");
    Tag(kOtherTag);
    ReferenceFields({.feature = kBaseId,
                     .face = face,
                     .list_class = "moFaceRef_c",
                     .list_number = 1});
  }
  void Zeros(std::size_t size) { AppendZeros(out, size); }

 private:
  /// The number that the next object gets.
  uint32_t NextNumber(const std::string& class_name) {
    // The class has a number of its own when it is declared.
    const bool is_new = declared_.insert({class_name, true}).second;
    return next() + (is_new ? 1 : 0);
  }
  /// @return The number of the edge.
  uint32_t ChainReference(const ChainEdge& edge, bool has_version) {
    Object("moLineRef_w");
    Object("moCompEdge_c");
    Tag(kOtherTag);
    AppendU32(out, 2);
    AppendZeros(out, 39);
    out.insert(out.end(), 16, 0xff);
    AppendZeros(out, 20);
    if (has_version) AppendU32(out, 18000);
    AppendZeros(out, 1);
    uint32_t number = 0;
    if (const auto* stored = std::get_if<StoredEdge>(&edge)) {
      auto named = *stored;
      named.class_name = "moEdgeRef_c";
      number = NextNumber(named.class_name);
      Edge(named);
    } else {
      number = std::get<uint32_t>(edge);
      AppendU16(out, number);
    }
    AppendZeros(out, 30);
    return number;
  }
  void Flag(bool value) { AppendU32(out, value ? 1 : 0); }

  void Size(const std::string& name, double value) {
    Shown();
    Dimension("ParallelPlaneDistanceDim_c", "moLengthParameter_c", name, value,
              1);
    AppendText(out, "");
  }
  void Factor(const std::string& name, double value) {
    Shown();
    Dimension("moNumberDim_c", "moDimensionlessParameter_c", name, value, 1);
    AppendText(out, "");
  }
  void BendFields(const StoredBend& bend) {
    Size("D1", bend.radius);
    AppendZeros(out, 30);
    AppendU32(out, 1);
    out.push_back(bend.type);
    Factor("D2", bend.factor);
    Factor("D3", bend.allowance);
    AppendZeros(out, bend.gap);
    for (int i = 0; i < 4; ++i) AppendText(out, "");
  }
  void OnlyCommonValues(const StoredFlange& flange) {
    Size("D1", 0);
    AppendZeros(out, 30);
    Flag(flange.has_common_allowance);
    Flag(flange.has_common_radius);
    AppendZeros(out, 8);
    AppendU32(out, 2);
    AppendZeros(out, 8);
    BendNumbers({kFirstBendId});
    AppendU32(out, 1);
    AppendU32(out, 77);
  }
  void CommonFlags(bool has_allowance, bool has_radius) {
    AppendZeros(out, 8);
    Flag(has_allowance);
    Flag(has_radius);
  }

  std::map<std::string, bool> declared_;
};

struct Result {
  Feature feature;
  std::size_t incomplete = 0;
};

// Returns the last feature.
std::optional<Result> Read(const Bytes& data) {
  const auto stream = internal::ReadFeatureStream(data);
  if (!stream) return std::nullopt;
  return Result{stream->features.back(), stream->incomplete_sheet_metal};
}

std::optional<Result> ReadSheet(const StoredSheet& sheet) {
  SheetMetalWriter in;
  in.Feature("moSheetMetal_c", kFeatureId, "Sheet");
  in.Sheet(sheet);
  return Read(in.out);
}

std::optional<Result> ReadFlange(const StoredFlange& flange) {
  SheetMetalWriter in;
  in.Feature("moEdgeFlange_c", kFeatureId, "Flange");
  in.Flange(flange);
  return Read(in.out);
}

std::optional<Result> ReadMitered(const StoredMiteredFlange& flange) {
  SheetMetalWriter in;
  in.Feature("moSMMiteredFlange_c", kFeatureId, "Mitered");
  in.Mitered(flange);
  return Read(in.out);
}

std::optional<Result> ReadHem(const StoredHem& hem) {
  SheetMetalWriter in;
  in.Feature("moHem_c", kFeatureId, "Hem");
  in.Hem(hem);
  return Read(in.out);
}

std::optional<Result> ReadSketched(const StoredSketchedBend& bend) {
  SheetMetalWriter in;
  in.Feature("moSM3dBend_c", kFeatureId, "Sketched");
  in.Sketched(bend);
  return Read(in.out);
}

TEST(SheetMetalTest, ParametersHaveRadiusThicknessAndRelief) {
  const auto read = ReadSheet({});
  ASSERT_TRUE(read && read->feature.sheet_metal);
  const auto& sheet = *read->feature.sheet_metal;
  EXPECT_EQ(sheet.bend_radius, 0.0015);
  EXPECT_EQ(sheet.thickness, 0.002);
  EXPECT_EQ(sheet.allowance,
            (BendAllowance{BendAllowanceType::kKFactor, 0.42}));
  EXPECT_EQ(sheet.relief_use, BendReliefUse::kOwn);
  ASSERT_TRUE(sheet.relief);
  EXPECT_EQ(sheet.relief->type, BendReliefType::kRectangular);
  EXPECT_EQ(sheet.relief->ratio, 0.5);
  EXPECT_EQ(read->incomplete, 0);
}

TEST(SheetMetalTest, AllowanceIsOneOfFourKinds) {
  const std::vector<std::pair<uint8_t, BendAllowance>> kinds{
      {kTable, {BendAllowanceType::kTable, std::nullopt}},
      {kKFactor, {BendAllowanceType::kKFactor, 0.42}},
      {kAllowance, {BendAllowanceType::kAllowance, 0.0031}},
      {kDeduction, {BendAllowanceType::kDeduction, 0.0031}}};
  for (const auto& [type, expected] : kinds) {
    for (const std::size_t gap : {58, 62}) {
      const auto read = ReadSheet({.bend = {.type = type, .gap = gap}});
      ASSERT_TRUE(read && read->feature.sheet_metal);
      EXPECT_EQ(read->feature.sheet_metal->allowance, expected);
      EXPECT_EQ(read->incomplete, 0);
    }
  }
}

TEST(SheetMetalTest, UnknownKindOfAllowanceIsIncomplete) {
  const auto read = ReadSheet({.bend = {.type = 9}});
  ASSERT_TRUE(read && read->feature.sheet_metal);
  EXPECT_FALSE(read->feature.sheet_metal->allowance);
  EXPECT_EQ(read->incomplete, 1);
}

TEST(SheetMetalTest, ReliefHasATypeOrIsMissing) {
  const auto tear = ReadSheet({.relief_type = 1, .ratio = std::nullopt});
  ASSERT_TRUE(tear && tear->feature.sheet_metal);
  ASSERT_TRUE(tear->feature.sheet_metal->relief);
  EXPECT_EQ(tear->feature.sheet_metal->relief->type, BendReliefType::kTear);
  EXPECT_EQ(tear->incomplete, 0);

  // The sizes that take the place of the ratio are not stored.
  const auto sizes = ReadSheet({.relief_type = 2, .ratio = std::nullopt});
  ASSERT_TRUE(sizes && sizes->feature.sheet_metal);
  ASSERT_TRUE(sizes->feature.sheet_metal->relief);
  EXPECT_FALSE(sizes->feature.sheet_metal->relief->ratio);
  EXPECT_EQ(sizes->incomplete, 1);

  const auto none = ReadSheet({.has_relief = 0});
  ASSERT_TRUE(none && none->feature.sheet_metal);
  EXPECT_FALSE(none->feature.sheet_metal->relief);
  EXPECT_EQ(none->feature.sheet_metal->relief_use, BendReliefUse::kNone);
  EXPECT_EQ(none->incomplete, 0);

  const auto unknown = ReadSheet({.relief_type = 7});
  ASSERT_TRUE(unknown && unknown->feature.sheet_metal);
  EXPECT_FALSE(unknown->feature.sheet_metal->relief);
  EXPECT_EQ(unknown->feature.sheet_metal->relief_use, BendReliefUse::kUnknown);
  EXPECT_EQ(unknown->incomplete, 1);
}

TEST(SheetMetalTest, BodyCanUseTheReliefOfTheFolder) {
  const auto read = [](uint32_t folder_has_relief, uint32_t follows) {
    SheetMetalWriter in;
    in.Feature("moTemplateSheetMetal_c", kFeatureId, "Folder");
    in.Sheet({.has_thickness_dimension = true,
              .has_relief = folder_has_relief,
              .relief_type = 2,
              .ratio = 0.8});
    in.Feature("moSheetMetal_c", kFeatureId + 1, "Body");
    in.Sheet({.follows_folder = follows});
    return Read(in.out);
  };
  const auto relief = [](const std::optional<Result>& result) {
    return result && result->feature.sheet_metal
               ? result->feature.sheet_metal->relief
               : std::nullopt;
  };
  EXPECT_EQ(relief(read(1, 1)),
            (BendRelief{BendReliefType::kObround, 0.8, {}, {}, {}}));
  const BendRelief own{BendReliefType::kRectangular, 0.5, {}, {}, {}};
  EXPECT_EQ(relief(read(1, 0)), own);
  EXPECT_EQ(relief(read(0, 1)), own);
  const auto uncertain = read(1, 3);
  EXPECT_FALSE(relief(uncertain));
  ASSERT_TRUE(uncertain);
  EXPECT_EQ(uncertain->incomplete, 1);
}

TEST(SheetMetalTest, FolderCanLeaveTheReliefToTheBodies) {
  for (const auto& ratio : {std::optional(0.5), std::optional<double>()}) {
    SheetMetalWriter in;
    in.Feature("moTemplateSheetMetal_c", kFeatureId, "Folder");
    in.Sheet(
        {.has_thickness_dimension = true, .has_relief = 0, .ratio = ratio});
    const auto read = Read(in.out);
    ASSERT_TRUE(read && read->feature.sheet_metal);
    EXPECT_EQ(read->feature.sheet_metal->relief_use,
              BendReliefUse::kLeftToBodies);
    EXPECT_EQ(read->incomplete, 0);
  }
}

TEST(SheetMetalTest, WithoutDimensionsNothingIsKnown) {
  SheetMetalWriter in;
  in.Feature("moSheetMetal_c", kFeatureId, "Sheet");
  const auto read = Read(in.out);
  ASSERT_TRUE(read);
  EXPECT_FALSE(read->feature.sheet_metal);
  EXPECT_EQ(read->incomplete, 1);
}

TEST(EdgeFlangeTest, HasEdgesAngleLengthAndPosition) {
  const auto read = ReadFlange({.angle = 1.2, .is_length_reversed = true});
  ASSERT_TRUE(read && read->feature.edge_flange);
  const auto& flange = *read->feature.edge_flange;
  ASSERT_EQ(flange.edges.edges.size(), 1);
  EXPECT_EQ(flange.edges.edges[0].first_face.front().feature_index, 1);
  EXPECT_NEAR(flange.angle, 1.2, 1e-12);
  EXPECT_EQ(flange.length, 0.02);
  EXPECT_TRUE(flange.is_length_reversed);
  EXPECT_EQ(flange.length_start, FlangeLengthStart::kOuterVirtualSharp);
  EXPECT_EQ(flange.position, BendPosition::kMaterialInside);
  EXPECT_FALSE(flange.position_offset);
  EXPECT_FALSE(flange.gap);
  EXPECT_EQ(flange.overrides, BendOverrides{});
  EXPECT_EQ(read->incomplete, 0);
}

TEST(EdgeFlangeTest, PositionsAndStartsHaveNumbers) {
  const std::vector<std::pair<uint32_t, BendPosition>> positions{
      {1, BendPosition::kMaterialInside},
      {2, BendPosition::kMaterialOutside},
      {3, BendPosition::kBendOutside},
      {6, BendPosition::kVirtualSharp},
      {7, BendPosition::kTangent}};
  for (const auto& [number, expected] : positions) {
    const auto read = ReadFlange({.position = number});
    ASSERT_TRUE(read && read->feature.edge_flange);
    EXPECT_EQ(read->feature.edge_flange->position, expected);
  }
  const std::vector<std::pair<uint32_t, FlangeLengthStart>> starts{
      {0, FlangeLengthStart::kInnerVirtualSharp},
      {1, FlangeLengthStart::kOuterVirtualSharp},
      {2, FlangeLengthStart::kTangent}};
  for (const auto& [number, expected] : starts) {
    const auto read = ReadFlange({.length_start = number});
    ASSERT_TRUE(read && read->feature.edge_flange);
    EXPECT_EQ(read->feature.edge_flange->length_start, expected);
  }
}

TEST(EdgeFlangeTest, OffsetCanBeReversed) {
  const auto offset = [](bool is_reversed) {
    const auto read =
        ReadFlange({.has_offset = true, .is_offset_reversed = is_reversed});
    return read && read->feature.edge_flange
               ? read->feature.edge_flange->position_offset
               : std::nullopt;
  };
  EXPECT_EQ(offset(false), 0.004);
  EXPECT_EQ(offset(true), -0.004);
}

TEST(EdgeFlangeTest, CanHaveOwnValues) {
  const auto read = ReadFlange({.bend = {.type = kDeduction},
                                .has_common_allowance = false,
                                .has_common_radius = false,
                                .has_common_relief = false,
                                .relief = {.type = 2, .uses_ratio = false}});
  ASSERT_TRUE(read && read->feature.edge_flange);
  const auto& own = read->feature.edge_flange->overrides;
  EXPECT_EQ(own.radius, 0.0015);
  EXPECT_EQ(own.allowance,
            (BendAllowance{BendAllowanceType::kDeduction, 0.0031}));
  EXPECT_EQ(own.relief,
            (BendRelief{BendReliefType::kObround, {}, 0.0011, 0.0013, {}}));
  EXPECT_EQ(read->incomplete, 0);
}

TEST(EdgeFlangeTest, TearsExtendOrRipTheSheet) {
  for (const bool rips : {false, true}) {
    const auto read = ReadFlange({.has_common_relief = false,
                                  .relief = {.type = 1, .rips_sheet = rips}});
    ASSERT_TRUE(read && read->feature.edge_flange);
    const auto& relief = read->feature.edge_flange->overrides.relief;
    ASSERT_TRUE(relief);
    EXPECT_EQ(relief->extends_sheet, !rips);
    EXPECT_FALSE(relief->ratio);
  }
}

TEST(EdgeFlangeTest, SeveralEdgesHaveAGap) {
  const auto read = ReadFlange({.edges = {kEdge, {.faces = {kLeft, kTop}}}});
  ASSERT_TRUE(read && read->feature.edge_flange);
  EXPECT_EQ(read->feature.edge_flange->edges.edges.size(), 2);
  EXPECT_EQ(read->feature.edge_flange->gap, 0.0007);
}

TEST(EdgeFlangeTest, OwnValuesAreBehindTheSketchesAndBends) {
  for (const bool sketch_is_last : {false, true}) {
    SheetMetalWriter in;
    in.Feature("moEdgeFlange_c", kFeatureId, "Flange");
    if (!sketch_is_last) in.Feature("moProfileFeature_c", 40, "Profile");
    static_cast<void>(in.Bend(kFirstBendId));
    if (sketch_is_last) in.Feature("moProfileFeature_c", 40, "Profile");
    in.Flange({});
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const auto& flange = stream->features[2].edge_flange;
    ASSERT_TRUE(flange);
    EXPECT_EQ(flange->length, 0.02);
    EXPECT_EQ(stream->features[2].sketches,
              (std::vector<UsedSketch>{{SketchRole::kProfile, FeatureId{40},
                                        sketch_is_last ? 4U : 3U}}));
  }
}

TEST(EdgeFlangeTest, OutlinesAreUnknownIfABendHasNone) {
  SheetMetalWriter in;
  in.Feature("moEdgeFlange_c", kFeatureId, "Flange");
  in.Feature("moProfileFeature_c", 40, "Profile");
  static_cast<void>(in.Bend(kFirstBendId));
  static_cast<void>(in.Bend(kSecondBendId));
  in.Flange({});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_TRUE(stream->features[2].edge_flange);
  EXPECT_TRUE(stream->features[2].sketches.empty());
  // The base flange of these streams has no sketch, either.
  EXPECT_EQ(stream->unreadable_sketch_uses, 2);
}

TEST(EdgeFlangeTest, CanEndAtAVertex) {
  // The length is still stored, but it no longer counts.
  const auto read = ReadFlange({.end_point = {{0.1, 0.2, 0.3}}});
  ASSERT_TRUE(read && read->feature.edge_flange);
  const auto& flange = *read->feature.edge_flange;
  EXPECT_EQ(flange.end, FlangeEnd::kUpToVertex);
  EXPECT_EQ(flange.end_reference,
            (LimitReference{std::nullopt, Point{0.1, 0.2, 0.3}}));
  EXPECT_FALSE(flange.length);
  EXPECT_EQ(flange.edges.edges.size(), 1);
  EXPECT_EQ(read->incomplete, 0);
}

TEST(EdgeFlangeTest, LostVertexIsIncomplete) {
  const auto read = ReadFlange({.unknown = 3});
  ASSERT_TRUE(read && read->feature.edge_flange);
  EXPECT_EQ(read->feature.edge_flange->end, FlangeEnd::kUpToVertex);
  EXPECT_FALSE(read->feature.edge_flange->end_reference);
  EXPECT_EQ(read->incomplete, 1);
}

TEST(EdgeFlangeTest, CanHaveNoLength) {
  const auto read = ReadFlange({.length = std::nullopt, .behind_numbers = 20});
  ASSERT_TRUE(read && read->feature.edge_flange);
  EXPECT_EQ(read->feature.edge_flange->end, FlangeEnd::kLength);
  EXPECT_FALSE(read->feature.edge_flange->length);
  EXPECT_EQ(read->feature.edge_flange->edges.edges.size(), 1);
  EXPECT_EQ(read->incomplete, 0);
}

TEST(EdgeFlangeTest, LengthCanHaveAnotherName) {
  const auto read = ReadFlange({.length_name = "Height"});
  ASSERT_TRUE(read && read->feature.edge_flange);
  EXPECT_EQ(read->feature.edge_flange->length, 0.02);
}

TEST(EdgeFlangeTest, CanOnlyHaveCommonValues) {
  const auto read = ReadFlange({.has_allowance = false});
  ASSERT_TRUE(read && read->feature.edge_flange);
  EXPECT_EQ(read->feature.edge_flange->overrides, BendOverrides{});
  EXPECT_EQ(read->feature.edge_flange->length, 0.02);
  EXPECT_EQ(read->incomplete, 0);
  const auto own =
      ReadFlange({.has_common_radius = false, .has_allowance = false});
  ASSERT_TRUE(own);
  EXPECT_FALSE(own->feature.edge_flange);
}

TEST(EdgeFlangeTest, UncertainValuesAreIncomplete) {
  const std::vector<StoredFlange> uncertain{
      {.angle = 4},
      {.position = 4},
      {.length_start = 3},
      {.unknown = 2},
      {.offset = std::nullopt, .has_offset = true},
      {.length = std::nullopt}};
  for (const auto& flange : uncertain) {
    const auto read = ReadFlange(flange);
    ASSERT_TRUE(read);
    EXPECT_FALSE(read->feature.edge_flange);
    EXPECT_EQ(read->incomplete, 1);
  }
}

TEST(EdgeFlangeTest, UnknownEdgesAreIncomplete) {
  const auto read = ReadFlange(
      {.edges = {
           {.faces = {{{"moEndFace3IntSurfIdRep_c", 77, {1, 0, 0}}}, kLeft}}}});
  ASSERT_TRUE(read && read->feature.edge_flange);
  EXPECT_TRUE(read->feature.edge_flange->edges.edges.empty());
  EXPECT_EQ(read->feature.edge_flange->edges.unreadable, 1);
  EXPECT_EQ(read->incomplete, 1);
}

TEST(MiteredFlangeTest, HasEdgesGapAndOffsets) {
  const auto read = ReadMitered({.trims_side_bends = 1});
  ASSERT_TRUE(read && read->feature.mitered_flange);
  const auto& flange = *read->feature.mitered_flange;
  EXPECT_EQ(flange.gap, 0.0005);
  EXPECT_EQ(flange.start_offset, 0.011);
  EXPECT_EQ(flange.end_offset, 0.013);
  EXPECT_EQ(flange.position, BendPosition::kMaterialInside);
  EXPECT_TRUE(flange.trims_side_bends);
  EXPECT_EQ(flange.overrides, BendOverrides{});
  ASSERT_EQ(flange.edges.edges.size(), 1);
  EXPECT_EQ(flange.edges.unreadable, 0);
  EXPECT_EQ(flange.edges.edges[0].first_face.at(0).feature_id,
            FeatureId{kBaseId});
  EXPECT_EQ(read->incomplete, 0);
}

TEST(MiteredFlangeTest, PositionsHaveNumbers) {
  for (const auto& [number, position] :
       {std::pair{0U, BendPosition::kMaterialInside},
        std::pair{1U, BendPosition::kMaterialOutside},
        std::pair{2U, BendPosition::kBendOutside}}) {
    const auto read = ReadMitered({.position = number});
    ASSERT_TRUE(read && read->feature.mitered_flange) << number;
    EXPECT_EQ(read->feature.mitered_flange->position, position);
  }
}

TEST(MiteredFlangeTest, CanHaveOwnValues) {
  const auto read = ReadMitered(
      {.bend = {.radius = 0.0027, .allowance = 0.0031, .type = kDeduction},
       .has_common_allowance = false,
       .has_common_radius = false,
       .has_common_relief = false,
       .relief = {.type = 2, .ratio = 0.7}});
  ASSERT_TRUE(read && read->feature.mitered_flange);
  const auto& overrides = read->feature.mitered_flange->overrides;
  EXPECT_EQ(overrides.radius, 0.0027);
  EXPECT_EQ(overrides.allowance,
            (BendAllowance{BendAllowanceType::kDeduction, 0.0031}));
  ASSERT_TRUE(overrides.relief);
  EXPECT_EQ(overrides.relief->type, BendReliefType::kObround);
  EXPECT_EQ(overrides.relief->ratio, 0.7);
  EXPECT_EQ(read->incomplete, 0);
}

TEST(MiteredFlangeTest, OnlyRippedSheetsAreCertain) {
  for (const bool rips_sheet : {false, true}) {
    const auto read =
        ReadMitered({.has_common_relief = false,
                     .relief = {.type = 1, .rips_sheet = rips_sheet}});
    ASSERT_TRUE(read && read->feature.mitered_flange);
    const auto& relief = read->feature.mitered_flange->overrides.relief;
    ASSERT_TRUE(relief);
    EXPECT_EQ(relief->type, BendReliefType::kTear);
    EXPECT_EQ(relief->extends_sheet,
              rips_sheet ? std::optional(false) : std::nullopt);
  }
}

TEST(MiteredFlangeTest, EdgesCanBeStoredInTheBends) {
  const StoredEdge other{
      .faces = {kTop,
                {{"moFromSktEnt3IntSurfIdRep_c", 32, {6, 0xffffffff, 0}}}}};
  const StoredEdge third{
      .faces = {kTop,
                {{"moFromSktEnt3IntSurfIdRep_c", 32, {7, 0xffffffff, 0}}}}};
  for (const bool has_version : {true, false}) {
    SheetMetalWriter in;
    in.Feature("moSMMiteredFlange_c", kFeatureId, "Mitered");
    const uint32_t first = in.MiterBend(kFirstBendId, kEdge);
    const uint32_t second = in.MiterBend(kSecondBendId, other);
    in.Mitered({.has_version = has_version, .edges = {second, third, first}});
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    const auto& flange = stream->features.at(2).mitered_flange;
    ASSERT_TRUE(flange);
    std::vector<uint32_t> sides;
    for (const auto& edge : flange->edges.edges)
      sides.push_back(edge.second_face.at(0).numbers.at(0));
    EXPECT_EQ(sides, (std::vector<uint32_t>{6, 7, 5}));
    EXPECT_EQ(stream->incomplete_sheet_metal, 0);
  }
}

TEST(MiteredFlangeTest, UnknownEdgesAreIncomplete) {
  // The number is that of something in front of the flange.
  const auto read = ReadMitered({.edges = {kEdge, kStart + 1}});
  ASSERT_TRUE(read && read->feature.mitered_flange);
  EXPECT_EQ(read->feature.mitered_flange->edges.edges.size(), 1);
  EXPECT_EQ(read->feature.mitered_flange->edges.unreadable, 1);
  EXPECT_EQ(read->incomplete, 1);
}

TEST(MiteredFlangeTest, UncertainValuesAreIncomplete) {
  const std::vector<StoredMiteredFlange> flanges{
      {.position = 3},
      {.gap = -1},
      {.trims_side_bends = 2},
      {.other_start = 0.5},
      {.other_end = 0.5},
      {.relief = {.type = 3}},
      {.has_common_relief = false, .second_relief_type = 2},
      {.bend = {.type = 7}, .has_common_allowance = false}};
  for (std::size_t i = 0; i < flanges.size(); ++i) {
    const auto read = ReadMitered(flanges[i]);
    ASSERT_TRUE(read);
    EXPECT_FALSE(read->feature.mitered_flange) << i;
    EXPECT_EQ(read->incomplete, 1) << i;
  }
}

TEST(HemTest, SizesDependOnTheType) {
  const auto open = ReadHem({.type = 1});
  ASSERT_TRUE(open && open->feature.hem);
  EXPECT_EQ(open->feature.hem->type, HemType::kOpen);
  EXPECT_EQ(open->feature.hem->length, 0.008);
  EXPECT_EQ(open->feature.hem->gap, 0.0011);
  EXPECT_FALSE(open->feature.hem->angle);
  EXPECT_FALSE(open->feature.hem->miter_gap);
  EXPECT_EQ(open->feature.hem->edges.edges.size(), 1);
  EXPECT_EQ(open->incomplete, 0);

  const auto closed = ReadHem({.type = 2});
  ASSERT_TRUE(closed && closed->feature.hem);
  EXPECT_EQ(closed->feature.hem->type, HemType::kClosed);
  EXPECT_FALSE(closed->feature.hem->gap);

  for (const auto& [number, type] :
       {std::pair{3U, HemType::kTearDrop}, std::pair{4U, HemType::kRolled}}) {
    const auto round = ReadHem({.angle = 4, .type = number});
    ASSERT_TRUE(round && round->feature.hem);
    EXPECT_EQ(round->feature.hem->type, type);
    EXPECT_EQ(round->feature.hem->angle, 4);
    EXPECT_EQ(round->feature.hem->radius, 0.0015);
    EXPECT_FALSE(round->feature.hem->length);
  }
}

TEST(HemTest, HasPositionDirectionAndMiterGap) {
  const auto inside = ReadHem({.is_reversed = true, .edges = {kEdge, kEdge}});
  ASSERT_TRUE(inside && inside->feature.hem);
  EXPECT_EQ(inside->feature.hem->position, BendPosition::kMaterialInside);
  EXPECT_TRUE(inside->feature.hem->is_reversed);
  EXPECT_EQ(inside->feature.hem->miter_gap, 0.0006);
  const auto outside = ReadHem({.position = 1});
  ASSERT_TRUE(outside && outside->feature.hem);
  EXPECT_EQ(outside->feature.hem->position, BendPosition::kBendOutside);
}

TEST(HemTest, CanHaveOwnReliefAndAllowance) {
  for (const std::size_t gap : {50, 54}) {
    const auto read = ReadHem({.has_common_allowance = false,
                               .relief = StoredRelief{},
                               .relief_gap = gap});
    ASSERT_TRUE(read && read->feature.hem);
    EXPECT_EQ(read->feature.hem->overrides.relief,
              (BendRelief{BendReliefType::kRectangular, 0.6, {}, {}, {}}));
    EXPECT_EQ(read->feature.hem->overrides.allowance,
              (BendAllowance{BendAllowanceType::kKFactor, 0.42}));
  }
}

TEST(HemTest, CanBeWithoutDimensionsOfTheAllowance) {
  for (const std::size_t zeros : {15, 21}) {
    const auto read = ReadHem({.zeros_without_allowance = zeros});
    ASSERT_TRUE(read && read->feature.hem);
    EXPECT_EQ(read->feature.hem->length, 0.008);
    EXPECT_EQ(read->feature.hem->gap, 0.0011);
    EXPECT_EQ(read->feature.hem->edges.edges.size(), 1);
    EXPECT_EQ(read->feature.hem->overrides, BendOverrides{});
    EXPECT_EQ(read->incomplete, 0);
  }
}

TEST(HemTest, UncertainValuesAreIncomplete) {
  const std::vector<StoredHem> uncertain{
      {.angle = 7},
      {.type = 0},
      {.position = 5},
      {.zeros_without_allowance = 15, .has_common_allowance = false},
      {.zeros_without_allowance = 12},
      {.relief = StoredRelief{.type = 8}}};
  for (const auto& hem : uncertain) {
    const auto read = ReadHem(hem);
    ASSERT_TRUE(read);
    EXPECT_FALSE(read->feature.hem);
    EXPECT_EQ(read->incomplete, 1);
  }
}

TEST(SketchedBendTest, HasAngleFaceAndPosition) {
  const auto read = ReadSketched({.angle = 0.7, .is_reversed = true});
  ASSERT_TRUE(read && read->feature.sketched_bend);
  const auto& bend = *read->feature.sketched_bend;
  EXPECT_EQ(bend.angle, 0.7);
  EXPECT_TRUE(bend.is_reversed);
  EXPECT_EQ(bend.position, BendPosition::kBendOutside);
  EXPECT_EQ(bend.fixed_face.type, ParentType::kFace);
  ASSERT_FALSE(bend.fixed_face.face.empty());
  EXPECT_EQ(bend.fixed_face.face.front().feature_id.value, kBaseId);
  EXPECT_EQ(bend.fixed_point, (Point{0.01, 0.02, 0}));
  EXPECT_EQ(bend.overrides, BendOverrides{});
  EXPECT_EQ(read->incomplete, 0);
}

TEST(SketchedBendTest, PositionsHaveNumbers) {
  const std::vector<std::pair<uint32_t, BendPosition>> positions{
      {0, BendPosition::kBendCenterline},
      {1, BendPosition::kMaterialInside},
      {2, BendPosition::kMaterialOutside},
      {3, BendPosition::kBendOutside}};
  for (const auto& [number, expected] : positions) {
    const auto read = ReadSketched({.position = number});
    ASSERT_TRUE(read && read->feature.sketched_bend);
    EXPECT_EQ(read->feature.sketched_bend->position, expected);
  }
}

TEST(SketchedBendTest, CanHaveOwnValues) {
  const auto read = ReadSketched({.bend = {.type = kAllowance},
                                  .has_common_allowance = false,
                                  .has_common_radius = false});
  ASSERT_TRUE(read && read->feature.sketched_bend);
  EXPECT_EQ(read->feature.sketched_bend->overrides.radius, 0.0015);
  EXPECT_EQ(read->feature.sketched_bend->overrides.allowance,
            (BendAllowance{BendAllowanceType::kAllowance, 0.0031}));
}

TEST(SketchedBendTest, UncertainValuesAreIncomplete) {
  for (const auto& bend : std::vector<StoredSketchedBend>{
           {.angle = 0}, {.angle = 4}, {.position = 6}}) {
    const auto read = ReadSketched(bend);
    ASSERT_TRUE(read);
    EXPECT_FALSE(read->feature.sketched_bend);
    EXPECT_EQ(read->incomplete, 1);
  }
}

TEST(BendStatesTest, HaveBendsAndTheFixedFace) {
  for (const std::string name : {"moUnFold_c", "moFold_c"}) {
    SheetMetalWriter in;
    const uint32_t first = in.Bend(kFirstBendId);
    const uint32_t second = in.Bend(kSecondBendId);
    in.Feature(name, kFeatureId, "States");
    in.Zeros(52);
    in.BendNumbers({second, first});
    in.FixedFace();
    const auto read = Read(in.out);
    ASSERT_TRUE(read && read->feature.bend_states);
    const auto& states = *read->feature.bend_states;
    EXPECT_EQ(states.bends,
              (std::vector<UsedBend>{{FeatureId{kSecondBendId}, 3},
                                     {FeatureId{kFirstBendId}, 2}}));
    EXPECT_EQ(states.unreadable, 0);
    ASSERT_FALSE(states.fixed_face.face.empty());
    EXPECT_EQ(states.fixed_face.face.front().feature_id.value, kBaseId);
    EXPECT_EQ(read->incomplete, 0);
  }
}

TEST(BendStatesTest, OtherNumbersAreUnreadable) {
  SheetMetalWriter in;
  const uint32_t bend = in.Bend(kFirstBendId);
  in.Feature("moUnFold_c", kFeatureId, "States");
  in.Zeros(52);
  in.BendNumbers({bend, bend, 1});
  in.FixedFace();
  const auto read = Read(in.out);
  ASSERT_TRUE(read && read->feature.bend_states);
  EXPECT_EQ(read->feature.bend_states->bends.size(), 1);
  EXPECT_EQ(read->feature.bend_states->unreadable, 2);
  EXPECT_EQ(read->incomplete, 1);
}

TEST(FlatPatternTest, HasTheFixedFaceOfTheLastCopy) {
  SheetMetalWriter in;
  in.Feature("moFlatPattern_c", kFeatureId, "Flat");
  in.FixedFace(kTop);
  in.Feature("moFlatPattern_c", kFeatureId, "Flat");
  in.FixedFace(kLeft);
  // A copy without a face does not replace it.
  in.Feature("moFlatPattern_c", kFeatureId, "Flat");
  const auto read = Read(in.out);
  ASSERT_TRUE(read && read->feature.flat_pattern);
  const auto& face = read->feature.flat_pattern->fixed_face.face;
  ASSERT_FALSE(face.empty());
  EXPECT_EQ(face.front().numbers.front(), 5);
  EXPECT_EQ(read->incomplete, 0);
}

TEST(FlatPatternTest, WithoutAFaceItIsIncomplete) {
  SheetMetalWriter in;
  in.Feature("moFlatPattern_c", kFeatureId, "Flat");
  const auto read = Read(in.out);
  ASSERT_TRUE(read && read->feature.flat_pattern);
  EXPECT_EQ(read->feature.flat_pattern->fixed_face.type, ParentType::kUnknown);
  EXPECT_EQ(read->incomplete, 1);
}

}  // namespace
}  // namespace openswfeat
