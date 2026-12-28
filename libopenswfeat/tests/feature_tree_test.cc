// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/feature_tree.h"

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "configuration_states.h"
#include "feature_stream.h"
#include "modern_file_builder.h"

namespace openswfeat {
namespace {

using openswx::test::AppendU16;
using openswx::test::AppendU32;
using openswx::test::Bytes;

constexpr uint32_t kStart = 100;   // number of the first class of a stream
constexpr uint32_t kNameTag = 4;   // class of the names, known from elsewhere
constexpr uint32_t kOtherTag = 7;  // any other class from elsewhere

void AppendText(Bytes& out, std::string_view text) {
  out.insert(out.end(), {0xff, 0xfe, 0xff, static_cast<uint8_t>(text.size())});
  for (const char c : text) AppendU16(out, static_cast<uint8_t>(c));
}
void AppendZeros(Bytes& out, std::size_t size) {
  out.insert(out.end(), size, 0);
}

// Writes objects and counts them as SolidWorks does.
class ObjectWriter {
 public:
  explicit ObjectWriter(uint32_t next) : next_(next) {}

  void Object(const std::string& name) {
    if (const auto known = classes_.find(name); known != classes_.end()) {
      Tag(known->second);
      return;
    }
    AppendU16(out, 0xffff);
    AppendU16(out, 1);
    AppendU16(out, name.size());
    out.insert(out.end(), name.begin(), name.end());
    classes_[name] = next_;
    next_ += 2;
  }
  void Tag(uint32_t number) {
    if (number < 0x7fff) {
      AppendU16(out, 0x8000 | number);
    } else {
      AppendU16(out, 0x7fff);
      AppendU32(out, 0x80000000 | number);
    }
    ++next_;
  }
  [[nodiscard]] uint32_t next() const { return next_; }

  Bytes out;

 private:
  std::map<std::string, uint32_t> classes_;
  uint32_t next_;
};

class FeatureWriter : public ObjectWriter {
 public:
  explicit FeatureWriter(uint32_t start = kStart) : ObjectWriter(start) {
    AppendU32(out, start);
    AppendU16(out, 25);
  }
  void Feature(const std::string& class_name, uint32_t id,
               std::string_view name, bool suppressed = false,
               bool rolled_back = false, const Bytes& inputs = {0, 0}) {
    Object(class_name);
    Tag(kNameTag);
    AppendText(out, name);
    AppendU32(out, rolled_back ? 1 : 0);
    AppendU32(out, 0xc0000000);
    AppendU32(out, id);
    AppendU32(out, 0);
    AppendText(out, "");
    AppendU32(out, 0);
    AppendU16(out, 0);
    openswx::test::AppendAll(out, inputs);
    AppendU32(out, 0);
    AppendU16(out, suppressed ? 1 : 0);
    AppendZeros(out, 20);
  }
  void OtherObjects(uint32_t count) {
    for (; count > 0; --count) {
      Tag(kOtherTag);
      AppendZeros(out, 4);
    }
  }
};

std::vector<std::string> Classes(const std::vector<Feature>& features) {
  std::vector<std::string> result;
  for (const auto& feature : features) result.push_back(feature.class_name);
  return result;
}

TEST(FeatureStreamTest, ReadsNamesOrderAndFlags) {
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moProfileFeature_c", 26, "Sketch1");
  in.Feature("moExtrusion_c", 32, "Boss", true);
  in.Feature("moCut_c", 40, "Cut", false, true);
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->size(), 4);
  const auto& boss = (*features)[2];
  EXPECT_EQ(boss.name, "Boss");
  EXPECT_EQ(boss.id, FeatureId{32});
  EXPECT_EQ(boss.class_name, "moExtrusion_c");
  EXPECT_EQ(boss.suppression, Suppression::kSuppressed);
  EXPECT_EQ(boss.suppression_source, SuppressionSource::kConfiguration);
  EXPECT_FALSE(boss.rolled_back);
  EXPECT_EQ((*features)[3].suppression, Suppression::kActive);
  EXPECT_TRUE((*features)[3].rolled_back);
}

TEST(FeatureStreamTest, FindsTheClassesOfLaterFeatures) {
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moProfileFeature_c", 26, "Sketch1");
  in.OtherObjects(9);
  in.Feature("moExtrusion_c", 32, "Boss1");
  in.OtherObjects(5);
  in.Feature("moProfileFeature_c", 33, "Sketch2");
  in.Feature("moExtrusion_c", 40, "Boss2");
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  EXPECT_EQ(Classes(*features),
            (std::vector<std::string>{"moSensorFolder_c", "moProfileFeature_c",
                                      "moExtrusion_c", "moProfileFeature_c",
                                      "moExtrusion_c"}));
}

TEST(FeatureStreamTest, ReadsLongClassNumbers) {
  FeatureWriter in(0x9000);
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moProfileFeature_c", 26, "Sketch1");
  in.Feature("moProfileFeature_c", 33, "Sketch2");
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->size(), 3);
  EXPECT_EQ((*features)[2].class_name, "moProfileFeature_c");
}

