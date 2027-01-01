// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/feature_tree.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "configuration_states.h"
#include "feature_stream.h"
#include "modern_file_builder.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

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
  in.Feature("moCut_c", 40, "Cut", false, 1);
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->features.size(), 4);
  const auto& boss = features->features[2];
  EXPECT_EQ(boss.name, "Boss");
  EXPECT_EQ(boss.id, FeatureId{32});
  EXPECT_EQ(boss.class_name, "moExtrusion_c");
  EXPECT_EQ(boss.suppression, Suppression::kSuppressed);
  EXPECT_EQ(boss.suppression_source, SuppressionSource::kConfiguration);
  EXPECT_FALSE(boss.rolled_back);
  EXPECT_EQ(features->features[3].suppression, Suppression::kActive);
  EXPECT_TRUE(features->features[3].rolled_back);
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
  EXPECT_EQ(Classes(features->features),
            (std::vector<std::string>{"moSensorFolder_c", "moProfileFeature_c",
                                      "moExtrusion_c", "moProfileFeature_c",
                                      "moExtrusion_c"}));
}

// The list of features can begin with some that another stream has stored.
TEST(FeatureStreamTest, FindsTheClassesBehindStoredObjects) {
  constexpr std::size_t kBegin = 6;  // of the first class
  const auto has_class = [](const std::vector<uint32_t>& stored) {
    FeatureWriter in;
    in.Feature("moSensorFolder_c", 22, "Sensors");
    in.Feature("moRefPlane_c", 3, "Front");
    in.Feature("moRefPlane_c", 4, "Top");
    Bytes objects;
    for (const uint32_t number : stored) AppendU16(objects, number);
    in.out.insert(in.out.begin() + kBegin, objects.begin(), objects.end());
    const auto stream = internal::ReadFeatureStream(in.out);
    if (!stream || stream->features.size() != 3) {
      ADD_FAILURE() << "The stream must have a folder and two planes";
      return false;
    }
    return stream->features[2].class_name == "moRefPlane_c";
  };
  EXPECT_TRUE(has_class({1}));
  EXPECT_TRUE(has_class({5, kStart - 1}));
  EXPECT_FALSE(has_class({0}));
  EXPECT_FALSE(has_class({5, kStart}));
}

TEST(FeatureStreamTest, ReadsLongClassNumbers) {
  FeatureWriter in(0x9000);
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moProfileFeature_c", 26, "Sketch1");
  in.Feature("moProfileFeature_c", 33, "Sketch2");
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->features.size(), 3);
  EXPECT_EQ(features->features[2].class_name, "moProfileFeature_c");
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
  ASSERT_EQ(features->features.size(), 4);
  EXPECT_EQ(features->features[3].class_name, "");
  EXPECT_EQ(features->features[3].possible_classes,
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
  ASSERT_EQ(features->features.size(), 2);
  EXPECT_EQ(features->features[0].class_name, "moSensorFolder_c");
  EXPECT_EQ(features->features[1].class_name, "");
  EXPECT_TRUE(features->features[1].possible_classes.empty());
}

// Up to SolidWorks 2014, the stream begins without the number.
Bytes WithoutFirstNumber(const FeatureWriter& in) {
  return Bytes(in.out.begin() + 4, in.out.end());
}

// The distances between the numbers leave only one that fits.
TEST(FeatureStreamTest, FindsTheClassesWithoutTheFirstNumber) {
  const std::vector<std::string> classes{"moSensorFolder_c",
                                         "moProfileFeature_c", "moExtrusion_c",
                                         "moRefPlane_c", "moCut_c"};
  FeatureWriter in;
  uint32_t id = 20;
  for (int i = 0; i < 2; ++i)
    for (const auto& name : classes)
      in.Feature(name, ++id, "Feature" + std::to_string(id));
  const auto features = internal::ReadFeatureStream(WithoutFirstNumber(in));
  ASSERT_TRUE(features);
  auto expected = classes;
  expected.insert(expected.end(), classes.begin(), classes.end());
  EXPECT_EQ(Classes(features->features), expected);
}

