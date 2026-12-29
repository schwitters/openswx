// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <limits>

#include "model_test_helpers.h"
#include "openparasolid/brep.h"

namespace openparasolid {
namespace {
using namespace test;
TEST(ParasolidModel, RetainsTransmittedEdgeTolerancesWithoutInferringDefaults) {
  ModelFixture f;
  f.Add(16, 1, {Numbers("tolerance", {2.5e-7})});
  f.Add(16, 2, {});
  f.Add(14, 3, {Numbers("tolerance", {1.})});
  const auto result = ModelBuilder::Build(f.report);
  ASSERT_TRUE(result.ok());
  ASSERT_TRUE(result.value().FindNode(NodeId{1})->edge_tolerance.has_value());
  EXPECT_DOUBLE_EQ(*result.value().FindNode(NodeId{1})->edge_tolerance, 2.5e-7);
  EXPECT_FALSE(result.value().FindNode(NodeId{2})->edge_tolerance.has_value());
  EXPECT_FALSE(result.value().FindNode(NodeId{3})->edge_tolerance.has_value());
}
TEST(ParasolidModel, RetainsTransmittedVertexTolerances) {
  ModelFixture f;
  f.Add(18, 1, {Numbers("tolerance", {2.5e-5})});
  f.Add(18, 2, {});
  f.Add(16, 3, {Numbers("tolerance", {2.5e-5})});
  const auto result = ModelBuilder::Build(f.report);
  ASSERT_TRUE(result.ok());
  const auto& model = result.value();
  ASSERT_TRUE(model.FindNode(NodeId{1})->vertex_tolerance.has_value());
  EXPECT_DOUBLE_EQ(*model.FindNode(NodeId{1})->vertex_tolerance, 2.5e-5);
  EXPECT_FALSE(model.FindNode(NodeId{2})->vertex_tolerance.has_value());
  EXPECT_FALSE(model.FindNode(NodeId{3})->vertex_tolerance.has_value());
  // Only used between the tolerance and the maximum.
  EXPECT_EQ(VertexTolerance(model, NodeId{1}, 1e-6, 5e-5), 2.5e-5);
  EXPECT_EQ(VertexTolerance(model, NodeId{1}, 3e-5, 5e-5), 3e-5);
  EXPECT_EQ(VertexTolerance(model, NodeId{1}, 1e-6, 2e-5), 1e-6);
  EXPECT_EQ(VertexTolerance(model, NodeId{1}, 1e-6, 0), 1e-6);
  EXPECT_EQ(VertexTolerance(model, NodeId{2}, 1e-6, 5e-5), 1e-6);
  EXPECT_EQ(VertexTolerance(model, NodeId{9}, 1e-6, 5e-5), 1e-6);
}
TEST(ParasolidModel, ResolvesForwardNullCyclicAndTypedReferences) {
  ModelFixture f;
  f.Add(74, 8,
        {Pointer("next_block", 8, 74), Pointer("entry", 9, 29),
         Pointer("empty", 0, 29)});
  f.Point(9);
  const auto result = ModelBuilder::Build(f.report);
  ASSERT_TRUE(result.ok());
  const auto& model = result.value();
  ASSERT_EQ(model.nodes().size(), 2);
  EXPECT_TRUE(model.references_verified());
  EXPECT_TRUE(model.typed_geometry_complete());
  EXPECT_EQ(model.statistics().resolved_references, 2);
  EXPECT_EQ(model.statistics().null_references, 1);
  EXPECT_EQ(model.nodes()[0].references[0].target_node, 0);
  EXPECT_EQ(model.nodes()[0].references[1].target_node, 1);
  EXPECT_EQ(model.FindNode(NodeId{9}), &model.nodes()[1]);
  EXPECT_EQ(model.FindNode(NodeId{10}), nullptr);
  ASSERT_EQ(model.geometry().size(), 1);
  EXPECT_EQ(std::get<PointGeometry>(model.geometry()[0].payload).position.y,
            -2.);
}
TEST(ParasolidModel, DistinguishesMissingWrongAndUnreviewedClasses) {
  ModelFixture f;
  f.Add(74, 8,
        {Pointer("missing", 100, 29), Pointer("wrong", 9, 50),
         Pointer("unchecked", 9, 60000), Pointer("geometry", 9, 1003)});
  f.Point(9);
  const auto result = ModelBuilder::Build(f.report);
  ASSERT_TRUE(result.ok());
  const auto& m = result.value();
  EXPECT_FALSE(m.references_verified());
  EXPECT_EQ(m.statistics().missing_references, 1);
  EXPECT_EQ(m.statistics().wrong_class_references, 1);
  EXPECT_EQ(m.statistics().unverified_references, 1);
  EXPECT_EQ(m.statistics().resolved_references, 1);
  EXPECT_EQ(m.issues().size(), 3);
  EXPECT_EQ(m.nodes()[0].references[0].status,
            ModelReferenceStatus::kMissingTarget);
  EXPECT_EQ(m.nodes()[0].references[1].status,
            ModelReferenceStatus::kWrongClass);
  EXPECT_EQ(m.nodes()[0].references[2].status,
            ModelReferenceStatus::kUnverifiedClass);
}
TEST(ParasolidModel, BodyOwnerUnionAcceptsWorldAndBodyButRejectsOtherTypes) {
  ModelFixture f;
  f.Add(12, 1,
        {Pointer("world", 2, 1040), Pointer("parent", 3, 1040),
         Pointer("wrong", 4, 1040), Pointer("future", 5, 1040)});
  f.Add(101, 2, {});
  f.Add(12, 3, {});
  f.Add(13, 4, {});
  f.Add(250, 5, {});
  const auto result = ModelBuilder::Build(f.report);
  ASSERT_TRUE(result.ok());
  const auto& refs = result.value().nodes()[0].references;
  EXPECT_EQ(refs[0].status, ModelReferenceStatus::kResolved);
  EXPECT_EQ(refs[1].status, ModelReferenceStatus::kResolved);
  EXPECT_EQ(refs[2].status, ModelReferenceStatus::kWrongClass);
  EXPECT_EQ(refs[3].status, ModelReferenceStatus::kUnverifiedClass);
}
TEST(ParasolidModel, DoesNotGuessMembershipForFutureTargetTypes) {
  ModelFixture f;
  f.Add(74, 1, {Pointer("future_curve", 2, 1008)});
  f.Add(250, 2, {});
  const auto result = ModelBuilder::Build(f.report);
  ASSERT_TRUE(result.ok());
  EXPECT_EQ(result.value().statistics().unverified_references, 1);
  EXPECT_EQ(result.value().statistics().wrong_class_references, 0);
}
TEST(ParasolidModel, RejectsPartialDeltaAndMalformedReports) {
  ModelFixture fixture;
  fixture.Point(1);
  for (int change = 0; change < 11; ++change) {
    auto r = fixture.report;
    switch (change) {
      case 0:
        r.complete = false;
        break;
      case 1:
        r.header.kind = StreamKind::kDeltas;
        break;
      case 2:
        r.nodes[0].schema_index = 100;
        break;
      case 3:
        r.nodes[0].index = 0;
        break;
      case 4:
        r.nodes.push_back(r.nodes[0]);
        break;
      case 5:
        r.nodes[0].fields[0].components = 1;
        break;
      case 6:
        r.nodes[0].fields[0].values[0] = uint64_t{1};
        break;
      case 7:
        r.nodes[0].fields[0].definition_index = 100;
        break;
      case 8:
        r.nodes[0].fields[0].offset = r.byte_size;
        break;
      case 9:
        r.delta_nodes.push_back(r.nodes[0]);
        break;
      case 10:
        r.nodes[0].node_type = UINT16_MAX;
        break;
    }
    EXPECT_FALSE(ModelBuilder::Build(r).ok()) << change;
  }
}
TEST(ParasolidModel, LimitsBoundNodesFieldsReferencesValuesAndDiagnostics) {
  ModelFixture f;
  f.Point(9);
  f.Add(74, 8,
        {Pointer("one", 10, 29), Pointer("two", 11, 29),
         Pointer("three", 12, 29)});
  for (int cap = 0; cap < 4; ++cap) {
    ModelOptions o;
    if (cap == 0) o.max_nodes = 1;
    if (cap == 1) o.max_fields = 2;
    if (cap == 2) o.max_references = 1;
    if (cap == 3) o.max_values = 2;
    const auto result = ModelBuilder::Build(f.report, o);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
  }
  ModelOptions o;
  o.max_diagnostics = 1;
  const auto result = ModelBuilder::Build(f.report, o);
  ASSERT_TRUE(result.ok());
  EXPECT_EQ(result.value().issues().size(), 1);
  EXPECT_EQ(result.value().statistics().total_issues, 3);
  EXPECT_TRUE(result.value().issues_truncated());
  o.max_values = 0;
  EXPECT_FALSE(ModelBuilder::Build(f.report, o).ok());
}
TEST(ParasolidModel,
     OwnsGeometryAndIndexAcrossReportDestructionCopiesAndMoves) {
  auto build = [] {
    ModelFixture f;
    f.Point(7);
    return ModelBuilder::Build(f.report);
  };
  const auto result = build();
  ASSERT_TRUE(result.ok());
  Model copy = result.value();
  Model moved = std::move(copy);
  ASSERT_NE(moved.FindNode(NodeId{7}), nullptr);
  EXPECT_EQ(moved.FindNode(NodeId{7})->geometry, 0);
  EXPECT_EQ(std::get<PointGeometry>(moved.geometry()[0].payload).position.z,
            3.);
}
TEST(ParasolidModel, ReorderedFieldsAndInsertedValuesDoNotChangeRoles) {
  ModelFixture f;
  f.Add(30, 1,
        {Numbers("unused", {99.}),
         Numbers("direction", {0., 2., 0.}, FieldType::kVector),
         ByteValue("sense", '?', FieldType::kCharacter),
         Numbers("origin", {-4., 5., 6.}, FieldType::kVector)});
  const auto result = ModelBuilder::Build(f.report);
  ASSERT_TRUE(result.ok());
  ASSERT_EQ(result.value().geometry().size(), 1);
  const auto& g = result.value().geometry()[0];
  EXPECT_EQ(g.sense, '?');
  const auto& line = std::get<LineGeometry>(g.payload);
  EXPECT_EQ(line.origin.x, -4.);
  EXPECT_EQ(line.direction.y, 2.);  // No normalization.
}
TEST(ParasolidModel,
     InvalidAndUnsupportedGeometryRemainExplicitWithoutPartialObjects) {
  for (int bad = 0; bad < 5; ++bad) {
    ModelFixture f;
    const double value = bad == 1   ? std::numeric_limits<double>::infinity()
                         : bad == 0 ? 0.
                                    : 1.;
    f.Add(bad == 4 ? 130 : 31, 1,
          {Numbers("center", {0., 0., 0.}, FieldType::kVector),
           Numbers("normal", {0., 0., bad == 2 ? 0. : 1.}, FieldType::kVector),
           Numbers("x_axis", {bad == 3 ? 0. : 1., 0., bad == 3 ? 1. : 0.},
                   FieldType::kVector),
           Numbers("radius", {value}),
           ByteValue("sense", '+', FieldType::kCharacter)});
    const auto result = ModelBuilder::Build(f.report);
    ASSERT_TRUE(result.ok());
    EXPECT_TRUE(result.value().geometry().empty());
    EXPECT_FALSE(result.value().typed_geometry_complete());
    EXPECT_EQ(result.value().statistics().geometry_candidates, 1);
    ASSERT_EQ(result.value().issues().size(), 1);
    EXPECT_EQ(result.value().issues()[0].code,
              bad == 4 ? ModelIssueCode::kUnsupportedGeometry
                       : ModelIssueCode::kInvalidGeometry);
  }
}
TEST(ParasolidModel, PreservesLemonTorusSignAndRejectsItsDegenerateLimits) {
  for (double major : {-1., -2., 0., 2.}) {
    ModelFixture f;
    f.Add(54, 1,
          {Numbers("center", {0., 0., 0.}, FieldType::kVector),
           Numbers("axis", {0., 0., 1.}, FieldType::kVector),
           Numbers("x_axis", {1., 0., 0.}, FieldType::kVector),
           Numbers("major_radius", {major}), Numbers("minor_radius", {2.}),
           ByteValue("sense", '-', FieldType::kCharacter)});
    const auto result = ModelBuilder::Build(f.report);
    ASSERT_TRUE(result.ok());
    const bool valid = major == -1. || major == 2.;
    EXPECT_EQ(result.value().typed_geometry_complete(), valid);
    if (valid) {
      ASSERT_EQ(result.value().geometry().size(), 1);
      EXPECT_EQ(std::get<TorusGeometry>(result.value().geometry()[0].payload)
                    .major_radius,
                major);
    } else
      EXPECT_TRUE(result.value().geometry().empty());
  }
}
TEST(ParasolidModel, BuildsAnalyticFamiliesAndPreservesCoefficients) {
  for (uint16_t type : {uint16_t{31}, uint16_t{32}, uint16_t{50}, uint16_t{51},
                        uint16_t{52}, uint16_t{53}, uint16_t{54}}) {
    ModelFixture f;
    std::vector<ModelField> fields{
        Numbers(type == 50 || type == 51 || type == 52 ? "origin" : "center",
                {1., 2., 3.}, FieldType::kVector),
        Numbers(type == 31 || type == 32 || type == 50 ? "normal" : "axis",
                {0., 0., 1.}, FieldType::kVector),
        Numbers("x_axis", {1., 0., 0.}, FieldType::kVector),
        ByteValue("sense", '-', FieldType::kCharacter)};
    if (type == 32 || type == 54) {
      fields.push_back(Numbers("major_radius", {4.}));
      fields.push_back(Numbers("minor_radius", {2.}));
    } else if (type != 50)
      fields.push_back(Numbers("radius", {3.}));
    if (type == 52) {
      fields.push_back(Numbers("sin_half_angle", {.6}));
      fields.push_back(Numbers("cos_half_angle", {.8}));
    }
    f.Add(type, 1, std::move(fields));
    const auto result = ModelBuilder::Build(f.report);
    ASSERT_TRUE(result.ok());
    ASSERT_EQ(result.value().geometry().size(), 1) << type;
    EXPECT_TRUE(result.value().typed_geometry_complete());
    EXPECT_EQ(result.value().geometry()[0].sense, '-');
  }
}
TEST(ParasolidModel, ReadsColourAttributes) {
  ModelFixture f;
  f.Add(14, 1, {ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(14, 2, {ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(16, 3, {});
  f.Add(12, 4, {ByteValue("body_type", 1)});
  f.Colour(100, 1, "SDL/TYSA_COLOUR", {1, 0.5, 0});
  f.Colour(110, 3, "SDL/TYSA_COLOUR", {0, 0, 1});
  f.Colour(120, 4, "SDL/TYSA_COLOUR_2", {0.25, 0.25, 0.25});
  f.Colour(130, 2, "SDL/TYSA_TRANSLUCENCY", {1, 1, 1});
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  const auto colour = [&](uint32_t id) {
    return model.value().FindNode(NodeId{id})->colour;
  };
  EXPECT_EQ(colour(1), (Colour{1, 0.5, 0}));
  EXPECT_EQ(colour(2), std::nullopt);
  EXPECT_EQ(colour(3), (Colour{0, 0, 1}));
  EXPECT_EQ(colour(4), (Colour{0.25, 0.25, 0.25}));
}
TEST(ParasolidModel, IgnoresDoubtfulColourAttributes) {
  ModelFixture f;
  for (uint32_t id = 1; id <= 6; ++id)
    f.Add(14, id, {ByteValue("sense", '+', FieldType::kCharacter)});
  f.Colour(100, 1, "SDL/TYSA_COLOUR", {1.5, 0, 0});
  f.Colour(110, 2, "SDL/TYSA_COLOUR", {1, 0});
  f.Colour(120, 3, "SDL/TYSA_COLOUR_2", {1, 0, 0});
  f.Colour(130, 4, "SDL/TYSA_COLOUR", {1, 0, 0});
  f.Colour(140, 4, "SDL/TYSA_COLOUR", {0, 1, 0});
  f.Colour(150, 5, "SDL/TYSA_COLOUR",
           {std::numeric_limits<double>::quiet_NaN(), 0, 0});
  f.Colour(160, 6, "SDL/TYSA_COLOUR", {1, 0, 0});
  f.Colour(170, 6, "SDL/TYSA_COLOUR", {1, 0, 0});
  f.Colour(180, 9999, "SDL/TYSA_COLOUR", {1, 0, 0});
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  for (uint32_t id = 1; id <= 5; ++id)
    EXPECT_EQ(model.value().FindNode(NodeId{id})->colour, std::nullopt) << id;
  EXPECT_EQ(model.value().FindNode(NodeId{6})->colour, (Colour{1, 0, 0}));
}
TEST(ParasolidModel, ReadsDisplayKeys) {
  ModelFixture f;
  for (uint32_t id = 1; id <= 4; ++id)
    f.Add(14, id, {ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(16, 5, {});
  f.DisplayKey(100, 1, 0x89abcdef);
  f.DisplayKey(110, 2, 7, "Other");
  f.DisplayKey(120, 3, 7);
  f.DisplayKey(130, 3, 8);
  f.DisplayKey(140, 5, 7);
  f.DisplayKey(150, 9999, 7);
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  const auto key = [&](uint32_t id) {
    return model.value().FindNode(NodeId{id})->display_key;
  };
  EXPECT_EQ(key(1), 0x89abcdef);
  for (uint32_t id = 2; id <= 5; ++id) EXPECT_EQ(key(id), std::nullopt) << id;
}
TEST(ParasolidModel, ReadsFaceIds) {
  ModelFixture f;
  for (uint32_t id = 1; id <= 4; ++id)
    f.Add(14, id, {ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(16, 5, {});
  f.FaceId(100, 1, {74, 31, 1700000000, 0, -1});
  f.FaceId(110, 2, {40, 31, 7, 0, 2, 0});
  f.FaceId(120, 2, {74, 32, 8, 0, 1});
  f.FaceId(130, 3, {74, 31, 7, 0, 1}, "Other");
  f.FaceId(140, 4, {});
  f.FaceId(150, 5, {74, 31, 7, 0, 1});
  f.FaceId(160, 9999, {74, 31, 7, 0, 1});
  const auto model = ModelBuilder::Build(f.report);
  ASSERT_TRUE(model.ok()) << model.error().message;
  using Lists = std::vector<std::vector<uint32_t>>;
  const auto ids = [&](uint32_t id) {
    return model.value().FindNode(NodeId{id})->face_ids;
  };
  EXPECT_EQ(ids(1), (Lists{{74, 31, 1700000000, 0, 0xffffffff}}));
  EXPECT_EQ(ids(2), (Lists{{40, 31, 7, 0, 2, 0}, {74, 32, 8, 0, 1}}));
  for (uint32_t id = 3; id <= 5; ++id) EXPECT_TRUE(ids(id).empty()) << id;
}
}  // namespace
}  // namespace openparasolid