// The bytes between the features could be objects or not, so both classes are
// possible.
TEST(FeatureStreamTest, DoesNotGuessTheClass) {
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  for (int i = 0; i < 5; ++i) AppendU16(in.out, 0x8000 | kOtherTag);
  in.Feature("moExtrusion_c", 32, "Boss1");
  in.Feature("moCut_c", 40, "Cut1");
  // The number of the cut if none of the bytes are objects, and that of the
  // extrusion if three of them are.
  in.Tag(kStart + 3 + 3);
  in.Tag(kNameTag);
  AppendText(in.out, "Later");
  AppendU32(in.out, 0);
  AppendU32(in.out, 0);
  AppendU32(in.out, 50);
  AppendZeros(in.out, 40);
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->size(), 4);
  EXPECT_EQ((*features)[3].class_name, "");
  EXPECT_EQ((*features)[3].possible_classes,
            (std::vector<std::string>{"moExtrusion_c", "moCut_c"}));
}

TEST(FeatureStreamTest, LeavesTheClassOpenWithoutTheFirstNumber) {
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moSensorFolder_c", 23, "Again");
  Bytes data = in.out;
  data.insert(data.begin(), {0, 0});
  const auto features = internal::ReadFeatureStream(data);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->size(), 2);
  EXPECT_EQ((*features)[0].class_name, "moSensorFolder_c");
  EXPECT_EQ((*features)[1].class_name, "");
  EXPECT_TRUE((*features)[1].possible_classes.empty());
}

TEST(FeatureStreamTest, SuppressionBehindInputs) {
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moExtrusion_c", 32, "Boss", true, false, {2, 0, 9, 0, 11, 0});
  // The second input is stored in place, so the flag cannot be found.
  in.Feature("moCut_c", 40, "Cut", true, false, {2, 0, 9, 0, 7, 0x80});
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->size(), 3);
  EXPECT_EQ((*features)[1].suppression, Suppression::kSuppressed);
  EXPECT_EQ((*features)[2].suppression, Suppression::kUnknown);
  EXPECT_EQ((*features)[2].suppression_source, SuppressionSource::kNone);
}

TEST(FeatureStreamTest, FoldersAndRepeatedFeatures) {
  FeatureWriter in;
  in.Feature("moFtrFolder_c", 62, "Folder1");
  in.Feature("moFtrFolder_c", 63, "Folder1___EndTag___");
  in.Feature("moFlatPattern_c", 70, "Flat");
  in.Feature("moFlatPattern_c", 70, "Flat");
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->size(), 3);
  EXPECT_FALSE((*features)[0].is_folder_end);
  EXPECT_TRUE((*features)[1].is_folder_end);
}

TEST(FeatureStreamTest, DamagedStreams) {
  EXPECT_FALSE(internal::ReadFeatureStream({}));
  EXPECT_FALSE(internal::ReadFeatureStream(Bytes(100, 0)));
  EXPECT_FALSE(internal::ReadFeatureStream(Bytes(100, 0xff)));
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moExtrusion_c", 32, "Boss1");
  in.Feature("moExtrusion_c", 33, "Boss2");
  for (std::size_t size = 0; size < in.out.size(); ++size) {
    const auto features =
        internal::ReadFeatureStream(std::span(in.out).first(size));
    if (features) EXPECT_LE(features->size(), 3);
  }
}

struct TestObject {
  uint32_t id;
  uint32_t state;
  bool has_colours = false;
};

