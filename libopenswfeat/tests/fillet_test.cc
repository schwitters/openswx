// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/fillet.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "feature_stream.h"
#include "stream_writer.h"

namespace openswfeat {
namespace {

using namespace test;  // NOLINT: the writers are only for tests

constexpr uint32_t kBlockId = 32, kNoNumber = 0xffffffff;
const std::string kEndClass = "moEndFace3IntSurfIdRep_c";
const std::string kSideClass = "moFromSktEnt3IntSurfIdRep_c";

using StoredFace = std::vector<StoredStep>;
const StoredFace kTop{{kEndClass, kBlockId, {1, 0, 0}}};

StoredFace SideFace(uint32_t entity) {
  return {{kSideClass, kBlockId, {entity, kNoNumber, 0}}};
}

struct StoredSettings {
  uint8_t propagates = 1;
  uint8_t kind = 2;
  uint8_t items = 1;
  uint8_t has_one_size = 1;
  uint32_t is_continuous = 0;
};

class FilletWriter : public DimensionWriter {
 public:
  FilletWriter() {
    Feature("moSensorFolder_c", 22, "Sensors");
    Feature("moICE_c", kBlockId, "Block");
    Extrusion({.start = 0});
  }
  /// Writes the edges of the top face with the sides 1 to `count`.
  void Edges(uint32_t count) {
    EdgeCount(count);
    for (uint32_t side = 1; side <= count; ++side) {
      edge_numbers.push_back(next());
      Edge({.faces = {kTop, SideFace(side)}});
    }
  }
  /// The start of a list that the user has selected.
  void ListStart(uint16_t count) {
    Tag(kOtherTag);
    AppendU16(out, count);
  }
  void ToEdge(uint32_t number, bool is_flipped = false, bool is_newer = true) {
    Object("moCompEdge_c");
    EdgeFields(number, is_flipped, is_newer);
    AppendZeros(out, 20);
  }
  void ToFace(const StoredFace& face) {
    Object("moCompFace_c");
    Tag(kOtherTag);
    ReferenceFields(
        {.face = face, .list_class = "moFaceRef_c", .list_number = 1});
    AppendZeros(out, 20);
  }
  void ToVertex(const std::array<double, 3>& point) {
    Object("moCompVertex_c");
    Tag(kOtherTag);
    ReferenceFields({.face = kTop,
                     .list_class = "moVertexRef_c",
                     .list_number = kNoNumber});
    AppendU16(out, 18000);
    AppendZeros(out, 6);
    AppendU32(out, 1);
    for (const double value : point) Number(value);
    AppendZeros(out, 20);
  }
  /// The end of an edge from which a position is measured.
  void ToEnd(uint32_t number, const std::array<double, 3>& point,
             double percent) {
    Object("moEndPointRef_w");
    EdgeFields(number, false, true);
    AppendZeros(out, 60);
    for (int i = 0; i < 3; ++i) AppendU32(out, 0xffffcfc7);
    AppendU32(out, 0);
    AppendU16(out, 18000);
    AppendZeros(out, 14);
    AppendU32(out, 0xffffffff);
    for (const double value : point) Number(value);
    Number(percent);
    AppendZeros(out, 20);
  }
  void Length(const std::string& name, double value) {
    Dimension("ThreeDRadiusDim_c", "moLengthParameter_c", name, value, 1);
  }
  void Angle(const std::string& name, double value) {
    Dimension("AngularDim_c", "moAngleParameter_c", name, value, 1);
  }
  void Settings(const StoredSettings& settings) {
    out.push_back(settings.propagates);
    AppendZeros(out, 7);
    out.insert(out.end(), {settings.kind, 2, settings.items});
    AppendZeros(out, 5);
    out.push_back(settings.has_one_size);
    AppendU32(out, settings.is_continuous);
    for (int i = 0; i < 2; ++i) Number(0.5);
  }
  void End(uint32_t profile = 0, bool is_asymmetric = false) {
    AppendZeros(out, 30);
    out.push_back(is_asymmetric ? 1 : 0);
    AppendU32(out, profile);
    AppendU32(out, profile);
    AppendZeros(out, 3);
  }
  /// The flag of a chamfer and the start of the reference behind it.
  void Propagates(uint8_t value) {
    out.insert(out.end(), {10, value});
    ToEdge(edge_numbers.back());
  }

  std::vector<uint32_t> edge_numbers;