TEST(FeatureStreamTest, KeepsAllClassesThatAFirstNumberAllows) {
  FeatureWriter in;
  in.Feature("moNotesAreaFtrFolder_c", 22, "Notes");
  in.Feature("moProfileFeature_c", 26, "Sketch1");
  in.Feature("moProfileFeature_c", 34, "Sketch2");
  const auto features = internal::ReadFeatureStream(WithoutFirstNumber(in));
  ASSERT_TRUE(features);
  ASSERT_EQ(features->features.size(), 3);
  EXPECT_EQ(features->features[2].class_name, "");
  EXPECT_EQ(features->features[2].possible_classes,
            (std::vector<std::string>{"moNotesAreaFtrFolder_c",
                                      "moProfileFeature_c"}));
}

TEST(FeatureStreamTest, LeavesTheClassesOpenIfTooManyFirstNumbersFit) {
  FeatureWriter in(5000);
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.OtherObjects(3000);
  in.Feature("moProfileFeature_c", 26, "Sketch1");
  in.Feature("moProfileFeature_c", 34, "Sketch2");
  const auto features = internal::ReadFeatureStream(WithoutFirstNumber(in));
  ASSERT_TRUE(features);
  ASSERT_EQ(features->features.size(), 3);
  EXPECT_EQ(features->features[2].class_name, "");
  EXPECT_TRUE(features->features[2].possible_classes.empty());
}

TEST(FeatureStreamTest, LeavesTheClassesOpenIfNoFirstNumberFits) {
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moProfileFeature_c", 26, "Sketch1");
  in.Feature("moExtrusion_c", 32, "Boss1");
  in.Feature("moExtrusion_c", 33, "Boss2");
  // A class of another stream. Its number is too small for this one.
  in.Tag(1);
  in.Tag(kNameTag);
  AppendText(in.out, "Other");
  AppendU32(in.out, 0);
  AppendU32(in.out, 0);
  AppendU32(in.out, 50);
  AppendZeros(in.out, 40);
  const auto features = internal::ReadFeatureStream(WithoutFirstNumber(in));
  ASSERT_TRUE(features);
  ASSERT_EQ(features->features.size(), 5);
  EXPECT_EQ(features->features[3].class_name, "");
  EXPECT_TRUE(features->features[3].possible_classes.empty());
}

TEST(FeatureStreamTest, SuppressionBehindInputs) {
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moExtrusion_c", 32, "Boss", true, 0, {2, 0, 9, 0, 11, 0});
  // The second input is stored in place, so the flag cannot be found.
  in.Feature("moCut_c", 40, "Cut", true, 0, {2, 0, 9, 0, 7, 0x80});
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->features.size(), 3);
  EXPECT_EQ(features->features[1].suppression, Suppression::kSuppressed);
  EXPECT_EQ(features->features[2].suppression, Suppression::kUnknown);
  EXPECT_EQ(features->features[2].suppression_source, SuppressionSource::kNone);
}

TEST(FeatureStreamTest, SuppressionBehindLongNumbers) {
  const Bytes reference{0xff, 0x7f, 0xbf, 0x20, 2, 0};
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moExtrusion_c", 32, "Boss", true, 0,
             {1, 0, 0xff, 0x7f, 0xbc, 0x55, 2, 0}, reference);
  in.Feature("moCut_c", 40, "Cut", false, 0, {0, 0}, reference);
  // An object is stored here instead of its number.
  in.Feature("moRib_c", 41, "Rib", true, 0, {0, 0}, {7, 0x80});
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->features.size(), 4);
  EXPECT_EQ(features->features[1].suppression, Suppression::kSuppressed);
  EXPECT_EQ(features->features[2].suppression, Suppression::kActive);
  EXPECT_EQ(features->features[3].suppression, Suppression::kUnknown);
}

TEST(FeatureStreamTest, FoldersAndRepeatedFeatures) {
  FeatureWriter in;
  in.Feature("moFtrFolder_c", 62, "Folder1");
  in.Feature("moFtrFolder_c", 63, "Folder1___EndTag___");
  in.Feature("moFlatPattern_c", 70, "Flat");
  in.Feature("moFlatPattern_c", 70, "Flat");
  const auto features = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(features);
  ASSERT_EQ(features->features.size(), 3);
  EXPECT_FALSE(features->features[0].is_folder_end);
  EXPECT_TRUE(features->features[1].is_folder_end);
}

