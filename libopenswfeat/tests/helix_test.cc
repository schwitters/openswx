// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/helix.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kMinusOne = 0xffffffff;

struct StoredHelix {
  double start_angle = 0.5;
  uint32_t is_forward = 1;
  uint32_t is_clockwise = 0;
  double height = 0.01;
  double pitch = 0.002;
  double revolutions = 5;
  double taper = 0;
  double radius = 0.005;
  uint8_t has_variable_pitch = 0;
  uint32_t definition = 0;
  /// Value of the dimension of the pitch if it differs.
  std::optional<double> other_pitch;
  bool has_start_dimension = true;
  /// How often the values are there.
  int copies = 1;
};

class HelixWriter : public DimensionWriter {
 public:
  HelixWriter() { Feature("moSensorFolder_c", 22, "Sensors"); }

  void Helix(const StoredHelix& helix) {
    Feature("moHelix_c", 40, "Helix");
    for (int i = 0; i < helix.copies; ++i) Values(helix);
    if (helix.has_variable_pitch == 0) {
      if (helix.height != 0) Size("D3", helix.height);
      Size("D4", helix.other_pitch.value_or(helix.pitch));
      Size("D5", helix.revolutions);
      if (helix.taper != 0)
        Size("D6", helix.taper < 0 ? -helix.taper : helix.taper);
    }
    AppendZeros(out, 40);
    AppendU32(out, helix.definition);
    if (helix.has_start_dimension) Size("D7", helix.start_angle);
    AppendZeros(out, 20);
  }

 private:
  void Values(const StoredHelix& helix) {
    AppendZeros(out, 9);
    Number(helix.start_angle);
    AppendU32(out, helix.is_forward);
    AppendU32(out, helix.is_clockwise);
    for (const double value : {helix.height, helix.pitch, helix.revolutions,
                               helix.taper, helix.radius})
      Number(value);
    AppendZeros(out, 40);
    out.push_back(helix.has_variable_pitch);
  }
  void Size(const std::string& name, double value) {
    Shown();
    Dimension("ParallelPlaneDistanceDim_c", "moLengthParameter_c", name, value,
              1);
    AppendText(out, "");
  }
};

struct Result {
  std::optional<Helix> helix;
  std::size_t incomplete = 0;
};

Result Read(const std::vector<StoredHelix>& helices) {
  HelixWriter in;
  for (const auto& helix : helices) in.Helix(helix);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream) return {};
  return {stream->features.back().helix, stream->incomplete_helices};
}
Result Read(const StoredHelix& helix) { return Read(std::vector{helix}); }

TEST(HelixTest, HasItsSizes) {
  const auto read = Read(StoredHelix{});
  ASSERT_TRUE(read.helix);
  EXPECT_EQ(read.helix->height, 0.01);
  EXPECT_EQ(read.helix->pitch, 0.002);
  EXPECT_EQ(read.helix->revolutions, 5);
  EXPECT_EQ(read.helix->start_angle, 0.5);
  EXPECT_EQ(read.helix->radius, 0.005);
  EXPECT_FALSE(read.helix->taper_angle);
  EXPECT_EQ(read.incomplete, 0);
}

TEST(HelixTest, DefinitionsHaveNumbers) {
  for (const auto& [number, definition] :
       {std::pair{0U, HelixDefinition::kPitchAndRevolutions},
        std::pair{1U, HelixDefinition::kHeightAndRevolutions},
        std::pair{2U, HelixDefinition::kHeightAndPitch}}) {
    const auto read = Read(StoredHelix{.definition = number});
    ASSERT_TRUE(read.helix) << number;
    EXPECT_EQ(read.helix->definition, definition);
  }
}

TEST(HelixTest, HasTwoDirections) {
  const auto forward = Read(StoredHelix{});
  ASSERT_TRUE(forward.helix);
  EXPECT_FALSE(forward.helix->is_reversed);
  EXPECT_FALSE(forward.helix->is_clockwise);
  for (const uint32_t clockwise : {1U, kMinusOne}) {
    const auto read =
        Read(StoredHelix{.is_forward = 0, .is_clockwise = clockwise});
    ASSERT_TRUE(read.helix);
    EXPECT_TRUE(read.helix->is_reversed);
    EXPECT_TRUE(read.helix->is_clockwise);
  }
}

TEST(HelixTest, TaperGoesInwardsOrOutwards) {
  for (const double taper : {-0.05, 0.07}) {
    const auto read = Read(StoredHelix{.taper = taper});
    ASSERT_TRUE(read.helix);
    EXPECT_EQ(read.helix->taper_angle, taper);
    EXPECT_EQ(read.incomplete, 0);
  }
}

TEST(HelixTest, SpiralHasNoHeight) {
  const auto read = Read(StoredHelix{.height = 0, .definition = 3});
  ASSERT_TRUE(read.helix);
  EXPECT_EQ(read.helix->definition, HelixDefinition::kSpiral);
  EXPECT_FALSE(read.helix->height);
  EXPECT_EQ(read.incomplete, 0);
}

TEST(HelixTest, VariablePitchIsIncomplete) {
  const auto read = Read(StoredHelix{.has_variable_pitch = 1, .definition = 2});
  ASSERT_TRUE(read.helix);
  EXPECT_TRUE(read.helix->has_variable_pitch);
  EXPECT_EQ(read.incomplete, 1);
}

TEST(HelixTest, UncertainValuesAreIncomplete) {
  const std::vector<StoredHelix> helices{{.is_forward = 2},
                                         {.is_clockwise = 2},
                                         {.height = -0.01},
                                         {.pitch = 0},
                                         {.revolutions = 0},
                                         {.taper = 2},
                                         {.radius = 0},
                                         {.has_variable_pitch = 2},
                                         {.definition = 4},
                                         {.definition = 3},
                                         {.height = 0},
                                         {.other_pitch = 0.003},
                                         {.has_start_dimension = false},
                                         {.copies = 2}};
  for (std::size_t i = 0; i < helices.size(); ++i) {
    const auto read = Read(helices[i]);
    EXPECT_FALSE(read.helix) << i;
    EXPECT_EQ(read.incomplete, 1) << i;
  }
}

TEST(HelixTest, CopiesMustAgree) {
  EXPECT_TRUE(Read({StoredHelix{}, StoredHelix{}}).helix);
  const auto read = Read({StoredHelix{}, StoredHelix{.pitch = 0.003}});
  EXPECT_FALSE(read.helix);
  EXPECT_EQ(read.incomplete, 1);
}

}  // namespace
}  // namespace openswfeat
