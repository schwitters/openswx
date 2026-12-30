// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/feature_bodies.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

using Numbers = std::vector<uint32_t>;

struct StoredBodies {
  Numbers results;
  Numbers changed = {};
  /// Absent if it is that of the results.
  std::optional<uint32_t> id_count = {};
  uint32_t kind = 3;
  uint32_t has_objects = 0;
};

class BodyWriter : public FeatureWriter {
 public:
  BodyWriter() { Feature("moSensorFolder_c", 22, "Sensors"); }

  void Add(uint32_t id, const std::string& class_name = "moICE_c") {
    Feature(class_name, id, "Feature" + std::to_string(id));
  }
  void Bodies(const StoredBodies& bodies) {
    AppendZeros(out, 10);
    AppendU32(out, 1);
    List(bodies.results);
    AppendU32(out, bodies.changed.empty() ? 0 : 1);
    if (!bodies.changed.empty()) List(bodies.changed);
    AppendU16(out, 0);
    const auto ids = static_cast<uint32_t>(bodies.results.size());
    AppendU32(out, bodies.id_count.value_or(ids));
    for (uint32_t i = 0; i < bodies.id_count.value_or(ids); ++i)
      AppendU32(out, 101 + i);
    AppendU32(out, bodies.kind);
    AppendU32(out, bodies.has_objects);
    AppendU16(out, 0xffff);
  }

 private:
  void List(const Numbers& numbers) {
    AppendU16(out, static_cast<uint32_t>(numbers.size()));
    for (const uint32_t number : numbers) {
      if (number >= 0x7fff) {
        AppendU16(out, 0x7fff);
        AppendU32(out, number);
      } else {
        AppendU16(out, number);
      }
    }
  }
};

// The bodies of the features behind the folder.
std::vector<std::optional<FeatureBodies>> Read(const Bytes& data) {
  std::vector<std::optional<FeatureBodies>> result;
  const auto stream = internal::ReadFeatureStream(data);
  EXPECT_TRUE(stream);
  if (!stream) return result;
  std::size_t unreadable = 0;
  for (const auto& feature : stream->features) {
    result.push_back(feature.bodies);
    if (feature.bodies && feature.bodies->unreadable > 0) ++unreadable;
  }
  EXPECT_EQ(stream->unreadable_bodies, unreadable);
  result.erase(result.begin());
  return result;
}

// @param index Position behind the folder.
BodyReference Body(uint32_t id, std::size_t index, std::size_t position = 0) {
  return {FeatureId{id}, index + 1, position};
}

TEST(FeatureBodiesTest, AreFollowedThroughTheFeatures) {
  BodyWriter in;
  in.Add(30);
  in.Bodies({.results = {60}});
  in.Add(31);
  in.Bodies({.results = {0x12345}});
  // Cuts the second body into two.
  in.Add(32);
  in.Bodies({.results = {62, 63}, .changed = {0x12345}, .has_objects = 1});
  // Joins a part of it with the first body.
  in.Add(33);
  in.Bodies({.results = {64}, .changed = {63, 60}, .has_objects = 1});
  const auto bodies = Read(in.out);
  ASSERT_EQ(bodies.size(), 4);
  EXPECT_EQ(bodies[0], (FeatureBodies{1, {}, 0}));
  EXPECT_EQ(bodies[1], (FeatureBodies{1, {}, 0}));
  EXPECT_EQ(bodies[2], (FeatureBodies{2, {Body(31, 1)}, 0}));
  EXPECT_EQ(bodies[3], (FeatureBodies{1, {Body(32, 2, 1), Body(30, 0)}, 0}));
}

TEST(FeatureBodiesTest, HaveOtherForms) {
  for (const StoredBodies& form :
       {StoredBodies{.results = {60}, .id_count = 3},
        StoredBodies{.results = {60}, .kind = 0},
        StoredBodies{.results = {60}, .has_objects = 1}}) {
    BodyWriter in;
    in.Add(30);
    in.Bodies(form);
    EXPECT_EQ(Read(in.out).front(), (FeatureBodies{1, {}, 0}));
  }
}

TEST(FeatureBodiesTest, FollowTheSketchesAndThreadsInsideOfTheFeature) {
  BodyWriter in;
  in.Add(30, "moHoleWzd_c");
  in.Add(31, "moProfileFeature_c");
  in.Add(32, "moCosmeticThread_c");
  in.Bodies({.results = {60}});
  // These do not belong to the hole, which has its bodies already.
  in.Add(33, "moProfileFeature_c");
  in.Bodies({.results = {61}});
  const auto bodies = Read(in.out);
  ASSERT_EQ(bodies.size(), 4);
  EXPECT_EQ(bodies[0], (FeatureBodies{1, {}, 0}));
  for (const std::size_t i : {1, 2, 3}) EXPECT_FALSE(bodies[i]) << i;
}

TEST(FeatureBodiesTest, CountUnknownBodies) {
  BodyWriter in;
  in.Add(30);
  in.Bodies({.results = {60}});
  in.Add(31);
  in.Bodies({.results = {61}, .changed = {60, 59}});
  EXPECT_EQ(Read(in.out).back(), (FeatureBodies{1, {Body(30, 0)}, 1}));
}

TEST(FeatureBodiesTest, DoNotGuessBetweenTwoFeatures) {
  BodyWriter in;
  in.Add(30);
  in.Bodies({.results = {60}});
  in.Add(31);
  in.Bodies({.results = {60}});
  in.Add(32);
  in.Bodies({.results = {61}, .changed = {60}});
  EXPECT_EQ(Read(in.out).back(), (FeatureBodies{1, {}, 1}));
}

TEST(FeatureBodiesTest, AreAbsentIfTheyDoNotFit) {
  for (const StoredBodies& form :
       {StoredBodies{.results = {}}, StoredBodies{.results = {60}, .kind = 1},
        StoredBodies{.results = {60, 61}, .id_count = 1},
        StoredBodies{.results = {60}, .has_objects = 2}}) {
    BodyWriter in;
    in.Add(30);
    in.Bodies(form);
    EXPECT_FALSE(Read(in.out).front());
  }
}

TEST(FeatureBodiesTest, AreAbsentIfTheyAreThereTwice) {
  BodyWriter in;
  in.Add(30);
  in.Bodies({.results = {60}});
  in.Bodies({.results = {61}});
  EXPECT_FALSE(Read(in.out).front());
}

TEST(FeatureBodiesTest, AreAbsentIfTheStreamEnds) {
  BodyWriter in;
  in.Add(30);
  const std::size_t begin = in.out.size();
  in.Bodies({.results = {60}, .changed = {59}});
  // The last two bytes belong to what follows.
  for (std::size_t size = begin; size + 2 < in.out.size(); ++size) {
    const Bytes data(in.out.begin(),
                     in.out.begin() + static_cast<std::ptrdiff_t>(size));
    EXPECT_FALSE(Read(data).front()) << size;
  }
}

}  // namespace
}  // namespace openswfeat
