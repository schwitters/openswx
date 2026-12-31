// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/equation.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "equation_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr const char* kLength = "moLengthParameter_c";
constexpr const char* kDistance = "ParallelPlaneDistanceDim_c";
constexpr uint8_t kUnsolved = 1, kLeftOut = 8;
constexpr uint8_t kAlways = 2, kSuppressed = 1, kDisabled = 4;

struct StoredFlags {
  uint8_t first = 0;
  uint8_t second = kAlways;
  uint8_t linked = 0;
};

// Writes the list of equations. Begin() has to be the first call of each
// equation and End() the last one.
class EquationWriter : public DimensionWriter {
 public:
  explicit EquationWriter(uint32_t count) {
    Object("moRelMgr_c");
    AppendU16(out, count);
  }
  void Begin(std::string_view text, StoredFlags flags = {}) {
    Object("moRelation_c");
    AppendText(out, text);
    out.insert(out.end(), {flags.first, flags.second, flags.linked, 0, 0, 0});
    Object("moRelEquationSide_c");
    AppendU16(out, 1);
  }
  void Variable(std::string_view quoted) {
    Symbol("moRelGlobalVar_c", 2, "moGlobalVar_c");
    AppendText(out, quoted);
  }
  void FeatureName(std::string_view quoted) {
    Symbol("moRelFeature_c", 6, "moFeatureRef_c");
    AppendText(out, quoted);
  }
  void DimensionValue(double value) {
    Symbol("moRelDimension_c", 4, "moDimRefWrapper_c");
    AppendF64(value);
  }
  void Missing(std::string_view quoted) {
    Object("moRelDimension_c");
    AppendZeros(out, 4);
    AppendText(out, quoted);
  }
  /// A part of the expression that follows another one.
  void NextPart() { AppendZeros(out, 16); }
  void Used(std::string_view before, std::string_view quoted) {
    NextPart();
    AppendText(out, before);
    AppendText(out, quoted);
  }
  void End(std::string_view unit = "uuUNDEFINED") {
    NextPart();
    AppendText(out, "right side");
    AppendZeros(out, 8);
    AppendU32(out, 5);
    AppendU16(out, 0);
    AppendU32(out, 1);
    AppendText(out, unit);
    for (const uint32_t field : {1, 0, 0}) AppendU32(out, field);
  }
  void Finish(std::string_view path = "", uint32_t disabled = 0,
              const std::vector<std::string>& values = {}) {
    AppendU16(out, values.size());
    for (const auto& name : values) {
      AppendText(out, name);
      AppendF64(1.5);
    }
    AppendText(out, path);
    AppendU32(out, path.empty() ? 0 : 1);
    AppendZeros(out, 12);
    AppendU16(out, disabled);
  }

 private:
  void Symbol(const std::string& class_name, std::size_t zeros,
              const std::string& wrapper) {
    Object(class_name);
    AppendZeros(out, zeros);
    Object(wrapper);
  }
};

std::vector<Feature> TwoFeatures() {
  std::vector<Feature> features(2);
  features[0].name = "Outline";
  features[0].id = FeatureId{26};
  features[1].name = "Block";
  features[1].id = FeatureId{34};
  return features;
}

std::vector<Equation> Read(const EquationWriter& in) {
  const auto stream = internal::ReadEquations(in.out, TwoFeatures());
  EXPECT_TRUE(stream);
  return stream ? stream->equations.equations : std::vector<Equation>{};
}

// An equation that sets a global variable to a number.
Equation ReadNumber(const std::string& expression,
                    std::string_view unit = "uuUNDEFINED") {
  EquationWriter in(1);
  in.Begin("\"Wide\" = " + expression);
  in.Variable("\"Wide\"");
  in.End(unit);
  in.Finish();
  const auto equations = Read(in);
  return equations.size() == 1 ? equations[0] : Equation{};
}

TEST(EquationTest, SplitsTheText) {
  EquationWriter in(2);
  in.Begin("\"It's = here\"= 2 * (3 + 4) ' why = \"so\" ");
  in.Variable("\"It's = here\"");
  in.End();
  in.Begin("'only a comment", {kUnsolved});
  in.Missing("\"\"");
  in.End();
  in.Finish();
  const auto equations = Read(in);
  ASSERT_EQ(equations.size(), 2);
  EXPECT_EQ(equations[0].target,
            (EquationSymbol{EquationSymbolKind::kGlobalVariable, "It's = here",
                            std::nullopt}));
  EXPECT_EQ(equations[0].expression, "2 * (3 + 4)");
  EXPECT_EQ(equations[0].comment, "why = \"so\"");
  EXPECT_FALSE(equations[0].is_linked);
  EXPECT_TRUE(equations[0].references.empty());
  EXPECT_FALSE(equations[1].target);
  EXPECT_EQ(equations[1].comment, "only a comment");
  EXPECT_EQ(equations[1].state, EquationState::kActive);
}

