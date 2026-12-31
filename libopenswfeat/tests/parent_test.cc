// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "feature_stream.h"
#include "openswfeat/parent_reference.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kPlaneId = 30, kSketchId = 31, kBlockId = 32;
constexpr uint32_t kNoNumber = 0xffffffff;
const std::string kFaceClass = "moEndFace3IntSurfIdRep_c";
const std::vector<StoredStep> kTop{{kFaceClass, kBlockId, {1, 0, 0}}};
const std::vector<StoredStep> kBottom{{kFaceClass, kBlockId, {2, 0, 0}}};

struct StoredParent {
  std::string component;
  StoredReferenceFields fields;
};

StoredParent Face() {
  return {"moCompFace_c",
          {.face = kTop, .list_class = "moFaceRef_c", .list_number = 1}};
}
StoredParent EdgeOfBlock() {
  return {"moCompEdge_c",
          {.face = kTop,
           .other_face = kBottom,
           .list_class = "moEdgeRef_c",
           .list_number = 1}};
}
StoredParent Vertex() {
  return {"moCompVertex_c",
          {.point = {{0.1, 0.2, 0.3}},
           .face = kTop,
           .list_class = "moVertexRef_c",
           .list_number = kNoNumber}};
}
StoredParent WholeFeature(uint32_t id, uint16_t version = 18000) {
  return {"moCompRefPlane_c",
          {.feature = id, .is_on_body = false, .version = version}};
}

class ParentWriter : public ExtrusionWriter {
 public:
  ParentWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moRefPlane_c", kPlaneId, "Plane1");
    Feature("moProfileFeature_c", kSketchId, "Sketch1");
    Feature("moICE_c", kBlockId, "Block");
    Extrusion({.start = 0});
  }
  void Parent(const StoredParent& parent) {
    Object("moSomeRef_w");
    Object(parent.component);
    AppendU16(out, 0x8105);
    ReferenceFields(parent.fields);
    AppendZeros(out, 20);
  }
};

std::optional<internal::FeatureStream> ReadStream(
    const std::vector<StoredParent>& parents,
    const std::string& class_name = "moRefPlane_c") {
  ParentWriter in;
  in.Feature(class_name, 40, "Plane2");
  for (const auto& parent : parents) in.Parent(parent);
  return internal::ReadFeatureStream(in.out);
}

std::vector<ParentReference> Read(const std::vector<StoredParent>& parents) {
  const auto stream = ReadStream(parents);
  EXPECT_TRUE(stream);
  if (!stream) return {};
  return stream->features.back().parents;
}

TEST(ParentTest, ReadsFaces) {
  const auto parents = Read({Face()});
  ASSERT_EQ(parents.size(), 1);
  EXPECT_EQ(parents[0].type, ParentType::kFace);
  EXPECT_EQ(parents[0].feature_id, FeatureId{kBlockId});
  ASSERT_EQ(parents[0].face.size(), 1);
  EXPECT_EQ(parents[0].face[0].numbers, (std::vector<uint32_t>{1, 0, 0}));
  EXPECT_EQ(parents[0].face[0].feature_index, 3);
  EXPECT_FALSE(parents[0].edge);
  EXPECT_FALSE(parents[0].point);
  EXPECT_TRUE(IsComplete(parents[0]));
}

TEST(ParentTest, ReadsFacesThatStoreTheirDocument) {
  StoredParent parent = Face();
  parent.fields.face.front().document = StoredDocument::kNew;
  const auto parents = Read({parent});
  ASSERT_EQ(parents.size(), 1);
  EXPECT_EQ(parents[0].type, ParentType::kFace);
  EXPECT_EQ(parents[0].feature_id, FeatureId{kBlockId});
  EXPECT_TRUE(IsComplete(parents[0]));
}

TEST(ParentTest, ReadsEdges) {
  const auto parents = Read({EdgeOfBlock()});
  ASSERT_EQ(parents.size(), 1);
  EXPECT_EQ(parents[0].type, ParentType::kEdge);
  EXPECT_FALSE(parents[0].feature_id);
  EXPECT_TRUE(parents[0].face.empty());
  ASSERT_TRUE(parents[0].edge);
  EXPECT_EQ(parents[0].edge->first_face[0].numbers[0], 1);
  EXPECT_EQ(parents[0].edge->second_face[0].numbers[0], 2);
  EXPECT_TRUE(IsComplete(parents[0]));
}

TEST(ParentTest, ReadsVertices) {
  const auto parents = Read({Vertex()});
  ASSERT_EQ(parents.size(), 1);
  EXPECT_EQ(parents[0].type, ParentType::kVertex);
  EXPECT_EQ(parents[0].point, (Point{0.1, 0.2, 0.3}));
  EXPECT_FALSE(parents[0].feature_id);
  EXPECT_TRUE(IsComplete(parents[0]));
}

TEST(ParentTest, ReadsFeaturesOfNewAndOlderFiles) {
  for (const uint16_t version : {18000, 0}) {
    const auto parents = Read({WholeFeature(kPlaneId, version)});
    ASSERT_EQ(parents.size(), 1) << version;
    EXPECT_EQ(parents[0].type, ParentType::kFeature) << version;
    EXPECT_EQ(parents[0].feature_id, FeatureId{kPlaneId}) << version;
  }
}

