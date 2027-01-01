// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/scale.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

struct StoredScale {
  uint32_t is_uniform = 1;
  std::array<double, 3> factors{1.5, 1.5, 1.5};
  uint32_t center = 0;
  std::size_t zeros = 18;
  int copies = 1;
};

class ScaleWriter : public DimensionWriter {
 public:
  ScaleWriter() { Feature("moSensorFolder_c", 22, "Sensors"); }

  void Scale(const StoredScale& scale) {
    Feature("moScale_c", 40, "Scale");
    for (int i = 0; i < scale.copies; ++i) {
      AppendU32(out, 7);
      AppendZeros(out, scale.zeros);
      AppendU32(out, scale.is_uniform);
      for (const double factor : scale.factors) Number(factor);
      AppendU32(out, scale.center);
      AppendU16(out, 0);
      AppendU16(out, 1);
    }
    AppendU32(out, 7);
  }
};

struct Result {
  Scale scale;
  std::size_t incomplete = 0;
};

std::optional<Result> Read(const std::vector<StoredScale>& scales) {
  ScaleWriter in;
  for (const auto& scale : scales) in.Scale(scale);
  const auto stream = internal::ReadFeatureStream(in.out);
  if (!stream || !stream->features.back().scale) return std::nullopt;
  return Result{*stream->features.back().scale, stream->incomplete_scales};
}

TEST(ScaleTest, HasFactorAndCenter) {
  const auto result = Read({{}});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->scale, (Scale{1.5, ScaleCenter::kCentroid}));
  EXPECT_EQ(result->incomplete, 0);
}

TEST(ScaleTest, OtherCentersAreUnknown) {
  const auto result = Read({{.center = 1}});
  ASSERT_TRUE(result);
  EXPECT_EQ(result->scale, (Scale{1.5, ScaleCenter::kUnknown}));
  EXPECT_EQ(result->incomplete, 1);
}

TEST(ScaleTest, UncertainFactorsAreAbsent) {
  constexpr double kNotANumber = std::numeric_limits<double>::quiet_NaN();
  const std::vector<StoredScale> uncertain{
      {.factors = {1.5, 1.5, 2}},
      {.is_uniform = 0},
      {.factors = {0, 0, 0}},
      {.factors = {-1, -1, -1}},
      {.factors = {kNotANumber, kNotANumber, kNotANumber}},
      {.zeros = 14},  // the number in front ends with three more
      {.copies = 2}};
  for (const auto& scale : uncertain) {
    const auto result = Read({scale});
    ASSERT_TRUE(result);
    EXPECT_EQ(result->scale, Scale{});
    EXPECT_EQ(result->incomplete, 1);
  }
}

TEST(ScaleTest, StoredTwiceMustAgree) {
  const auto same = Read({{}, {}});
  ASSERT_TRUE(same);
  EXPECT_EQ(same->scale.factor, 1.5);
  const auto different = Read({{}, {.factors = {2, 2, 2}}});
  ASSERT_TRUE(different);
  EXPECT_EQ(different->scale, Scale{});
  EXPECT_EQ(different->incomplete, 1);
}

// The stream can end anywhere.
TEST(ScaleTest, TruncatedStream) {
  ScaleWriter in;
  const std::size_t begin = in.out.size();
  in.Scale({});
  for (std::size_t size = begin; size < in.out.size(); ++size)
    EXPECT_TRUE(internal::ReadFeatureStream(std::span(in.out).first(size)));
}

}  // namespace
}  // namespace openswfeat