// Only the first bit tells whether the feature is rolled back.
TEST(FeatureStreamTest, OtherStateBits) {
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moHoleWzd_c", 34, "Hole1", false, 4);
  in.Feature("moHoleWzd_c", 35, "Hole2", false, 5);
  const auto stream = internal::ReadFeatureStream(in.out);
  ASSERT_TRUE(stream);
  ASSERT_EQ(stream->features.size(), 3);
  EXPECT_FALSE(stream->features[1].rolled_back);
  EXPECT_TRUE(stream->features[2].rolled_back);
}

// Of a feature that is stored several times, the copies from a model that was
// rolled back do not count if there are others.
TEST(FeatureStreamTest, CopiesOfRolledBackModelsDoNotCount) {
  const auto is_rolled_back = [](const std::vector<uint32_t>& states) {
    FeatureWriter in;
    in.Feature("moSensorFolder_c", 22, "Sensors");
    for (const uint32_t state : states)
      in.Feature("moFlatPattern_c", 34, "Flat", state == 1, state);
    const auto stream = internal::ReadFeatureStream(in.out);
    if (!stream || stream->features.size() != 2) {
      ADD_FAILURE() << "The stream must have a folder and a flat pattern";
      return false;
    }
    EXPECT_EQ(stream->features[1].suppression == Suppression::kSuppressed,
              stream->features[1].rolled_back);
    return stream->features[1].rolled_back;
  };
  EXPECT_FALSE(is_rolled_back({1, 0}));
  EXPECT_FALSE(is_rolled_back({0, 1}));
  EXPECT_FALSE(is_rolled_back({1, 0, 1}));
  EXPECT_TRUE(is_rolled_back({1, 1}));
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
    if (features) EXPECT_LE(features->features.size(), 3);
  }
}

