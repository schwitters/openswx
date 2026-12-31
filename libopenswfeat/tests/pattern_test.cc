// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/pattern.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kTime = 0x6b33861f;
constexpr uint32_t kListTag = 0x8009;

class PatternWriter : public FeatureWriter {
 public:
  explicit PatternWriter(uint32_t start = kStart) : FeatureWriter(start) {
    // The class of the names is recognised here.
    Feature("moSensorFolder_c", 22, "Sensors");
  }

  /// @return The number that other objects refer to it with.
  uint32_t Add(const std::string& class_name, uint32_t id) {
    Feature(class_name, id, class_name + std::to_string(id));
    return next() - 2;  // The name is an object, too.
  }
  void Number(uint32_t number) {
    if (number < 0x7fff) {
      AppendU16(out, number);
    } else {
      AppendU16(out, 0x7fff);
      AppendU32(out, number);
    }
  }
  void Profile(uint32_t owner) {
    Number(owner);
    AppendU16(out, 1);
    AppendU32(out, 1);
    Number(owner);
    AppendZeros(out, 20);
  }
  void NewFace(uint32_t owner, uint32_t id, uint32_t time = kTime) {
    Number(owner);
    Tag(kOtherTag);
    AppendU16(out, 7);
    AppendU32(out, id);
    AppendU32(out, time);
    AppendZeros(out, 20);
  }
  void RepeatedBodies(uint32_t count) {
    for (int i = 0; i < 2; ++i) {
      AppendU16(out, kListTag);
      AppendU16(out, 0);
    }
    AppendU32(out, 1);
    AppendU16(out, 0);
    AppendU16(out, 1);
    AppendZeros(out, 3);
    AppendU16(out, kListTag);
    AppendU16(out, count);
    AppendZeros(out, 20);
  }
  void Repeated(const std::vector<uint32_t>& numbers) {
    AppendU16(out, kListTag);
    AppendU16(out, static_cast<uint32_t>(numbers.size()));
    for (const uint32_t number : numbers) Number(number);
    AppendU16(out, kListTag);
    AppendU16(out, 0);
    AppendU32(out, 1);
    AppendZeros(out, 20);
  }
};

struct Result {
  std::vector<std::pair<uint32_t, std::size_t>> features;  // number and index
  std::size_t unreadable = 0;
  bool operator==(const Result&) const = default;
};

// What the last feature repeats.
std::optional<Result> Read(const Bytes& data) {
  const auto stream = internal::ReadFeatureStream(data);
  if (!stream) return std::nullopt;
  const auto& repeated = stream->features.back().repeated_features;
  EXPECT_EQ(stream->unreadable_patterns,
            repeated && repeated->unreadable == 0 ? 0 : 1);
  if (!repeated) return std::nullopt;
  Result result{{}, repeated->unreadable};
  for (const auto& feature : repeated->features)
    result.features.emplace_back(feature.id.value, feature.index);
  return result;
}

const Result kUnreadable{{}, 1};

TEST(RepeatedFeaturesTest, AreFoundByTheirProfiles) {
  for (const std::string name :
       {"moLPattern_c", "moCirPattern_c", "moMirrorPattern_c",
        "moSketchPattern_c", "moCurvePattern_c", "moAPattern_c"}) {
    PatternWriter in;
    in.Add("moICE_c", 30);
    const uint32_t second = in.Add("moICE_c", 31);
    in.Profile(second);
    const uint32_t third = in.Add("moICE_c", 32);
    in.Profile(third);
    in.Add("moICE_c", 33);
    in.Add(name, 40);
    in.Repeated({third, second});
    EXPECT_EQ(Read(in.out), (Result{{{32, 3}, {31, 2}}, 0})) << name;
  }
}

TEST(RepeatedFeaturesTest, AreFoundByTheirFaces) {
  PatternWriter in;
  in.Add("Fillet_c", 30);
  const uint32_t second = in.Add("Fillet_c", 31);
  in.NewFace(second, 31);
  in.Add("Fillet_c", 32);
  in.Add("moMirrorPattern_c", 40);
  in.Repeated({second});
  EXPECT_EQ(Read(in.out), (Result{{{31, 2}}, 0}));
}

TEST(RepeatedFeaturesTest, IgnoreFacesOfOtherFeatures) {
  for (const auto& [id, time] :
       {std::pair{30U, kTime}, std::pair{31U, uint32_t{5}}}) {
    PatternWriter in;
    in.Add("Fillet_c", 30);
    in.BytesLikeObjects(5, 3);
    const uint32_t second = in.Add("Fillet_c", 31);
    in.NewFace(second, id, time);
    in.Add("Fillet_c", 32);
    in.Add("moMirrorPattern_c", 40);
    in.Repeated({second});
    EXPECT_EQ(Read(in.out), kUnreadable) << id;
  }
}

