// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "feature_json.h"

#include <gtest/gtest.h>

#include <chrono>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace swx_features {
namespace {

using openswfeat::Feature;
using openswfeat::FeatureId;

openswx::Result<openswx::Document> NoDocument() {
  return openswx::Result<openswx::Document>::Err("no document");
}

openswfeat::FeatureTree TreeWith(Feature feature) {
  openswfeat::FeatureTree tree;
  auto& configuration = tree.configurations.emplace_back();
  configuration.configuration = "Default";
  configuration.features.emplace().push_back(std::move(feature));
  return tree;
}

Json FeatureJson(Feature feature) {
  return PartToJson("a.SLDPRT", TreeWith(std::move(feature)), NoDocument(),
                    {})["configurations"][0]["features"][0];
}

TEST(FeatureJsonTest, WritesThreads) {
  Feature feature;
  auto& thread = feature.thread.emplace();
  thread.side = openswfeat::ThreadSide::kExternal;
  thread.end = openswfeat::ThreadEnd::kThrough;
  thread.major_diameter = 0.006;
  thread.length = 0.01;
  thread.placements = {{{1, 2, 3}, {0, 0, 1}}};
  thread.callout = "M6 left";
  const Json json = FeatureJson(feature)["thread"];
  EXPECT_EQ(json["side"], "external");
  EXPECT_EQ(json["end"], "through");
  EXPECT_EQ(json["major_diameter"], 0.006);
  EXPECT_EQ(json["length"], 0.01);
  EXPECT_TRUE(json["pitch"].is_null());
  EXPECT_EQ(json["designation"], "M6");
  EXPECT_EQ(json["callout"], "M6 left");
  EXPECT_EQ(json["placements"].size(), 1);
  EXPECT_FALSE(FeatureJson(Feature{}).contains("thread"));
}

TEST(FeatureJsonTest, WritesChangedComponents) {
  Feature feature;
  EXPECT_FALSE(FeatureJson(feature).contains("changed_components"));
  feature.changed_components.emplace();
  EXPECT_EQ(FeatureJson(feature)["changed_components"], Json::array());
  feature.changed_components->push_back({{{FeatureId{24}, "plate-1"}}, 2});
  EXPECT_EQ(FeatureJson(feature)["changed_components"], Json::parse(R"([
      {"path": [{"id": 24, "name": "plate-1"}], "body_count": 2}])"));
}

TEST(FeatureJsonTest, WritesAffectedComponents) {
  Feature feature;
  EXPECT_FALSE(FeatureJson(feature).contains("affected_components"));
  feature.affected_components = openswfeat::AffectedComponents{
      .includes_all = true,
      .propagates_to_parts = false,
      .components = {{{{FeatureId{24}, "unit-1"}, {FeatureId{25}, ""}}, true}}};
  const Json affected = FeatureJson(feature)["affected_components"];
  EXPECT_EQ(affected["includes_all"], true);
  EXPECT_EQ(affected["propagates_to_parts"], false);
  const Json& json = affected["components"];
  ASSERT_EQ(json.size(), 1);
  EXPECT_EQ(json[0]["can_change"], true);
  ASSERT_EQ(json[0]["path"].size(), 2);
  EXPECT_EQ(json[0]["path"][0]["id"], 24);
  EXPECT_EQ(json[0]["path"][0]["name"], "unit-1");
}

TEST(FeatureJsonTest, WritesColours) {
  using openswfeat::Colour;
  Feature feature;
  EXPECT_FALSE(FeatureJson(feature).contains("colour"));
  feature.colour = Colour{255, 128, 9};
  EXPECT_EQ(FeatureJson(feature)["colour"], "#ff8009");

  auto tree = TreeWith(feature);
  // Two streams can use the same number.
  const PartBody body{2, Colour{0, 0, 255}, 0}, plain{2, {}, 1};
  std::vector<ConfigurationFaces> faces{
      openswx::Result<std::vector<PartFace>>::Ok(
          {{5, {}, Colour{1, 2, 3}, body},
           {6, {}, {}, body},
           {7, {}, {}, plain},
           {8, {}}})};
  Json json =
      PartToJson("a.SLDPRT", tree, NoDocument(), faces)["configurations"][0];
  EXPECT_TRUE(json["colour"].is_null());
  EXPECT_EQ(json["bodies"], Json::parse(R"([{"node": 2, "colour": "#0000ff"},
                            {"node": 2, "colour": null}])"));
  EXPECT_EQ(json["faces"][0]["colour"], "#010203");
  EXPECT_EQ(json["faces"][0]["body"], 0);
  EXPECT_EQ(json["faces"][2]["body"], 1);
  EXPECT_TRUE(json["faces"][1]["colour"].is_null());
  EXPECT_TRUE(json["faces"][3]["body"].is_null());

  tree.configurations[0].colour = Colour{0, 255, 0};
  json = PartToJson("a.SLDPRT", tree, NoDocument(), {})["configurations"][0];
  EXPECT_EQ(json["colour"], "#00ff00");
  EXPECT_TRUE(json["bodies"].is_null());
}

TEST(FeatureJsonTest, WritesDimensionsAndConditions) {
  Feature feature;
  feature.id = FeatureId{32};
  feature.name = "Boss";
  feature.class_name = "moExtrusion_c";
  feature.dimensions = {
      {"D1", openswfeat::Length{0.01}, openswfeat::DimensionForm::kDistance,
       openswfeat::Tolerance{openswfeat::ToleranceType::kFit, 0, 0, "H7", ""}},
      {"D2", openswfeat::Count{4}, openswfeat::DimensionForm::kUnknown, {}}};
  auto& extrusion = feature.extrusion.emplace();
  extrusion.end = openswfeat::EndCondition::kUpToSurface;
  extrusion.end_reference = {FeatureId{7}, std::nullopt};
  const Json json = FeatureJson(feature);
  EXPECT_EQ(json["id"], 32);
  EXPECT_EQ(json["class"], "moExtrusion_c");
  EXPECT_EQ(json["dimensions"][0]["value"], 0.01);
  EXPECT_EQ(json["dimensions"][0]["unit"], "m");
  EXPECT_EQ(json["dimensions"][0]["tolerance"]["hole_fit"], "H7");
  EXPECT_EQ(json["dimensions"][1]["value"], 4);
  EXPECT_TRUE(json["dimensions"][1]["tolerance"].is_null());
  EXPECT_EQ(json["extrusion"]["end"],
            ToString(openswfeat::EndCondition::kUpToSurface));
  EXPECT_EQ(json["extrusion"]["end_reference"]["feature"], 7);
  EXPECT_TRUE(json["extrusion"]["second_end"].is_null());
  EXPECT_TRUE(json["extrusion"]["direction"].is_null());
  EXPECT_FALSE(json.contains("hole"));

  // A selected direction is there even if its reference is not certain.
  extrusion.direction.emplace();
  const Json unknown = FeatureJson(feature)["extrusion"]["direction"];
  ASSERT_TRUE(unknown.is_object());
  EXPECT_TRUE(unknown["reference"].is_null());
  extrusion.direction->reference = {FeatureId{8}, std::nullopt};
  EXPECT_EQ(
      FeatureJson(feature)["extrusion"]["direction"]["reference"]["feature"],
      8);
}

TEST(FeatureJsonTest, WritesWhatIsNotKnown) {
  Feature feature;
  feature.possible_classes = {"moCut_c", "moExtrusion_c"};
  feature.revolution.emplace().end_reference = {FeatureId{7}, std::nullopt};
  feature.hole.emplace().end_reference = {FeatureId{8}, std::nullopt};
  feature.sketch.emplace().curves = {{openswfeat::UnreadCurve::kSpline}};
  const Json json = FeatureJson(feature);
  EXPECT_TRUE(json["class"].is_null());
  EXPECT_EQ(json["possible_classes"].size(), 2);
  EXPECT_TRUE(json["revolution"]["reversed"].is_null());
  EXPECT_EQ(json["revolution"]["end_reference"]["feature"], 7);
  EXPECT_EQ(json["hole"]["end_reference"]["feature"], 8);
  EXPECT_TRUE(json["sketch"]["placement"].is_null());
  EXPECT_TRUE(json["sketch"]["constraints"].is_null());
  EXPECT_EQ(json["sketch"]["contour_selection"]["type"], "unknown");
  EXPECT_TRUE(json["sketch"]["original"].is_null());
  EXPECT_TRUE(json["sketch"]["contour_selection"]["contours"].empty());
  EXPECT_EQ(json["sketch"]["curves"][0]["type"], "unread");
}

TEST(FeatureJsonTest, WritesReferenceGeometry) {
  Feature feature;
  EXPECT_FALSE(FeatureJson(feature).contains("reference_plane"));
  EXPECT_FALSE(FeatureJson(feature).contains("reference_axis"));
  EXPECT_FALSE(FeatureJson(feature).contains("reference_point"));
  EXPECT_FALSE(FeatureJson(feature).contains("coordinate_system"));
  feature.reference_plane = {{1, 2, 3},
                             {0, 1, 0},
                             {0, 0, 1},
                             openswfeat::PlaneConstruction::kMidPlane};
  feature.reference_point = {{7, 8, 9},
                             openswfeat::PointConstruction::kAlongCurve};
  feature.coordinate_system = {{1, 1, 2}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0}};
  feature.reference_axis = {{4, 5, 6}, {-1, 0, 0}};
  const Json json = FeatureJson(feature);
  EXPECT_EQ(json["reference_plane"]["origin"], Json({1.0, 2.0, 3.0}));
  EXPECT_EQ(json["reference_plane"]["normal"], Json({0.0, 1.0, 0.0}));
  EXPECT_EQ(json["reference_plane"]["x_axis"], Json({0.0, 0.0, 1.0}));
  EXPECT_EQ(json["reference_axis"]["origin"], Json({4.0, 5.0, 6.0}));
  EXPECT_EQ(json["reference_axis"]["direction"], Json({-1.0, 0.0, 0.0}));
  EXPECT_EQ(json["reference_axis"]["construction"], "unknown");
  EXPECT_EQ(json["reference_plane"]["construction"], "mid plane");
  EXPECT_EQ(json["reference_point"]["position"], Json({7.0, 8.0, 9.0}));
  EXPECT_EQ(json["reference_point"]["construction"], "along curve");
  EXPECT_EQ(json["coordinate_system"]["origin"], Json({1.0, 1.0, 2.0}));
  EXPECT_EQ(json["coordinate_system"]["x_axis"], Json({0.0, 1.0, 0.0}));
  EXPECT_EQ(json["coordinate_system"]["y_axis"], Json({0.0, 0.0, 1.0}));
  EXPECT_EQ(json["coordinate_system"]["z_axis"], Json({1.0, 0.0, 0.0}));
}