struct TestObject {
  uint32_t id;
  uint32_t state;
  bool has_colours = false;
  // Whether the colours have a light and no appearance.
  bool has_light = false;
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
      AppendColours(object.has_light);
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
  void AppendColours(bool has_light) {
    Object("moVisualProperties_c");
    const auto fields = [this](std::initializer_list<std::size_t> sizes) {
      for (const std::size_t size : sizes) {
        AppendZeros(out, size);
        AppendText(out, "x");
      }
    };
    fields({12, 0});
    AppendZeros(out, 48);
    AppendU32(out, has_light ? 1 : 0);
    if (has_light) {
      fields({104, 46});
      AppendZeros(out, 4);
      AppendU32(out, 0);
      fields({0});
    } else {
      fields({20});
      AppendZeros(out, 4);
      AppendU32(out, 1);
      fields({8, 81, 12, 76});
      if (version_ > 13000) fields({4, 0, 0, 92});
    }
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

TEST(ConfigurationStatesTest, ReadsColoursWithLight) {
  StatesWriter in(18000);
  in.Configuration({{32, 1, true, true}, {40, 0, true}});
  const auto states = internal::ReadConfigurationStates(in.out, 1);
  ASSERT_TRUE(states);
  ASSERT_EQ((*states)[0].size(), 2);
  EXPECT_EQ((*states)[0][0].suppression, Suppression::kSuppressed);
  EXPECT_EQ((*states)[0][1].suppression, Suppression::kActive);
}

TEST(ConfigurationStatesTest, UnknownClass) {
  StatesWriter in(18000);
  in.Configuration({{32, 1}});
  auto data = in.out;
  data[6 + 2] = 'X';  // in the name of the first class
  EXPECT_FALSE(internal::ReadConfigurationStates(data, 1));
}

// The names of the configurations and the N of their streams.
Bytes TwoFeatures(bool draft_suppressed) {
  FeatureWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Feature("moDraft_c", 32, "Draft", draft_suppressed);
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

// They also exist for configurations without features.
TEST(FeatureTreeTest, SharedDimensions) {
  const std::vector<SharedDimension> thickness{
      {"moLengthParameter_c", "Thickness", 0.002}};
  const auto result = Read({
      {"Contents/CMgrHdr2", ConfigurationList({{"A", 0}, {"B", 1}})},
      {"Contents/Config-0", SharedDimensions(thickness, 1)},
      {"Contents/Config-0-ResolvedFeatures", TwoFeatures(false)},
      {"Contents/Config-1", SharedDimensions(thickness, 1)},
  });
  ASSERT_TRUE(result.ok()) << result.error();
  const auto& configurations = result.value().configurations;
  ASSERT_EQ(configurations.size(), 2);
  EXPECT_FALSE(configurations[1].features);
  for (const auto& configuration : configurations) {
    ASSERT_EQ(configuration.shared_dimensions.size(), 1);
    EXPECT_EQ(configuration.shared_dimensions[0].name, "Thickness");
  }
}

TEST(FeatureTreeTest, ReportsUnreadableSharedDimensions) {
  const auto result = Read({
      {"Contents/CMgrHdr2", ConfigurationList({{"A", 3}})},
      {"Contents/Config-3", SharedDimensions({}, 1)},
      {"Contents/Config-3-ResolvedFeatures", TwoFeatures(false)},
  });
  ASSERT_TRUE(result.ok()) << result.error();
  const auto& limitations = result.value().limitations;
  EXPECT_EQ(std::count_if(limitations.begin(), limitations.end(),
                          [](const Limitation& limitation) {
                            return limitation.code ==
                                   LimitationCode::kUnreadableSharedDimensions;
                          }),
            1);
}

TEST(FeatureTreeTest, ReportsUnreadableEquations) {
  ObjectWriter equations(1);
  equations.Object("moRelMgr_c");
  AppendU16(equations.out, 1);
  const auto result = Read({
      {"Contents/CMgrHdr2", ConfigurationList({{"A", 3}})},
      {"Contents/Config-3", equations.out},
      {"Contents/Config-3-ResolvedFeatures", TwoFeatures(false)},
  });
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_FALSE(result.value().configurations.at(0).equations);
  const auto& limitations = result.value().limitations;
  const auto found = std::ranges::find(
      limitations, LimitationCode::kUnreadableEquations, &Limitation::code);
  ASSERT_NE(found, limitations.end());
  EXPECT_EQ(found->configuration_index, 3);
}

TEST(FeatureTreeTest, ReportsUnreadableExtrusions) {
  ExtrusionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Extrusion({});
  const auto result = Read({
      {"Contents/CMgrHdr2", ConfigurationList({{"A", 3}})},
      {"Contents/Config-3-ResolvedFeatures", in.out},
  });
  ASSERT_TRUE(result.ok()) << result.error();
  const auto& limitations = result.value().limitations;
  EXPECT_EQ(std::count_if(limitations.begin(), limitations.end(),
                          [](const Limitation& limitation) {
                            return limitation.code ==
                                   LimitationCode::kUnreadableExtrusions;
                          }),
            1);
}

TEST(FeatureTreeTest, ReportsFeaturesWithoutPlace) {
  FeatureWriter configuration(1);
  configuration.out.clear();  // the stream starts with its first class
  configuration.Object("moPart_c");
  configuration.Feature("moEnvFolder_c", 74, "Lights");
  configuration.Feature("moProfileFeature_c", 77, "Sketch7");
  const auto result = Read({
      {"Contents/CMgrHdr2", ConfigurationList({{"A", 3}})},
      {"Contents/Config-3", configuration.out},
      {"Contents/Config-3-ResolvedFeatures", TwoFeatures(true)},
  });
  ASSERT_TRUE(result.ok()) << result.error();
  const auto& limitations = result.value().limitations;
  const auto found = std::find_if(
      limitations.begin(), limitations.end(), [](const Limitation& limitation) {
        return limitation.code == LimitationCode::kFeaturesWithoutPlace;
      });
  ASSERT_NE(found, limitations.end());
  EXPECT_EQ(found->configuration_index, 3);
}

TEST(FeatureTreeTest, ReportsDimensionsWithoutFeature) {
  DimensionWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  in.Dimension("ParallelPlaneDistanceDim_c", "moLengthParameter_c", "D1", 0.01,
               21);
  const auto result = Read({
      {"Contents/CMgrHdr2", ConfigurationList({{"A", 3}})},
      {"Contents/Config-3-ResolvedFeatures", in.out},
  });
  ASSERT_TRUE(result.ok()) << result.error();
  const auto& limitations = result.value().limitations;
  const auto found = std::find_if(
      limitations.begin(), limitations.end(), [](const Limitation& limitation) {
        return limitation.code == LimitationCode::kDimensionsWithoutFeature;
      });
  ASSERT_NE(found, limitations.end());
  EXPECT_EQ(found->configuration_index, 3);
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