TEST(RepeatedFeaturesTest, AreFoundIfTheyDeclareTheirClass) {
  PatternWriter in;
  const uint32_t hole = in.Add("moHoleWzd_c", 30);
  in.Add("moHoleWzd_c", 31);
  in.Add("moLPattern_c", 40);
  in.Repeated({hole});
  EXPECT_EQ(Read(in.out), (Result{{{30, 1}}, 0}));
}

TEST(RepeatedFeaturesTest, AreFoundBetweenTheirNeighbours) {
  PatternWriter in;
  in.Add("moHoleWzd_c", 29);
  in.Profile(in.Add("moICE_c", 30));
  const uint32_t hole = in.Add("moHoleWzd_c", 31);
  // They are stored inside the hole and cannot be repeated.
  in.Add("moProfileFeature_c", 32);
  in.Add("moCosmeticThread_c", 33);
  in.Profile(in.Add("moICE_c", 34));
  in.Add("moHoleWzd_c", 35);
  in.Add("moLPattern_c", 40);
  in.Repeated({hole});
  EXPECT_EQ(Read(in.out), (Result{{{31, 3}}, 0}));
}

TEST(RepeatedFeaturesTest, CountsWhatIsNotCertain) {
  PatternWriter in;
  in.Add("moHoleWzd_c", 29);
  const uint32_t boss = in.Add("moICE_c", 30);
  in.Profile(boss);
  in.BytesLikeObjects(5, 3);
  const uint32_t hole = in.Add("moHoleWzd_c", 31);
  in.Add("moHoleWzd_c", 32);
  in.Add("moLPattern_c", 40);
  in.Repeated({hole, boss});
  EXPECT_EQ(Read(in.out), (Result{{{30, 2}}, 1}));
}

TEST(RepeatedFeaturesTest, PartsBehindASketchCanBelongToAnotherFeature) {
  PatternWriter in;
  in.Add("moSketchHole", 29);
  const uint32_t hole = in.Add("moSketchHole", 30);
  in.Add("moProfileFeature_c", 31);
  in.Profile(hole);
  in.Add("moLPattern_c", 40);
  in.Repeated({hole});
  EXPECT_EQ(Read(in.out), (Result{{{30, 2}}, 0}));
}

TEST(RepeatedFeaturesTest, NumbersOfOtherObjectsAreUnreadable) {
  PatternWriter in;
  const uint32_t class_number = in.next();
  in.Add("moICE_c", 30);
  const uint32_t other = in.next() + 1;
  in.Object("moEndSpec_c");
  AppendZeros(in.out, 20);
  in.Add("moLPattern_c", 40);
  const Bytes start = in.out;
  for (const uint32_t number : {class_number, other}) {
    in.out = start;
    in.Repeated({number});
    EXPECT_EQ(Read(in.out), kUnreadable) << number;
  }
}

TEST(RepeatedFeaturesTest, AreInFrontOfThePattern) {
  PatternWriter in;
  in.Add("moICE_c", 30);
  const uint32_t pattern = in.Add("moLPattern_c", 40);
  in.Repeated({pattern});
  EXPECT_EQ(Read(in.out), kUnreadable);
}

TEST(RepeatedFeaturesTest, EachIsRepeatedOnce) {
  PatternWriter in;
  const uint32_t boss = in.Add("moICE_c", 30);
  in.Profile(boss);
  in.Add("moLPattern_c", 40);
  in.Repeated({boss, boss});
  EXPECT_EQ(Read(in.out), (Result{{{30, 1}}, 1}));
}

TEST(RepeatedFeaturesTest, TwoOwnersOfANumberContradictEachOther) {
  PatternWriter in;
  in.Add("moICE_c", 29);
  in.BytesLikeObjects(5, 3);
  const uint32_t first = in.Add("moICE_c", 30);
  in.Profile(first);
  in.Add("moICE_c", 31);
  in.Profile(first);
  in.Add("moLPattern_c", 40);
  in.Repeated({first});
  EXPECT_EQ(Read(in.out), kUnreadable);
}

// Such a number would need more objects than there can be.
TEST(RepeatedFeaturesTest, IgnoreImpossibleNumbersOfOwners) {
  PatternWriter in;
  in.Add("moICE_c", 29);
  in.Profile(in.next() + 1000);
  const uint32_t first = in.Add("moICE_c", 30);
  in.Profile(first);
  in.Add("moICE_c", 31);
  in.Add("moLPattern_c", 40);
  in.Repeated({first});
  EXPECT_EQ(Read(in.out), (Result{{{30, 2}}, 0}));
}