TEST(ParentTest, ReadsSketches) {
  auto sketch = WholeFeature(kSketchId);
  sketch.component = "moCompSketchEntHandle_c";
  const auto parents = Read({sketch});
  ASSERT_EQ(parents.size(), 1);
  EXPECT_EQ(parents[0].type, ParentType::kSketchGeometry);
  EXPECT_EQ(parents[0].feature_id, FeatureId{kSketchId});
}

TEST(ParentTest, KeepsTheOrder) {
  const auto parents = Read({Vertex(), Face(), WholeFeature(kPlaneId)});
  ASSERT_EQ(parents.size(), 3);
  EXPECT_EQ(parents[0].type, ParentType::kVertex);
  EXPECT_EQ(parents[1].type, ParentType::kFace);
  EXPECT_EQ(parents[2].type, ParentType::kFeature);
}

TEST(ParentTest, ReportsWhatIsNotCertain) {
  auto other_list = Face();
  other_list.fields.list_class = "moEdgeRef_c";
  auto other_number = Face();
  other_number.fields.list_number = kNoNumber;
  auto silhouette = EdgeOfBlock();
  silhouette.component = "moCompSilhEdge_c";
  silhouette.fields.list_class = "moSilhEdgeRef_c";
  auto no_point = Vertex();
  no_point.fields.point.reset();
  auto one_face = EdgeOfBlock();
  one_face.fields.other_face.clear();
  auto sketch_as_plane = WholeFeature(kSketchId);
  for (const auto& [name, parent] :
       {std::pair{"other list", other_list},
        std::pair{"other number", other_number},
        std::pair{"silhouette", silhouette}, std::pair{"no point", no_point},
        std::pair{"one face", one_face},
        std::pair{"unknown feature", WholeFeature(77)},
        std::pair{"later feature", WholeFeature(40)},
        std::pair{"sketch as plane", sketch_as_plane}}) {
    const auto stream = ReadStream({parent});
    ASSERT_TRUE(stream) << name;
    const auto& parents = stream->features.back().parents;
    ASSERT_EQ(parents.size(), 1) << name;
    EXPECT_FALSE(IsComplete(parents[0])) << name;
    EXPECT_EQ(stream->unreadable_parents, 1) << name;
  }
}

TEST(ParentTest, HasNoneWithoutReferences) {
  const auto stream = ReadStream({});
  ASSERT_TRUE(stream);
  EXPECT_TRUE(stream->features.back().parents.empty());
  EXPECT_EQ(stream->unreadable_parents, 0);
}

TEST(ParentTest, ReportsMissingParents) {
  for (const auto& [class_name, unreadable] :
       {std::pair{"moLineAxisData_c", 0}, std::pair{"moTwoPtsAxisData_c", 1},
        std::pair{"moOtherAxisData_c", 0}}) {
    ParentWriter in;
    in.Feature("moRefAxis_c", 40, "Axis1");
    AppendU32(in.out, 1);
    AppendZeros(in.out, 10);
    in.Object(class_name);
    // An axis from z = -1 to z = 4 with an origin at z = 1.
    for (const double number : {2, 3, -1, 2, 3, 4, 2, 3, 0, 0, 1, 2, 3, 1})
      in.Number(number);
    in.Parent(EdgeOfBlock());
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    ASSERT_TRUE(stream->features.back().reference_axis) << class_name;
    EXPECT_EQ(stream->features.back().parents.size(), 1) << class_name;
    EXPECT_EQ(stream->unreadable_parents, unreadable) << class_name;
  }
}

TEST(ParentTest, BelongsOnlyToReferenceGeometry) {
  const auto stream = ReadStream({Face()}, "moShell_c");
  ASSERT_TRUE(stream);
  EXPECT_TRUE(stream->features.back().parents.empty());
}

TEST(ParentTest, StoredTwiceHasToAgree) {
  for (const bool is_same : {true, false}) {
    ParentWriter in;
    in.Feature("moRefPlane_c", 40, "Plane2");
    in.Parent(Face());
    in.Feature("moRefPlane_c", 40, "Plane2");
    in.Parent(is_same ? Face() : Vertex());
    const auto stream = internal::ReadFeatureStream(in.out);
    ASSERT_TRUE(stream);
    EXPECT_EQ(stream->features.back().parents.size(), is_same ? 1 : 0);
    EXPECT_EQ(stream->unreadable_parents, is_same ? 0 : 1);
  }
}

TEST(ParentTest, TruncatedStream) {
  ParentWriter in;
  in.Feature("moRefPlane_c", 40, "Plane2");
  const std::size_t begin = in.out.size();
  in.Parent(EdgeOfBlock());
  for (std::size_t size = begin; size < in.out.size(); ++size) {
    const Bytes data(in.out.begin(),
                     in.out.begin() + static_cast<std::ptrdiff_t>(size));
    const auto stream = internal::ReadFeatureStream(data);
    ASSERT_TRUE(stream) << size;
    EXPECT_LE(stream->features.back().parents.size(), 1) << size;
  }
}

}  // namespace
}  // namespace openswfeat