TEST(FeatureJsonTest, WritesHoles) {
  openswfeat::Hole hole{.end = openswfeat::EndCondition::kThroughAll};
  hole.type = openswfeat::HoleType::kCounterbore;
  hole.size = "M6";
  Feature feature;
  feature.hole = hole;
  EXPECT_TRUE(FeatureJson(feature)["hole"]["dimensions"].is_null());
  EXPECT_TRUE(FeatureJson(feature)["hole"]["start"].is_null());
  feature.hole->dimensions = openswfeat::HoleDimensions{
      .diameter = 0.5,
      .counterbore = openswfeat::Counterbore{1, 0.25},
      .head_clearance = openswfeat::HeadClearance{0.125, true}};
  feature.hole->start = openswfeat::ParentReference{
      .type = openswfeat::ParentType::kFeature, .feature_id = FeatureId{7}};
  const Json json = FeatureJson(feature)["hole"];
  EXPECT_EQ(json["type"], "counterbore");
  EXPECT_EQ(json["size"], "M6");
  EXPECT_EQ(json["end"], "through all");
  EXPECT_EQ(json["start"]["feature"], 7);
  EXPECT_FALSE(json["start"].contains("component"));
  const Json& dimensions = json["dimensions"];
  EXPECT_EQ(dimensions["diameter"], 0.5);
  EXPECT_TRUE(dimensions["depth"].is_null());
  EXPECT_EQ(dimensions["counterbore"],
            Json({{"diameter", 1.0}, {"depth", 0.25}}));
  EXPECT_EQ(dimensions["head_clearance"]["included"], true);
  EXPECT_TRUE(dimensions["slot_length"].is_null());
}

TEST(FeatureJsonTest, WritesTheComponentOfAReference) {
  Feature feature;
  feature.hole = openswfeat::Hole{};
  feature.hole->start =
      openswfeat::ParentReference{.type = openswfeat::ParentType::kFeature,
                                  .feature_id = FeatureId{7},
                                  .component = {{FeatureId{24}, "plate-1"}},
                                  .is_feature_in_component = true};
  const Json json = FeatureJson(feature)["hole"]["start"];
  EXPECT_EQ(json["component"],
            Json::parse(R"([{"id": 24, "name": "plate-1"}])"));
  EXPECT_EQ(json["feature_in_component"], true);
}

TEST(FeatureJsonTest, WritesParents) {
  Feature feature;
  EXPECT_FALSE(FeatureJson(feature).contains("parents"));
  const openswfeat::FaceStep step{.feature_id = FeatureId{7}};
  feature.parents = {
      {.type = openswfeat::ParentType::kFace,
       .feature_id = FeatureId{7},
       .face = {step}},
      {.type = openswfeat::ParentType::kEdge,
       .edge = openswfeat::Edge{{step}, {step}}},
      {.type = openswfeat::ParentType::kVertex, .point = {{1, 2, 3}}},
      {}};
  const Json json = FeatureJson(feature)["parents"];
  ASSERT_EQ(json.size(), 4);
  EXPECT_EQ(json[0]["type"], "face");
  EXPECT_EQ(json[0]["feature"], 7);
  EXPECT_EQ(json[0]["face"].size(), 1);
  EXPECT_TRUE(json[0]["edge"].is_null());
  EXPECT_EQ(json[1]["type"], "edge");
  EXPECT_EQ(json[1]["edge"]["faces"].size(), 2);
  EXPECT_TRUE(json[1]["feature"].is_null());
  EXPECT_EQ(json[2]["point"], Json({1.0, 2.0, 3.0}));
  EXPECT_EQ(json[3]["type"], "unknown");
}

TEST(FeatureJsonTest, WritesBodies) {
  Feature feature;
  EXPECT_FALSE(FeatureJson(feature).contains("bodies"));
  feature.bodies = {3, {{FeatureId{7}, 0, 1}}, 2};
  const Json json = FeatureJson(feature)["bodies"];
  EXPECT_EQ(json["result_count"], 3);
  ASSERT_EQ(json["changed"].size(), 1);
  EXPECT_EQ(json["changed"][0]["feature"], 7);
  EXPECT_EQ(json["changed"][0]["position"], 1);
  EXPECT_EQ(json["unreadable"], 2);
}