TEST(RepeatedFeaturesTest, AbsentWithoutExactlyOneList) {
  for (const int count : {0, 2}) {
    PatternWriter in;
    const uint32_t boss = in.Add("moICE_c", 30);
    in.Profile(boss);
    in.Add("moLPattern_c", 40);
    for (int i = 0; i < count; ++i) in.Repeated({boss});
    EXPECT_EQ(Read(in.out), std::nullopt) << count;
  }
}

TEST(RepeatedFeaturesTest, AbsentIfTheStoredPatternsDisagree) {
  for (const bool agree : {true, false}) {
    PatternWriter in;
    const uint32_t first = in.Add("moICE_c", 30);
    in.Profile(first);
    const uint32_t second = in.Add("moICE_c", 31);
    in.Profile(second);
    in.Add("moLPattern_c", 40);
    in.Repeated({first});
    in.Add("moLPattern_c", 40);
    in.Repeated({agree ? first : second});
    EXPECT_EQ(Read(in.out),
              agree ? std::optional(Result{{{30, 1}}, 0}) : std::nullopt);
  }
}

TEST(RepeatedFeaturesTest, CanBeBodiesInstead) {
  const auto read = [](const std::vector<uint32_t>& counts) {
    PatternWriter in;
    in.Add("moICE_c", 30);
    in.Add("moLPattern_c", 40);
    for (const uint32_t count : counts) in.RepeatedBodies(count);
    return internal::ReadFeatureStream(in.out);
  };
  const auto stream = read({3});
  ASSERT_TRUE(stream);
  const auto& repeated = stream->features.back().repeated_features;
  ASSERT_TRUE(repeated);
  EXPECT_EQ(repeated->bodies, 3);
  EXPECT_TRUE(repeated->features.empty());
  EXPECT_EQ(stream->unreadable_patterns, 0);
  for (const auto& counts : {std::vector<uint32_t>{0}, {1, 2}}) {
    const auto unclear = read(counts);
    ASSERT_TRUE(unclear);
    EXPECT_FALSE(unclear->features.back().repeated_features);
    EXPECT_EQ(unclear->unreadable_patterns, 1);
  }
}

// Some bytes only look like the number of a feature.
TEST(RepeatedFeaturesTest, IgnoreNumbersInTheWrongOrder) {
  PatternWriter in;
  const uint32_t boss = in.Add("moICE_c", 30);
  in.Profile(boss + 500);
  in.Profile(boss);
  in.Add("moICE_c", 31);
  in.Object("moEndSpec_c");  // tells that the numbers here are still smaller
  AppendZeros(in.out, 20);
  const uint32_t hole = in.Add("moCut_c", 32);
  in.Add("moLPattern_c", 40);
  in.Repeated({boss, hole});
  EXPECT_EQ(Read(in.out), (Result{{{30, 1}, {32, 3}}, 0}));
}

TEST(RepeatedFeaturesTest, OtherFeaturesHaveNone) {
  PatternWriter in;
  const uint32_t boss = in.Add("moICE_c", 30);
  in.Profile(boss);
  in.Add("moHoleWzd_c", 31);
  in.Repeated({boss});
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  EXPECT_FALSE(stream->features.back().repeated_features);
  EXPECT_EQ(stream->unreadable_patterns, 0);
}

TEST(RepeatedFeaturesTest, CanHaveLongNumbers) {
  constexpr uint32_t kLongStart = 0x9000;
  PatternWriter in(kLongStart);
  in.Add("moICE_c", 30);
  const uint32_t second = in.Add("moICE_c", 31);
  in.Profile(second);
  in.Add("moICE_c", 32);
  in.Add("moLPattern_c", 40);
  in.Repeated({second});
  EXPECT_EQ(Read(in.out), (Result{{{31, 2}}, 0}));
}

TEST(RepeatedFeaturesTest, SurvivesTruncation) {
  PatternWriter in;
  const uint32_t boss = in.Add("moICE_c", 30);
  in.Profile(boss);
  in.Add("moLPattern_c", 40);
  const std::size_t begin = in.out.size();
  in.Repeated({boss});
  constexpr std::size_t kZerosBehindList = 20;
  for (std::size_t size = begin; size < in.out.size() - kZerosBehindList;
       ++size) {
    const auto stream =
        internal::ReadFeatureStream(std::span(in.out).first(size));
    ASSERT_TRUE(stream);
    EXPECT_FALSE(stream->features.back().repeated_features) << size;
    EXPECT_EQ(stream->unreadable_patterns, 1) << size;
  }
}

}  // namespace
}  // namespace openswfeat