TEST(EquationTest, ReadsNumbersWithUnits) {
  EXPECT_EQ(ReadNumber("90").value, DimensionValue(Factor{90}));
  EXPECT_EQ(ReadNumber("+5").value, DimensionValue(Factor{5}));
  EXPECT_EQ(ReadNumber("-12.5").value, DimensionValue(Factor{-12.5}));
  EXPECT_EQ(ReadNumber("2in", "uuMM").value,
            DimensionValue(Length{2 * 0.0254}));
  EXPECT_EQ(ReadNumber("20 mm").value, DimensionValue(Length{20 * 1e-3}));
  EXPECT_EQ(ReadNumber("30deg", "uuDEGREES").value,
            DimensionValue(Angle{30 * (std::numbers::pi / 180)}));
}

TEST(EquationTest, DoesNotCompute) {
  EXPECT_FALSE(ReadNumber("10 / 3").value);
  EXPECT_FALSE(ReadNumber("(5)").value);
  EXPECT_FALSE(ReadNumber("5 furlongs").value);
  // The number has a unit that the text does not show.
  EXPECT_FALSE(ReadNumber("5", "uuMM").value);
}

TEST(EquationTest, TakesTheValueOfAVariableFromItsUse) {
  EquationWriter in(4);
  in.Begin("\"Third\" = 10 / 3");
  in.Variable("\"Third\"");
  in.End();
  in.Begin("\"Inch\" = 1in + 1in");
  in.Variable("\"Inch\"");
  in.End("uuMM");
  in.Begin("\"Unused\" = \"THIRD\" + \"Inch\" + \"Third\"");
  in.Variable("\"Unused\"");
  in.Used("3.3333", "\"THIRD\"");
  in.Used("50.8", "\"Inch\"");
  in.Used("3.3333", "\"Third\"");
  in.End();
  in.Begin("\"Weight\" = \"SW-Mass\" + \"Gone\"");
  in.Variable("\"Weight\"");
  in.Used("SW-Mass", "\"SW-Mass\"");
  in.Used("", "\"Gone\"");
  in.End();
  in.Finish();
  const auto equations = Read(in);
  ASSERT_EQ(equations.size(), 4);
  EXPECT_EQ(equations[0].value, DimensionValue(Factor{3.3333}));
  EXPECT_EQ(equations[1].value, DimensionValue(Length{50.8 * 1e-3}));
  EXPECT_FALSE(equations[2].value);
  ASSERT_EQ(equations[2].references.size(), 3);
  EXPECT_EQ(equations[2].references[0].kind,
            EquationSymbolKind::kGlobalVariable);
  ASSERT_EQ(equations[3].references.size(), 2);
  EXPECT_EQ(equations[3].references[0].kind, EquationSymbolKind::kFileProperty);
  EXPECT_EQ(equations[3].references[1].kind, EquationSymbolKind::kUnknown);
  EXPECT_EQ(equations[3].state, EquationState::kUnresolved);
}

TEST(EquationTest, DoesNotChooseBetweenDifferentValues) {
  EquationWriter in(2);
  in.Begin("\"Third\" = 10 / 3");
  in.Variable("\"Third\"");
  in.End();
  in.Begin("\"Sum\" = \"Third\" + \"third\"");
  in.Variable("\"Sum\"");
  in.Used("3.3333", "\"Third\"");
  in.Used("4", "\"third\"");
  in.End();
  in.Finish();
  const auto equations = Read(in);
  ASSERT_EQ(equations.size(), 2);
  EXPECT_FALSE(equations[0].value);
}