TEST(FeatureJsonTest, WritesDraftsWallsAndAxes) {
  Feature feature;
  auto& extrusion = feature.extrusion.emplace();
  extrusion.merges_result = false;
  extrusion.draft = {openswfeat::DraftType::kInward, 0.1};
  extrusion.wall = {openswfeat::WallType::kBothSides, 0.001, 0.002, 0.003};
  auto& revolution = feature.revolution.emplace();
  revolution.axis = {{1, 2, 3}, {0, 0, 1}, FeatureId{30}};
  const Json json = FeatureJson(feature);
  EXPECT_EQ(json["extrusion"]["merges_result"], false);
  EXPECT_EQ(json["extrusion"]["draft"]["type"], "inward");
  EXPECT_EQ(json["extrusion"]["draft"]["angle"], 0.1);
  EXPECT_EQ(json["extrusion"]["second_draft"]["type"], "unknown");
  EXPECT_TRUE(json["extrusion"]["second_draft"]["angle"].is_null());
  const Json& wall = json["extrusion"]["thin_wall"];
  EXPECT_EQ(wall["type"], "both sides");
  EXPECT_EQ(wall["thickness"], 0.001);
  EXPECT_EQ(wall["second_thickness"], 0.002);
  EXPECT_EQ(wall["cap_thickness"], 0.003);
  EXPECT_TRUE(json["revolution"]["merges_result"].is_null());
  const Json& axis = json["revolution"]["axis"];
  EXPECT_EQ(axis["origin"], Json::array({1.0, 2.0, 3.0}));
  EXPECT_EQ(axis["direction"], Json::array({0.0, 0.0, 1.0}));
  EXPECT_EQ(axis["feature"], 30);

  feature.revolution->axis.reset();
  EXPECT_TRUE(FeatureJson(feature)["revolution"]["axis"].is_null());
}

TEST(FeatureJsonTest, WritesSketches) {
  openswfeat::Sketch sketch;
  sketch.curves = {{openswfeat::SketchLine{{0, 0}, {1, 2}}, true},
                   {openswfeat::SketchCircle{{0, 0}, 3}}};
  sketch.constraints.emplace().relations = {
      {openswfeat::SketchRelationType::kTangent,
       {openswfeat::CurveReference{1}, openswfeat::ExternalReference{},
        openswfeat::SketchPoint{1, 2}},
       openswfeat::SketchConstraintState::kOverDefining}};
  sketch.selection = {openswfeat::ContourSelectionType::kContours, {{{1, 0}}}};
  sketch.original = openswfeat::FeatureId{30};
  Feature feature;
  feature.sketch = sketch;
  Json json = FeatureJson(feature)["sketch"];
  EXPECT_EQ(json["original"], 30);
  EXPECT_EQ(json["curves"][0]["end"], Json::array({1.0, 2.0}));
  EXPECT_EQ(json["curves"][0]["construction"], true);
  EXPECT_EQ(json["curves"][1]["index"], 1);
  EXPECT_FALSE(json["curves"][1].contains("normal"));
  EXPECT_EQ(json["contour_selection"]["type"], "contours");
  EXPECT_EQ(json["contour_selection"]["contours"][0]["curves"],
            Json::array({1, 0}));
  const Json& references = json["constraints"]["relations"][0]["references"];
  EXPECT_EQ(references[0]["curve"], 1);
  EXPECT_EQ(json["constraints"]["relations"][0]["state"], "over defining");
  EXPECT_EQ(references[1], "external");
  EXPECT_EQ(references[2]["point"], Json::array({1.0, 2.0}));

  feature.sketch->kind = openswfeat::SketchKind::kSpatial;
  json = FeatureJson(feature)["sketch"];
  EXPECT_EQ(json["curves"][0]["end"], Json::array({1.0, 2.0, 0.0}));
  EXPECT_TRUE(json["curves"][1].contains("normal"));
}

TEST(FeatureJsonTest, WritesFacesAndTheirErrors) {
  using Faces = openswx::Result<std::vector<PartFace>>;
  Feature feature;
  feature.id = FeatureId{32};
  feature.name = "Boss";
  const auto tree = TreeWith(feature);
  openswfeat::FaceStep step;
  step.feature_id = feature.id;
  step.time = std::chrono::sys_seconds{std::chrono::seconds{86461}};
  step.feature_index = 0;
  const PartFace face{5, {{{step}, openswfeat::FaceHistoryStatus::kComplete}}};
  std::vector<ConfigurationFaces> faces{Faces::Ok({face})};
  Json json = PartToJson("a", tree, NoDocument(), faces)["configurations"][0];
  const Json& written = json["faces"][0];
  EXPECT_EQ(written["node"], 5);
  EXPECT_EQ(written["histories"][0]["steps"][0]["name"], "Boss");
  EXPECT_EQ(written["histories"][0]["steps"][0]["time"],
            "1970-01-02T00:01:01Z");
  EXPECT_FALSE(json.contains("faces_error"));

  faces = {Faces::Err("broken")};
  json = PartToJson("a", tree, NoDocument(), faces)["configurations"][0];
  EXPECT_TRUE(json["faces"].is_null());
  EXPECT_EQ(json["faces_error"], "broken");
  EXPECT_EQ(json["features"].size(), 1);
}

TEST(FeatureJsonTest, FindsTheFacesOfAReference) {
  openswfeat::FaceStep step;
  step.feature_id = FeatureId{32};
  step.kind = 81;
  step.numbers = {1, 0, 0};
  Feature feature;
  auto& extrusion = feature.extrusion.emplace();
  extrusion.end_reference = {FeatureId{32}, std::nullopt, {step}};
  extrusion.start_reference = {FeatureId{7}, std::nullopt};
  auto other = step;
  other.numbers = {0, 0, 0};
  constexpr auto kComplete = openswfeat::FaceHistoryStatus::kComplete;
  std::vector<ConfigurationFaces> faces{
      openswx::Result<std::vector<PartFace>>::Ok(
          {{5, {{{other}, kComplete}}},
           {6, {{{other}, kComplete}, {{step}, kComplete}}}})};
  const Json written =
      PartToJson("a", TreeWith(feature), NoDocument(),
                 faces)["configurations"][0]["features"][0]["extrusion"];
  EXPECT_EQ(written["end_reference"]["face"][0]["kind"], 81);
  EXPECT_EQ(written["end_reference"]["nodes"], Json::array({6}));
  EXPECT_TRUE(written["start_reference"]["face"].is_null());
  EXPECT_FALSE(written["start_reference"].contains("nodes"));
}

TEST(FeatureJsonTest, FindsTheFacesOfEdges) {
  openswfeat::FaceStep first, second;
  first.feature_id = second.feature_id = FeatureId{32};
  first.numbers = {1, 0};
  second.numbers = {2, 0};
  Feature feature;
  feature.replaced_edges = {{{{first}, {second}}}, 2};
  std::vector<ConfigurationFaces> faces{
      openswx::Result<std::vector<PartFace>>::Ok(
          {{5, {{{second}, openswfeat::FaceHistoryStatus::kComplete}}}})};
  const Json written =
      PartToJson("a", TreeWith(feature), NoDocument(),
                 faces)["configurations"][0]["features"][0]["replaced_edges"];
  EXPECT_EQ(written["unreadable"], 2);
  ASSERT_EQ(written["edges"].size(), 1);
  const Json& sides = written["edges"][0]["faces"];
  ASSERT_EQ(sides.size(), 2);
  EXPECT_EQ(sides[0]["face"][0]["numbers"], Json::array({1, 0}));
  EXPECT_EQ(sides[0]["nodes"], Json::array());
  EXPECT_EQ(sides[1]["nodes"], Json::array({5}));
}