class StatesWriter : public ObjectWriter {
 public:
  explicit StatesWriter(int version) : ObjectWriter(1), version_(version) {}

  void Configuration(const std::vector<TestObject>& objects) {
    AppendU16(out, objects.size());
    for (const auto& object : objects) Append(object);
    AppendU16(out, 0);
    AppendText(out, "Object");
    if (version_ > 13000) AppendText(out, "");
  }

 private:
  void Append(const TestObject& object) {
    Object("moPartConfigObject_c");
    AppendU32(out, object.state);
    AppendU32(out, object.id);
    AppendU16(out, 0);
    if (object.has_colours)
      AppendColours();
    else
      AppendU16(out, 0);
    AppendU16(out, 1);
    Object("moParameterNameValuePair");
    AppendText(out, "D1");
    AppendZeros(out, 24);
    AppendZeros(out, 10);
    AppendU16(out, 1);
    Object("moRefWrapperConfigData_c");
    AppendZeros(out, 4);
    AppendText(out, "");
    AppendZeros(out, 6);
    AppendZeros(out, 6);
    AppendU16(out, 1);
    AppendText(out, "M6");
    AppendZeros(out, 2);
    AppendU16(out, 1);
    Object("moParameterToleranceData_c");
    AppendText(out, "D1");
    AppendZeros(out, 20);
    AppendText(out, "");
    AppendText(out, "");
    AppendZeros(out, 2);
    AppendU32(out, 1);
    AppendZeros(out, 10);
  }
  void AppendColours() {
    Object("moVisualProperties_c");
    const auto fields = [this](std::initializer_list<std::size_t> sizes) {
      for (const std::size_t size : sizes) {
        AppendZeros(out, size);
        AppendText(out, "x");
      }
    };
    fields({12, 0, 72, 16, 81, 12, 76});
    if (version_ > 13000) fields({4, 0, 0, 92});
    fields({8, 8});
    AppendZeros(out, version_ >= 18000 ? 24 : 20);
  }

  int version_;
};

class ConfigurationStatesTest : public testing::TestWithParam<int> {};

TEST_P(ConfigurationStatesTest, ReadsAllConfigurations) {
  StatesWriter in(GetParam());
  in.Configuration({{32, 0, true}, {40, 1}});
  in.Configuration({});
  in.Configuration({{32, 1}, {40, 256, true}});
  const auto states = internal::ReadConfigurationStates(in.out, 3);
  ASSERT_TRUE(states);
  ASSERT_EQ(states->size(), 3);
  ASSERT_EQ((*states)[0].size(), 2);
  EXPECT_EQ((*states)[0][0].id, FeatureId{32});
  EXPECT_EQ((*states)[0][0].suppression, Suppression::kActive);
  EXPECT_EQ((*states)[0][1].id, FeatureId{40});
  EXPECT_EQ((*states)[0][1].suppression, Suppression::kSuppressed);
  EXPECT_TRUE((*states)[1].empty());
  EXPECT_EQ((*states)[2][0].suppression, Suppression::kSuppressed);
  EXPECT_EQ((*states)[2][1].suppression, Suppression::kUnknown);

  EXPECT_FALSE(internal::ReadConfigurationStates(in.out, 2));
  EXPECT_FALSE(internal::ReadConfigurationStates(in.out, 4));
  auto data = in.out;
  data.push_back(0);
  EXPECT_FALSE(internal::ReadConfigurationStates(data, 3));
  for (std::size_t size = 0; size < in.out.size(); ++size)
    EXPECT_FALSE(
        internal::ReadConfigurationStates(std::span(in.out).first(size), 3));
}
INSTANTIATE_TEST_SUITE_P(Versions, ConfigurationStatesTest,
                         testing::Values(13000, 16000, 18000));

TEST(ConfigurationStatesTest, UnknownClass) {
  StatesWriter in(18000);
  in.Configuration({{32, 1}});
  auto data = in.out;
  data[6 + 2] = 'X';  // in the name of the first class
  EXPECT_FALSE(internal::ReadConfigurationStates(data, 1));
}