TEST(EquationTest, FindsDimensionsAndTheirFeatures) {
  EquationWriter in(1);
  in.Begin("\"width@OUTLINE\" = \"D1@Block\" * 2");
  in.DimensionValue(0.04);
  in.Dimension(kDistance, kLength, "Width", 0.04, 33);
  AppendText(in.out, "\"Width@Outline\"");
  in.NextPart();
  in.DimensionValue(0.02);
  in.Dimension(kDistance, kLength, "D1", 0.02, 34);
  AppendText(in.out, "\"D1@Block\"");
  in.End();
  in.Finish();
  const auto stream = internal::ReadEquations(in.out, TwoFeatures());
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->equations.equations.size(), 1);
  const auto& equation = stream->equations.equations[0];
  EXPECT_EQ(equation.target, (EquationSymbol{EquationSymbolKind::kDimension,
                                             "width@OUTLINE", FeatureId{26}}));
  EXPECT_EQ(equation.value, DimensionValue(Length{0.04}));
  EXPECT_EQ(equation.references,
            (std::vector<EquationSymbol>{
                {EquationSymbolKind::kDimension, "D1@Block", FeatureId{34}}}));
  // The features do not have these dimensions themselves.
  ASSERT_EQ(stream->dimensions.size(), 2);
  EXPECT_EQ(stream->dimensions[0].feature_id, FeatureId{26});
  EXPECT_EQ(stream->dimensions[0].dimension.name, "Width");
  EXPECT_EQ(stream->dimensions[1].feature_id, FeatureId{34});
  EXPECT_EQ(stream->dimensions[1].dimension.value,
            DimensionValue(Length{0.02}));
}

// A renamed feature keeps its old name behind the target.
TEST(EquationTest, FindsTheDimensionOfARenamedFeature) {
  EquationWriter in(1);
  in.Begin("\"D1@Block\" = 20");
  in.DimensionValue(0.02);
  in.Dimension(kDistance, kLength, "D1", 0.02, 33);
  AppendText(in.out, "\"D1@Boss\"");
  in.End();
  in.Finish();
  const auto stream = internal::ReadEquations(in.out, TwoFeatures());
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->equations.equations.size(), 1);
  EXPECT_EQ(stream->equations.equations[0].value, DimensionValue(Length{0.02}));
  ASSERT_EQ(stream->dimensions.size(), 1);
  EXPECT_EQ(stream->dimensions[0].feature_id, FeatureId{34});
}

// A sketch also keeps the earlier states of a parameter.
TEST(EquationTest, IgnoresDimensionsWithAnotherValue) {
  EquationWriter in(1);
  in.Begin("\"D1@Block\" = 20");
  in.DimensionValue(0.02);
  in.Dimension(kDistance, kLength, "D1", 0.01, 33);
  AppendText(in.out, "\"D1@Block\"");
  in.End();
  in.Finish();
  const auto stream = internal::ReadEquations(in.out, TwoFeatures());
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->equations.equations.size(), 1);
  EXPECT_EQ(stream->equations.equations[0].state, EquationState::kActive);
  EXPECT_FALSE(stream->equations.equations[0].value);
  EXPECT_TRUE(stream->dimensions.empty());
}

TEST(EquationTest, FindsSuppressedFeatures) {
  EquationWriter in(1);
  in.Begin("\"Block\" = \"suppressed\"");
  in.FeatureName("\"Block\"");
  in.End("");
  in.Finish();
  const auto equations = Read(in);
  ASSERT_EQ(equations.size(), 1);
  EXPECT_EQ(equations[0].target, (EquationSymbol{EquationSymbolKind::kFeature,
                                                 "Block", FeatureId{34}}));
  // This is a value and no name.
  EXPECT_TRUE(equations[0].references.empty());
  EXPECT_FALSE(equations[0].value);
}

TEST(EquationTest, DoesNotChooseBetweenFeaturesWithTheSameName) {
  EquationWriter in(1);
  in.Begin("\"Block\" = \"suppressed\"");
  in.FeatureName("\"Block\"");
  in.End("");
  in.Finish();
  auto features = TwoFeatures();
  features[0].name = "Block";
  const auto stream = internal::ReadEquations(in.out, features);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->equations.equations.size(), 1);
  ASSERT_TRUE(stream->equations.equations[0].target);
  EXPECT_FALSE(stream->equations.equations[0].target->feature_id);
}

// The mark of a text could also be the number of a class.
TEST(EquationTest, FindsMissingTargets) {
  EquationWriter in(1);
  in.Begin("\"D1@Block@Other.Part\" = 5");
  in.Missing("\"D1@Block@Other.Part\"");
  in.End();
  in.Finish();
  const auto equations = Read(in);
  ASSERT_EQ(equations.size(), 1);
  EXPECT_EQ(equations[0].state, EquationState::kUnresolved);
  EXPECT_EQ(equations[0].target,
            (EquationSymbol{EquationSymbolKind::kDimension,
                            "D1@Block@Other.Part", std::nullopt}));
  EXPECT_FALSE(equations[0].value);
}