TEST(FeatureJsonTest, WritesFillets) {
  openswfeat::FaceStep step;
  step.feature_id = FeatureId{32};
  step.numbers = {1, 0};
  const openswfeat::ParentReference face{.type = openswfeat::ParentType::kFace,
                                         .feature_id = FeatureId{32},
                                         .face = {step},
                                         .edge = {},
                                         .point = {}};
  Feature feature;
  auto& fillet = feature.fillet.emplace();
  fillet.propagates = true;
  fillet.radii = {{{0.002, 0.003, std::nullopt}, {{1, std::nullopt}}},
                  {{0.004, std::nullopt, 0.35}, {{std::nullopt, face}}},
                  {{0.005, std::nullopt, std::nullopt}, std::nullopt}};
  fillet.vertices = {{{0.006, std::nullopt, std::nullopt}, {1, 2, 3}}};
  fillet.control_points = {
      {{0.007, std::nullopt, std::nullopt}, {0, std::nullopt}, {4, 5, 6}, 0.5}};
  fillet.face_sets = {{face}, {}};
  std::vector<ConfigurationFaces> faces{
      openswx::Result<std::vector<PartFace>>::Ok(
          {{5, {{{step}, openswfeat::FaceHistoryStatus::kComplete}}}})};
  const Json written =
      PartToJson("a", TreeWith(feature), NoDocument(),
                 faces)["configurations"][0]["features"][0]["fillet"];
  EXPECT_EQ(written["type"], "constant radius");
  EXPECT_EQ(written["profile"], "unknown");
  EXPECT_EQ(written["propagates"], true);
  ASSERT_EQ(written["radii"].size(), 3);
  EXPECT_EQ(written["radii"][0]["second_radius"], 0.003);
  EXPECT_TRUE(written["radii"][0]["conic"].is_null());
  EXPECT_EQ(written["radii"][0]["selection"]["edge"], 1);
  EXPECT_TRUE(written["radii"][0]["selection"]["face"].is_null());
  EXPECT_EQ(written["radii"][1]["selection"]["face"]["nodes"],
            Json::array({5}));
  EXPECT_TRUE(written["radii"][2]["selection"].is_null());
  EXPECT_EQ(written["vertices"][0]["point"], Json::array({1, 2, 3}));
  EXPECT_EQ(written["control_points"][0]["position"], 0.5);
  EXPECT_EQ(written["control_points"][0]["start"], Json::array({4, 5, 6}));
  ASSERT_EQ(written["face_sets"].size(), 2);
  EXPECT_EQ(written["face_sets"][0][0]["nodes"], Json::array({5}));
}

// A face with the node 5 in PatternJson().
openswfeat::ParentReference PatternFace() {
  openswfeat::FaceStep step;
  step.feature_id = FeatureId{32};
  return {.type = openswfeat::ParentType::kFace,
          .feature_id = FeatureId{32},
          .face = {step},
          .edge = {},
          .point = {}};
}

Json PatternJson(const Feature& feature) {
  std::vector<ConfigurationFaces> faces{
      openswx::Result<std::vector<PartFace>>::Ok(
          {{5,
            {{PatternFace().face,
              openswfeat::FaceHistoryStatus::kComplete}}}})};
  return PartToJson("a", TreeWith(feature), NoDocument(),
                    faces)["configurations"][0]["features"][0];
}

TEST(FeatureJsonTest, WritesLinearPatterns) {
  Feature feature;
  auto& pattern = feature.linear_pattern.emplace();
  pattern.first.direction = openswfeat::Direction{0, 0, 1};
  pattern.first.reference = PatternFace();
  pattern.first.count = 4;
  pattern.first.spacing = 0.006;
  auto& second = pattern.second.emplace();
  second.extent = openswfeat::LinearExtent::kUpToReference;
  second.end_reference = PatternFace();
  second.end_offset = 0.001;
  pattern.options = {true, {{{1, 0}}}};
  const Json written = PatternJson(feature)["linear_pattern"];
  EXPECT_EQ(written["first"]["direction"], Json::array({0, 0, 1}));
  EXPECT_EQ(written["first"]["reversed"], false);
  EXPECT_EQ(written["first"]["reference"]["nodes"], Json::array({5}));
  EXPECT_EQ(written["first"]["count"], 4);
  EXPECT_EQ(written["first"]["spacing"], 0.006);
  EXPECT_EQ(written["first"]["extent"], "spacing");
  EXPECT_TRUE(written["first"]["end_reference"].is_null());
  EXPECT_TRUE(written["second"]["direction"].is_null());
  EXPECT_TRUE(written["second"]["count"].is_null());
  EXPECT_EQ(written["second"]["extent"], "up to reference");
  EXPECT_EQ(written["second"]["end_reference"]["nodes"], Json::array({5}));
  EXPECT_EQ(written["second"]["end_offset"], 0.001);
  EXPECT_EQ(written["second_repeats_only_seed"], false);
  EXPECT_EQ(written["copies_geometry"], true);
  EXPECT_EQ(written["skipped"], Json::array({{{"first", 1}, {"second", 0}}}));
}

TEST(FeatureJsonTest, WritesShells) {
  Feature feature;
  auto& shell = feature.shell.emplace();
  EXPECT_EQ(PatternJson(feature)["shell"], (Json{{"thickness", nullptr},
                                                 {"direction", nullptr},
                                                 {"removed_faces", nullptr},
                                                 {"walls", nullptr}}));
  shell.thickness = 0.002;
  shell.direction = openswfeat::ShellDirection::kOutward;
  shell.removed_faces = {PatternFace()};
  shell.walls = {{PatternFace(), 0.004}};
  const Json written = PatternJson(feature)["shell"];
  EXPECT_EQ(written["thickness"], 0.002);
  EXPECT_EQ(written["direction"], "outward");
  EXPECT_EQ(written["removed_faces"][0]["nodes"], Json::array({5}));
  EXPECT_EQ(written["walls"][0]["thickness"], 0.004);
  EXPECT_EQ(written["walls"][0]["face"]["nodes"], Json::array({5}));
}

TEST(FeatureJsonTest, WritesScales) {
  Feature feature;
  auto& scale = feature.scale.emplace();
  EXPECT_EQ(PatternJson(feature)["scale"],
            (Json{{"factor", nullptr}, {"center", nullptr}}));
  scale = {1.5, openswfeat::ScaleCenter::kCentroid};
  EXPECT_EQ(PatternJson(feature)["scale"],
            (Json{{"factor", 1.5}, {"center", "centroid"}}));
}

TEST(FeatureJsonTest, WritesSweeps) {
  Feature feature;
  auto& sweep = feature.sweep.emplace();
  const Json unknown = PatternJson(feature)["sweep"];
  for (const char* key : {"orientation", "twist_angle", "path_alignment",
                          "direction", "circular_profile_diameter", "path_edge",
                          "start_tangency", "end_tangency"})
    EXPECT_TRUE(unknown[key].is_null()) << key;
  EXPECT_FALSE(PatternJson(feature).contains("loft"));
  sweep.orientation = openswfeat::ProfileOrientation::kTwistAlongPath;
  sweep.twist_angle = 0.5;
  sweep.is_twist_reversed = true;
  sweep.path_alignment = openswfeat::PathAlignment::kMinimumTwist;
  sweep.direction = openswfeat::SweepDirection::kBoth;
  sweep.has_circular_profile = true;
  sweep.circular_profile_diameter = 0.004;
  sweep.path_edge = {PatternFace().face, PatternFace().face};
  sweep.start_tangency = openswfeat::EndTangency::kNormalToProfile;
  sweep.merges_result = true;
  const Json written = PatternJson(feature)["sweep"];
  EXPECT_EQ(written["orientation"], "twist along path");
  EXPECT_EQ(written["twist_angle"], 0.5);
  EXPECT_EQ(written["twist_reversed"], true);
  EXPECT_EQ(written["path_alignment"], "minimum twist");
  EXPECT_EQ(written["direction"], "both");
  EXPECT_EQ(written["circular_profile"], true);
  EXPECT_EQ(written["circular_profile_diameter"], 0.004);
  EXPECT_EQ(written["path_edge"]["faces"][1]["nodes"], Json::array({5}));
  EXPECT_EQ(written["start_tangency"], "normal to profile");
  EXPECT_EQ(written["merges_result"], true);
}