 private:
  /// The fields of a reference that only has the number of an object.
  void EdgeFields(uint32_t number, bool is_flipped, bool is_newer) {
    Tag(kOtherTag);
    AppendU32(out, is_flipped ? 0x80000002 : 2);
    AppendZeros(out, 39);
    out.insert(out.end(), 16, 0xff);
    AppendZeros(out, 20);
    if (is_newer) {
      AppendU16(out, 18000);
      AppendU16(out, 0);
    }
    AppendZeros(out, 1);
    AppendU16(out, number);
  }
};

using Write = std::function<void(FilletWriter&)>;

internal::FeatureStream Read(const std::string& class_name,
                             const std::vector<Write>& copies) {
  FilletWriter in;
  for (const auto& write : copies) {
    in.Feature(class_name, 40, "Rounding");
    write(in);
  }
  in.Feature("moSensorFolder_c", 41, "Last");
  auto stream = internal::ReadFeatureStream(in.out);
  EXPECT_TRUE(stream);
  return stream.value_or(internal::FeatureStream{});
}

std::optional<Fillet> ReadFillet(const Write& write,
                                 const std::string& class_name = "Fillet_c") {
  const auto stream = Read(class_name, {write});
  EXPECT_EQ(stream.features.size(), 4);
  if (stream.features.size() != 4) return std::nullopt;
  const auto& fillet = stream.features[2].fillet;
  EXPECT_EQ(stream.incomplete_fillets, fillet && IsComplete(*fillet) ? 0 : 1);
  return fillet;
}

std::optional<Chamfer> ReadChamfer(const Write& write) {
  const auto stream = Read("Chamfer_c", {write});
  EXPECT_EQ(stream.features.size(), 4);
  if (stream.features.size() != 4) return std::nullopt;
  const auto& chamfer = stream.features[2].chamfer;
  EXPECT_EQ(stream.incomplete_fillets, chamfer && IsComplete(*chamfer) ? 0 : 1);
  return chamfer;
}

// A fillet with the same size everywhere.
Write OneSize(const StoredSettings& settings, uint32_t profile = 0,
              bool is_asymmetric = false,
              const std::function<void(FilletWriter&)>& more = {}) {
  return [=](FilletWriter& in) {
    in.Edges(1);
    in.ListStart(1);
    in.ToEdge(in.edge_numbers[0]);
    in.Length("D1", 0.002);
    in.ToEdge(in.edge_numbers[0]);
    if (more) more(in);
    in.Settings(settings);
    in.End(profile, is_asymmetric);
  };
}

TEST(FilletTest, ReadsOneRadius) {
  for (const uint8_t propagates : {0, 1}) {
    const auto fillet = ReadFillet(OneSize({.propagates = propagates}));
    ASSERT_TRUE(fillet);
    EXPECT_EQ(fillet->type, FilletType::kConstantRadius);
    EXPECT_EQ(fillet->profile, FilletProfile::kCircular);
    EXPECT_EQ(fillet->propagates, propagates == 1);
    ASSERT_EQ(fillet->radii.size(), 1);
    EXPECT_EQ(fillet->radii[0],
              (FilletRadius{{.radius = 0.002, .second_radius = {}, .conic = {}},
                            std::nullopt}));
    EXPECT_TRUE(fillet->vertices.empty());
    EXPECT_TRUE(fillet->face_sets.empty());
  }
}

TEST(FilletTest, ReadsTheProfile) {
  const auto rho = ReadFillet(OneSize({}, 1, false, [](FilletWriter& in) {
    in.Dimension("moScalerDim_c", "moScalerParameter_c", "D2", 0.35, 2);
  }));
  ASSERT_TRUE(rho && rho->radii.size() == 1);
  EXPECT_EQ(rho->profile, FilletProfile::kConicRho);
  EXPECT_EQ(rho->radii[0].size.conic, 0.35);

  const auto conic = ReadFillet(
      OneSize({}, 2, false, [](FilletWriter& in) { in.Length("D2", 0.0012); }));
  ASSERT_TRUE(conic && conic->radii.size() == 1);
  EXPECT_EQ(conic->profile, FilletProfile::kConicRadius);
  EXPECT_EQ(conic->radii[0].size.conic, 0.0012);

  const auto continuous = ReadFillet(OneSize({.is_continuous = 1}));
  ASSERT_TRUE(continuous);
  EXPECT_EQ(continuous->profile, FilletProfile::kCurvatureContinuous);

  const auto chamfer = ReadFillet(
      OneSize({}, 3, true, [](FilletWriter& in) { in.Length("D2", 0.003); }));
  ASSERT_TRUE(chamfer && chamfer->radii.size() == 1);
  EXPECT_EQ(chamfer->profile, FilletProfile::kChamfer);
  EXPECT_EQ(chamfer->radii[0].size.second_radius, 0.003);
}

TEST(FilletTest, KeepsWhatIsCertain) {
  // The second radius is missing.
  const auto asymmetric = ReadFillet(OneSize({}, 0, true));
  ASSERT_TRUE(asymmetric);
  EXPECT_TRUE(asymmetric->radii.empty());
  const auto unknown = ReadFillet(OneSize({}, 7));
  ASSERT_TRUE(unknown);
  EXPECT_EQ(unknown->profile, FilletProfile::kUnknown);
  EXPECT_FALSE(IsComplete(*unknown));
}

TEST(FilletTest, AbsentWithoutKnownSettings) {
  EXPECT_FALSE(ReadFillet(OneSize({.kind = 3})));
  EXPECT_FALSE(ReadFillet(OneSize({.items = 5})));
  EXPECT_FALSE(ReadFillet(OneSize({.has_one_size = 2})));
  // Twice, so that it is not certain which ones are right.
  EXPECT_FALSE(ReadFillet(
      OneSize({}, 0, false, [](FilletWriter& in) { in.Settings({}); })));
}

// Two selected edges of four with a radius each.
Write TwoSizes(const std::array<std::size_t, 2>& selected,
               bool is_newer = true) {
  return [=](FilletWriter& in) {
    in.Edges(4);
    in.ListStart(2);
    for (const std::size_t i : selected)
      in.ToEdge(in.edge_numbers[i], false, is_newer);
    double radius = 0.001;
    for (const std::size_t i : selected) {
      in.Length(i == selected[0] ? "D1" : "D2", radius);
      in.ToEdge(in.edge_numbers[i], false, is_newer);
      radius += 0.001;
    }
    in.Settings({.has_one_size = 0});
    in.End();
  };
}

TEST(FilletTest, FindsTheEdgeOfEachRadius) {
  for (const bool is_newer : {true, false}) {
    const auto fillet = ReadFillet(TwoSizes({3, 1}, is_newer));
    ASSERT_TRUE(fillet && fillet->radii.size() == 2);
    EXPECT_EQ(fillet->radii[0].size.radius, 0.001);
    ASSERT_TRUE(fillet->radii[0].selection && fillet->radii[1].selection);
    EXPECT_EQ(fillet->radii[0].selection->edge, 3);
    EXPECT_EQ(fillet->radii[1].size.radius, 0.002);
    EXPECT_EQ(fillet->radii[1].selection->edge, 1);
  }
}

// Such a face has neither numbers nor a further step.
TEST(FilletTest, FacesWithoutNumbersDoNotHideTheEdges) {
  const auto fillet = ReadFillet([](FilletWriter& in) {
    const StoredFace unnamed{{"moSurfaceIdRep_c", kBlockId, {}}};
    in.EdgeCount(2);
    const uint32_t first = in.next();
    in.Edge({.faces = {kTop, SideFace(1), unnamed, SideFace(2)}});
    const uint32_t second = in.next();
    in.Edge({.faces = {kTop, SideFace(2), SideFace(1), unnamed}});
    in.Length("D1", 0.001);
    in.ToEdge(second);
    in.Length("D2", 0.002);
    in.ToEdge(first);
    in.Settings({.has_one_size = 0});
    in.End();
  });
  ASSERT_TRUE(fillet && fillet->radii.size() == 2);
  ASSERT_TRUE(fillet->radii[0].selection && fillet->radii[1].selection);
  EXPECT_EQ(fillet->radii[0].selection->edge, 1);
  EXPECT_EQ(fillet->radii[1].selection->edge, 0);
}

TEST(FilletTest, ReportsEdgesThatAreNotCertain) {
  const auto fillet = ReadFillet([](FilletWriter& in) {
    in.Edges(2);
    in.Length("D1", 0.001);
    in.ToEdge(in.edge_numbers[1]);
    in.Length("D2", 0.002);
    in.ToEdge(in.edge_numbers[0] + 1);  // is something else
    in.Settings({.has_one_size = 0});
    in.End();
  });
  ASSERT_TRUE(fillet && fillet->radii.size() == 2);
  for (const auto& radius : fillet->radii) {
    ASSERT_TRUE(radius.selection);
    EXPECT_FALSE(radius.selection->edge);
    EXPECT_FALSE(radius.selection->face);
  }
}

TEST(FilletTest, ReadsTheRadiusOfAFace) {
  const auto fillet = ReadFillet([](FilletWriter& in) {
    in.Edges(1);
    in.Length("D1", 0.001);
    in.ToFace(SideFace(9));
    in.Settings({.has_one_size = 0});
    in.End();
  });
  ASSERT_TRUE(fillet && fillet->radii.size() == 1);
  const auto& selection = fillet->radii[0].selection;
  ASSERT_TRUE(selection && selection->face);
  EXPECT_FALSE(selection->edge);
  ASSERT_EQ(selection->face->face.size(), 1);
  EXPECT_EQ(selection->face->face[0].numbers[0], 9);
}

TEST(FilletTest, ReadsTheSetsOfAFaceFillet) {
  const auto write = [](uint16_t count) {
    return [count](FilletWriter& in) {
      in.ListStart(count);
      in.ToFace(kTop);
      in.ListStart(2);
      in.ToFace(SideFace(1));
      in.ToFace(SideFace(2));
      in.Length("D1", 0.002);
      in.Settings({.kind = 1, .items = 2});
      in.End();
    };
  };
  const auto fillet = ReadFillet(write(1));
  ASSERT_TRUE(fillet);
  EXPECT_EQ(fillet->type, FilletType::kFace);
  ASSERT_EQ(fillet->radii.size(), 1);
  EXPECT_FALSE(fillet->radii[0].selection);
  ASSERT_EQ(fillet->face_sets.size(), 2);
  EXPECT_EQ(fillet->face_sets[0].size(), 1);
  ASSERT_EQ(fillet->face_sets[1].size(), 2);
  EXPECT_EQ(fillet->face_sets[1][1].face[0].numbers[0], 2);

  const auto wrong = ReadFillet(write(9));
  ASSERT_TRUE(wrong);
  EXPECT_TRUE(wrong->face_sets.empty());
}

TEST(FilletTest, FullRoundFilletsHaveNoRadius) {
  const auto stream = Read("Fillet_c", {[](FilletWriter& in) {
                             for (const uint32_t side : {1, 2, 3}) {
                               in.ListStart(1);
                               in.ToFace(SideFace(side));
                             }
                             in.Settings({.items = 2});
                             in.End();
                           }});
  ASSERT_EQ(stream.features.size(), 4);
  const auto& fillet = stream.features[2].fillet;
  ASSERT_TRUE(fillet);
  EXPECT_EQ(fillet->type, FilletType::kFullRound);
  EXPECT_EQ(fillet->face_sets.size(), 3);
  EXPECT_TRUE(fillet->radii.empty());
  EXPECT_EQ(stream.incomplete_fillets, 0);
  // It does not start from edges, so that none are missing.
  EXPECT_FALSE(stream.features[2].replaced_edges);
  EXPECT_EQ(stream.unreadable_edges, 0);
}

TEST(FilletTest, ReadsVariableRadii) {
  const auto write = [](double percent) {
    return [percent](FilletWriter& in) {
      in.Edges(1);
      in.ListStart(1);
      in.ToEdge(in.edge_numbers[0]);
      in.Length("D1", 0.001);
      in.ToVertex({0.1, 0.2, 0.3});
      in.Length("D2", 0.0015);
      in.Length("D3", 0.003);
      in.ToVertex({0.4, 0.2, 0.3});
      in.Length("D4", 0.002);
      in.ToEdge(in.edge_numbers[0]);
      in.ToEnd(in.edge_numbers[0], {0.1, 0.2, 0.3}, percent);
      in.End();
    };
  };
  const auto fillet = ReadFillet(write(30), "VarFillet_c");
  ASSERT_TRUE(fillet);
  EXPECT_EQ(fillet->type, FilletType::kVariableRadius);
  EXPECT_EQ(fillet->profile, FilletProfile::kUnknown);
  EXPECT_FALSE(fillet->propagates);
  ASSERT_EQ(fillet->vertices.size(), 2);
  EXPECT_EQ(fillet->vertices[0].size.radius, 0.001);
  EXPECT_EQ(fillet->vertices[0].size.second_radius, 0.0015);
  EXPECT_EQ(fillet->vertices[0].point, (Point{0.1, 0.2, 0.3}));
  EXPECT_FALSE(fillet->vertices[1].size.second_radius);
  EXPECT_EQ(fillet->vertices[1].point, (Point{0.4, 0.2, 0.3}));
  ASSERT_EQ(fillet->control_points.size(), 1);
  EXPECT_EQ(fillet->control_points[0].size.radius, 0.002);
  EXPECT_EQ(fillet->control_points[0].selection.edge, 0);
  EXPECT_EQ(fillet->control_points[0].start, (Point{0.1, 0.2, 0.3}));
  EXPECT_DOUBLE_EQ(fillet->control_points[0].position, 0.3);

  const auto outside = ReadFillet(write(130), "VarFillet_c");
  ASSERT_TRUE(outside);
  EXPECT_TRUE(outside->vertices.empty());
  EXPECT_TRUE(outside->control_points.empty());
}

TEST(FilletTest, CopiesHaveToAgree) {
  EXPECT_EQ(Read("Fillet_c", {OneSize({}), OneSize({})}).incomplete_fillets, 0);
  const auto stream =
      Read("Fillet_c", {OneSize({}), OneSize({.propagates = 0})});
  EXPECT_EQ(stream.incomplete_fillets, 1);
  EXPECT_FALSE(stream.features[2].fillet);
}

TEST(ChamferTest, ReadsADistanceAndAnAngle) {
  for (const bool is_flipped : {false, true}) {
    const auto chamfer = ReadChamfer([&](FilletWriter& in) {
      in.Edges(2);
      in.ListStart(2);
      in.ToEdge(in.edge_numbers[1], is_flipped);
      in.ToEdge(in.edge_numbers[0]);
      in.Length("D1", 0.002);
      in.Angle("D2", 0.5);
      in.Propagates(1);
    });
    ASSERT_TRUE(chamfer);
    EXPECT_EQ(chamfer->mode, ChamferMode::kDistanceAngle);
    EXPECT_EQ(chamfer->distances, std::vector<double>{0.002});
    EXPECT_EQ(chamfer->angle, 0.5);
    EXPECT_EQ(chamfer->propagates, true);
    ASSERT_EQ(chamfer->selections.size(), 2);
    EXPECT_EQ(chamfer->selections[0].selection.edge, 1);
    EXPECT_EQ(chamfer->selections[0].is_flipped, is_flipped);
    EXPECT_EQ(chamfer->selections[1].selection.edge, 0);
    EXPECT_FALSE(chamfer->selections[1].is_flipped);
  }
}

// A chamfer of one edge with these distances and angles.
Write Distances(const std::vector<double>& distances,
                const std::vector<double>& angles = {}) {
  return [=](FilletWriter& in) {
    in.Edges(1);
    in.ListStart(1);
    in.ToEdge(in.edge_numbers[0]);
    int number = 0;
    for (const double value : distances)
      in.Length("D" + std::to_string(++number), value);
    for (const double value : angles)
      in.Angle("D" + std::to_string(++number), value);
    in.Propagates(0);
  };
}

TEST(ChamferTest, TheDimensionsTellTheMode) {
  const auto equal = ReadChamfer(Distances({0.001}));
  ASSERT_TRUE(equal);
  EXPECT_EQ(equal->mode, ChamferMode::kEqualDistance);
  EXPECT_EQ(equal->propagates, false);
  const auto two = ReadChamfer(Distances({0.001, 0.002}));
  ASSERT_TRUE(two);
  EXPECT_EQ(two->mode, ChamferMode::kDistanceDistance);
  EXPECT_EQ(two->distances, (std::vector<double>{0.001, 0.002}));
  const auto vertex = ReadChamfer(Distances({0.001, 0.002, 0.003}));
  ASSERT_TRUE(vertex);
  EXPECT_EQ(vertex->mode, ChamferMode::kVertex);
  EXPECT_TRUE(vertex->selections.empty());
}

TEST(ChamferTest, AbsentIfTheDimensionsDoNotFit) {
  EXPECT_FALSE(ReadChamfer(Distances({})));
  EXPECT_FALSE(ReadChamfer(Distances({}, {0.5})));
  EXPECT_FALSE(ReadChamfer(Distances({0.001}, {0.5, 0.6})));
  EXPECT_FALSE(ReadChamfer(Distances({0.001, 0.002}, {0.5})));
  EXPECT_FALSE(ReadChamfer(Distances({1, 2, 3, 4})));
}

TEST(FilletTest, EveryPrefixIsReadWithoutErrors) {
  FilletWriter in;
  in.Feature("Fillet_c", 40, "Rounding");
  TwoSizes({3, 1})(in);
  for (std::size_t size = 0; size < in.out.size(); size += 7)
    static_cast<void>(
        internal::ReadFeatureStream(std::span(in.out).first(size)));
}

}  // namespace
}  // namespace openswfeat