struct StateCase {
  StoredFlags flags;
  EquationState expected;
};
class EquationStateTest : public testing::TestWithParam<StateCase> {};

TEST_P(EquationStateTest, ReadsTheFlags) {
  EquationWriter in(1);
  in.Begin("\"Wide\" = 90", GetParam().flags);
  in.Variable("\"Wide\"");
  in.End();
  in.Finish();
  const auto equations = Read(in);
  ASSERT_EQ(equations.size(), 1);
  EXPECT_EQ(equations[0].state, GetParam().expected);
  EXPECT_EQ(equations[0].value.has_value(),
            GetParam().expected == EquationState::kActive);
}
INSTANTIATE_TEST_SUITE_P(
    States, EquationStateTest,
    testing::Values(StateCase{{}, EquationState::kActive},
                    StateCase{{kUnsolved}, EquationState::kUnresolved},
                    StateCase{{kLeftOut, kAlways | kSuppressed},
                              EquationState::kSuppressed},
                    StateCase{{kUnsolved, kAlways | kDisabled},
                              EquationState::kDisabled},
                    StateCase{{0, 0}, EquationState::kUnknown},
                    StateCase{{2, kAlways}, EquationState::kUnknown},
                    StateCase{{0, kAlways, 2}, EquationState::kUnknown}));

TEST(EquationTest, ReadsDisabledAndLinkedOnes) {
  EquationWriter in(1);
  in.Begin("\"Wide\" = 90", {0, kAlways, 1});
  in.Variable("\"Wide\"");
  in.End();
  in.Finish("C:\\folder/values.txt", 1, {"wide", "other"});
  in.Begin("\"High\" = 10", {0, kAlways | kDisabled});
  in.Variable("\"High\"");
  in.End();
  const auto stream = internal::ReadEquations(in.out, {});
  ASSERT_TRUE(stream);
  EXPECT_EQ(stream->equations.linked_file, "values.txt");
  const auto& equations = stream->equations.equations;
  ASSERT_EQ(equations.size(), 2);
  EXPECT_TRUE(equations[0].is_linked);
  EXPECT_EQ(equations[1].state, EquationState::kDisabled);
  EXPECT_FALSE(equations[1].is_linked);
}

TEST(EquationTest, IsEmptyWithoutEquations) {
  EXPECT_TRUE(internal::ReadEquations({}, {}));
  EXPECT_EQ(Read(EquationWriter(0)), std::vector<Equation>{});
}

TEST(EquationTest, FailsForEveryTruncation) {
  EquationWriter in(1);
  const std::size_t begin = in.out.size();
  in.Begin("\"Wide\" = 90");
  in.Variable("\"Wide\"");
  in.End();
  in.Finish();
  ASSERT_TRUE(internal::ReadEquations(in.out, {}));
  for (std::size_t size = begin; size < in.out.size(); ++size)
    EXPECT_FALSE(internal::ReadEquations({in.out.data(), size}, {})) << size;
}

TEST(EquationTest, FailsForAWrongLinkMark) {
  EquationWriter in(1);
  in.Begin("\"Wide\" = 90");
  in.Variable("\"Wide\"");
  in.End();
  AppendU16(in.out, 0);
  AppendText(in.out, "");
  AppendU32(in.out, 2);
  AppendZeros(in.out, 14);
  EXPECT_FALSE(internal::ReadEquations(in.out, {}));
}

TEST(EquationTest, HasNamesForAllValues) {
  EXPECT_STREQ(ToString(EquationSymbolKind::kUnknown), "unknown");
  EXPECT_STREQ(ToString(EquationSymbolKind::kGlobalVariable),
               "global variable");
  EXPECT_STREQ(ToString(EquationSymbolKind::kDimension), "dimension");
  EXPECT_STREQ(ToString(EquationSymbolKind::kFeature), "feature");
  EXPECT_STREQ(ToString(EquationSymbolKind::kFileProperty), "file property");
  EXPECT_STREQ(ToString(EquationState::kUnknown), "unknown");
  EXPECT_STREQ(ToString(EquationState::kActive), "active");
  EXPECT_STREQ(ToString(EquationState::kSuppressed), "suppressed");
  EXPECT_STREQ(ToString(EquationState::kDisabled), "disabled");
  EXPECT_STREQ(ToString(EquationState::kUnresolved), "unresolved");
}

}  // namespace
}  // namespace openswfeat