TEST(FeatureJsonTest, WritesLofts) {
  Feature feature;
  auto& loft = feature.loft.emplace();
  EXPECT_TRUE(PatternJson(feature)["loft"]["start"].is_null());
  loft.end = {openswfeat::EndTangency::kAdjacentFaces, 1.5, true};
  loft.is_closed = true;
  loft.guide_influence = openswfeat::GuideInfluence::kGlobal;
  const Json written = PatternJson(feature)["loft"];
  EXPECT_EQ(written["end"], (Json{{"tangency", "adjacent faces"},
                                  {"length", 1.5},
                                  {"reversed", true}}));
  EXPECT_EQ(written["closed"], true);
  EXPECT_EQ(written["guide_influence"], "global");
  EXPECT_EQ(written["merges_result"], false);
}

TEST(FeatureJsonTest, WritesSimpleHoles) {
  Feature feature;
  auto& hole = feature.simple_hole.emplace();
  const Json unknown = PatternJson(feature)["simple_hole"];
  for (const char* key :
       {"diameter", "depth", "end_reference", "offset_distance", "offset"})
    EXPECT_TRUE(unknown[key].is_null()) << key;
  hole.diameter = 0.004;
  hole.end = openswfeat::EndCondition::kOffsetFromSurface;
  hole.offset_distance = 0.006;
  hole.offset = {.is_reversed = true, .translates_surface = false};
  hole.end_reference.emplace().feature_id = openswfeat::FeatureId{32};
  hole.draft = {openswfeat::DraftType::kInward, 0.05};
  const Json written = PatternJson(feature)["simple_hole"];
  EXPECT_EQ(written["diameter"], 0.004);
  EXPECT_EQ(written["offset_distance"], 0.006);
  EXPECT_EQ(written["offset"],
            (Json{{"reversed", true}, {"translates_surface", false}}));
  EXPECT_EQ(written["end_reference"]["feature"], 32);
  EXPECT_EQ(written["reversed"], false);
  EXPECT_EQ(written["draft"]["angle"], 0.05);
}