// The names of the configurations and the N of their streams.
Bytes ConfigurationList(
    const std::vector<std::pair<std::string, uint32_t>>& configurations) {
  ObjectWriter in(1);
  in.Object("dmConfigMgrHeader_c");
  AppendU16(in.out, configurations.size());
  for (const auto& [name, index] : configurations) {
    in.Object("dmConfigHeader_c");
    AppendU32(in.out, 0);
    AppendText(in.out, name);
    AppendU32(in.out, index);
    AppendU32(in.out, 0);
    AppendText(in.out, name);
    AppendU32(in.out, 0xffffffff);
    AppendU32(in.out, 0);
    AppendText(in.out, "");
    AppendText(in.out, "");
    AppendZeros(in.out, 16);
  }
  return in.out;
}

Bytes TwoFeatures(bool boss_suppressed) {
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moExtrusion_c", 32, "Boss", boss_suppressed);
  return in.out;
}

openswx::Result<FeatureTree> Read(openswx::test::Streams streams) {
  streams.push_back({"_MO_VERSION_18000/History", {0}});
  const auto file = openswx::test::MakeModernFile(streams);
  const auto inspection = openswx::InspectContainer(file);
  EXPECT_TRUE(inspection.ok());
  return ReadFeatureTree(inspection.value());
}

// The list follows the order of the configurations and not their numbers.
TEST(FeatureTreeTest, ListOfTheDocumentWins) {
  StatesWriter states(18000);
  states.Configuration({{32, 1}});
  states.Configuration({});
  states.Configuration({{32, 0}});
  const auto result = Read({
      {"Contents/CMgrHdr2", ConfigurationList({{"B", 2}, {"A", 0}, {"C", 5}})},
      {"Contents/CnfgObjs", states.out},
      {"Contents/Config-0-ResolvedFeatures", TwoFeatures(true)},
      {"Contents/Config-2-ResolvedFeatures", TwoFeatures(false)},
  });
  ASSERT_TRUE(result.ok()) << result.error();
  const auto& tree = result.value();
  EXPECT_TRUE(tree.limitations.empty());
  ASSERT_EQ(tree.configurations.size(), 3);
  const auto& b = tree.configurations[0];
  EXPECT_EQ(b.configuration, "B");
  EXPECT_EQ(b.index, 2);
  ASSERT_TRUE(b.features);
  EXPECT_EQ((*b.features)[1].suppression, Suppression::kSuppressed);
  EXPECT_EQ((*b.features)[1].suppression_source, SuppressionSource::kDocument);
  const auto& a = tree.configurations[1];
  EXPECT_EQ(a.configuration, "A");
  ASSERT_TRUE(a.features);
  EXPECT_EQ((*a.features)[1].suppression, Suppression::kSuppressed);
  EXPECT_EQ((*a.features)[1].suppression_source,
            SuppressionSource::kConfiguration);
  const auto& c = tree.configurations[2];
  EXPECT_FALSE(c.features);
  ASSERT_TRUE(c.states);
  EXPECT_EQ(c.states->front().suppression, Suppression::kActive);
}

TEST(FeatureTreeTest, ReportsWhatCannotBeRead) {
  const Bytes list = ConfigurationList({{"A", 0}, {"B", 1}});
  const auto result = Read({
      {"Contents/CMgrHdr2", list},
      {"Contents/CnfgObjs", Bytes(9, 1)},
      {"Contents/Config-0-ResolvedFeatures", TwoFeatures(true)},
      {"Contents/Config-1-ResolvedFeatures", Bytes(9, 1)},
  });
  ASSERT_TRUE(result.ok()) << result.error();
  const auto& limitations = result.value().limitations;
  ASSERT_EQ(limitations.size(), 2);
  EXPECT_EQ(limitations[0].code, LimitationCode::kUnreadableStates);
  EXPECT_FALSE(limitations[0].configuration_index);
  EXPECT_EQ(limitations[1].code, LimitationCode::kUnreadableFeatures);
  EXPECT_EQ(limitations[1].configuration_index, 1);
  EXPECT_FALSE(result.value().configurations[0].states);
  EXPECT_FALSE(result.value().configurations[1].features);

  EXPECT_FALSE(Read({{"Contents/CMgrHdr2", list}}).ok());
  EXPECT_FALSE(
      Read({{"Contents/Config-0-ResolvedFeatures", TwoFeatures(true)}}).ok());
}

}  // namespace
}  // namespace openswfeat