TEST(FeatureJsonTest, WritesOperationsOnBodies) {
  const openswfeat::BodyReference body{openswfeat::FeatureId{40}, 0, 1};
  const Json written_body{{"feature", 40}, {"position", 1}};
  const Json selected{{"bodies", Json::array({written_body})},
                      {"unreadable", 2}};
  Feature feature;
  feature.combine_bodies = {
      openswfeat::CombineOperation::kSubtract, body, {{body}, 2}};
  feature.delete_bodies = {openswfeat::DeleteMode::kKeep, {{body}, 2}};
  auto& move = feature.move_copy_bodies.emplace();
  move.bodies = {{body}, 2};
  move.transform = {{{{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}}, {0.1, 0.2, 0.3}};
  move.copies = 3;
  const Json written = PatternJson(feature);
  EXPECT_EQ(written["combine_bodies"], (Json{{"operation", "subtract"},
                                             {"target", written_body},
                                             {"tools", selected}}));
  EXPECT_EQ(written["delete_bodies"],
            (Json{{"mode", "keep"}, {"selected", selected}}));
  EXPECT_EQ(written["move_copy_bodies"]["transform"],
            Json::parse("[[0,-1,0,0.1],[1,0,0,0.2],[0,0,1,0.3],[0,0,0,1]]"));
  EXPECT_EQ(written["move_copy_bodies"]["copy"], true);
  EXPECT_EQ(written["move_copy_bodies"]["copies"], 3);
  EXPECT_EQ(written["move_copy_bodies"]["selected"], selected);
  EXPECT_EQ(written["move_copy_bodies"]["inserted_part"], nullptr);
  move.inserted_part = openswfeat::FeatureId{44};
  EXPECT_EQ(PatternJson(feature)["move_copy_bodies"]["inserted_part"], 44);
}

TEST(FeatureJsonTest, WritesNullForUnknownOperationsOnBodies) {
  Feature feature;
  feature.combine_bodies.emplace();
  feature.move_copy_bodies.emplace();
  feature.delete_bodies.emplace();
  const Json written = PatternJson(feature);
  EXPECT_TRUE(written["combine_bodies"]["operation"].is_null());
  EXPECT_TRUE(written["combine_bodies"]["target"].is_null());
  EXPECT_TRUE(written["delete_bodies"]["mode"].is_null());
  for (const char* key : {"transform", "copy", "copies"})
    EXPECT_TRUE(written["move_copy_bodies"][key].is_null()) << key;
}

TEST(FeatureJsonTest, WritesParametersOfSheetMetal) {
  Feature feature;
  auto& sheet = feature.sheet_metal.emplace();
  sheet.bend_radius = 0.0015;
  sheet.allowance = {openswfeat::BendAllowanceType::kKFactor, 0.42};
  sheet.relief_use = openswfeat::BendReliefUse::kOwn;
  sheet.relief.emplace().ratio = 0.5;
  const Json written = PatternJson(feature)["sheet_metal"];
  EXPECT_EQ(written["bend_radius"], 0.0015);
  EXPECT_TRUE(written["thickness"].is_null());
  EXPECT_EQ(written["allowance"],
            (Json{{"type", "k-factor"}, {"value", 0.42}}));
  EXPECT_EQ(written["relief_use"], "own");
  EXPECT_EQ(written["relief"]["type"], "rectangular");
  EXPECT_EQ(written["relief"]["ratio"], 0.5);
  EXPECT_TRUE(written["relief"]["extends_sheet"].is_null());
}

TEST(FeatureJsonTest, WritesFlangesAndHems) {
  Feature feature;
  auto& flange = feature.edge_flange.emplace();
  flange.edges.edges.push_back({PatternFace().face, {}});
  flange.angle = 1.5;
  flange.length = 0.02;
  flange.position = openswfeat::BendPosition::kBendOutside;
  flange.overrides.radius = 0.003;
  auto& hem = feature.hem.emplace();
  hem.type = openswfeat::HemType::kTearDrop;
  hem.edges.edges.push_back({{}, PatternFace().face});
  hem.angle = 4;
  const Json written = PatternJson(feature);
  const Json& edges = written["edge_flange"]["edges"]["edges"];
  EXPECT_EQ(edges[0]["faces"][0]["nodes"], Json::array({5}));
  EXPECT_EQ(written["edge_flange"]["angle"], 1.5);
  EXPECT_EQ(written["edge_flange"]["length"], 0.02);
  EXPECT_EQ(written["edge_flange"]["length_start"], "outer virtual sharp");
  EXPECT_EQ(written["edge_flange"]["position"], "bend outside");
  EXPECT_TRUE(written["edge_flange"]["position_offset"].is_null());
  EXPECT_EQ(written["edge_flange"]["overrides"]["radius"], 0.003);
  EXPECT_TRUE(written["edge_flange"]["overrides"]["relief"].is_null());
  EXPECT_EQ(written["hem"]["type"], "tear drop");
  EXPECT_EQ(written["hem"]["edges"]["edges"][0]["faces"][1]["nodes"],
            Json::array({5}));
  EXPECT_EQ(written["hem"]["angle"], 4);
  EXPECT_TRUE(written["hem"]["length"].is_null());
}

TEST(FeatureJsonTest, WritesMiteredFlangesWithTheirEdges) {
  Feature feature;
  auto& flange = feature.mitered_flange.emplace();
  flange.edges.edges.push_back({PatternFace().face, PatternFace().face});
  flange.position = openswfeat::BendPosition::kBendOutside;
  flange.gap = 0.5;
  flange.start_offset = 0.25;
  flange.end_offset = 0.125;
  flange.trims_side_bends = true;
  const Json written = PatternJson(feature)["mitered_flange"];
  EXPECT_EQ(written["position"], "bend outside");
  EXPECT_EQ(written["gap"], 0.5);
  EXPECT_EQ(written["start_offset"], 0.25);
  EXPECT_EQ(written["end_offset"], 0.125);
  EXPECT_EQ(written["trims_side_bends"], true);
  EXPECT_TRUE(written["overrides"]["radius"].is_null());
  EXPECT_EQ(written["edges"]["edges"][0]["faces"][1]["nodes"],
            Json::array({5}));
}

TEST(FeatureJsonTest, WritesRipsWithTheirEdges) {
  Feature feature;
  auto& rip = feature.rip.emplace();
  rip.gap = 0.5;
  rip.edges.push_back({{PatternFace().face, PatternFace().face},
                       openswfeat::RipDirection::kOther});
  const Json written = PatternJson(feature)["rip"];
  EXPECT_EQ(written["gap"], 0.5);
  EXPECT_EQ(written["unreadable"], 0);
  EXPECT_EQ(written["edges"][0]["direction"], "other");
  EXPECT_EQ(written["edges"][0]["faces"][1]["nodes"], Json::array({5}));
}

TEST(FeatureJsonTest, WritesBrokenCornersAndCrossBreaks) {
  Feature feature;
  auto& corners = feature.corner_break.emplace();
  corners.type = openswfeat::CornerBreakType::kChamfer;
  corners.size = 0.5;
  corners.trim = {
      true, openswfeat::CornerTrimRelief::kBendWaist, 0.25, {PatternFace()}};
  feature.cross_break = {1.5, 0.75, true, PatternFace()};
  const Json json = PatternJson(feature);
  const Json& written = json["corner_break"];
  EXPECT_EQ(written["type"], "chamfer");
  EXPECT_EQ(written["size"], 0.5);
  EXPECT_EQ(written["entities"], Json::array());
  EXPECT_EQ(written["trim"]["only_internal"], true);
  EXPECT_EQ(written["trim"]["relief"], "bend waist");
  EXPECT_EQ(written["trim"]["relief_size"], 0.25);
  EXPECT_EQ(written["trim"]["corners"][0]["nodes"], Json::array({5}));
  EXPECT_EQ(json["cross_break"]["angle"], 1.5);
  EXPECT_EQ(json["cross_break"]["radius"], 0.75);
  EXPECT_EQ(json["cross_break"]["is_reversed"], true);
  EXPECT_EQ(json["cross_break"]["face"]["nodes"], Json::array({5}));
}

TEST(FeatureJsonTest, WritesWraps) {
  Feature feature;
  auto& wrap = feature.wrap.emplace();
  wrap.type = openswfeat::WrapType::kDeboss;
  wrap.thickness = 0.5;
  wrap.faces.push_back(PatternFace());
  const Json written = PatternJson(feature)["wrap"];
  EXPECT_EQ(written["type"], "deboss");
  EXPECT_EQ(written["thickness"], 0.5);
  EXPECT_EQ(written["is_reversed"], nullptr);
  EXPECT_EQ(written["method"], nullptr);
  EXPECT_EQ(written["pull_direction"], nullptr);
  EXPECT_EQ(written["faces"][0]["nodes"], Json::array({5}));
}

TEST(FeatureJsonTest, WritesFormTools) {
  Feature feature;
  auto& tool = feature.form_tool.emplace();
  tool.file_name = "louver.sldprt";
  EXPECT_EQ(PatternJson(feature)["form_tool"]["settings"], nullptr);
  auto& settings = tool.settings.emplace();
  settings.configuration = "Small";
  settings.angle = 0.5;
  settings.pick_point = {1, 2, 3};
  Json written = PatternJson(feature)["form_tool"];
  EXPECT_EQ(written["file_name"], "louver.sldprt");
  EXPECT_EQ(written["settings"]["configuration"], "Small");
  EXPECT_EQ(written["settings"]["angle"], 0.5);
  EXPECT_EQ(written["settings"]["pick_point"], Json::array({1, 2, 3}));
  EXPECT_EQ(written["settings"]["display"], nullptr);
  EXPECT_EQ(written["settings"]["is_linked"], nullptr);
  settings.display = {.punch = true, .profile = false, .center = true};
  settings.is_linked = false;
  written = PatternJson(feature)["form_tool"]["settings"];
  EXPECT_EQ(written["display"]["punch"], true);
  EXPECT_EQ(written["display"]["profile"], false);
  EXPECT_EQ(written["display"]["center"], true);
  EXPECT_EQ(written["is_linked"], false);
}

TEST(FeatureJsonTest, WritesHelices) {
  Feature feature;
  feature.helix = {.definition = openswfeat::HelixDefinition::kSpiral,
                   .height = std::nullopt,
                   .pitch = 0.5,
                   .revolutions = 3,
                   .start_angle = 0.25,
                   .is_reversed = true,
                   .is_clockwise = false,
                   .taper_angle = -0.125,
                   .radius = 2,
                   .has_variable_pitch = false};
  const Json written = PatternJson(feature)["helix"];
  EXPECT_EQ(written["definition"], "spiral");
  EXPECT_TRUE(written["height"].is_null());
  EXPECT_EQ(written["pitch"], 0.5);
  EXPECT_EQ(written["revolutions"], 3);
  EXPECT_EQ(written["start_angle"], 0.25);
  EXPECT_EQ(written["reversed"], true);
  EXPECT_EQ(written["clockwise"], false);
  EXPECT_EQ(written["taper_angle"], -0.125);
  EXPECT_EQ(written["radius"], 2);
  EXPECT_EQ(written["variable_pitch"], false);
}

TEST(FeatureJsonTest, WritesCurvesThroughPoints) {
  Feature feature;
  feature.point_curve = {.points = {{1, 2, 3}, {4, 5, 6}},
                         .coordinate_system = std::nullopt};
  EXPECT_EQ(PatternJson(feature)["point_curve"],
            (Json{{"points", {{1, 2, 3}, {4, 5, 6}}},
                  {"coordinate_system", nullptr}}));
  feature.point_curve->coordinate_system = openswfeat::FeatureId{7};
  EXPECT_EQ(PatternJson(feature)["point_curve"]["coordinate_system"], 7);
}

TEST(FeatureJsonTest, WritesClosedCorners) {
  Feature feature;
  feature.closed_corner = {openswfeat::ClosedCornerType::kUnderlap,
                           0.5,
                           0.25,
                           std::nullopt,
                           {PatternFace()},
                           {PatternFace()}};
  const Json written = PatternJson(feature)["closed_corner"];
  EXPECT_EQ(written["type"], "underlap");
  EXPECT_EQ(written["gap"], 0.5);
  EXPECT_EQ(written["ratio"], 0.25);
  EXPECT_TRUE(written["opens_bend_region"].is_null());
  for (const char* name : {"extended_faces", "matched_faces"})
    EXPECT_EQ(written[name][0]["nodes"], Json::array({5}));
}

TEST(FeatureJsonTest, WritesBendsWithTheirFixedFace) {
  Feature feature;
  auto& bend = feature.sketched_bend.emplace();
  bend.angle = 0.5;
  bend.fixed_face = PatternFace();
  bend.fixed_point = {1, 2, 3};
  feature.bend_states = {PatternFace(), {{FeatureId{7}, 1}}, 2};
  feature.flat_pattern.emplace().fixed_face = PatternFace();
  const Json written = PatternJson(feature);
  EXPECT_EQ(written["sketched_bend"]["angle"], 0.5);
  EXPECT_EQ(written["sketched_bend"]["position"], "bend centerline");
  EXPECT_EQ(written["sketched_bend"]["fixed_point"], Json::array({1, 2, 3}));
  EXPECT_EQ(written["bend_states"]["bends"], Json::array({7}));
  EXPECT_EQ(written["bend_states"]["unreadable"], 2);
  for (const char* name : {"sketched_bend", "bend_states", "flat_pattern"})
    EXPECT_EQ(written[name]["fixed_face"]["nodes"], Json::array({5}));
}

TEST(FeatureJsonTest, WritesCircularPatterns) {
  Feature feature;
  auto& pattern = feature.circular_pattern.emplace();
  pattern.origin = {1, 2, 3};
  pattern.axis = {0, 0, 1};
  pattern.reference = PatternFace();
  pattern.first = {openswfeat::CircularSpacing::kStep, 6, 0.5};
  const Json written = PatternJson(feature)["circular_pattern"];
  EXPECT_EQ(written["origin"], Json::array({1, 2, 3}));
  EXPECT_EQ(written["axis"], Json::array({0, 0, 1}));
  EXPECT_EQ(written["reversed"], false);
  EXPECT_EQ(written["reference"]["nodes"], Json::array({5}));
  EXPECT_EQ(written["first"],
            (Json{{"spacing", "step"}, {"count", 6}, {"angle", 0.5}}));
  EXPECT_TRUE(written["second"].is_null());
  EXPECT_EQ(written["symmetric"], false);
  EXPECT_TRUE(written["copies_geometry"].is_null());
  EXPECT_TRUE(written["skipped"].is_null());
}

TEST(FeatureJsonTest, WritesFillPatterns) {
  Feature feature;
  auto& pattern = feature.fill_pattern.emplace();
  pattern.layout = openswfeat::FillLayout::kPolygon;
  pattern.boundaries.push_back(PatternFace());
  pattern.loop_spacing = 0.5;
  Json written = PatternJson(feature)["fill_pattern"];
  EXPECT_EQ(written["layout"], "polygon");
  EXPECT_EQ(written["boundaries"][0]["nodes"], Json::array({5}));
  EXPECT_EQ(written["loop_spacing"], 0.5);
  EXPECT_EQ(written["stagger_angle"], nullptr);
  EXPECT_EQ(written["instances"], nullptr);
  pattern.instances = {{1, 2, 3}};
  written = PatternJson(feature)["fill_pattern"];
  EXPECT_EQ(written["instances"][0], Json::array({1.0, 2.0, 3.0}));
}

TEST(FeatureJsonTest, WritesSketchPatterns) {
  Feature feature;
  feature.sketch_pattern = {
      openswfeat::PatternBase::kSelectedPoint, {1, 2, 3}, {true, {}}};
  const Json written = PatternJson(feature)["sketch_pattern"];
  EXPECT_EQ(written["base"], "selected point");
  EXPECT_EQ(written["base_point"], Json::array({1, 2, 3}));
  EXPECT_EQ(written["copies_geometry"], true);
  EXPECT_TRUE(written["skipped"].is_null());
}

TEST(FeatureJsonTest, WritesRepeatedComponents) {
  openswfeat::Feature feature;
  const openswfeat::ComponentReference seed{openswfeat::FeatureId{24},
                                            "bolt-1"};
  feature.repeated_components = {
      .seeds = {seed},
      .seed_patterns = {openswfeat::FeatureId{30}},
      .unreadable = 1,
      .generated = {{.component = {openswfeat::FeatureId{25}, "bolt-2"},
                     .seed = seed,
                     .position = openswfeat::PatternPosition{2, {}},
                     .placement =
                         openswfeat::BodyTransform{
                             .rotation = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}},
                             .translation = {4, 5, 6}}},
                    {.component = {openswfeat::FeatureId{26}, "bolt-3"}}},
      .mirror = openswfeat::ComponentMirror{
          {openswfeat::MirroredOrientation::kReversedY, std::nullopt},
          openswfeat::MirroredCenter::kCenterOfMass}};
  const auto written = FeatureJson(feature)["repeated_components"];
  EXPECT_EQ(written["seeds"][0]["id"], 24);
  EXPECT_EQ(written["seeds"][0]["name"], "bolt-1");
  EXPECT_EQ(written["seed_patterns"][0], 30);
  EXPECT_EQ(written["unreadable"], 1);
  const auto& first = written["generated"][0];
  EXPECT_EQ(first["component"]["name"], "bolt-2");
  EXPECT_EQ(first["seed"]["name"], "bolt-1");
  EXPECT_EQ(first["position"]["first"], 2);
  EXPECT_TRUE(first["position"]["second"].is_null());
  EXPECT_EQ(first["transform"][1][3], 5);
  const auto& second = written["generated"][1];
  EXPECT_TRUE(second["seed"].is_null());
  EXPECT_TRUE(second["position"].is_null());
  EXPECT_TRUE(second["transform"].is_null());
  EXPECT_EQ(written["mirror"]["orientations"][0], "reversed y");
  EXPECT_TRUE(written["mirror"]["orientations"][1].is_null());
  EXPECT_EQ(written["mirror"]["center"], "center of mass");
}

TEST(FeatureJsonTest, WritesMirrors) {
  Feature feature;
  feature.mirror = {openswfeat::MirroredKind::kBodies,
                    {1, 2, 3},
                    {0, 1, 0},
                    PatternFace(),
                    true,
                    std::nullopt};
  const Json written = PatternJson(feature)["mirror"];
  EXPECT_EQ(written["kind"], "bodies");
  EXPECT_EQ(written["origin"], Json::array({1, 2, 3}));
  EXPECT_EQ(written["normal"], Json::array({0, 1, 0}));
  EXPECT_EQ(written["plane"]["nodes"], Json::array({5}));
  EXPECT_EQ(written["merges_bodies"], true);
  EXPECT_TRUE(written["copies_geometry"].is_null());
}

TEST(FeatureJsonTest, WritesChamfers) {
  Feature feature;
  auto& chamfer = feature.chamfer.emplace();
  chamfer.distances = {0.002};
  chamfer.angle = 0.5;
  chamfer.selections = {{{0, std::nullopt}, true}};
  const Json written = FeatureJson(feature)["chamfer"];
  EXPECT_EQ(written["mode"], "distance angle");
  EXPECT_EQ(written["distances"], Json::array({0.002}));
  EXPECT_EQ(written["angle"], 0.5);
  EXPECT_TRUE(written["propagates"].is_null());
  EXPECT_EQ(written["selections"][0]["edge"], 0);
  EXPECT_EQ(written["selections"][0]["flipped"], true);
}

TEST(FeatureJsonTest, WritesRepeatedFeatures) {
  Feature feature;
  feature.repeated_features = {{{FeatureId{30}, 0}, {FeatureId{32}, 2}}, 4, 1};
  const Json written =
      PartToJson("a", TreeWith(feature), NoDocument(),
                 {})["configurations"][0]["features"][0]["repeated_features"];
  EXPECT_EQ(written["features"], Json::array({30, 32}));
  EXPECT_EQ(written["bodies"], 4);
  EXPECT_EQ(written["unreadable"], 1);
}

TEST(FeatureJsonTest, WritesUsedSketches) {
  Feature feature;
  feature.sketches = {{openswfeat::SketchRole::kPosition, FeatureId{33}, 4}};
  const Json written =
      PartToJson("a", TreeWith(feature), NoDocument(),
                 {})["configurations"][0]["features"][0]["sketches"];
  EXPECT_EQ(written, (Json::array({{{"id", 33}, {"role", "position"}}})));
}

TEST(FeatureJsonTest, WritesConfigurationsWithoutFeatures) {
  openswfeat::FeatureTree tree;
  tree.configurations.emplace_back().states = {
      {FeatureId{3}, openswfeat::Suppression::kSuppressed}};
  tree.limitations = {{openswfeat::LimitationCode::kUnreadableHoles, 2}};
  const Json json = PartToJson("a", tree, NoDocument(), {});
  EXPECT_TRUE(json["configurations"][0]["features"].is_null());
  EXPECT_EQ(json["configurations"][0]["document_states"][0]["id"], 3);
  EXPECT_EQ(json["limitations"][0]["configuration"], 2);
}

TEST(FeatureJsonTest, WritesMetadataAndProperties) {
  openswfeat::FeatureTree tree = TreeWith({});
  tree.configurations[0].index = 3;
  tree.configurations.emplace_back().index = 7;
  openswx::Document document;
  document.version = 18000;
  document.length_unit = openswx::LengthUnit::kInch;
  document.global_properties = {{"Author", "somebody"}};
  document.typed_properties = {{"Count", openswx::PropertyType::kInteger, "i4",
                                int64_t{5}, "5", std::nullopt}};
  document.configurations.resize(2);
  document.configurations[0].index = 1;
  auto& configuration = document.configurations[1];
  configuration.index = 3;
  configuration.derived_from_index = 1;
  configuration.properties = {{"Material", "Steel"}};
  configuration.typed_properties = {{"Mass", openswx::PropertyType::kText,
                                     "lpstr", std::string("2.5"), "2.5",
                                     "\"SW-Mass@part.SLDPRT\""}};
  configuration.mass_properties.emplace().mass = 2.5;
  configuration.cut_list = {{"Tube", 4, {{"LENGTH", "100"}}, {}}};
  const Json json = PartToJson(
      "a", tree, openswx::Result<openswx::Document>::Ok(document), {});
  EXPECT_FALSE(json.contains("document_error"));
  EXPECT_EQ(json["model_version"], 18000);
  EXPECT_EQ(json["length_unit"], "in");
  EXPECT_TRUE(json["active_configuration"].is_null());
  EXPECT_EQ(json["global_properties"]["Author"], "somebody");
  EXPECT_EQ(json["typed_properties"][0]["value"], 5);
  EXPECT_FALSE(json["typed_properties"][0].contains("expression"));
  const Json& found = json["configurations"][0];
  EXPECT_EQ(found["derived_from_index"], 1);
  EXPECT_EQ(found["properties"]["Material"], "Steel");
  EXPECT_EQ(found["typed_properties"][0]["expression"],
            "\"SW-Mass@part.SLDPRT\"");
  EXPECT_EQ(found["mass_properties"]["mass"], 2.5);
  EXPECT_EQ(found["cut_list"][0]["quantity"], 4);
  EXPECT_EQ(found["cut_list"][0]["properties"]["LENGTH"], "100");
  // The document does not know this one.
  EXPECT_TRUE(json["configurations"][1]["properties"].is_null());
  // And the tree does not know this one.
  ASSERT_EQ(json["unlisted_configurations"].size(), 1);
  EXPECT_EQ(json["unlisted_configurations"][0]["index"], 1);
}

TEST(FeatureJsonTest, WritesEquations) {
  using openswfeat::EquationSymbolKind;
  auto tree = TreeWith({});
  EXPECT_TRUE(
      PartToJson("a", tree, NoDocument(), {})["configurations"][0]["equations"]
          .is_null());
  auto& equations = tree.configurations[0].equations.emplace();
  equations.linked_file = "values.txt";
  equations.equations.resize(2);
  auto& equation = equations.equations[0];
  equation.text = "\"D1@Block\" = \"Wide\" / 2 'half";
  equation.target = {EquationSymbolKind::kDimension, "D1@Block", FeatureId{34}};
  equation.expression = "\"Wide\" / 2";
  equation.comment = "half";
  equation.value = openswfeat::Length{0.5};
  equation.state = openswfeat::EquationState::kActive;
  equation.references = {
      {EquationSymbolKind::kGlobalVariable, "Wide", std::nullopt}};
  const Json json =
      PartToJson("a", tree, NoDocument(), {})["configurations"][0]["equations"];
  EXPECT_EQ(json["linked_file"], "values.txt");
  ASSERT_EQ(json["equations"].size(), 2);
  const Json& first = json["equations"][0];
  EXPECT_EQ(first["text"], equation.text);
  EXPECT_EQ(first["state"], "active");
  EXPECT_EQ(
      first["target"],
      Json({{"kind", "dimension"}, {"name", "D1@Block"}, {"feature", 34}}));
  EXPECT_EQ(first["expression"], "\"Wide\" / 2");
  EXPECT_EQ(first["comment"], "half");
  EXPECT_EQ(first["value"], 0.5);
  EXPECT_EQ(first["unit"], "m");
  EXPECT_EQ(first["linked"], false);
  EXPECT_EQ(first["references"][0]["kind"], "global variable");
  EXPECT_TRUE(first["references"][0]["feature"].is_null());
  EXPECT_TRUE(json["equations"][1]["target"].is_null());
  EXPECT_TRUE(json["equations"][1]["value"].is_null());
  EXPECT_TRUE(json["equations"][1]["unit"].is_null());
}

TEST(FeatureJsonTest, KeepsTheFeaturesIfTheDocumentIsNotRead) {
  const Json json = PartToJson("a", TreeWith({}), NoDocument(), {});
  EXPECT_EQ(json["document_error"], "no document");
  EXPECT_FALSE(json.contains("global_properties"));
  EXPECT_EQ(json["configurations"][0]["features"].size(), 1);
}

TEST(FeatureJsonTest, KeepsFilesWithErrors) {
  const Json json = DocumentToJson({ErrorToJson("a", "not found")});
  EXPECT_EQ(json["version"], 1);
  ASSERT_EQ(json["files"].size(), 1);
  EXPECT_EQ(json["files"][0]["error"], "not found");
  EXPECT_TRUE(DocumentToJson({})["files"].is_array());
}

TEST(PrettyPrintTest, KeepsShortValuesOnALine) {
  Json json;
  json["point"] = {1.5, 2};
  json["text"] = std::string(110, 'x');
  EXPECT_EQ(PrettyPrint(json), "{\n  \"point\": [1.5, 2],\n  \"text\": \"" +
                                   std::string(110, 'x') + "\"\n}\n");
  EXPECT_EQ(PrettyPrint(Json::object()), "{}\n");
}

TEST(PrettyPrintTest, IsValidForAnyContent) {
  Json json;
  json["bad\xff"] = std::string("a\"\n\xfe") + std::string(100, 'y');
  json["number"] = std::numeric_limits<double>::quiet_NaN();
  json["long"] = std::vector<double>(100, 0.1);
  const Json read = Json::parse(PrettyPrint(json), nullptr, false);
  ASSERT_FALSE(read.is_discarded());
  EXPECT_TRUE(read["number"].is_null());
  EXPECT_EQ(read["long"], json["long"]);
}

}  // namespace
}  // namespace swx_features
