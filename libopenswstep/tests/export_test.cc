// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswstep/export.h"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <fstream>
#include <limits>
#include <map>
#include <numbers>
#include <regex>
#include <set>
#include <utility>

#include "../../libopenswx/tests/test_helpers.h"
#include "../src/analytic_patch.h"
#include "../src/annular_boundary.h"
#include "../src/cone_patch.h"
#include "../src/conic_boundary.h"
#include "../src/convex_boundary.h"
#include "../src/cylinder_band.h"
#include "../src/cylinder_patch.h"
#include "../src/nurbs_wire.h"
#include "../src/sphere_boundary.h"
#include "../src/spun_ellipse.h"
#include "../src/spun_sphere.h"
#include "../src/spun_torus.h"
#include "../src/step_writer.h"
#include "../src/tolerant_circle.h"
#include "../src/torus_boundary.h"
#include "../src/torus_meridian.h"
#include "fixtures.h"

namespace openswstep {
namespace {
using namespace openparasolid;
ExportOptions Options() {
  ExportOptions options;
  options.length_unit = LengthUnit::kMetre;
  return options;
}
Result<StepDocument> Export(const test::ModelFixture& f,
                            ExportOptions options = Options()) {
  const auto model = ModelBuilder::Build(f.report);
  if (!model.ok()) return Result<StepDocument>::Err(model.error());
  return ExportBody(model.value(), NodeId{1}, options);
}
Result<internal::ConvexBoundary> ValidateSplineFace(
    const test::ModelFixture& fixture, uint64_t& checks,
    double tolerance = 1e-7) {
  using Return = Result<internal::ConvexBoundary>;
  const auto built = ModelBuilder::Build(fixture.report);
  if (!built.ok()) return Return::Err(built.error());
  const auto& model = built.value();
  const auto bound = BindBodyGeometry(model, NodeId{1}, tolerance);
  if (!bound.ok()) return Return::Err(bound.error());
  const auto& face = bound.value().faces.front();
  std::vector<internal::PlanarCurve> curves;
  for (const auto& fin : face.loops.front().fins) {
    auto id = fin.curve;
    const GeometryPayload* geometry = nullptr;
    while (true) {
      geometry = &model.geometry()[*model.FindNode(id)->geometry].payload;
      const auto* trim = std::get_if<TrimmedCurveGeometry>(geometry);
      if (!trim) break;
      id = trim->basis_curve;
    }
    curves.push_back({geometry, fin.start, fin.end});
  }
  const auto& surface =
      model.geometry()[*model.FindNode(face.surface)->geometry];
  return internal::ValidateConvexPlanarLoop(
      curves, std::get<PlaneGeometry>(surface.payload),
      face.face_sense == surface.sense, tolerance, checks);
}
void CheckReferences(const StepDocument& document) {
  const std::regex definitions("#([0-9]+)="), references("#([0-9]+)");
  std::set<std::string> ids;
  for (std::sregex_iterator
           i(document.text.begin(), document.text.end(), definitions),
       end;
       i != end; ++i)
    EXPECT_TRUE(ids.insert((*i)[1]).second);
  EXPECT_EQ(ids.size(), document.statistics.entities);
  for (std::sregex_iterator
           i(document.text.begin(), document.text.end(), references),
       end;
       i != end; ++i)
    EXPECT_TRUE(ids.contains((*i)[1]));
  EXPECT_TRUE(document.text.starts_with("ISO-10303-21;\nHEADER;"));
  EXPECT_TRUE(document.text.ends_with("END-ISO-10303-21;\n"));
}
TEST(OpenSwStep, ExportsClosedSolidWithSharedEdgesAndVertices) {
  const auto result = Export(test::Tetrahedron());
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.solids, 1);
  EXPECT_EQ(result.value().statistics.shells, 1);
  EXPECT_EQ(result.value().statistics.faces, 4);
  EXPECT_EQ(result.value().statistics.edges, 6);
  EXPECT_EQ(result.value().statistics.vertices, 4);
  EXPECT_NE(result.value().text.find("MANIFOLD_SOLID_BREP("),
            std::string::npos);
  CheckReferences(result.value());
}
TEST(OpenSwStep, DeclaresSelectedSchema) {
  auto options = Options();
  const auto ap214 = Export(test::Tetrahedron(), options);
  options.schema = StepSchema::kAp242;
  const auto ap242 = Export(test::Tetrahedron(), options);
  ASSERT_TRUE(ap214.ok() && ap242.ok());
  CheckReferences(ap242.value());
  // Only these places differ.
  auto text = ap242.value().text;
  for (const auto& [from, to] :
       {std::pair<std::string, std::string>{
            "FILE_SCHEMA(('AP242_MANAGED_MODEL_BASED_3D_ENGINEERING_MIM_LF "
            "{ 1 0 10303 442 1 1 4 }'))",
            "FILE_SCHEMA(('AUTOMOTIVE_DESIGN'))"},
        {"APPLICATION_CONTEXT('managed model based 3d engineering')",
         "APPLICATION_CONTEXT('automotive design')"},
        {"'ap242_managed_model_based_3d_engineering',2014,",
         "'automotive_design',2000,"}}) {
    const auto at = text.find(from);
    ASSERT_NE(at, std::string::npos) << from;
    text.replace(at, from.size(), to);
  }
  EXPECT_EQ(text, ap214.value().text);

  options.schema = static_cast<StepSchema>(99);
  EXPECT_FALSE(Export(test::Tetrahedron(), options).ok());
}
TEST(OpenSwStep, ExportsVoidsAsOrientedShells) {
  const auto box = [](double low, double high, bool inward = false) {
    return test::Box({low, low, low}, {high, high, high}, inward);
  };
  const auto sphere = test::CompleteSphere(true, true);  // radius 2 at 1, 2, 3
  const auto count = [](const std::string& text, const std::string& part) {
    std::size_t out = 0;
    for (auto at = text.find(part); at != std::string::npos;
         at = text.find(part, at + 1))
      ++out;
    return out;
  };
  const auto cases = {
      std::pair{test::WithVoid(box(-5, 9), box(-4, -2, true)), 1u},
      std::pair{test::WithVoid(box(-5, 9), sphere), 1u},
      std::pair{test::WithVoid(test::WithVoid(box(-5, 9), box(-4, -2, true)),
                               sphere, 40000),
                2u}};
  for (const auto& [fixture, voids] : cases) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    const auto& text = result.value().text;
    EXPECT_EQ(result.value().statistics.solids, 1u);
    EXPECT_EQ(result.value().statistics.shells, voids + 1);
    EXPECT_EQ(count(text, "=BREP_WITH_VOIDS("), 1u);
    EXPECT_EQ(count(text, "=MANIFOLD_SOLID_BREP("), 0u);
    EXPECT_EQ(count(text, "=ORIENTED_CLOSED_SHELL('',*,#"), voids);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, FindsTheOuterShellInAnyOrder) {
  // The void is the first shell of the material region.
  const auto result = Export(test::WithVoid(
      test::Box({1, 1, 1}, {2, 2, 2}, true), test::Box({0, 0, 0}, {4, 4, 4})));
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto& text = result.value().text;
  std::smatch solid;
  ASSERT_TRUE(std::regex_search(
      text, solid,
      std::regex(R"(=BREP_WITH_VOIDS\('[^']*',#(\d+),\(#(\d+)\)\))")));
  std::smatch oriented;
  ASSERT_TRUE(std::regex_search(
      text, oriented,
      std::regex("#" + solid[2].str() +
                 R"(=ORIENTED_CLOSED_SHELL\('',\*,#(\d+),\.T\.\))")));
  // The void was written after the outer shell, although it comes first.
  EXPECT_LT(std::stoi(solid[1]), std::stoi(oriented[1]));
}
TEST(OpenSwStep, RejectsShellsThatDoNotFormOneSolid) {
  const auto outer = test::Box({0, 0, 0}, {4, 4, 4});
  // Two outer shells, only a void, and a void that is larger than the solid.
  for (const auto& [fixture, message] :
       {std::pair{test::WithVoid(outer, test::Box({5, 5, 5}, {6, 6, 6})),
                  "more than one outer shell"},
        std::pair{test::Box({0, 0, 0}, {4, 4, 4}, true), "signed volume"},
        std::pair{
            test::WithVoid(outer, test::Box({-1, -1, -1}, {5, 5, 5}, true)),
            "Voids are not smaller"}}) {
    const auto result = Export(fixture);
    ASSERT_FALSE(result.ok()) << message;
    EXPECT_NE(result.error().message.find(message), std::string::npos)
        << result.error().message;
  }
}
TEST(OpenSwStep, ExportsSheetAndLineWireDeterministically) {
  const auto f = test::Square();
  const auto a = Export(f), b = Export(f);
  ASSERT_TRUE(a.ok()) << a.error().message;
  ASSERT_TRUE(b.ok());
  EXPECT_EQ(a.value().text, b.value().text);
  EXPECT_EQ(a.value().statistics.faces, 1);
  EXPECT_EQ(a.value().statistics.solids, 0);
  EXPECT_NE(a.value().text.find("OPEN_SHELL("), std::string::npos);
  CheckReferences(a.value());
  const auto wire = Export(test::Polyhedron({{0, 0, 0}, {2, 0, 0}}, {}));
  ASSERT_TRUE(wire.ok()) << wire.error().message;
  EXPECT_EQ(wire.value().statistics.edges, 1);
  EXPECT_NE(
      wire.value().text.find("EDGE_BASED_WIREFRAME_SHAPE_REPRESENTATION("),
      std::string::npos);
  CheckReferences(wire.value());
}
TEST(OpenSwStep, ExportsPlanarQuadraticSplineBoundsWithSourceEdges) {
  for (bool partial : {false, true})
    for (bool reverse : {false, true})
      for (bool inward : {false, true})
        for (bool unclamped : {false, true}) {
          const auto fixture =
              test::QuadraticSplineFace(partial, reverse, inward, unclamped);
          const auto result = Export(fixture);
          ASSERT_TRUE(result.ok()) << result.error().message;
          EXPECT_EQ(result.value().statistics.faces, 1);
          EXPECT_EQ(result.value().statistics.edges, 2);
          EXPECT_EQ(result.value().statistics.vertices, 2);
          EXPECT_EQ(result.value().statistics.solids, 0);
          EXPECT_NE(result.value().text.find("B_SPLINE_CURVE_WITH_KNOTS("),
                    std::string::npos);
          CheckReferences(result.value());
          const auto source = test::Serialize(fixture);
          const auto binary = ExportParasolid(source.bytes, NodeId{1},
                                              Options(), &source.catalog);
          ASSERT_TRUE(binary.ok()) << binary.error().message;
          EXPECT_EQ(result.value().text, binary.value().text);
        }
  for (bool partial : {false, true}) {
    const auto oblique = Export(test::ObliqueQuadraticSplineFace(partial));
    ASSERT_TRUE(oblique.ok()) << oblique.error().message;
  }
  const auto mixed =
      Export(test::QuadraticSplineFace(false, false, false, false, true));
  ASSERT_TRUE(mixed.ok()) << mixed.error().message;
}
TEST(OpenSwStep, IntegratesQuadraticSplineFaceAreaAnalytically) {
  for (bool partial : {false, true})
    for (bool reverse : {false, true})
      for (bool inward : {false, true}) {
        uint64_t checks = 1000;
        const auto area = ValidateSplineFace(
            test::QuadraticSplineFace(partial, reverse, inward), checks);
        ASSERT_TRUE(area.ok()) << area.error().message;
        EXPECT_NEAR(area.value().area, partial ? 256.L / 375 : 4.L / 3, 1e-14);
      }
}
TEST(OpenSwStep, PreservesMultiSpanQuadraticFaceEdgesAndAnalyticArea) {
  for (bool repeated : {false, true})
    for (bool partial : {false, true})
      for (bool reverse : {false, true})
        for (bool inward : {false, true})
          for (double split : {.05, .3, .5, .95}) {
            const auto fixture = test::MultiSpanQuadraticSplineFace(
                repeated, partial, reverse, inward, split);
            const auto result = Export(fixture);
            ASSERT_TRUE(result.ok()) << result.error().message;
            EXPECT_EQ(result.value().statistics.edges, 2);
            EXPECT_EQ(result.value().statistics.vertices, 2);
            EXPECT_EQ(result.value().statistics.faces, 1);
            const std::regex splines("B_SPLINE_CURVE_WITH_KNOTS\\(");
            EXPECT_EQ(std::distance(std::sregex_iterator(
                                        result.value().text.begin(),
                                        result.value().text.end(), splines),
                                    std::sregex_iterator()),
                      1);
            CheckReferences(result.value());
            uint64_t checks = 1000;
            const auto area = ValidateSplineFace(fixture, checks);
            ASSERT_TRUE(area.ok()) << area.error().message;
            EXPECT_NEAR(area.value().area, partial ? 256.L / 375 : 4.L / 3,
                        1e-14);
            const auto source = test::Serialize(fixture);
            const auto binary = ExportParasolid(source.bytes, NodeId{1},
                                                Options(), &source.catalog);
            ASSERT_TRUE(binary.ok()) << binary.error().message;
            EXPECT_EQ(result.value().text, binary.value().text);
          }
}
TEST(OpenSwStep, BoundsMultiSpanQuadraticFaceRestrictionAndJoinChecks) {
  for (bool repeated : {false, true})
    for (bool partial : {false, true}) {
      const auto fixture =
          test::MultiSpanQuadraticSplineFace(repeated, partial);
      auto options = Options();
      options.max_polygon_checks =
          partial ? (repeated ? 92 : 89) : (repeated ? 22 : 29);
      const auto exact = Export(fixture, options);
      ASSERT_TRUE(exact.ok()) << exact.error().message;
      --options.max_polygon_checks;
      const auto limited = Export(fixture, options);
      ASSERT_FALSE(limited.ok());
      EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
    }
}
TEST(OpenSwStep, ExportsCubicSplineFaceBoundsWithExactAnalyticArea) {
  for (bool partial : {false, true})
    for (bool reverse : {false, true})
      for (bool inward : {false, true})
        for (bool elevated : {false, true})
          for (unsigned multiplicity : {0u, 1u, 2u, 3u}) {
            const auto fixture = test::CubicSplineFace(
                partial, reverse, inward, false, multiplicity, elevated);
            const auto result = Export(fixture);
            ASSERT_TRUE(result.ok()) << result.error().message;
            EXPECT_EQ(result.value().statistics.faces, 1);
            EXPECT_EQ(result.value().statistics.edges, 2);
            EXPECT_EQ(result.value().statistics.vertices, 2);
            CheckReferences(result.value());
            uint64_t checks = 10000;
            const auto area = ValidateSplineFace(fixture, checks);
            ASSERT_TRUE(area.ok()) << area.error().message;
            const long double expected =
                elevated ? (partial ? 256.L / 375 : 4.L / 3)
                         : (partial ? 12924.L / 15625 : 63.L / 40);
            EXPECT_NEAR(area.value().area, expected, 1e-14);
            const auto source = test::Serialize(fixture);
            const auto binary = ExportParasolid(source.bytes, NodeId{1},
                                                Options(), &source.catalog);
            ASSERT_TRUE(binary.ok()) << binary.error().message;
            EXPECT_EQ(result.value().text, binary.value().text);
          }
  for (bool partial : {false, true})
    for (bool reverse : {false, true}) {
      const auto fixture =
          test::CubicSplineFace(partial, reverse, false, true, 2, false, .3);
      const auto result = Export(fixture);
      ASSERT_TRUE(result.ok()) << result.error().message;
      const auto oblique_fixture = test::ObliqueSplineFace(fixture);
      uint64_t checks = 10000;
      const auto certificate = ValidateSplineFace(oblique_fixture, checks);
      ASSERT_TRUE(certificate.ok())
          << "partial=" << partial << " reverse=" << reverse << ": "
          << certificate.error().message;
      const auto oblique = Export(oblique_fixture);
      ASSERT_TRUE(oblique.ok()) << oblique.error().message;
    }
}
TEST(OpenSwStep, BoundsCubicSplineControlAndCurvatureProofs) {
  for (bool partial : {false, true})
    for (bool reverse : {false, true}) {
      const auto fixture = test::CubicThreeSpanFace(partial, reverse);
      const auto result = Export(fixture);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.edges, 2);
      uint64_t checks = 10000;
      const auto area = ValidateSplineFace(fixture, checks);
      ASSERT_TRUE(area.ok()) << area.error().message;
      EXPECT_NEAR(area.value().area, partial ? 12924.L / 15625 : 63.L / 40,
                  1e-14);
      auto options = Options();
      options.max_polygon_checks = partial ? 240 : 86;
      const auto exact = Export(fixture, options);
      ASSERT_TRUE(exact.ok()) << exact.error().message;
      --options.max_polygon_checks;
      const auto limited = Export(fixture, options);
      ASSERT_FALSE(limited.ok());
      EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
    }
  for (unsigned multiplicity : {0u, 1u, 2u, 3u}) {
    const auto fixture =
        test::CubicSplineFace(false, false, false, false, multiplicity);
    auto options = Options();
    const std::array<uint64_t, 4> costs{9, 52, 43, 32};
    options.max_polygon_checks = costs[multiplicity];
    const auto exact = Export(fixture, options);
    ASSERT_TRUE(exact.ok()) << exact.error().message;
    --options.max_polygon_checks;
    const auto limited = Export(fixture, options);
    ASSERT_FALSE(limited.ok());
    EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  }
  auto options = Options();
  options.max_polygon_checks = 107;
  const auto exact = Export(test::CubicSplineFace(true), options);
  ASSERT_TRUE(exact.ok()) << exact.error().message;
  --options.max_polygon_checks;
  const auto limited = Export(test::CubicSplineFace(true), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, BoundsRoundoffAtKnownContinuousSplineJoins) {
  const auto fixture = test::ObliqueSplineFace(
      test::CubicSplineFace(false, false, false, true, 2, false, .3));
  uint64_t checks = 10000;
  const auto resolved = ValidateSplineFace(fixture, checks);
  ASSERT_TRUE(resolved.ok()) << resolved.error().message;
  checks = 10000;
  const auto strict = ValidateSplineFace(fixture, checks, 1e-12);
  ASSERT_FALSE(strict.ok());
  EXPECT_EQ(strict.error().code, ErrorCode::kUnsupportedFormat);
  EXPECT_NE(strict.error().message.find("rounding"), std::string::npos);
}
TEST(OpenSwStep, CertifiesCubicDerivativeConesBeyondEndpointTurning) {
  // Equal middle poles are safe: the endpoint derivative controls still
  // provide a nonzero derivative throughout the open parameter interval.
  const auto zero = test::CubicZeroMiddleFace();
  const auto exported = Export(zero);
  ASSERT_TRUE(exported.ok()) << exported.error().message;
  uint64_t checks = 1000;
  const auto area = ValidateSplineFace(zero, checks);
  ASSERT_TRUE(area.ok());
  EXPECT_NEAR(area.value().area, 9.L / 10, 1e-14);
  for (bool reversal : {false, true}) {
    auto fixture = test::CubicSplineFace();
    for (auto& node : fixture.report.nodes)
      if (node.index == 8001) {
        auto& values = node.fields[0].values;
        // Both endpoint tangents turn positively, but the middle derivative
        // control lies outside their cone and introduces an inflection.
        values[3] = reversal ? -2. : -.8;
        values[4] = reversal ? 0. : 2.;
        values[6] = reversal ? 2. : .8;
        values[7] = reversal ? 0. : 1.;
      }
    checks = 1000;
    const auto certified = ValidateSplineFace(fixture, checks);
    ASSERT_FALSE(certified.ok());
    EXPECT_EQ(certified.error().code, ErrorCode::kUnsupportedFormat);
    EXPECT_NE(certified.error().message.find("tangent cone"),
              std::string::npos);
    const auto result = Export(fixture);
    EXPECT_EQ(result.ok(), !reversal);
  }
}
TEST(OpenSwStep, RetainsConvexKinkChecksAndExportsSimpleKinkedSplines) {
  for (double height : {.75, 1.25}) {
    auto fixture = test::MultiSpanQuadraticSplineFace();
    for (auto& node : fixture.report.nodes)
      if (node.index == 8001) node.fields[0].values[4] = height;
    uint64_t checks = 1000;
    const auto certified = ValidateSplineFace(fixture, checks);
    ASSERT_FALSE(certified.ok());
    EXPECT_EQ(certified.error().code, ErrorCode::kUnsupportedFormat);
    EXPECT_NE(certified.error().message.find("continuous tangent"),
              std::string::npos);
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
  }
  for (double height : {1.2, 1.3}) {
    auto fixture = test::CubicSplineFace(false, false, false, false, 3);
    for (auto& node : fixture.report.nodes)
      if (node.index == 8001) node.fields[0].values[7] = height;
    uint64_t checks = 1000;
    const auto certified = ValidateSplineFace(fixture, checks);
    ASSERT_FALSE(certified.ok());
    EXPECT_EQ(certified.error().code, ErrorCode::kUnsupportedFormat);
    EXPECT_NE(certified.error().message.find("continuous tangent"),
              std::string::npos);
  }
}
TEST(OpenSwStep, BoundsQuadraticSplineFaceChecksAcrossPreparationAndWriting) {
  for (bool partial : {false, true}) {
    const auto fixture = test::QuadraticSplineFace(partial);
    const auto baseline = Export(fixture);
    ASSERT_TRUE(baseline.ok());
    auto options = Options();
    // Full: three plane checks, two corners and one endpoint-hull check.
    // Partial: both preparation and serialization also restrict the source.
    options.max_polygon_checks = partial ? 56 : 6;
    const auto exact = Export(fixture, options);
    ASSERT_TRUE(exact.ok()) << exact.error().message;
    EXPECT_EQ(exact.value().text, baseline.value().text);
    --options.max_polygon_checks;
    const auto limited = Export(fixture, options);
    ASSERT_FALSE(limited.ok());
    EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  }
}
TEST(OpenSwStep, RejectsDegenerateQuadraticBoundsAndExportsCircularHoles) {
  for (int change = 0; change < 4; ++change) {
    auto fixture = test::QuadraticSplineFace();
    for (auto& node : fixture.report.nodes)
      if (node.index == 8001) {
        auto& controls = node.fields[0].values;
        if (change == 0) controls[4] = -2.;     // Concave source orientation.
        if (change == 1) controls[5] = 1.5e-7;  // Hull outside plane tolerance.
        if (change == 2) {                      // Zero endpoint derivative.
          controls[3] = 1.;
          controls[4] = 0.;
        }
        if (change == 3) controls[4] = 0.;  // Zero-area boundary.
      }
    const auto result = Export(fixture);
    EXPECT_FALSE(result.ok());
  }
  const auto holes = Export(
      test::WithCircularHole(test::QuadraticSplineFace(), {0, .5, 0}, .1));
  ASSERT_TRUE(holes.ok()) << holes.error().message;
}
TEST(OpenSwStep, ExportsPolynomialSplineHolesWithOriginalSourceTopology) {
  for (unsigned kind : {0u, 1u, 2u, 3u})
    for (bool partial : {false, true})
      for (bool reverse : {false, true})
        for (bool circular : {false, true})
          for (bool first : {false, true})
            for (bool inward : {false, true}) {
              const auto donor =
                  kind == 0   ? test::QuadraticSplineFace(partial, reverse)
                  : kind == 1 ? test::CubicSplineFace(partial, reverse)
                  : kind == 2 ? test::MultiSpanQuadraticSplineFace(
                                    true, partial, reverse)
                              : test::CubicSplineFace(partial, reverse, false,
                                                      false, 3);
              test::SplineHoleOptions hole;
              hole.circular_outer = circular;
              hole.hole_first = first;
              hole.inward = inward;
              const auto fixture = test::WithSplineHole(donor, hole);
              const auto result = Export(fixture);
              ASSERT_TRUE(result.ok()) << result.error().message;
              EXPECT_EQ(result.value().statistics.faces, 1);
              EXPECT_EQ(result.value().statistics.edges, circular ? 3 : 6);
              EXPECT_EQ(result.value().statistics.vertices, circular ? 3 : 6);
              CheckReferences(result.value());
              const auto source = test::Serialize(fixture);
              const auto binary = ExportParasolid(source.bytes, NodeId{1},
                                                  Options(), &source.catalog);
              ASSERT_TRUE(binary.ok()) << binary.error().message;
              EXPECT_EQ(binary.value().text, result.value().text);
            }
  for (bool circular : {false, true})
    for (bool inward : {false, true}) {
      test::SplineHoleOptions options;
      options.circular_outer = circular;
      options.inward = inward;
      options.hole_first = true;
      options.second = true;
      options.mixed = true;
      const auto fixture =
          test::WithSplineHole(test::CubicSplineFace(true), options);
      const auto result = Export(fixture);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.edges, circular ? 10 : 13);
      EXPECT_EQ(result.value().statistics.vertices, circular ? 10 : 13);
      const auto oblique = Export(test::ObliqueSplineFace(fixture));
      ASSERT_TRUE(oblique.ok()) << oblique.error().message;
    }
}
TEST(OpenSwStep, BoundsSplineHoleEnvelopeAndRestrictionWork) {
  for (bool cubic : {false, true})
    for (bool partial : {false, true}) {
      const auto donor = cubic ? test::CubicSplineFace(partial)
                               : test::QuadraticSplineFace(partial);
      const auto fixture = test::WithSplineHole(donor);
      auto options = Options();
      options.max_polygon_checks =
          cubic ? (partial ? 188 : 41) : (partial ? 112 : 37);
      const auto exact = Export(fixture, options);
      ASSERT_TRUE(exact.ok()) << exact.error().message;
      --options.max_polygon_checks;
      const auto limited = Export(fixture, options);
      ASSERT_FALSE(limited.ok());
      EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
    }
}
TEST(OpenSwStep, RejectsSplineHoleCrossingsAndNesting) {
  for (double top : {.5, 1.}) {
    test::SplineHoleOptions options;
    options.top = top;
    const auto fixture =
        test::WithSplineHole(test::QuadraticSplineFace(), options);
    const auto model = ModelBuilder::Build(fixture.report);
    ASSERT_TRUE(model.ok());
    ASSERT_TRUE(BindBodyGeometry(model.value(), NodeId{1}, 1e-7).ok());
    const auto result = Export(fixture);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
  }
  for (double separation : {0., 1., 2.}) {
    test::SplineHoleOptions options;
    options.second = true;
    options.separation = separation;
    const auto result =
        Export(test::WithSplineHole(test::CubicSplineFace(), options));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
  }
  auto nested = test::WithSplineHole(test::QuadraticSplineFace());
  test::AppendFaceLoops(nested,
                        test::ClockwiseHole(test::QuadraticSplineFace(true)),
                        300, false, 30000);
  const auto result = Export(nested);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
}
TEST(OpenSwStep, RejectsIncorrectlyWoundSplineHoles) {
  for (bool circular : {false, true})
    for (bool inward : {false, true}) {
      test::SplineHoleOptions options;
      options.circular_outer = circular;
      options.inward = inward;
      const auto fixture = test::WithSplineHole(
          test::ClockwiseHole(test::CubicSplineFace()), options);
      const auto result = Export(fixture);
      ASSERT_FALSE(result.ok());
      EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
    }
}
TEST(OpenSwStep, ExportsPlanarFacesWithLinesThatAreStoredAsSplines) {
  auto f = test::QuadraticSplineFace();
  test::RemoveNode(f, 4000);
  f.Add(134, 4000,
        {test::Pointer("nurbs", 8100, 136),
         test::ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(136, 8100,
        {test::Integer("degree", 1, FieldType::kShort),
         test::Integer("n_vertices", 2),
         test::Integer("vertex_dim", 3, FieldType::kShort),
         test::Integer("n_knots", 2), test::ByteValue("knot_type", 0),
         test::Logical("periodic", false), test::Logical("closed", false),
         test::Logical("rational", false), test::ByteValue("curve_form", 0),
         test::Pointer("bspline_vertices", 8101, 45),
         test::Pointer("knots", 8102, 128),
         test::Pointer("knot_mult", 8103, 127)});
  f.Add(
      45, 8101,
      {test::Array("vertices", FieldType::kDouble, {-1., 0., 0., 1., 0., 0.})});
  f.Add(128, 8102, {test::Array("knots", FieldType::kDouble, {0., 1.})});
  f.Add(127, 8103,
        {test::Array("multiplicities", FieldType::kShort,
                     {int64_t{2}, int64_t{2}})});
  const auto result = Export(f);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 1);
  EXPECT_EQ(result.value().statistics.edges, 2);
  // The curve itself is written as it is stored.
  EXPECT_NE(result.value().text.find("=B_SPLINE_CURVE_WITH_KNOTS('',1,"),
            std::string::npos);
  CheckReferences(result.value());
}
TEST(OpenSwStep, SupportsRationalAndHigherDegreeSplineFaceBounds) {
  for (unsigned kind : {0u, 1u}) {
    auto fixture = test::QuadraticSplineFace();
    for (auto& node : fixture.report.nodes)
      if (node.index == 8000) {
        const auto& fields =
            fixture.report.schemas[node.schema_index].definition.fields;
        for (std::size_t i = 0; i < fields.size(); ++i) {
          if (kind == 0 && fields[i].name == "rational")
            node.fields[i].values = {true};
          if (kind == 0 && fields[i].name == "vertex_dim")
            node.fields[i].values = {int64_t{4}};
          if (kind == 1 && fields[i].name == "degree")
            node.fields[i].values = {int64_t{4}};
          if (fields[i].name == "n_vertices")
            node.fields[i].values = {int64_t{kind == 0 ? 3 : 5}};
        }
      }
    test::RemoveNode(fixture, 8001);
    if (kind == 0)
      fixture.Add(
          45, 8001,
          {test::Array("vertices", FieldType::kDouble,
                       {1., 0., 0., 1., 0., 2., 0., 1., -1., 0., 0., 1.})});
    if (kind == 1) {
      fixture.Add(45, 8001,
                  {test::Array("vertices", FieldType::kDouble,
                               {1., 0., 0., .5, 1., 0., 0., 4. / 3, 0., -.5, 1.,
                                0., -1., 0., 0.})});
      test::RemoveNode(fixture, 8003);
      fixture.Add(127, 8003,
                  {test::Array("multiplicities", FieldType::kShort,
                               {int64_t{5}, int64_t{5}})});
    }
    const auto model = ModelBuilder::Build(fixture.report);
    ASSERT_TRUE(model.ok()) << model.error().message;
    ASSERT_TRUE(BindBodyGeometry(model.value(), NodeId{1}, 1e-7).ok());
    const auto result = ExportBody(model.value(), NodeId{1}, Options());
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ExportsExactPolynomialAndRationalSplineWires) {
  for (bool rational : {false, true})
    for (bool multi : {false, true})
      for (bool reverse : {false, true})
        for (bool wrapped : {false, true}) {
          const auto fixture =
              test::SplineWire(rational, multi, reverse, wrapped);
          const auto result = Export(fixture);
          ASSERT_TRUE(result.ok()) << result.error().message;
          const auto& document = result.value();
          EXPECT_EQ(document.statistics.edges, 1);
          EXPECT_EQ(document.statistics.vertices, 2);
          EXPECT_EQ(document.statistics.faces, 0);
          EXPECT_NE(document.text.find("B_SPLINE_CURVE_WITH_KNOTS("),
                    std::string::npos);
          EXPECT_EQ(document.text.find("RATIONAL_B_SPLINE_CURVE(") !=
                        std::string::npos,
                    rational);
          EXPECT_NE(document.text.find(multi ? "(3,1,1,3),(2.,3.,5.,7.)"
                                             : "(3,3),(2.,7.)"),
                    std::string::npos);
          EXPECT_EQ(document.text.find("TRIMMED_CURVE("), std::string::npos);
          CheckReferences(document);
          const auto again = Export(fixture);
          ASSERT_TRUE(again.ok());
          EXPECT_EQ(again.value().text, document.text);
          const auto source = test::Serialize(fixture);
          const auto binary = ExportParasolid(source.bytes, NodeId{1},
                                              Options(), &source.catalog);
          ASSERT_TRUE(binary.ok()) << binary.error().message;
          EXPECT_EQ(binary.value().text, document.text);
        }
}
TEST(OpenSwStep, BoundsSplineSerializationAndControlChecks) {
  const auto fixture = test::SplineWire(true, true);
  const auto baseline = Export(fixture);
  ASSERT_TRUE(baseline.ok()) << baseline.error().message;
  auto options = Options();
  options.max_polygon_checks = 3;
  options.max_entities = baseline.value().statistics.entities;
  options.max_output_bytes = baseline.value().text.size();
  const auto exact = Export(fixture, options);
  ASSERT_TRUE(exact.ok()) << exact.error().message;
  EXPECT_EQ(exact.value().text, baseline.value().text);
  --options.max_polygon_checks;
  auto result = Export(fixture, options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
  options.max_polygon_checks = 3;
  --options.max_entities;
  result = Export(fixture, options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
  ++options.max_entities;
  --options.max_output_bytes;
  result = Export(fixture, options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, AcceptsSplineWiresThatReachBeyondTheirEnds) {
  NurbsCurveGeometry curve;
  curve.axis.degree = 3;
  curve.axis.control_count = 4;
  curve.axis.knots = {0, 1};
  curve.axis.multiplicities = {4, 4};
  curve.controls.dimension = 3;
  // More than half a circle.
  curve.controls.values = {0, 0, 0, 3, -.5, 0, 3, 2.5, 0, 0, 2, 0};
  uint64_t checks = 1000;
  const auto hook = internal::ValidateNurbsWire(curve, 0, 1, 1e-6, checks);
  EXPECT_TRUE(hook.ok()) << hook.error().message;
  // Runs through its own start on the way to its end.
  curve.axis.degree = 1;
  curve.axis.knots = {0, 1, 2, 3};
  curve.axis.multiplicities = {2, 1, 1, 2};
  curve.controls.values = {0, 0, 0, 1, 1, 0, -1, -1, 0, 1, 0, 0};
  checks = 1000;
  const auto returning = internal::ValidateNurbsWire(curve, 0, 3, 1e-6, checks);
  ASSERT_FALSE(returning.ok());
  EXPECT_EQ(returning.error().code, ErrorCode::kUnsupportedFormat);
}
TEST(OpenSwStep, RejectsUncertifiedSplineWireDomainsAndEndpointAmbiguity) {
  const auto model = ModelBuilder::Build(test::SplineWire(true).report);
  ASSERT_TRUE(model.ok());
  const auto& spline = std::get<NurbsCurveGeometry>(
      model.value()
          .geometry()[*model.value().FindNode(NodeId{4000})->geometry]
          .payload);
  uint64_t checks = 100;
  const auto valid = internal::ValidateNurbsWire(spline, 7, 2, 1e-7, checks);
  ASSERT_TRUE(valid.ok()) << valid.error().message;
  EXPECT_EQ(checks, 99);
  const auto partial = internal::ValidateNurbsWire(spline, 2, 5, 1e-7, checks);
  ASSERT_FALSE(partial.ok());
  EXPECT_EQ(partial.error().code, ErrorCode::kUnsupportedFormat);
  for (int change = 0; change < 4; ++change) {
    auto other = spline;
    if (change == 0) other.axis.closed = true;
    if (change == 1) {
      other.axis.closed = true;
      other.axis.periodic = true;
    }
    if (change == 2) {
      // An interior control at the start point defeats endpoint separation.
      for (std::size_t i = 0; i < 3; ++i)
        other.controls.values[4 + i] =
            other.controls.values[i] * other.controls.values[7];
    }
    if (change == 3) {
      other.axis.knots = {1, 2, 7, 8};
      other.axis.multiplicities = {1, 2, 2, 1};
    }
    const auto result = internal::ValidateNurbsWire(other, 2, 7, 1e-7, checks);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
  }
  auto wrapped = test::SplineWire(false, false, false, true);
  // Keep the vertex and trim point consistent with the interior parameter.
  for (auto& node : wrapped.report.nodes) {
    if (node.index == 501) node.fields[0].values = {1., .5, 0.};
    if (node.index == 8004) {
      node.fields[2].values = {1., .5, 0.};
      node.fields[4].values = {4.5};
    }
  }
  const auto partial_export = Export(wrapped);
  ASSERT_TRUE(partial_export.ok()) << partial_export.error().message;
}
TEST(OpenSwStep, ExportsRestrictedPolynomialAndRationalSplineWires) {
  for (bool rational : {false, true})
    for (bool multi : {false, true})
      for (bool reverse : {false, true})
        for (bool nested : {false, true})
          for (const auto bounds : {std::pair{2., 5.}, std::pair{3., 7.},
                                    std::pair{3., 5.}, std::pair{2.5, 6.}}) {
            const auto fixture = test::TrimmedSplineWire(
                rational, multi, reverse, nested, bounds.first, bounds.second);
            const auto result = Export(fixture);
            // The reader requires positive trim senses. A descending outer
            // trim contradicts its positively sensed inner trim basis.
            if (nested && reverse) {
              ASSERT_FALSE(result.ok());
              EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
              continue;
            }
            ASSERT_TRUE(result.ok()) << result.error().message;
            EXPECT_EQ(result.value().statistics.edges, 1);
            EXPECT_EQ(result.value().statistics.vertices, 2);
            EXPECT_EQ(result.value().statistics.faces, 0);
            CheckReferences(result.value());
            const auto source = test::Serialize(fixture);
            const auto binary = ExportParasolid(source.bytes, NodeId{1},
                                                Options(), &source.catalog);
            ASSERT_TRUE(binary.ok()) << binary.error().message;
            EXPECT_EQ(binary.value().text, result.value().text);
          }
}
TEST(OpenSwStep, PreservesSplineSectionsAndDerivativesAcrossKnotSpans) {
  for (bool rational : {false, true}) {
    const auto model =
        ModelBuilder::Build(test::SplineWire(rational, true).report);
    ASSERT_TRUE(model.ok());
    const auto spline = std::get<NurbsCurveGeometry>(
        model.value()
            .geometry()[*model.value().FindNode(NodeId{4000})->geometry]
            .payload);
    for (const auto bounds :
         {std::pair{2., 5.}, std::pair{3., 7.}, std::pair{3., 5.},
          std::pair{2.5, 6.}, std::pair{3.5, 4.5}}) {
      uint64_t checks = 1000;
      const auto result = internal::RestrictNurbsWire(spline, bounds.first,
                                                      bounds.second, checks);
      ASSERT_TRUE(result.ok()) << result.error().message;
      const auto reversed = internal::RestrictNurbsWire(spline, bounds.second,
                                                        bounds.first, checks);
      ASSERT_TRUE(reversed.ok());
      const auto& section = result.value();
      EXPECT_EQ(section.axis.knots.front(), bounds.first);
      EXPECT_EQ(section.axis.knots.back(), bounds.second);
      EXPECT_EQ(section.axis.multiplicities.front(), spline.axis.degree + 1);
      EXPECT_EQ(section.axis.multiplicities.back(), spline.axis.degree + 1);
      EXPECT_EQ(section.axis.knots, reversed.value().axis.knots);
      EXPECT_EQ(section.controls.values, reversed.value().controls.values);
      EXPECT_EQ(section.controls.rational, rational);
      for (unsigned i = 0; i <= 100; ++i) {
        const double t = std::lerp(bounds.first, bounds.second, i / 100.);
        const auto before = EvaluateCurve(spline, t);
        const auto after = EvaluateCurve(section, t);
        ASSERT_TRUE(before.ok());
        ASSERT_TRUE(after.ok()) << after.error().message;
        const auto a = before.value(), b = after.value();
        EXPECT_NEAR(a.position.x, b.position.x, 2e-14);
        EXPECT_NEAR(a.position.y, b.position.y, 2e-14);
        EXPECT_NEAR(a.position.z, b.position.z, 2e-14);
        EXPECT_NEAR(a.first_derivative.x, b.first_derivative.x, 2e-14);
        EXPECT_NEAR(a.first_derivative.y, b.first_derivative.y, 2e-14);
        EXPECT_NEAR(a.first_derivative.z, b.first_derivative.z, 2e-14);
      }
    }
  }
}
TEST(OpenSwStep, BoundsSplineKnotInsertionBeforePublishingSections) {
  const auto fixture = test::TrimmedSplineWire();
  const auto baseline = Export(fixture);
  ASSERT_TRUE(baseline.ok()) << baseline.error().message;
  // The initial copy charges 3 controls. Four insertions produce 4+5+6+7;
  // the retained quadratic section
  // additionally checks its single interior control against endpoint planes.
  auto options = Options();
  options.max_polygon_checks = 26;
  auto result = Export(fixture, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().text, baseline.value().text);
  --options.max_polygon_checks;
  result = Export(fixture, options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
  options.max_polygon_checks = 3;
  result = Export(fixture, options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, ExportsUnclampedSplineNaturalDomainsAndPartialIntervals) {
  for (bool rational : {false, true})
    for (bool reverse : {false, true})
      for (bool partial : {false, true})
        for (bool inactive : {false, true}) {
          const auto fixture =
              test::UnclampedSplineWire(rational, reverse, partial, inactive);
          const auto result = Export(fixture);
          ASSERT_TRUE(result.ok()) << result.error().message;
          EXPECT_EQ(result.value().statistics.edges, 1);
          EXPECT_EQ(result.value().statistics.vertices, 2);
          CheckReferences(result.value());
          const auto source = test::Serialize(fixture);
          const auto binary = ExportParasolid(source.bytes, NodeId{1},
                                              Options(), &source.catalog);
          ASSERT_TRUE(binary.ok()) << binary.error().message;
          EXPECT_EQ(binary.value().text, result.value().text);
        }
}
TEST(OpenSwStep, ClampsUnclampedSplineDomainsWithoutChangingTheirCurves) {
  for (uint32_t degree : {1u, 2u, 3u})
    for (bool rational : {false, true})
      for (unsigned layout : {0u, 1u, 2u}) {
        NurbsCurveGeometry curve;
        curve.axis.degree = degree;
        curve.axis.control_count = degree + 3;
        curve.controls.dimension = rational ? 4 : 3;
        curve.controls.rational = rational;
        // Simple exterior knots on both sides, with a nonuniform active axis.
        for (uint32_t i = 0; i < 2 * degree + 4; ++i) {
          curve.axis.knots.push_back(double(i * i + i));
          curve.axis.multiplicities.push_back(1);
        }
        if (layout && degree > 1) {
          // Mixed endpoint multiplicities exercise natural boundaries inside
          // repeated-knot groups, instead of only simple outer knots.
          curve.axis.knots.erase(curve.axis.knots.begin() + 1);
          curve.axis.multiplicities.erase(curve.axis.multiplicities.begin() +
                                          1);
          curve.axis.multiplicities[degree] = 2;
        }
        if (layout == 2) {
          std::reverse(curve.axis.knots.begin(), curve.axis.knots.end());
          for (auto& knot : curve.axis.knots) knot = -knot;
          std::reverse(curve.axis.multiplicities.begin(),
                       curve.axis.multiplicities.end());
        }
        for (uint32_t i = 0; i < curve.axis.control_count; ++i) {
          const double weight = rational ? double(1 + i % 3) : 1.;
          for (double p : {double(i), double(i % 2), double(i % 3)})
            curve.controls.values.push_back(p * weight);
          if (rational) curve.controls.values.push_back(weight);
        }
        std::vector<double> expanded;
        for (std::size_t i = 0; i < curve.axis.knots.size(); ++i)
          expanded.insert(expanded.end(), curve.axis.multiplicities[i],
                          curve.axis.knots[i]);
        const auto low = expanded[degree];
        const auto high = expanded[curve.axis.control_count];
        for (bool partial : {false, true}) {
          const auto a = partial ? std::lerp(low, high, .2) : low;
          const auto b = partial ? std::lerp(low, high, .8) : high;
          uint64_t checks = 10000;
          const auto section = internal::RestrictNurbsWire(curve, a, b, checks);
          ASSERT_TRUE(section.ok()) << section.error().message;
          EXPECT_EQ(section.value().axis.knots.front(), a);
          EXPECT_EQ(section.value().axis.knots.back(), b);
          EXPECT_EQ(section.value().axis.multiplicities.front(), degree + 1);
          EXPECT_EQ(section.value().axis.multiplicities.back(), degree + 1);
          for (unsigned i = 0; i <= 100; ++i) {
            const double t = std::lerp(a, b, i / 100.);
            const auto before = EvaluateCurve(curve, t);
            const auto after = EvaluateCurve(section.value(), t);
            ASSERT_TRUE(before.ok()) << before.error().message;
            ASSERT_TRUE(after.ok()) << after.error().message;
            const auto p = before.value(), q = after.value();
            EXPECT_NEAR(p.position.x, q.position.x, 2e-14);
            EXPECT_NEAR(p.position.y, q.position.y, 2e-14);
            EXPECT_NEAR(p.position.z, q.position.z, 2e-14);
            EXPECT_NEAR(p.first_derivative.x, q.first_derivative.x, 2e-14);
            EXPECT_NEAR(p.first_derivative.y, q.first_derivative.y, 2e-14);
            EXPECT_NEAR(p.first_derivative.z, q.first_derivative.z, 2e-14);
          }
        }
      }
}
TEST(OpenSwStep, BoundsUnclampedSplineWorkAndRejectsKnotExteriorExtrapolation) {
  for (bool inactive : {false, true}) {
    const auto fixture =
        test::UnclampedSplineWire(true, false, false, inactive);
    auto options = Options();
    // Source copy + each insertion's output controls + retained interior
    // endpoint checks: 4+5+6+2, or 3+1 for inactive exterior end knots.
    options.max_polygon_checks = inactive ? 4 : 17;
    const auto exact = Export(fixture, options);
    ASSERT_TRUE(exact.ok()) << exact.error().message;
    --options.max_polygon_checks;
    const auto limited = Export(fixture, options);
    ASSERT_FALSE(limited.ok());
    EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
    const auto model = ModelBuilder::Build(fixture.report).value();
    auto curve = std::get<NurbsCurveGeometry>(
        model.geometry()[*model.FindNode(NodeId{4000})->geometry].payload);
    uint64_t checks = 1000;
    for (const auto bounds : {std::pair{curve.axis.knots.front(), 7.},
                              std::pair{2., curve.axis.knots.back()}}) {
      const auto outside = internal::RestrictNurbsWire(curve, bounds.first,
                                                       bounds.second, checks);
      ASSERT_FALSE(outside.ok());
      EXPECT_EQ(outside.error().code, ErrorCode::kInvalidOptions);
    }
    curve.axis.closed = true;
    const auto closed = internal::RestrictNurbsWire(curve, 2, 7, checks);
    ASSERT_FALSE(closed.ok());
    EXPECT_EQ(closed.error().code, ErrorCode::kUnsupportedFormat);
    curve.axis.periodic = true;
    const auto periodic = internal::RestrictNurbsWire(curve, 2, 7, checks);
    ASSERT_FALSE(periodic.ok());
    EXPECT_EQ(periodic.error().code, ErrorCode::kUnsupportedFormat);
  }
}
TEST(OpenSwStep, RestrictsLinearAndCubicSplineSectionsWithoutResampling) {
  for (uint32_t degree : {1u, 3u})
    for (bool rational : {false, true}) {
      NurbsCurveGeometry curve;
      curve.axis.degree = degree;
      curve.axis.control_count = degree == 1 ? 3 : 6;
      curve.axis.knots = {2, 4, 7};
      curve.axis.multiplicities = {static_cast<uint16_t>(degree + 1),
                                   static_cast<uint16_t>(degree == 1 ? 1 : 2),
                                   static_cast<uint16_t>(degree + 1)};
      curve.controls.dimension = rational ? 4 : 3;
      curve.controls.rational = rational;
      for (uint32_t i = 0; i < curve.axis.control_count; ++i) {
        const double weight = rational ? 1. + i % 3 : 1.;
        for (double p : {double(i), double(i % 2), double(i % 3)})
          curve.controls.values.push_back(p * weight);
        if (rational) curve.controls.values.push_back(weight);
      }
      const auto original_controls = curve.controls.values;
      for (const auto bounds : {std::pair{2.25, 6.5}, std::pair{2., 4.},
                                std::pair{4., 7.}, std::pair{3., 3.5}}) {
        uint64_t remaining = 1000;
        const auto section = internal::RestrictNurbsWire(
            curve, bounds.first, bounds.second, remaining);
        ASSERT_TRUE(section.ok()) << section.error().message;
        for (unsigned i = 0; i <= 100; ++i) {
          const auto t = std::lerp(bounds.first, bounds.second, i / 100.);
          const auto expected = EvaluateCurve(curve, t);
          const auto actual = EvaluateCurve(section.value(), t);
          ASSERT_TRUE(expected.ok());
          ASSERT_TRUE(actual.ok());
          const auto a = expected.value().position, b = actual.value().position;
          EXPECT_NEAR(a.x, b.x, 2e-14);
          EXPECT_NEAR(a.y, b.y, 2e-14);
          EXPECT_NEAR(a.z, b.z, 2e-14);
        }
        EXPECT_EQ(curve.controls.values, original_controls);
      }
      uint64_t remaining = 1000;
      const auto zero = internal::RestrictNurbsWire(curve, 4, 4, remaining);
      ASSERT_FALSE(zero.ok());
      EXPECT_EQ(zero.error().code, ErrorCode::kInvalidOptions);
      const auto outside = internal::RestrictNurbsWire(curve, 1, 6, remaining);
      ASSERT_FALSE(outside.ok());
      EXPECT_EQ(outside.error().code, ErrorCode::kInvalidOptions);
    }
}
TEST(OpenSwStep, KeepsDistinctSplineSectionsAndCallerIntervals) {
  for (bool rational : {false, true}) {
    const auto sections = Export(test::TwoSplineSections(rational));
    ASSERT_TRUE(sections.ok()) << sections.error().message;
    EXPECT_EQ(sections.value().statistics.edges, 2);
    EXPECT_EQ(sections.value().statistics.vertices, 4);
    const std::regex splines(rational ? "RATIONAL_B_SPLINE_CURVE\\("
                                      : "B_SPLINE_CURVE_WITH_KNOTS\\(");
    EXPECT_EQ(std::distance(
                  std::sregex_iterator(sections.value().text.begin(),
                                       sections.value().text.end(), splines),
                  std::sregex_iterator()),
              2);
    CheckReferences(sections.value());
    auto fixture = test::TrimmedSplineWire(rational, true);
    const auto original = Export(fixture);
    ASSERT_TRUE(original.ok());
    test::Set(fixture, 100, "curve", 4000);
    auto options = Options();
    options.wire_intervals = {{NodeId{100}, 2.5, 6.}};
    const auto explicit_interval = Export(fixture, options);
    ASSERT_TRUE(explicit_interval.ok()) << explicit_interval.error().message;
    EXPECT_EQ(original.value().text, explicit_interval.value().text);
    options.wire_intervals.front().end = 5.5;
    const auto contradictory = Export(fixture, options);
    ASSERT_FALSE(contradictory.ok());
    EXPECT_EQ(contradictory.error().code, ErrorCode::kInvalidRecord);
  }
}
TEST(OpenSwStep, RejectsMalformedSplineWireControlsAndKnots) {
  for (int change = 0; change < 5; ++change) {
    SCOPED_TRACE(change);
    auto fixture = test::SplineWire(true);
    for (auto& node : fixture.report.nodes) {
      if (node.index == 8001 && change == 0) node.fields[0].values[7] = 0.;
      if (node.index == 8001 && change == 1)
        node.fields[0].values[4] = std::numeric_limits<double>::infinity();
      if (node.index == 8001 && change == 2) node.fields[0].values.pop_back();
      if (node.index == 8002 && change == 3) node.fields[0].values[1] = 2.;
      if (node.index == 8003 && change == 4)
        node.fields[0].values[1] = int64_t{2};
    }
    const auto result = Export(fixture);
    ASSERT_FALSE(result.ok());
    // Some malformed records are retained as untyped source nodes by the
    // reader, so binding reports unavailable geometry before serialization.
    EXPECT_TRUE(result.error().code == ErrorCode::kInvalidRecord ||
                result.error().code == ErrorCode::kUnsupportedFormat);
  }
}
TEST(OpenSwStep, RequiresUnitsAndBoundsOutput) {
  auto options = Options();
  options.length_unit = LengthUnit::kUnspecified;
  auto result = Export(test::Square(), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kInvalidOptions);
  options = Options();
  options.max_entities = 1;
  result = Export(test::Square(), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
  options = Options();
  options.max_output_bytes = 32;
  result = Export(test::Square(), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
  options = Options();
  options.tolerance = std::numeric_limits<double>::quiet_NaN();
  result = Export(test::Square(), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kInvalidOptions);
}
TEST(OpenSwStep, AcceptsExactEntityAndByteBudgets) {
  const auto fixture = test::Square();
  const auto baseline = Export(fixture);
  ASSERT_TRUE(baseline.ok());
  auto options = Options();
  options.max_entities = baseline.value().statistics.entities;
  options.max_output_bytes = baseline.value().text.size();
  const auto exact = Export(fixture, options);
  ASSERT_TRUE(exact.ok());
  EXPECT_EQ(exact.value().text, baseline.value().text);
  --options.max_output_bytes;
  const auto bytes = Export(fixture, options);
  ASSERT_FALSE(bytes.ok());
  EXPECT_EQ(bytes.error().code, ErrorCode::kResourceLimit);
  options.max_output_bytes = baseline.value().text.size();
  --options.max_entities;
  const auto entities = Export(fixture, options);
  ASSERT_FALSE(entities.ok());
  EXPECT_EQ(entities.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, ExportsCircularSectorsWithoutApproximation) {
  const auto result = Export(test::QuarterDisk());
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.vertices, 3);
  EXPECT_EQ(result.value().statistics.edges, 3);
  EXPECT_EQ(result.value().statistics.faces, 1);
  EXPECT_NE(result.value().text.find("=CIRCLE("), std::string::npos);
  CheckReferences(result.value());
}
TEST(OpenSwStep, RejectsCrossingPolygonsAndBoundsPolygonWork) {
  const auto crossing = Export(
      test::Polyhedron({{0, 0, 0}, {2, 0, 0}, {0, 2, 0}, {2, 2, 0}, {3, 1, 0}},
                       {{0, 1, 2, 3, 4}}));
  ASSERT_FALSE(crossing.ok());
  EXPECT_EQ(crossing.error().code, ErrorCode::kInvalidRecord);
  auto options = Options();
  options.max_polygon_checks = 1;
  const auto result = Export(test::Square(), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, SerializesExplicitUnitsAndEscapesProductNames) {
  auto options = Options();
  options.length_unit = LengthUnit::kMillimetre;
  options.product_name = "O'Brien\\part";
  const auto result = Export(test::Square(), options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_NE(result.value().text.find("SI_UNIT(.MILLI.,.METRE.)"),
            std::string::npos);
  EXPECT_NE(result.value().text.find("O''Brien\\\\part"), std::string::npos);
  options.product_name = "bad\nname";
  EXPECT_FALSE(Export(test::Square(), options).ok());
}
TEST(OpenSwStep, ParsesSelectedPayloadAndPreservesTruncationDiagnostics) {
  auto serialized = test::Serialize(test::Square());
  auto result = ExportParasolid(serialized.bytes, NodeId{1}, Options(),
                                &serialized.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  CheckReferences(result.value());
  openswx::ParasolidPayload payload;
  payload.header_valid = true;
  payload.kind = openswx::ParasolidPayloadKind::kTransmit;
  payload.payload.data = serialized.bytes;
  result = ExportPayload(payload, NodeId{1}, Options(), &serialized.catalog);
  ASSERT_TRUE(result.ok());
  payload.ghost_partition = true;
  EXPECT_FALSE(
      ExportPayload(payload, NodeId{1}, Options(), &serialized.catalog).ok());
  serialized.bytes.pop_back();
  const auto parsed =
      SchemaParser::Parse(serialized.bytes, &serialized.catalog);
  ASSERT_TRUE(parsed.ok());
  ASSERT_FALSE(parsed.value().complete);
  result = ExportParasolid(serialized.bytes, NodeId{1}, Options(),
                           &serialized.catalog);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().offset, parsed.value().diagnostics[0].error.offset);
  EXPECT_EQ(result.error().code, parsed.value().diagnostics[0].error.code);
}
TEST(OpenSwStep, ExportsConicArcsRingsAndPointOnlyAcorns) {
  for (const bool ellipse : {false, true})
    for (const bool ring : {false, true})
      for (const bool reverse : {false, true}) {
        const auto result = Export(test::Conic(ellipse, ring, reverse));
        ASSERT_TRUE(result.ok()) << result.error().message;
        EXPECT_EQ(result.value().statistics.edges, 1);
        EXPECT_EQ(result.value().statistics.vertices, ring ? 1 : 2);
        EXPECT_NE(result.value().text.find(ellipse ? "ELLIPSE(" : "CIRCLE("),
                  std::string::npos);
        CheckReferences(result.value());
      }
  const auto acorn = Export(test::Acorn());
  ASSERT_TRUE(acorn.ok()) << acorn.error().message;
  EXPECT_NE(acorn.value().text.find("GEOMETRIC_CURVE_SET("), std::string::npos);
  CheckReferences(acorn.value());
}
TEST(OpenSwStep, RejectsUnrepresentableConicTurns) {
  auto options = Options();
  options.wire_intervals = {{{100}, 0, 4 * std::numbers::pi}};
  const auto result = Export(test::Conic(false, true), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
}
TEST(OpenSwStep, PropagatesSheetOrientationAndChecksVertexLinks) {
  // Both faces traverse their common edge in the same source direction.
  const auto sheet = Export(test::Polyhedron(
      {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {{0, 1, 2}, {0, 1, 3}}));
  ASSERT_TRUE(sheet.ok()) << sheet.error().message;
  EXPECT_EQ(sheet.value().statistics.shells, 1);
  EXPECT_EQ(sheet.value().statistics.edges, 5);
}
TEST(OpenSwStep, WritesSheetsWhoseFacesTouchInAVertex) {
  // Two faces, and the same faces connected elsewhere by a third one.
  for (const bool connected : {false, true}) {
    std::vector<std::vector<unsigned>> faces{{0, 1, 2}, {0, 3, 4}};
    std::vector<Vector3> points{
        {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}};
    if (connected) {
      // Beside the plane of the other two.
      points = {{0, 0, 0}, {1, 0, 1}, {1, 1, 1}, {-1, 1, 1}, {-1, 0, 1}};
      faces = {{0, 1, 2}, {0, 3, 4}, {2, 1, 4, 3}};
    }
    const auto result = Export(test::Polyhedron(points, faces));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.shells, connected ? 1u : 2u);
    EXPECT_EQ(result.value().statistics.faces, faces.size());
    EXPECT_EQ(result.value().statistics.vertices, 5u);
    CheckReferences(result.value());
  }
  // Two tetrahedra with one common vertex are no manifold solid.
  const auto solid = Export(test::Polyhedron({{0, 0, 0},
                                              {1, 0, 1},
                                              {0, 1, 1},
                                              {-1, -1, 1},
                                              {1, 0, -1},
                                              {-1, -1, -1},
                                              {0, 1, -1}},
                                             {{0, 2, 1},
                                              {0, 3, 2},
                                              {0, 1, 3},
                                              {1, 2, 3},
                                              {0, 5, 4},
                                              {0, 6, 5},
                                              {0, 4, 6},
                                              {4, 5, 6}},
                                             true));
  ASSERT_FALSE(solid.ok());
  EXPECT_NE(solid.error().message.find("Disconnected vertex link"),
            std::string::npos)
      << solid.error().message;
}
TEST(OpenSwStep, HandlesNegativeSurfaceAndFaceSenses) {
  auto f = test::Square();
  test::Set(f, 300, "sense", '-');
  for (auto& node : f.report.nodes)
    if (node.index == 700) node.fields[1].values = {0., 0., -1.};
  const auto result = Export(f);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_NE(result.value().text.find("ADVANCED_FACE("), std::string::npos);
}
TEST(OpenSwStep, RejectsInvertedSolidAndUnclosedSolidTopology) {
  auto inverted = test::Tetrahedron();
  // Reverse which side of each source face is material, preserving all links.
  for (uint32_t i = 0; i < 4; ++i) {
    test::Set(inverted, 300 + i, "shell", 4);
    test::Set(inverted, 300 + i, "front_shell", 5);
  }
  test::Set(inverted, 4, "face", 300);
  test::Set(inverted, 4, "front_face", 0);
  test::Set(inverted, 5, "face", 0);
  test::Set(inverted, 5, "front_face", 300);
  const auto negative = Export(inverted);
  ASSERT_FALSE(negative.ok());
  EXPECT_EQ(negative.error().code, ErrorCode::kInvalidRecord);
  const auto open = Export(
      test::Polyhedron({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}, {{0, 1, 2}}, true));
  ASSERT_FALSE(open.ok());
  EXPECT_EQ(open.error().code, ErrorCode::kUnsupportedFormat);
}
TEST(OpenSwStep, RejectsGeneralBodiesAndUnsupportedFaces) {
  auto f = test::Square();
  test::Set(f, 1, "body_type", 6);
  const auto general = Export(f);
  ASSERT_FALSE(general.ok());
  EXPECT_EQ(general.error().code, ErrorCode::kUnsupportedFormat);
  f = test::Square();
  test::RemoveNode(f, 700);
  f.Add(51, 700,
        {test::Numbers("origin", {0, 0, 0}, FieldType::kVector),
         test::Numbers("axis", {0, 0, 1}, FieldType::kVector),
         test::Numbers("radius", {1}),
         test::Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         test::ByteValue("sense", '+', FieldType::kCharacter)});
  EXPECT_FALSE(Export(f).ok());
}
TEST(OpenSwStep, ExportsPolygonHolesWithoutAssumingSourceLoopOrder) {
  for (const bool hole_first : {false, true}) {
    const auto result = Export(test::PerforatedSheet(hole_first));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.vertices, 8);
    EXPECT_EQ(result.value().statistics.edges, 8);
    EXPECT_EQ(result.value().statistics.faces, 1);
    EXPECT_EQ(result.value().statistics.solids, 0);
    const auto& text = result.value().text;
    const auto outer = text.find("=FACE_OUTER_BOUND(");
    const auto inner = text.find("=FACE_BOUND(");
    ASSERT_NE(outer, std::string::npos);
    ASSERT_NE(inner, std::string::npos);
    EXPECT_EQ(inner < outer, hole_first);
    CheckReferences(result.value());
  }
  const auto multiple = Export(test::TwoHoleSheet());
  ASSERT_TRUE(multiple.ok()) << multiple.error().message;
  EXPECT_EQ(multiple.value().statistics.edges, 12);
  CheckReferences(multiple.value());
}
TEST(OpenSwStep, PreservesThroughHolesInClosedPlanarSolids) {
  const auto result = Export(test::PerforatedPrism());
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.vertices, 16);
  EXPECT_EQ(result.value().statistics.edges, 24);
  EXPECT_EQ(result.value().statistics.faces, 10);
  EXPECT_EQ(result.value().statistics.solids, 1);
  EXPECT_NE(result.value().text.find("=FACE_BOUND("), std::string::npos);
  CheckReferences(result.value());
}
TEST(OpenSwStep, ChecksHoleContainmentWindingNestingAndIntersections) {
  const std::vector<Vector3> outer{{0, 0, 0}, {4, 0, 0}, {4, 4, 0}, {0, 4, 0}};
  for (const auto& hole : std::vector<std::vector<Vector3>>{
           {{5, 1, 0}, {5, 2, 0}, {6, 2, 0}, {6, 1, 0}},  // outside
           {{3, 1, 0},
            {3, 2, 0},
            {5, 2, 0},
            {5, 1, 0}},  // crosses outer boundary
           {{0, 1, 0}, {0, 2, 0}, {1, 2, 0}, {1, 1, 0}},  // touches outer edge
           {{1, 1, 0}, {3, 1, 0}, {3, 3, 0}, {1, 3, 0}},  // wrong winding
           {{-1, -1, 0},
            {-1, 5, 0},
            {5, 5, 0},
            {5, -1, 0}}}) {  // surrounds outer
    auto points = outer;
    points.insert(points.end(), hole.begin(), hole.end());
    const auto result =
        Export(test::PlanarFace(points, {{0, 1, 2, 3}, {4, 5, 6, 7}}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
    EXPECT_NE(result.error().offset, 0);
  }
  for (const auto& second :
       std::vector<std::vector<Vector3>>{{{1.5, 1.5, 0},
                                          {1.5, 2.5, 0},
                                          {2.5, 2.5, 0},
                                          {2.5, 1.5, 0}},  // nested
                                         {{2, 2, 0},
                                          {2, 3.5, 0},
                                          {3.5, 3.5, 0},
                                          {3.5, 2, 0}},  // crossing holes
                                         {{3, 1, 0},
                                          {3, 2, 0},
                                          {3.5, 2, 0},
                                          {3.5, 1, 0}}}) {  // touching holes
    auto points = outer;
    const std::vector<Vector3> first{
        {1, 1, 0}, {1, 3, 0}, {3, 3, 0}, {3, 1, 0}};
    points.insert(points.end(), first.begin(), first.end());
    points.insert(points.end(), second.begin(), second.end());
    const auto result = Export(
        test::PlanarFace(points, {{0, 1, 2, 3}, {4, 5, 6, 7}, {8, 9, 10, 11}}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  }
}
TEST(OpenSwStep, BoundsHoleComparisonsAndContainmentTogether) {
  auto options = Options();
  options.max_polygon_checks = 24;
  const auto exact = Export(test::PerforatedSheet(true), options);
  ASSERT_TRUE(exact.ok()) << exact.error().message;
  options.max_polygon_checks = 23;
  const auto limited = Export(test::PerforatedSheet(true), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, RejectsToleranceAmbiguousHoleGaps) {
  for (const auto gap : {1e-9, 1e-5}) {
    const auto f = test::PlanarFace({{0, 0, 0},
                                     {4, 0, 0},
                                     {4, 4, 0},
                                     {0, 4, 0},
                                     {gap, 1, 0},
                                     {gap, 2, 0},
                                     {1, 2, 0},
                                     {1, 1, 0}},
                                    {{0, 1, 2, 3}, {4, 5, 6, 7}});
    const auto result = Export(f);
    EXPECT_EQ(result.ok(), gap > Options().tolerance);
    if (!result.ok()) EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  }
}
TEST(OpenSwStep, HandlesHolesWithNegativeSensesAndObliqueTranslatedPlanes) {
  for (const auto& f :
       {test::NegativePerforatedSheet(), test::ObliquePerforatedSheet()}) {
    const auto result = Export(f);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.edges, 8);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ParsesHoleLoopsThroughTheBinaryExportEntryPoint) {
  const auto fixture = test::Serialize(test::PerforatedPrism());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 10);
  CheckReferences(result.value());
}
TEST(OpenSwStep, ExportsExactConicDisksWithSyntheticOrSourceSeams) {
  for (const bool ellipse : {false, true}) {
    for (const bool named_seam : {false, true}) {
      test::ConicLoopSpec loop;
      loop.ellipse = ellipse;
      loop.major = ellipse ? 2 : 1;
      const auto result = Export(test::ConicSheet({loop}, named_seam));
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.vertices, 1);
      EXPECT_EQ(result.value().statistics.edges, 1);
      EXPECT_EQ(result.value().statistics.faces, 1);
      EXPECT_NE(result.value().text.find(ellipse ? "=ELLIPSE(" : "=CIRCLE("),
                std::string::npos);
      CheckReferences(result.value());
    }
  }
}
TEST(OpenSwStep, PreservesCircularHolesAndSourceLoopOrder) {
  for (const bool hole_first : {false, true}) {
    for (const bool named_seams : {false, true}) {
      const auto result =
          Export(test::CircularAnnulus(hole_first, named_seams));
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.vertices, 2);
      EXPECT_EQ(result.value().statistics.edges, 2);
      EXPECT_EQ(result.value().statistics.faces, 1);
      const auto& text = result.value().text;
      EXPECT_EQ(text.find("=FACE_BOUND(") < text.find("=FACE_OUTER_BOUND("),
                hole_first);
      CheckReferences(result.value());
    }
  }
  const auto result = Export(test::CircularHoles());
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.edges, 3);
  CheckReferences(result.value());
}
TEST(OpenSwStep, ChecksConicLoopDirectionAgainstTheFaceNormal) {
  for (const bool reverse_curve : {false, true})
    for (const bool reverse_fin : {false, true})
      for (const bool reverse_normal : {false, true}) {
        test::ConicLoopSpec loop;
        loop.reverse_curve = reverse_curve;
        loop.reverse_fin = reverse_fin;
        loop.reverse_normal = reverse_normal;
        const auto result = Export(test::ConicSheet({loop}));
        const bool positive = (reverse_curve == reverse_fin) != reverse_normal;
        EXPECT_EQ(result.ok(), positive);
        if (!result.ok())
          EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
      }
  auto negative = test::ConicSheet();
  test::Set(negative, 300, "sense", '-');
  test::Set(negative, 700, "sense", '-');
  const auto result = Export(negative);
  ASSERT_TRUE(result.ok()) << result.error().message;
}
TEST(OpenSwStep, RejectsInvalidCircularAndEllipticHoles) {
  test::ConicLoopSpec outer;
  outer.major = 3;
  test::ConicLoopSpec inner;
  inner.reverse_curve = true;
  for (const double x : {2., 2.5, 4., 2. - 1e-9}) {
    inner.center.x = x;
    const auto result = Export(test::ConicSheet({outer, inner}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
    EXPECT_NE(result.error().offset, 0);
  }
  inner.center = {0, 0, 0};
  for (const double x : {0., 0.5, 2.}) {
    auto second = inner;
    second.center.x = x;
    const auto result = Export(test::ConicSheet({outer, inner, second}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  }
  inner.ellipse = true;
  inner.major = 2;
  // Inside, touching, crossing and beside the outer circle.
  for (const double x : {0., 1., 2., 6.}) {
    inner.center.x = x;
    EXPECT_EQ(Export(test::ConicSheet({outer, inner})).ok(), x == 0) << x;
  }
}
TEST(OpenSwStep, ExportsEllipsesBesideOtherConicLoops) {
  test::ConicLoopSpec outer;
  outer.major = 8;
  test::ConicLoopSpec ellipse;
  ellipse.ellipse = true;
  ellipse.major = 2;
  ellipse.reverse_curve = true;
  ellipse.center = {-3, 0, 0};
  auto circle = ellipse;
  circle.ellipse = false;
  circle.center = {3, 0, 0};
  const auto result = Export(test::ConicSheet({ellipse, outer, circle}));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_NE(result.value().text.find("ELLIPSE("), std::string::npos);
  EXPECT_NE(result.value().text.find("FACE_OUTER_BOUND("), std::string::npos);
}
TEST(OpenSwStep, BoundsCircularHoleComparisonsAcrossAllLoops) {
  auto options = Options();
  options.max_polygon_checks = 3;
  const auto exact = Export(test::CircularHoles(), options);
  ASSERT_TRUE(exact.ok()) << exact.error().message;
  options.max_polygon_checks = 2;
  const auto limited = Export(test::CircularHoles(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, AcceptsCompleteTurnsUpToRounding) {
  constexpr double kTurn = 2 * std::numbers::pi;
  for (const double excess : {4.4e-15, 9e-13, 1e-10}) {
    auto options = Options();
    options.fin_intervals = {{NodeId{1000}, 0, kTurn + excess}};
    const auto result = Export(test::ConicSheet(), options);
    EXPECT_EQ(result.ok(), excess < 1e-12) << excess;
  }
}
TEST(OpenSwStep, RejectsPartialMultipleTurnAndNonplanarConicFaces) {
  for (const double span : {std::numbers::pi, 4 * std::numbers::pi}) {
    auto options = Options();
    options.fin_intervals = {{NodeId{1000}, 0, span}};
    const auto result = Export(test::ConicSheet(), options);
    EXPECT_FALSE(result.ok());
  }
  test::ConicLoopSpec offset;
  offset.center.z = 1e-5;
  EXPECT_FALSE(Export(test::ConicSheet({offset})).ok());
  test::ConicLoopSpec small;
  small.major = 1e-8;
  EXPECT_FALSE(Export(test::ConicSheet({small})).ok());
}
TEST(OpenSwStep, ChecksTheWholeConicAgainstItsPlaneBeyondBindingSamples) {
  auto tilted = test::ConicSheet();
  constexpr double angle = 1e-6;
  for (auto& node : tilted.report.nodes)
    if (node.index == 4000)
      node.fields[1].values = {0., std::sin(angle), std::cos(angle)};
  // The three binding samples at 0, pi and 2*pi lie on the X axis in the
  // plane. The extrema between them exceed the plane tolerance.
  const auto result = Export(tilted);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  EXPECT_NE(result.error().message.find("Complete conic boundary"),
            std::string::npos);
  const auto oblique = Export(test::RotateAndTranslate(test::CircularHoles()));
  ASSERT_TRUE(oblique.ok()) << oblique.error().message;
  EXPECT_EQ(oblique.value().statistics.edges, 3);
}
TEST(OpenSwStep, ParsesCircularFaceLoopsThroughTheBinaryEntryPoint) {
  const auto fixture = test::Serialize(test::CircularHoles());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 1);
  EXPECT_EQ(result.value().statistics.edges, 3);
  CheckReferences(result.value());
}
TEST(OpenSwStep, ExportsExactCylindersAndTubesWithSharedCircularEdges) {
  for (const bool tube : {false, true}) {
    for (const bool named_seams : {false, true}) {
      const auto result = Export(test::Cylinder(tube, named_seams));
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, tube ? 4 : 3);
      EXPECT_EQ(result.value().statistics.edges, tube ? 4 : 2);
      EXPECT_EQ(result.value().statistics.vertices, tube ? 4 : 2);
      EXPECT_EQ(result.value().statistics.solids, 1);
      EXPECT_NE(result.value().text.find("=CYLINDRICAL_SURFACE("),
                std::string::npos);
      CheckReferences(result.value());
    }
  }
}
TEST(OpenSwStep, ExportsFullCylinderMantlesAndClosedSheets) {
  for (const bool mantle_only : {false, true}) {
    const auto result =
        Export(test::Cylinder(false, false, false, mantle_only));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, mantle_only ? 1 : 3);
    EXPECT_EQ(result.value().statistics.solids, 0);
    EXPECT_NE(result.value().text.find(mantle_only ? "=OPEN_SHELL("
                                                   : "=CLOSED_SHELL("),
              std::string::npos);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, HandlesCylinderLoopOrderAxisAndNegativeSenses) {
  auto reversed_loops = test::Cylinder();
  test::Set(reversed_loops, 302, "loop", 605);
  test::Set(reversed_loops, 605, "next", 604);
  test::Set(reversed_loops, 604, "next", 0);
  auto negative_senses = test::Cylinder();
  test::Set(negative_senses, 302, "sense", '-');
  test::Set(negative_senses, 702, "sense", '-');
  auto negative_axis = test::Cylinder();
  for (auto& node : negative_axis.report.nodes)
    if (node.index == 702) node.fields[1].values = {0., 0., -1.};
  for (const auto& fixture : {reversed_loops, negative_senses, negative_axis}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.solids, 1);
  }
}
TEST(OpenSwStep, ChecksCompleteCylinderCutsBeyondBindingSamples) {
  auto tilted = test::Cylinder(false, false, false, true);
  constexpr double angle = 1e-6;
  for (auto& node : tilted.report.nodes)
    if (node.index == 4001)
      node.fields[1].values = {0., std::sin(angle), std::cos(angle)};
  // The tilted circle leaves the cylinder by less than 1e-12. The band check
  // rejects it, the general region check does not.
  const auto result = Export(tilted);
  ASSERT_TRUE(result.ok()) << result.error().message;
  for (const double height : {0., 1e-8, 1e-5}) {
    auto short_band = test::Cylinder(false, false, false, true);
    for (auto& node : short_band.report.nodes)
      if (node.index == 4001) node.fields[0].values = {0., 0., height};
    const auto band = Export(short_band);
    EXPECT_EQ(band.ok(), height > 2 * Options().tolerance);
    if (!band.ok()) EXPECT_EQ(band.error().code, ErrorCode::kInvalidRecord);
  }
  auto wrong_winding = test::Cylinder(false, false, false, true);
  test::Set(wrong_winding, 4001, "sense", '-');
  const auto winding = Export(wrong_winding);
  ASSERT_FALSE(winding.ok());
  EXPECT_NE(winding.error().message.find("winding"), std::string::npos);
}
TEST(OpenSwStep, BoundsCylinderAndCapComparisonsAcrossTheBody) {
  auto options = Options();
  // Two annular cap containment checks plus one cut-pair check per mantle.
  options.max_polygon_checks = 4;
  const auto exact = Export(test::Cylinder(true), options);
  ASSERT_TRUE(exact.ok()) << exact.error().message;
  options.max_polygon_checks = 3;
  const auto limited = Export(test::Cylinder(true), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, RejectsInvertedCurvedSolidsUsingAnalyticVolume) {
  auto inverted = test::Cylinder(true);
  for (uint32_t i = 0; i < 4; ++i) {
    test::Set(inverted, 300 + i, "shell", 4);
    test::Set(inverted, 300 + i, "front_shell", 5);
  }
  test::Set(inverted, 4, "face", 300);
  test::Set(inverted, 4, "front_face", 0);
  test::Set(inverted, 5, "face", 0);
  test::Set(inverted, 5, "front_face", 300);
  const auto result = Export(inverted);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  EXPECT_NE(result.error().message.find("signed volume"), std::string::npos);
}
TEST(OpenSwStep, ParsesCylindricalSolidsThroughTheBinaryEntryPoint) {
  const auto fixture = test::Serialize(test::Cylinder(true, true));
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 4);
  EXPECT_EQ(result.value().statistics.edges, 4);
  EXPECT_EQ(result.value().statistics.solids, 1);
  CheckReferences(result.value());
}
TEST(OpenSwStep, PreservesDistinctSeamPhasesOnCylinderCuts) {
  for (const bool named_seams : {false, true}) {
    const auto result = Export(test::ShiftedCylinderSeams(named_seams));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.vertices, 2);
    EXPECT_EQ(result.value().statistics.edges, 2);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ExportsExactExpandingAndNarrowingConicalFrustums) {
  for (const bool narrowing : {false, true})
    for (const bool named_seams : {false, true}) {
      const auto result = Export(test::Frustum(narrowing, false, named_seams));
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.solids, 1);
      EXPECT_EQ(result.value().statistics.faces, 3);
      EXPECT_EQ(result.value().statistics.edges, 2);
      EXPECT_NE(result.value().text.find("=CONICAL_SURFACE("),
                std::string::npos);
      CheckReferences(result.value());
    }
  const auto tube = Export(test::Frustum(false, true, true));
  ASSERT_TRUE(tube.ok()) << tube.error().message;
  EXPECT_EQ(tube.value().statistics.faces, 4);
  EXPECT_EQ(tube.value().statistics.edges, 4);
}
TEST(OpenSwStep, HandlesConicalSheetsAndReversedAxesAndLoops) {
  for (const auto& f : {test::Frustum(false, false, false, false, true),
                        test::ReversedFrustum(), test::ReversedFrustum(true),
                        test::FrustumAtApexOrigin(),
                        test::RotateAndTranslate(test::Frustum())}) {
    const auto result = Export(f);
    ASSERT_TRUE(result.ok()) << result.error().message;
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ExportsCertifiedConeApicesLikeNativeStep) {
  for (bool narrowing : {false, true})
    for (bool seams : {false, true})
      for (bool apex_first : {false, true}) {
        const auto result =
            Export(test::ApexCone(narrowing, seams, apex_first));
        ASSERT_TRUE(result.ok()) << result.error().message;
        EXPECT_EQ(result.value().statistics.solids, 1);
        EXPECT_EQ(result.value().statistics.faces, 2);
        EXPECT_EQ(result.value().statistics.edges, 1);
        EXPECT_EQ(result.value().statistics.vertices, 1);
        EXPECT_EQ(result.value().text.find("VERTEX_LOOP"), std::string::npos);
        EXPECT_EQ(result.value().text.find("EDGE_LOOP('',())"),
                  std::string::npos);
        CheckReferences(result.value());
      }
  ASSERT_TRUE(Export(test::RotateAndTranslate(test::ApexCone())).ok());
}
TEST(OpenSwStep, RejectsFalseConeApicesAndBoundsTheirWork) {
  auto wrong = test::ApexCone();
  for (auto& node : wrong.report.nodes)
    if (node.index == 8000) node.fields[0].values = {0., 0., 1.};
  EXPECT_FALSE(Export(wrong).ok());
  auto options = Options();
  options.max_polygon_checks = 1;
  EXPECT_TRUE(Export(test::ApexCone(), options).ok());
  options.max_polygon_checks = 0;
  EXPECT_FALSE(Export(test::ApexCone(), options).ok());
  for (bool seams : {false, true}) {
    const auto fixture = test::Serialize(test::ApexCone(false, seams));
    const auto binary =
        ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
    ASSERT_TRUE(binary.ok()) << binary.error().message;
    CheckReferences(binary.value());
  }
}
TEST(OpenSwStep, ValidatesWholeConeApexBoundariesAndTheirWinding) {
  const double q = std::sqrt(13.);
  const ConeGeometry support{{0, 0, 2}, {0, 0, 1}, 3, 3 / q, 2 / q, {1, 0, 0}};
  const internal::ConicBoundary cut{
      {0, 0, 2}, {0, 0, 1}, {1, 0, 0}, 3, 3, 0, -2 * std::numbers::pi, true};
  uint64_t checks = 1;
  const auto valid =
      internal::ValidateConeApex(cut, {}, support, true, 1e-7, checks);
  ASSERT_TRUE(valid.ok()) << valid.error().message;
  EXPECT_EQ(checks, 0);
  EXPECT_NEAR(valid.value().height, 2, 1e-14);
  EXPECT_EQ(valid.value().lower_radius, 0);
  EXPECT_NEAR(valid.value().upper_radius, 3, 1e-14);
  const auto exhausted =
      internal::ValidateConeApex(cut, {}, support, true, 1e-7, checks);
  ASSERT_FALSE(exhausted.ok());
  EXPECT_EQ(exhausted.error().code, ErrorCode::kResourceLimit);
  for (int bad = 0; bad < 10; ++bad) {
    auto circle = cut;
    auto cone = support;
    Vector3 apex{};
    if (bad == 0) apex.x = .1;
    if (bad == 1) circle.center.z = 1;
    if (bad == 2) circle.normal = {0, .6, .8};
    if (bad == 3) circle.end = -std::numbers::pi;
    if (bad == 4) circle.end = 2 * std::numbers::pi;
    if (bad == 5) circle.circle = false;
    if (bad == 6) cone.sin_half_angle = 0;
    if (bad == 7) circle.center.z = -1;
    if (bad == 8) circle.center.x = .1;
    if (bad == 9) circle.major_radius = circle.minor_radius = 1e-8;
    checks = 1;
    EXPECT_FALSE(
        internal::ValidateConeApex(circle, apex, cone, true, 1e-7, checks).ok())
        << bad;
  }
}
TEST(OpenSwStep, PreservesApexConeReferenceOriginsAndReversedAxes) {
  for (bool at_apex : {false, true}) {
    auto f = test::ApexCone();
    for (auto& node : f.report.nodes)
      if (node.index == 701) {
        if (at_apex) {
          node.fields[0].values = {0., 0., 0.};
          node.fields[2].values = {0.};
        } else {
          node.fields[1].values = {0., 0., -1.};
          node.fields[3].values = {-3 / std::sqrt(13.)};
        }
      }
    const auto result = Export(f);
    ASSERT_TRUE(result.ok()) << result.error().message;
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, RejectsConicalApexCutsAndInvalidProfiles) {
  for (const double radius : {0., 1e-8, 4.}) {
    auto f = test::Frustum(false, false, false, false, true);
    for (auto& node : f.report.nodes)
      if (node.index == 4001) node.fields[3].values = {radius};
    EXPECT_FALSE(Export(f).ok());
  }
  auto tilted = test::Frustum(false, false, false, false, true);
  for (auto& node : tilted.report.nodes)
    if (node.index == 4001)
      node.fields[1].values = {0., std::sin(1e-6), std::cos(1e-6)};
  const auto result = Export(tilted);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("tilted"), std::string::npos);
}
TEST(OpenSwStep, BoundsConicalBandsAndRejectsInvertedConicalSolids) {
  auto options = Options();
  options.max_polygon_checks = 4;
  ASSERT_TRUE(Export(test::Frustum(false, true), options).ok());
  options.max_polygon_checks = 3;
  const auto limited = Export(test::Frustum(false, true), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  auto inverted = test::Frustum(false, true);
  for (uint32_t i = 0; i < 4; ++i) {
    test::Set(inverted, 300 + i, "shell", 4);
    test::Set(inverted, 300 + i, "front_shell", 5);
  }
  test::Set(inverted, 4, "face", 300);
  test::Set(inverted, 4, "front_face", 0);
  test::Set(inverted, 5, "face", 0);
  test::Set(inverted, 5, "front_face", 300);
  const auto negative = Export(inverted);
  ASSERT_FALSE(negative.ok());
  EXPECT_NE(negative.error().message.find("signed volume"), std::string::npos);
}
TEST(OpenSwStep, ParsesConicalSolidsThroughTheBinaryEntryPoint) {
  const auto fixture = test::Serialize(test::Frustum(false, true, true));
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.solids, 1);
  EXPECT_EQ(result.value().statistics.faces, 4);
}
TEST(OpenSwStep, ExportsExactToroidalBandsAndClosedSolids) {
  for (const bool named_seams : {false, true}) {
    const auto result = Export(test::ToroidalBand(true, named_seams));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 3);
    EXPECT_EQ(result.value().statistics.edges, 2);
    EXPECT_EQ(result.value().statistics.solids, 1);
    EXPECT_NE(result.value().text.find("=TOROIDAL_SURFACE("),
              std::string::npos);
    CheckReferences(result.value());
  }
  for (const bool complement : {false, true}) {
    const auto result = Export(test::ToroidalBand(false, false, complement));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
    EXPECT_EQ(result.value().statistics.solids, 0);
  }
}
TEST(OpenSwStep, ExportsClosedTolerantRingsWithSourceOrSyntheticSeams) {
  for (const bool exterior : {false, true})
    for (const bool named : {false, true}) {
      const auto fixture = test::ClosedTolerantToroidalBand(exterior, named);
      const auto result = Export(fixture);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, 3);
      EXPECT_EQ(result.value().statistics.edges, 2);
      EXPECT_EQ(result.value().statistics.vertices, 2);
      EXPECT_EQ(result.value().statistics.solids, 1);
      EXPECT_DOUBLE_EQ(result.value().statistics.length_uncertainty, .001);
      CheckReferences(result.value());
      const auto serialized = test::Serialize(fixture);
      const auto binary = ExportParasolid(serialized.bytes, NodeId{1},
                                          Options(), &serialized.catalog);
      ASSERT_TRUE(binary.ok()) << binary.error().message;
      EXPECT_EQ(binary.value().text, result.value().text);
    }
  for (const bool profile : {false, true})
    for (const bool axis : {false, true}) {
      const auto fixture = test::RotateAndTranslate(
          test::ClosedTolerantToroidalBand(true, true, profile, axis));
      const auto result = Export(fixture);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.solids, 1);
    }
}
TEST(OpenSwStep, PreservesClosedTolerantRingSeamPhasesAcrossParameterTurns) {
  for (const double phase : {std::numbers::pi / 2, 3 * std::numbers::pi / 2,
                             -std::numbers::pi / 3, 8 * std::numbers::pi + .4})
    for (const bool named : {false, true}) {
      const auto result = Export(
          test::ClosedTolerantToroidalBand(true, named, false, false, phase));
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.edges, 2);
      EXPECT_EQ(result.value().statistics.vertices, 2);
      EXPECT_EQ(result.value().statistics.solids, 1);
    }
}
TEST(OpenSwStep, ExportsTolerantRingsInEachStoredDirection) {
  for (const bool torus : {false, true})
    for (const bool planes : {false, true})
      for (const bool others : {false, true})
        for (const bool shifted : {false, true}) {
          test::TolerantEdgeOptions edges;
          edges.rings = edges.exterior_knots = true;
          edges.against_planes = planes;
          edges.against_others = others;
          edges.shifted = shifted;
          const auto result = Export(test::TolerantEdges(
              torus ? test::SpunToroidalBand(test::ToroidalBand(true, false))
                    : test::Cylinder(false, false, true, false),
              edges));
          ASSERT_TRUE(result.ok()) << torus << planes << others << shifted
                                   << ": " << result.error().message;
          EXPECT_EQ(result.value().statistics.faces, 3);
          EXPECT_EQ(result.value().statistics.edges, 2);
          EXPECT_EQ(result.value().statistics.solids, 1);
        }
}
TEST(OpenSwStep, RecoversRingIntervalsOnlyAfterTheCompletePairedCertificate) {
  const auto model =
      ModelBuilder::Build(test::ClosedTolerantToroidalBand().report);
  ASSERT_TRUE(model.ok());
  const auto direct = BindBodyGeometry(model.value(), NodeId{1}, 1e-7);
  ASSERT_FALSE(direct.ok());
  EXPECT_EQ(direct.error().code, ErrorCode::kUnsupportedFormat);
  auto options = Options();
  constexpr uint64_t kBudget = 100000;
  uint64_t remaining = kBudget;
  const auto inferred = internal::ResolveClosedTolerantRingIntervals(
      model.value(), NodeId{1}, {}, options.tolerance, true, options.binding,
      remaining);
  ASSERT_TRUE(inferred.ok()) << inferred.error().message;
  ASSERT_EQ(inferred.value().size(), 4);
  const auto used = kBudget - remaining;
  EXPECT_GT(used, 0);
  const auto bound = BindBodyGeometryWithOverrides(model.value(), NodeId{1},
                                                   inferred.value(), {}, 1e-7);
  ASSERT_TRUE(bound.ok()) << bound.error().message;
  // Automatic recovery charges both its preflight and its final certificate,
  // plus the torus cut-pair check. Explicit intervals still need final proof.
  options.max_polygon_checks = 2 * used + 1;
  auto exported = ExportBody(model.value(), NodeId{1}, options);
  ASSERT_TRUE(exported.ok()) << exported.error().message;
  --options.max_polygon_checks;
  exported = ExportBody(model.value(), NodeId{1}, options);
  ASSERT_FALSE(exported.ok());
  EXPECT_EQ(exported.error().code, ErrorCode::kResourceLimit);
  options.max_polygon_checks = used + 1;
  options.fin_intervals = inferred.value();
  exported = ExportBody(model.value(), NodeId{1}, options);
  ASSERT_TRUE(exported.ok()) << exported.error().message;
  remaining = kBudget;
  const auto partial = internal::ResolveClosedTolerantRingIntervals(
      model.value(), NodeId{1}, std::span(inferred.value()).first(1), 1e-7,
      true, options.binding, remaining);
  ASSERT_TRUE(partial.ok()) << partial.error().message;
  EXPECT_EQ(partial.value().size(), 3);
  for (const auto& interval : partial.value())
    EXPECT_NE(interval.fin, inferred.value().front().fin);
  EXPECT_FALSE(BindBodyGeometry(model.value(), NodeId{1}, 1e-7).ok());
}
TEST(OpenSwStep, RestrictsPeriodicRingKnotsWithoutChangingSourcePolynomials) {
  const auto fixture = test::ClosedTolerantToroidalBand();
  const auto model = ModelBuilder::Build(fixture.report);
  ASSERT_TRUE(model.ok());
  const auto options = Options();
  uint64_t remaining = 100000;
  const auto inferred = internal::ResolveClosedTolerantRingIntervals(
      model.value(), NodeId{1}, {}, 1e-7, true, options.binding, remaining);
  ASSERT_TRUE(inferred.ok()) << inferred.error().message;
  const auto bound = BindBodyGeometryWithOverrides(model.value(), NodeId{1},
                                                   inferred.value(), {}, 1e-7);
  ASSERT_TRUE(bound.ok());
  const auto recovered = internal::RecoverTolerantCircles(
      model.value(), bound.value(), 1e-7, true, remaining);
  ASSERT_TRUE(recovered.ok()) << recovered.error().message;
  ASSERT_EQ(recovered.value().size(), 2);
  unsigned checked = 0;
  for (const auto& edge : recovered.value())
    for (const auto& use : edge.uses) {
      if (use.pcurve.axis.degree != 2) continue;
      const auto spline_id = test::PointerValue(
          fixture, 10000 + 10 * use.fin.value + 6, "b_curve");
      const auto* object = model.value().FindNode(NodeId{spline_id});
      ASSERT_NE(object, nullptr);
      ASSERT_TRUE(object->geometry.has_value());
      const auto& original = std::get<NurbsCurveGeometry>(
          model.value().geometry()[*object->geometry].payload);
      ASSERT_TRUE(original.axis.periodic);
      ASSERT_TRUE(original.axis.closed);
      EXPECT_EQ(original.controls.values, use.pcurve.controls.values);
      EXPECT_EQ(original.axis.knots.size(), use.pcurve.axis.knots.size() + 2);
      EXPECT_FALSE(use.pcurve.axis.periodic);
      EXPECT_TRUE(use.pcurve.axis.closed);
      for (double parameter : {0., .001, .11, .25, .57, .999, 1.}) {
        const auto a = EvaluateCurve(GeometryPayload{original}, parameter);
        const auto b = EvaluateCurve(GeometryPayload{use.pcurve}, parameter);
        ASSERT_TRUE(a.ok());
        ASSERT_TRUE(b.ok());
        EXPECT_NEAR(a.value().position.x, b.value().position.x, 1e-12);
        EXPECT_NEAR(a.value().position.y, b.value().position.y, 1e-12);
        EXPECT_NEAR(a.value().first_derivative.x, b.value().first_derivative.x,
                    1e-10);
        EXPECT_NEAR(a.value().first_derivative.y, b.value().first_derivative.y,
                    1e-10);
      }
      ++checked;
    }
  EXPECT_EQ(checked, 2);
}
TEST(OpenSwStep, RejectsClosedTolerantRingTurnsSeamsAndContradictoryOverrides) {
  auto invalid = test::ClosedTolerantToroidalBand();
  const auto trim_id = test::PointerValue(invalid, 1000, "curve");
  for (auto& node : invalid.report.nodes)
    if (node.index == trim_id)
      for (auto& field : node.fields)
        if (invalid.report.schemas[node.schema_index]
                .definition.fields[field.definition_index]
                .name == "parm_2")
          field.values = {.5};
  auto result = Export(invalid);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  EXPECT_NE(result.error().message.find("Stored closed-ring trim endpoint"),
            std::string::npos);
  auto multiple = test::ClosedTolerantToroidalBand();
  const uint32_t controls_id = 10000 + 10 * 1000 + 3;
  for (auto& node : multiple.report.nodes)
    if (node.index == controls_id)
      node.fields[0].values[3] = 4 * std::numbers::pi;
  result = Export(multiple);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
  EXPECT_NE(result.error().message.find("resolved arc or ring turn"),
            std::string::npos);
  auto options = Options();
  options.use_source_edge_tolerances = false;
  result = Export(test::ClosedTolerantToroidalBand(), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
  options = Options();
  options.fin_intervals = {{NodeId{1000}, 1, 0}};
  result = Export(test::ClosedTolerantToroidalBand(), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
  options.fin_intervals = {{NodeId{1000}, 0, 1}, {NodeId{1000}, 0, 1}};
  result = Export(test::ClosedTolerantToroidalBand(), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kInvalidOptions);
}
TEST(OpenSwStep, ExportsCertifiedTolerantCircularEdgesWithSourcePcurves) {
  const auto fixture = test::TolerantToroidalBand();
  const auto result = Export(fixture);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 3);
  EXPECT_EQ(result.value().statistics.edges, 8);
  EXPECT_EQ(result.value().statistics.vertices, 8);
  EXPECT_EQ(result.value().statistics.solids, 1);
  EXPECT_DOUBLE_EQ(result.value().statistics.length_uncertainty, .001);
  EXPECT_NE(result.value().text.find("=SURFACE_CURVE("), std::string::npos);
  EXPECT_NE(result.value().text.find("=PCURVE("), std::string::npos);
  EXPECT_NE(result.value().text.find("=B_SPLINE_CURVE_WITH_KNOTS("),
            std::string::npos);
  for (const auto& [type, count] : std::vector<std::pair<std::string, int>>{
           {"=SURFACE_CURVE", 8},
           {"=PCURVE", 16},
           {"=B_SPLINE_CURVE_WITH_KNOTS", 16}}) {
    std::size_t position = 0;
    int found = 0;
    while ((position = result.value().text.find(type, position)) !=
           std::string::npos) {
      ++found;
      ++position;
    }
    EXPECT_EQ(found, count) << type;
  }
  EXPECT_NE(result.value().text.find("LENGTH_MEASURE(0.001)"),
            std::string::npos);
  CheckReferences(result.value());
  const auto serialized = test::Serialize(fixture);
  const auto parsed = ExportParasolid(serialized.bytes, NodeId{1}, Options(),
                                      &serialized.catalog);
  ASSERT_TRUE(parsed.ok()) << parsed.error().message;
  EXPECT_EQ(parsed.value().text, result.value().text);
}
TEST(OpenSwStep,
     RetainsTolerantEdgeOrientationUnderReversedAndTranslatedFrames) {
  for (const bool profile : {false, true})
    for (const bool axis : {false, true}) {
      const auto fixture = test::TolerantToroidalBand(.001, profile, axis);
      for (const auto& input : {fixture, test::RotateAndTranslate(fixture)}) {
        const auto result = Export(input);
        ASSERT_TRUE(result.ok()) << result.error().message;
        EXPECT_EQ(result.value().statistics.solids, 1);
        EXPECT_EQ(result.value().statistics.edges, 8);
        EXPECT_DOUBLE_EQ(result.value().statistics.length_uncertainty, .001);
      }
    }
}
TEST(OpenSwStep, RejectsUnmappedTolerantBranchesAndInvalidVertexAgreement) {
  const auto fixture = test::TolerantToroidalBand();
  const auto model = ModelBuilder::Build(fixture.report);
  ASSERT_TRUE(model.ok());
  const auto bound = BindBodyGeometry(model.value(), NodeId{1}, 1e-7);
  ASSERT_TRUE(bound.ok());
  auto incomplete = bound.value();
  incomplete.faces.erase(incomplete.faces.begin());
  uint64_t remaining = 10000;
  const auto partial = internal::RecoverTolerantCircles(
      model.value(), incomplete, 1e-7, true, remaining);
  ASSERT_FALSE(partial.ok());
  EXPECT_EQ(partial.error().code, ErrorCode::kUnsupportedFormat);
  auto moved = bound.value();
  moved.vertices.front().position.x += .01;
  remaining = 10000;
  const auto displaced = internal::RecoverTolerantCircles(
      model.value(), moved, 1e-7, true, remaining);
  ASSERT_FALSE(displaced.ok());
  EXPECT_NE(displaced.error().message.find("vertex tolerance"),
            std::string::npos);
  auto truncated = bound.value();
  truncated.faces.front().loops.front().fins.front().end = .5;
  remaining = 10000;
  const auto domain = internal::RecoverTolerantCircles(model.value(), truncated,
                                                       1e-7, true, remaining);
  ASSERT_FALSE(domain.ok());
  EXPECT_NE(domain.error().message.find("full clamped spline domain"),
            std::string::npos);
}
TEST(OpenSwStep, EnforcesSourceTolerancePolicyAndWholeSplineCertificate) {
  auto options = Options();
  options.use_source_edge_tolerances = false;
  auto result = Export(test::TolerantToroidalBand(), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
  options.tolerance = .001;
  result = Export(test::TolerantToroidalBand(), options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  result = Export(test::TolerantToroidalBand(1e-6));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
  // Tolerance violations occur inside the Bezier spans: merely matching the
  // source endpoints and midpoints must not certify the complete edge.
  EXPECT_NE(result.error().message.find("exceeds the circular edge tolerance"),
            std::string::npos);
  options = Options();
  options.max_polygon_checks = 1;
  result = Export(test::TolerantToroidalBand(), options);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kResourceLimit);
  result = Export(test::TolerantToroidalBand(-1));
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
}
TEST(OpenSwStep, ExportsCircularSpunSurfacesWithCorrectNormals) {
  for (bool reverse_profile : {false, true})
    for (bool reverse_axis : {false, true}) {
      for (const auto& fixture :
           {test::SpunToroidalBand(test::ToroidalBand(), reverse_profile,
                                   reverse_axis),
            test::SpunToroidalBand(test::ToroidalBand(true, true),
                                   reverse_profile, reverse_axis),
            test::SpunToroidalBand(test::InwardToroidalBand(), reverse_profile,
                                   reverse_axis),
            test::RotateAndTranslate(test::SpunToroidalBand(
                test::ToroidalBand(), reverse_profile, reverse_axis))}) {
        const auto result = Export(fixture);
        ASSERT_TRUE(result.ok()) << result.error().message;
        EXPECT_NE(result.value().text.find("=TOROIDAL_SURFACE("),
                  std::string::npos);
        EXPECT_EQ(result.value().statistics.edges, 2);
        CheckReferences(result.value());
      }
    }
  const auto fixture = test::Serialize(test::SpunToroidalBand());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.solids, 1);
}
TEST(OpenSwStep, ExportsSphericalSpunCapsAcrossIndependentCutAxes) {
  for (const bool reverse : {false, true})
    for (const bool major : {false, true}) {
      const auto fixture = test::SpunSphericalCap(reverse, major);
      for (const auto& input : {fixture, test::RotateAndTranslate(fixture)}) {
        const auto result = Export(input);
        ASSERT_TRUE(result.ok()) << result.error().message;
        EXPECT_EQ(result.value().statistics.faces, 2);
        EXPECT_EQ(result.value().statistics.edges, 1);
        EXPECT_EQ(result.value().statistics.solids, 1);
        EXPECT_NE(result.value().text.find("=SPHERICAL_SURFACE("),
                  std::string::npos);
        EXPECT_EQ(result.value().text.find("=TOROIDAL_SURFACE("),
                  std::string::npos);
        CheckReferences(result.value());
      }
      const auto binary = test::Serialize(fixture);
      const auto parsed =
          ExportParasolid(binary.bytes, NodeId{1}, Options(), &binary.catalog);
      ASSERT_TRUE(parsed.ok()) << parsed.error().message;
    }
}
TEST(OpenSwStep, RejectsUncertifiedSphericalSpunSupports) {
  SpunSurfaceGeometry spun;
  spun.axis = {0, 1, 0};
  spun.start_parameter = 0;
  spun.end_parameter = std::numbers::pi;
  CircleGeometry circle{{}, {1, 0, 0}, {0, 1, 0}, 5};
  const auto exact = internal::RecognizeSpunSphere(spun, circle, 1e-7);
  ASSERT_TRUE(exact.ok()) << exact.error().message;
  EXPECT_TRUE(exact.value().same_normal);
  for (const int kind : {0, 1, 2, 3}) {
    auto s = spun;
    auto c = circle;
    if (kind == 0) s.end_parameter = 2 * std::numbers::pi;
    if (kind == 1) s.start_parameter.reset();
    if (kind == 2) c.center.x = .1;
    if (kind == 3) c.x_axis = {0, 0, 1};
    const auto rejected = internal::RecognizeSpunSphere(s, c, 1e-7);
    ASSERT_FALSE(rejected.ok());
    EXPECT_EQ(rejected.error().code, ErrorCode::kUnsupportedFormat);
  }
  EXPECT_FALSE(internal::RecognizeSpunSphere(spun, circle, 0).ok());
  auto near = circle;
  near.center.x = 1e-10;
  EXPECT_FALSE(internal::RecognizeSpunSphere(spun, near, 1e-12).ok());
}
TEST(OpenSwStep, RecognizesSpheresWithTheirCenterJustBesideTheAxis) {
  SpunSurfaceGeometry spun;
  spun.axis = {0, 1, 0};
  for (const double offset : {3e-8, -3e-8}) {
    // The arc is a little longer or shorter than half a turn.
    const CircleGeometry circle{{0, 0, offset}, {1, 0, 0}, {0, 1, 0}, 5};
    const double pole = -std::asin(offset / circle.radius);
    spun.start_parameter = pole;
    spun.end_parameter = std::numbers::pi - pole;
    const auto near = internal::RecognizeSpunSphere(spun, circle, 1e-7);
    ASSERT_TRUE(near.ok()) << near.error().message;
    EXPECT_TRUE(near.value().same_normal);
    EXPECT_EQ(near.value().geometry.center.z, 0);
    EXPECT_FALSE(internal::RecognizeSpunSphere(spun, circle, 2e-8).ok());
    // An arc that does not reach the axis leaves an opening, and one that goes
    // on is no sphere.
    spun.end_parameter = std::numbers::pi;
    EXPECT_FALSE(internal::RecognizeSpunSphere(spun, circle, 1e-7).ok());
    spun.end_parameter = 2 * std::numbers::pi + pole;
    EXPECT_FALSE(internal::RecognizeSpunSphere(spun, circle, 1e-7).ok());
  }
}
TEST(OpenSwStep, RecognizesSpunTorusFramesIndependentlyOfParameterPhase) {
  const auto canonical_model = ModelBuilder::Build(test::ToroidalBand().report);
  ASSERT_TRUE(canonical_model.ok());
  for (const bool reversed : {false, true}) {
    const auto fixture = test::SpunToroidalBand(test::ToroidalBand(), reversed);
    const auto model = ModelBuilder::Build(fixture.report);
    ASSERT_TRUE(model.ok());
    const auto& objects = model.value().geometry();
    const SpunSurfaceGeometry* spun = nullptr;
    const CircleGeometry* profile = nullptr;
    for (const auto& object : objects) {
      if (object.source.value == 702)
        spun = std::get_if<SpunSurfaceGeometry>(&object.payload);
      if (object.source.value == 9000)
        profile = std::get_if<CircleGeometry>(&object.payload);
    }
    ASSERT_NE(spun, nullptr);
    ASSERT_NE(profile, nullptr);
    const auto result = internal::RecognizeSpunTorus(*spun, *profile, 1e-7);
    ASSERT_TRUE(result.ok()) << result.error().message;
    const auto& torus = result.value().geometry;
    EXPECT_EQ(result.value().same_normal, !reversed);
    EXPECT_DOUBLE_EQ(torus.major_radius, 3);
    for (double u : {0., .7, 2.1, 4.8})
      for (double v : {0., .6, 3.2}) {
        const auto sample = EvaluateSurface(model.value(), NodeId{702}, u, v);
        ASSERT_TRUE(sample.ok());
        const auto inverse = InvertSurface(GeometryPayload{torus},
                                           sample.value().position, 1e-10);
        ASSERT_TRUE(inverse.ok()) << inverse.error().message;
        const auto n = EvaluateSurfaceNormal(model.value(), NodeId{702}, u, v);
        ASSERT_TRUE(n.ok());
        const auto canonical =
            EvaluateSurfaceNormal(canonical_model.value(), NodeId{702},
                                  inverse.value().u, inverse.value().v);
        ASSERT_TRUE(canonical.ok());
        EXPECT_NEAR(n.value().x, canonical.value().x, 1e-12);
        EXPECT_NEAR(n.value().y, canonical.value().y, 1e-12);
        EXPECT_NEAR(n.value().z, canonical.value().z, 1e-12);
      }
  }
}
TEST(OpenSwStep, RejectsNonmeridionalAndBoundedSpunProfiles) {
  SpunSurfaceGeometry spun;
  spun.axis = {0, 0, 1};
  CircleGeometry circle{{3, 0, 0}, {0, 1, 0}, {1, 0, 0}, 1};
  const auto require_unsupported = [&](const SpunSurfaceGeometry& s,
                                       const CircleGeometry& c) {
    const auto result = internal::RecognizeSpunTorus(s, c, 1e-7);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
  };
  spun.start_parameter = 0.;
  require_unsupported(spun, circle);
  spun.start_parameter.reset();
  spun.end_parameter = 7.;
  require_unsupported(spun, circle);
  spun.end_parameter.reset();
  auto bad = circle;
  bad.normal = {0, 0, 1};
  require_unsupported(spun, bad);
  bad = circle;
  bad.center = {3, 1, 0};
  require_unsupported(spun, bad);
  // The circle crosses the axis.
  bad = circle;
  bad.radius = 4;
  require_unsupported(spun, bad);
  auto axis = spun;
  axis.axis.z = 2;
  EXPECT_FALSE(internal::RecognizeSpunTorus(axis, circle, 1e-7).ok());
  EXPECT_FALSE(internal::RecognizeSpunTorus(spun, circle, 0).ok());
}
TEST(OpenSwStep, RecognizesSheetsOfSpunCirclesAtTheAxis) {
  constexpr double kPi = std::numbers::pi, kMajor = .5, kPhase = .7;
  const double half = std::acos(kMajor);
  SpunSurfaceGeometry spun;
  spun.axis = {0, 0, 1};
  for (const bool reversed : {false, true}) {
    // The centre is at the angle kPhase of the circle, seen from the axis.
    const Vector3 normal{0, reversed ? -1. : 1., 0};
    const auto circle = [&](double major) {
      return CircleGeometry{
          {major, 0, 0},
          normal,
          {std::cos(kPhase), 0, (reversed ? -1 : 1) * std::sin(kPhase)},
          1};
    };
    // The arc on the other side of the axis than the centre.
    spun.start_parameter = kPhase + kPi - half;
    spun.end_parameter = kPhase + kPi + half;
    const auto lemon = internal::RecognizeSpunTorus(spun, circle(kMajor), 1e-7);
    ASSERT_TRUE(lemon.ok()) << lemon.error().message;
    const auto& torus = lemon.value().geometry;
    EXPECT_TRUE(lemon.value().spindle);
    EXPECT_DOUBLE_EQ(torus.major_radius, -kMajor);
    EXPECT_DOUBLE_EQ(torus.minor_radius, 1);
    EXPECT_DOUBLE_EQ(torus.x_axis.x, -1);
    // The circle runs against the outer normal on this side.
    EXPECT_EQ(lemon.value().same_normal, reversed);
    for (const double part : {.1, .5, .8}) {
      const auto point = EvaluateCurve(
          GeometryPayload{circle(kMajor)},
          std::lerp(*spun.start_parameter, *spun.end_parameter, part));
      ASSERT_TRUE(point.ok());
      const auto& p = point.value().position;
      EXPECT_LT(p.x, 0);
      EXPECT_NEAR(std::hypot(std::hypot(p.x, p.y) + kMajor, p.z), 1, 1e-12);
    }
    // Shorter arcs and sheets thinner than the tolerance.
    *spun.end_parameter -= .1;
    EXPECT_FALSE(internal::RecognizeSpunTorus(spun, circle(kMajor), 1e-7).ok());
    const double thin = std::acos(1 - .5e-7);
    spun.start_parameter = kPhase + kPi - thin;
    spun.end_parameter = kPhase + kPi + thin;
    EXPECT_FALSE(
        internal::RecognizeSpunTorus(spun, circle(1 - .5e-7), 1e-7).ok());
    // Bounds a whole turn apart are no restriction, also if the circle touches
    // the axis.
    spun.start_parameter = -kPi;
    spun.end_parameter = kPi;
    for (const double major : {3., 1., 1 - .5e-7}) {
      const auto ring = internal::RecognizeSpunTorus(spun, circle(major), 1e-7);
      ASSERT_TRUE(ring.ok()) << ring.error().message;
      EXPECT_FALSE(ring.value().spindle);
      EXPECT_DOUBLE_EQ(ring.value().geometry.major_radius, major);
      EXPECT_EQ(ring.value().same_normal, !reversed);
    }
    EXPECT_FALSE(
        internal::RecognizeSpunTorus(spun, circle(1 - 2e-7), 1e-7).ok());
  }
}
TEST(OpenSwStep, PreservesSplitCircularTorusCutsAndSourceTopology) {
  for (const auto& fixture : {test::SplitToroidalBand(),
                              test::SpunToroidalBand(test::SplitToroidalBand()),
                              test::RotateAndTranslate(test::SpunToroidalBand(
                                  test::SplitToroidalBand()))}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 3);
    EXPECT_EQ(result.value().statistics.edges, 8);
    EXPECT_EQ(result.value().statistics.vertices, 8);
    EXPECT_EQ(result.value().statistics.solids, 1);
    CheckReferences(result.value());
  }
  auto options = Options();
  options.max_polygon_checks = 17;
  EXPECT_TRUE(Export(test::SplitToroidalBand(), options).ok());
  options.max_polygon_checks = 16;
  const auto limited = Export(test::SplitToroidalBand(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, RejectsUncertifiedSplitCircularCuts) {
  const double pi = std::numbers::pi;
  std::vector<internal::ConicBoundary> arcs{
      {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 3, 3, 0, pi, true},
      {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 3, 3, pi, 2 * pi, true}};
  uint64_t remaining = 2;
  auto result = internal::CombineCircularCut(arcs, 1e-7, remaining);
  ASSERT_TRUE(result.ok());
  EXPECT_EQ(remaining, 0);
  auto invalid = arcs;
  invalid[1].end = 0;
  remaining = 2;
  EXPECT_FALSE(internal::CombineCircularCut(invalid, 1e-7, remaining).ok());
  invalid = arcs;
  invalid[1].major_radius += 1e-5;
  remaining = 2;
  EXPECT_FALSE(internal::CombineCircularCut(invalid, 1e-7, remaining).ok());
  invalid = arcs;
  invalid[1].end = 1.5 * pi;
  remaining = 2;
  EXPECT_FALSE(internal::CombineCircularCut(invalid, 1e-7, remaining).ok());
  // Reversing a circle's normal and interval preserves its geometric direction.
  invalid = arcs;
  invalid[1].normal.z = -1;
  invalid[1].start = pi;
  invalid[1].end = 0;
  remaining = 2;
  EXPECT_TRUE(internal::CombineCircularCut(invalid, 1e-7, remaining).ok());
}
TEST(OpenSwStep, ExportsFullMeridianTorusSectorsInSourceWinding) {
  for (const bool major : {false, true})
    for (const bool solid : {false, true})
      for (const bool named : {false, true}) {
        const auto f = test::MeridianToroidalBand(solid, named, major);
        for (const auto& source : {f, test::RotateAndTranslate(f)}) {
          auto options = Options();
          options.max_polygon_checks = 1;
          const auto result = Export(source, options);
          ASSERT_TRUE(result.ok()) << result.error().message;
          EXPECT_EQ(result.value().statistics.faces, solid ? 3 : 1);
          EXPECT_EQ(result.value().statistics.edges, 2);
          EXPECT_EQ(result.value().statistics.solids, solid ? 1 : 0);
          CheckReferences(result.value());
        }
        const auto bytes = test::Serialize(f);
        ASSERT_TRUE(
            ExportParasolid(bytes.bytes, NodeId{1}, Options(), &bytes.catalog)
                .ok());
      }
}
TEST(OpenSwStep, ExportsEllipticRingSectors) {
  for (const double axial : {.5, 2.})
    for (const double offset : {0., .2, -.2})
      for (const bool reverse : {false, true})
        for (const bool major : {false, true})
          for (const bool solid : {false, true}) {
            SCOPED_TRACE(::testing::Message()
                         << axial << ' ' << offset << ' ' << reverse << ' '
                         << major << ' ' << solid);
            const auto f = test::EllipticRingSector(axial, offset, reverse,
                                                    major, solid);
            for (const auto& source : {f, test::RotateAndTranslate(f)}) {
              const auto result = Export(source);
              ASSERT_TRUE(result.ok()) << result.error().message;
              EXPECT_EQ(result.value().statistics.faces, solid ? 3 : 1);
              EXPECT_EQ(result.value().statistics.edges, 2);
              EXPECT_EQ(result.value().statistics.solids, solid ? 1 : 0);
              EXPECT_NE(result.value().text.find("=SURFACE_OF_REVOLUTION("),
                        std::string::npos);
              CheckReferences(result.value());
            }
          }
  // The face normal points into the material.
  auto wrong = test::EllipticRingSector(.5);
  test::Set(wrong, 702, "sense", '-');
  EXPECT_FALSE(Export(wrong).ok());
}
TEST(OpenSwStep, ExportsRingsOfCirclesBesideTheAxis) {
  for (const double offset : {.2, -.2})
    for (const bool reverse : {false, true})
      for (const bool major : {false, true}) {
        SCOPED_TRACE(::testing::Message()
                     << offset << ' ' << reverse << ' ' << major);
        auto f = test::EllipticRingSector(1, offset, reverse, major);
        // Store the ellipses with equal radii as circles.
        std::vector<openparasolid::DecodedNode> ellipses;
        for (const auto& node : f.report.nodes)
          if (node.node_type == 32) ellipses.push_back(node);
        ASSERT_EQ(ellipses.size(), 3u);
        for (const auto& node : ellipses) {
          test::RemoveNode(f, node.index);
          const auto copy = [&](std::size_t i, const char* name) {
            auto field = test::Numbers(name, {0, 0, 0}, FieldType::kVector);
            field.values = node.fields[i].values;
            return field;
          };
          f.Add(31, node.index,
                {copy(0, "center"), copy(1, "normal"), copy(2, "x_axis"),
                 test::Numbers("radius", {1}),
                 test::ByteValue("sense", '+', FieldType::kCharacter)});
        }
        for (const auto& source : {f, test::RotateAndTranslate(f)}) {
          const auto result = Export(source);
          ASSERT_TRUE(result.ok()) << result.error().message;
          EXPECT_EQ(result.value().statistics.faces, 3u);
          EXPECT_EQ(result.value().statistics.solids, 1u);
          EXPECT_NE(result.value().text.find("=SURFACE_OF_REVOLUTION("),
                    std::string::npos);
          EXPECT_EQ(result.value().text.find("=ELLIPSE("), std::string::npos);
          CheckReferences(result.value());
        }
        test::Set(f, 702, "sense", reverse ? '+' : '-');
        EXPECT_FALSE(Export(f).ok());
      }
}
TEST(OpenSwStep, RecognizesSpunCirclesBesideTheAxis) {
  SpunSurfaceGeometry spun;
  spun.axis = {0, 0, 1};
  // The reference direction of the circle does not matter.
  const CircleGeometry circle{
      {3, .2, 5}, {0, 1, 0}, {std::cos(.3), 0, std::sin(.3)}, 1};
  const auto ring = internal::RecognizeSpunCircle(spun, circle, 1e-7);
  ASSERT_TRUE(ring.ok()) << ring.error().message;
  EXPECT_DOUBLE_EQ(ring.value().torus.major_radius, 3);
  EXPECT_DOUBLE_EQ(ring.value().torus.minor_radius, 1);
  EXPECT_DOUBLE_EQ(ring.value().axial_radius, 1);
  EXPECT_DOUBLE_EQ(std::abs(ring.value().plane_offset), .2);
  const auto rejected = [&](auto change) {
    auto s = spun;
    auto c = circle;
    change(s, c);
    EXPECT_FALSE(internal::RecognizeSpunCircle(s, c, 1e-7).ok());
  };
  rejected([](auto& s, auto&) { s.start_parameter = 0; });
  rejected([](auto&, auto& c) { c.center.x = 1; });
  rejected([](auto&, auto& c) { c.radius = 0; });
  // The frame of the circle is checked although another one replaces it.
  rejected([](auto&, auto& c) { c.x_axis = {2, 0, 0}; });
  rejected([](auto&, auto& c) {
    c.normal = {0, std::cos(.1), std::sin(.1)};
    c.x_axis = {1, 0, 0};
  });
}
TEST(OpenSwStep, RecognizesAlignedSpunEllipsesOnly) {
  SpunSurfaceGeometry spun;
  spun.axis = {0, 0, 1};
  const EllipseGeometry ellipse{{3, .2, 5}, {0, 1, 0}, {1, 0, 0}, 1, .5};
  const auto ring = internal::RecognizeSpunEllipse(spun, ellipse, 1e-7);
  ASSERT_TRUE(ring.ok()) << ring.error().message;
  EXPECT_DOUBLE_EQ(ring.value().torus.major_radius, 3);
  EXPECT_DOUBLE_EQ(ring.value().torus.minor_radius, 1);
  EXPECT_DOUBLE_EQ(ring.value().axial_radius, .5);
  EXPECT_DOUBLE_EQ(std::abs(ring.value().plane_offset), .2);
  EXPECT_DOUBLE_EQ(ring.value().torus.center.z, 5);
  EXPECT_TRUE(ring.value().same_normal);
  EXPECT_DOUBLE_EQ(ring.value().step_axis.z, -1);
  const auto rejected = [&](auto change) {
    auto s = spun;
    auto e = ellipse;
    change(s, e);
    EXPECT_FALSE(internal::RecognizeSpunEllipse(s, e, 1e-7).ok());
  };
  rejected([](auto& s, auto&) { s.start_parameter = 0; });
  rejected([](auto& s, auto&) { s.end_parameter = 1; });
  rejected([](auto& s, auto&) { s.axis.z = 2; });
  rejected([](auto&, auto& e) { e.center.x = 1; });
  rejected([](auto&, auto& e) { e.normal = {0, 0, 1}; });
  rejected([](auto&, auto& e) {
    e.x_axis = {std::cos(.1), 0, std::sin(.1)};
  });
  rejected([](auto&, auto& e) {
    e.normal = {0, std::cos(.1), std::sin(.1)};
  });
  EXPECT_FALSE(internal::RecognizeSpunEllipse(spun, ellipse, 0).ok());
}
TEST(OpenSwStep, RejectsUncertifiedMeridianTorusCuts) {
  for (unsigned bad = 0; bad < 4; ++bad) {
    auto f = test::MeridianToroidalBand(false);
    for (auto& node : f.report.nodes) {
      if (bad == 0 && node.index == 702) node.fields[2].values = {1.};
      if (bad == 1 && node.index == 4001) node.fields[3].values = {1.001};
      if (bad == 2 && node.index == 4001)
        node.fields[0].values = {0., 3.001, 0.};
    }
    if (bad == 3) test::Set(f, 4001, "sense", '-');
    EXPECT_FALSE(Export(f).ok()) << bad;
  }
}
TEST(OpenSwStep, CertifiesMeridianSeparationBudgetAndTranslatedFlux) {
  constexpr double turn = 2 * std::numbers::pi;
  const TorusGeometry torus{{10, 20, 30}, {0, 0, 1}, 3, 1, {1, 0, 0}};
  const std::array<internal::ConicBoundary, 2> cuts{
      {{{13, 20, 30}, {0, 1, 0}, {1, 0, 0}, 1, 1, 0, turn, true},
       {{10, 23, 30}, {-1, 0, 0}, {0, 1, 0}, 1, 1, turn, 0, true}}};
  uint64_t checks = 1;
  const auto band =
      internal::ValidateTorusMeridians(cuts, torus, true, 1e-7, checks);
  ASSERT_TRUE(band.ok()) << band.error().message;
  EXPECT_EQ(checks, 0);
  const auto pi = std::numbers::pi_v<long double>;
  EXPECT_NEAR(band.value().span, pi / 2, 1e-15L);
  EXPECT_NEAR(internal::TorusMeridianVolume6(torus, band.value(), torus.center),
              9 * pi * pi, 1e-13L);
  EXPECT_NEAR(internal::TorusMeridianVolume6(torus, band.value(), {0, 0, 0}),
              9 * pi * pi + 60 * pi, 1e-12L);
  const auto limited =
      internal::ValidateTorusMeridians(cuts, torus, true, 1e-7, checks);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  for (int bad = 0; bad < 5; ++bad) {
    auto changed = cuts;
    if (bad == 0) {
      changed[1] = cuts[0];
      std::swap(changed[1].start, changed[1].end);
    }
    if (bad == 1) changed[1].start = std::numbers::pi;
    if (bad == 2) changed[1].normal = {0, 0, 1};
    if (bad == 3) changed[1].circle = false;
    if (bad == 4) {
      constexpr double angle = 1e-8;
      changed[1].center = {10 + 3 * std::cos(angle), 20 + 3 * std::sin(angle), 30};
      changed[1].normal = {-std::sin(angle), std::cos(angle), 0};
      changed[1].x_axis = {std::cos(angle), std::sin(angle), 0};
    }
    checks = 1;
    EXPECT_FALSE(
        internal::ValidateTorusMeridians(changed, torus, true, 1e-7, checks)
            .ok())
        << bad;
  }
  auto reversed = torus;
  reversed.axis.z = -1;
  checks = 1;
  const auto reversed_band =
      internal::ValidateTorusMeridians(cuts, reversed, true, 1e-7, checks);
  ASSERT_TRUE(reversed_band.ok()) << reversed_band.error().message;
  EXPECT_NEAR(reversed_band.value().span, pi / 2, 1e-15L);
  checks = 1;
  const auto complement =
      internal::ValidateTorusMeridians(cuts, torus, false, 1e-7, checks);
  ASSERT_TRUE(complement.ok()) << complement.error().message;
  EXPECT_NEAR(complement.value().span, 3 * pi / 2, 1e-15L);
}
TEST(OpenSwStep, HandlesToroidalCutOrderAndReversedAxes) {
  for (const auto& f :
       {test::ReversedToroidalBand(), test::ReversedToroidalBand(true),
        test::RotateAndTranslate(test::ToroidalBand())}) {
    const auto result = Export(f);
    ASSERT_TRUE(result.ok()) << result.error().message;
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ParsesToroidalSolidsThroughTheBinaryEntryPoint) {
  const auto fixture = test::Serialize(test::ToroidalBand(true, true));
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.solids, 1);
}
TEST(OpenSwStep, ChecksToroidalCutsWindingAndPositiveSheetRestrictions) {
  auto tilted = test::ToroidalBand(false);
  for (auto& node : tilted.report.nodes)
    if (node.index == 4001)
      node.fields[1].values = {0., std::sin(1e-6), std::cos(1e-6)};
  const auto tilt = Export(tilted);
  ASSERT_FALSE(tilt.ok());
  EXPECT_NE(tilt.error().message.find("tilted"), std::string::npos);
  auto coincident = test::ToroidalBand(false);
  for (auto& node : coincident.report.nodes)
    if (node.index == 4001) {
      node.fields[0].values = {0., 0., 0.};
      node.fields[3].values = {4.};
    }
  const auto cuts = Export(coincident);
  ASSERT_FALSE(cuts.ok());
  EXPECT_NE(cuts.error().message.find("coincide"), std::string::npos);
  auto winding = test::ToroidalBand(false);
  test::Set(winding, 4001, "sense", '-');
  const auto direction = Export(winding);
  ASSERT_FALSE(direction.ok());
  EXPECT_NE(direction.error().message.find("winding"), std::string::npos);
  for (const double major : {0.0625, 0.5, 1.}) {
    const auto result = Export(test::NonringToroidalBand(major, false));
    ASSERT_TRUE(result.ok()) << result.error().message;
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ExportsRegularSpindleAndHornBandsWithUnchangedTopology) {
  for (double major : {.0625, .5, 1.})
    for (bool named : {false, true}) {
      const auto fixture = test::NonringToroidalBand(major, true, named);
      for (const auto& source : {fixture, test::RotateAndTranslate(fixture)}) {
        const auto result = Export(source);
        ASSERT_TRUE(result.ok()) << result.error().message;
        EXPECT_EQ(result.value().statistics.faces, 3u);
        EXPECT_EQ(result.value().statistics.solids, 1u);
        EXPECT_NE(result.value().text.find("TOROIDAL_SURFACE"),
                  std::string::npos);
        const auto binary = test::Serialize(source);
        const auto parsed = ExportParasolid(binary.bytes, NodeId{1}, Options(),
                                            &binary.catalog);
        ASSERT_TRUE(parsed.ok()) << parsed.error().message;
        EXPECT_EQ(parsed.value().text, result.value().text);
      }
    }
}
TEST(OpenSwStep, ExportsApicesAndSphereCapsInsideSeveralEdges) {
  for (const bool sphere : {false, true}) {
    const auto fixture = test::PointedDisk(sphere);
    for (const auto& source : {fixture, test::RotateAndTranslate(fixture)}) {
      const auto result = Export(source);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, 2u);
      EXPECT_EQ(result.value().statistics.edges, 3u);
      EXPECT_EQ(result.value().statistics.solids, 1u);
      CheckReferences(result.value());
    }
    // The isolated vertex is not on the surface.
    EXPECT_FALSE(Export(test::PointedDisk(sphere, 1e-3)).ok());
  }
}
TEST(OpenSwStep, ExportsAccurateEdgesStoredOnSurfaces) {
  const auto fixture = test::SurfaceCurveSector();
  for (const auto& source : {fixture, test::RotateAndTranslate(fixture)}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 5u);
    EXPECT_EQ(result.value().statistics.solids, 1u);
    CheckReferences(result.value());
  }
  // The arcs leave their planes.
  EXPECT_FALSE(Export(test::SurfaceCurveSector(1e-3)).ok());
}
TEST(OpenSwStep, ExportsStraightSweepsAsPlanes) {
  const auto result = Export(test::SweptCube());
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 6u);
  EXPECT_EQ(result.value().statistics.solids, 1u);
  EXPECT_EQ(result.value().text.find("SURFACE_OF_LINEAR_EXTRUSION"),
            std::string::npos);
  CheckReferences(result.value());
  EXPECT_FALSE(Export(test::SweptCube(1e-3)).ok());
}
TEST(OpenSwStep, ExportsSweptEllipsesAsBSurfaces) {
  const auto tube = [](double major) {
    auto f = test::EllipticProfile(test::Cylinder());
    test::RemoveNode(f, 702);
    f.Add(32, 9000,
          {test::Numbers("center", {0, 0, .5}, FieldType::kVector),
           test::Numbers("normal", {0, 0, 1}, FieldType::kVector),
           test::Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           test::Numbers("major_radius", {major}),
           test::Numbers("minor_radius", {3}),
           test::ByteValue("sense", '+', FieldType::kCharacter)});
    f.Add(67, 702,
          {test::Pointer("section", 9000, 1008), test::Numbers("scale", {1}),
           test::Numbers("sweep", {0, 0, 1}, FieldType::kVector),
           test::ByteValue("sense", '+', FieldType::kCharacter)});
    return Export(f);
  };
  const auto result = tube(6);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 3u);
  EXPECT_EQ(result.value().statistics.solids, 1u);
  EXPECT_NE(result.value().text.find("RATIONAL_B_SPLINE_SURFACE"),
            std::string::npos);
  CheckReferences(result.value());
  // The edges leave the surface.
  EXPECT_FALSE(tube(6.001).ok());
}
TEST(OpenSwStep, ExportsObliquelySweptCirclesAsBSurfaces) {
  // A circle whose plane is tilted by 60 degrees to the ends of the tube.
  const auto tube = [](double radius) {
    auto f = test::EllipticProfile(test::Cylinder());
    test::RemoveNode(f, 702);
    f.Add(31, 9000,
          {test::Numbers("center", {0, 0, 1}, FieldType::kVector),
           test::Numbers("normal", {0, -std::sqrt(3.) / 2, .5},
                         FieldType::kVector),
           test::Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           test::Numbers("radius", {radius}),
           test::ByteValue("sense", '+', FieldType::kCharacter)});
    f.Add(67, 702,
          {test::Pointer("section", 9000, 1008), test::Numbers("scale", {1}),
           test::Numbers("sweep", {0, 0, 1}, FieldType::kVector),
           test::ByteValue("sense", '+', FieldType::kCharacter)});
    return Export(f);
  };
  const auto result = tube(6);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 3u);
  EXPECT_EQ(result.value().statistics.solids, 1u);
  EXPECT_NE(result.value().text.find("RATIONAL_B_SPLINE_SURFACE"),
            std::string::npos);
  CheckReferences(result.value());
  // The edges leave the surface.
  EXPECT_FALSE(tube(6.001).ok());
}
TEST(OpenSwStep, ExportsBarrelBandsAsInnerSheetsOfSpindleTori) {
  for (const bool named : {false, true}) {
    const auto fixture = test::NonringToroidalBand(-.5, true, named, false, .8);
    for (const auto& source : {fixture, test::RotateAndTranslate(fixture)}) {
      const auto result = Export(source);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, 3u);
      EXPECT_EQ(result.value().statistics.solids, 1u);
      // STEP does not allow a negative major radius.
      EXPECT_EQ(result.value().text.find("=TOROIDAL_SURFACE("),
                std::string::npos);
      EXPECT_NE(result.value().text.find("=DEGENERATE_TOROIDAL_SURFACE("),
                std::string::npos);
      EXPECT_NE(result.value().text.find(",0.5,1.,.F.)"), std::string::npos);
      CheckReferences(result.value());
    }
  }
  // The other part of the circle crosses the axis.
  const auto result =
      Export(test::NonringToroidalBand(-.5, false, false, true, .8));
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("axis"), std::string::npos);
}
TEST(OpenSwStep, RejectsIntervalsCrossingAnAxisEvenWhenBothCutsAreRegular) {
  for (double major : {.5, 1., 1. + .5e-7}) {
    const auto result =
        Export(test::NonringToroidalBand(major, false, false, true));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
    EXPECT_NE(result.error().message.find("axis"), std::string::npos);
  }
  const auto safe =
      Export(test::NonringToroidalBand(.5, false, false, false, 1.8));
  ASSERT_TRUE(safe.ok()) << safe.error().message;
  ASSERT_TRUE(
      Export(test::NonringToroidalBand(1. + 2e-7, false, false, true)).ok());
  auto options = Options();
  options.max_polygon_checks = 0;
  EXPECT_FALSE(Export(test::NonringToroidalBand(.5), options).ok());
}
TEST(OpenSwStep, BoundsToroidalCutComparisonsAcrossMixedSupportedFaces) {
  auto options = Options();
  options.max_polygon_checks = 4;
  const auto exact = Export(test::ToroidalTube(), options);
  ASSERT_TRUE(exact.ok()) << exact.error().message;
  EXPECT_EQ(exact.value().statistics.faces, 4);
  options.max_polygon_checks = 3;
  const auto limited = Export(test::ToroidalTube(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, RejectsInvertedToroidalSolidsUsingAnalyticVolume) {
  auto inverted = test::ToroidalBand();
  for (uint32_t i = 0; i < 3; ++i) {
    test::Set(inverted, 300 + i, "shell", 4);
    test::Set(inverted, 300 + i, "front_shell", 5);
  }
  test::Set(inverted, 4, "face", 300);
  test::Set(inverted, 4, "front_face", 0);
  test::Set(inverted, 5, "face", 0);
  test::Set(inverted, 5, "front_face", 300);
  const auto result = Export(inverted);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("signed volume"), std::string::npos);
  for (const auto& f :
       {test::InwardToroidalBand(), test::ToroidalProfileBand(false),
        test::ToroidalProfileBand(true)}) {
    const auto sheet = Export(f);
    ASSERT_TRUE(sheet.ok()) << sheet.error().message;
  }
}
TEST(OpenSwStep, ExportsRingSectorsWithASplineSide) {
  // The side from (0, 3) to (0, 1) bends into the sector, or beyond its outer
  // arc.
  for (const double bend : {.4, 6.}) {
    auto f = test::AnnularSector();
    uint32_t curve = 0;
    for (const auto& node : f.report.nodes) {
      if (node.node_type != 16) continue;
      const auto fin = test::PointerValue(f, node.index, "halfedge"),
                 other = test::PointerValue(f, fin, "other");
      if (test::PointerValue(f, other, "vertex") == 201 &&
          test::PointerValue(f, fin, "vertex") == 202)
        curve = test::PointerValue(f, node.index, "curve");
    }
    ASSERT_NE(curve, 0u);
    test::RemoveNode(f, curve);
    const auto donor = test::QuadraticSplineFace();
    for (const auto& node : donor.report.nodes)
      if (node.index == 4001 || (node.index >= 8000 && node.index <= 8003)) {
        auto fields = std::vector<test::ModelField>{};
        const auto& names =
            donor.report.schemas[node.schema_index].definition.fields;
        for (std::size_t i = 0; i < names.size(); ++i)
          fields.push_back({names[i], node.fields[i].values});
        if (node.index == 8001)
          fields[0].values = {0., 3., 0., bend, 2., 0., 0., 1., 0.};
        f.Add(node.node_type, node.index == 4001 ? curve : node.index,
              std::move(fields));
      }
    const auto result = Export(f);
    EXPECT_EQ(result.ok(), bend < 1)
        << (result.ok() ? "" : result.error().message);
    if (result.ok())
      EXPECT_NE(result.value().text.find("B_SPLINE_CURVE"), std::string::npos);
  }
}
TEST(OpenSwStep, ExportsExactAnnularSectorsAndClosedRingSectors) {
  for (const double span :
       {std::numbers::pi / 2, std::numbers::pi, 1.5 * std::numbers::pi})
    for (const bool inward : {false, true}) {
      const auto result = Export(test::AnnularSector(span, inward));
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, 1);
      EXPECT_EQ(result.value().statistics.edges, 4);
      CheckReferences(result.value());
    }
  for (const auto& fixture :
       {test::Stadium(), test::AnnularSectorSolid(),
        test::AnnularSectorSolid(1.5 * std::numbers::pi),
        test::PhaseShiftedAnnularSector(),
        test::RotateAndTranslate(test::AnnularSector()),
        test::RotateAndTranslate(test::AnnularSectorSolid())}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
  }
}
TEST(OpenSwStep, BoundsAnnularChecksAndRejectsInconsistentRadialGeometry) {
  auto options = Options();
  options.max_polygon_checks = 5;
  ASSERT_TRUE(Export(test::AnnularSector(), options).ok());
  options.max_polygon_checks = 4;
  // Two nonconcentric, positively curved stadium arcs retain convex support.
  ASSERT_TRUE(Export(test::Stadium(), options).ok());
  const auto limited = Export(test::AnnularSector(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  // Other shapes with the same kinds of edges need the general proof.
  for (const auto& [phase, shift] : {std::pair{0., .2}, std::pair{.1, 0.}}) {
    const auto other =
        Export(test::AnnularSector(std::numbers::pi / 2, false, phase, shift));
    ASSERT_TRUE(other.ok()) << other.error().message;
    EXPECT_EQ(other.value().statistics.faces, 1u);
  }
  // The arcs cross.
  EXPECT_FALSE(
      Export(test::AnnularSector(std::numbers::pi / 2, false, 0, 2.5)).ok());
  EXPECT_TRUE(Export(test::ConcaveArcFace()).ok());
  EXPECT_FALSE(Export(test::AnnularSector(1.5e-7)).ok());
  EXPECT_FALSE(
      Export(test::AnnularSector(std::numbers::pi / 2, false, 0, 0, 3 - 1e-7))
          .ok());
}
// The face between a circle and its tangent, from this height above the point
// where they touch.
test::ModelFixture WedgeAtATangent(double height) {
  constexpr double kTop = .5;
  auto f = test::Polyhedron({{std::sqrt(1 - height * height), height, 0},
                             {1, height, 0},
                             {1, kTop, 0},
                             {std::sqrt(1 - kTop * kTop), kTop, 0}},
                            {{0, 1, 2, 3}});
  test::Set(f, 300, "sense", '+');
  for (auto& node : f.report.nodes)
    if (node.index == 700) {
      node.fields[0].values = {0., 0., 0.};
      node.fields[1].values = {0., 0., 1.};
      node.fields[2].values = {1., 0., 0.};
    }
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = test::PointerValue(f, node.index, "halfedge"),
               other = test::PointerValue(f, fin, "other");
    if (test::PointerValue(f, other, "vertex") != 200 ||
        test::PointerValue(f, fin, "vertex") != 203)
      continue;
    test::CircleBasis(f, test::PointerValue(f, node.index, "curve"), {0, 0, 0});
    break;
  }
  return f;
}
TEST(OpenSwStep, ExportsFacesWithAReversedArcAndAShortEdge) {
  // The shortest edge is 45 nm long, less than the tolerance of 100 nm.
  for (const double height : {.1, 3e-4}) {
    const auto result = Export(WedgeAtATangent(height));
    ASSERT_TRUE(result.ok()) << height << ": " << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1u);
    EXPECT_EQ(result.value().statistics.edges, 4u);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, PreservesAnnularSourceSenseAndRejectsInvertedSolids) {
  auto negative = test::AnnularSector();
  test::Set(negative, 300, "sense", '-');
  for (auto& node : negative.report.nodes)
    if (node.index == 700) node.fields[1].values = {0., 0., -1.};
  ASSERT_TRUE(Export(negative).ok());
  auto inverted = test::AnnularSectorSolid();
  for (uint32_t i = 0; i < 6; ++i) {
    test::Set(inverted, 300 + i, "shell", 4);
    test::Set(inverted, 300 + i, "front_shell", 5);
  }
  test::Set(inverted, 4, "face", 300);
  test::Set(inverted, 4, "front_face", 0);
  test::Set(inverted, 5, "face", 0);
  test::Set(inverted, 5, "front_face", 300);
  const auto result = Export(inverted);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("signed volume"), std::string::npos);
}
TEST(OpenSwStep, IntegratesAnnularSourceCurveAreasInTranslatedFrames) {
  for (const double span : {std::numbers::pi / 2, 1.5 * std::numbers::pi})
    for (const Vector3 shift : {Vector3{}, Vector3{1e6, -2e6, 3e6}}) {
      const auto c = std::cos(span), s = std::sin(span);
      const std::array<GeometryPayload, 4> geometry{
          CircleGeometry{shift, {0, 0, 1}, {1, 0, 0}, 3},
          LineGeometry{{shift.x + 3 * c, shift.y + 3 * s, shift.z},
                       {-c, -s, 0}},
          CircleGeometry{shift, {0, 0, 1}, {1, 0, 0}, 1},
          LineGeometry{{shift.x + 1, shift.y, shift.z}, {1, 0, 0}}};
      const std::array<internal::PlanarCurve, 4> curves{
          {{&geometry[0], 0, span},
           {&geometry[1], 0, 2},
           {&geometry[2], span, 0},
           {&geometry[3], 0, 2}}};
      uint64_t remaining = 5;
      const auto result = internal::ValidateAnnularSector(
          curves, {shift, {0, 0, -1}, {1, 0, 0}}, false, 1e-7, remaining);
      ASSERT_TRUE(result.ok()) << result.error().message;
      // Independent sector formula: (outer_radius^2-inner_radius^2)*span/2.
      EXPECT_NEAR(result.value().area, 4 * span, 1e-9);
      EXPECT_EQ(remaining, 0);
    }
}
TEST(OpenSwStep, ParsesAnnularSectorsThroughBinaryEntryPoint) {
  const auto fixture = test::Serialize(test::AnnularSectorSolid());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.solids, 1);
  EXPECT_EQ(result.value().statistics.faces, 6);
}
TEST(OpenSwStep, ExportsObliqueAndSteppedCylinderBandsAsCompleteBodies) {
  for (const bool seams : {false, true})
    for (const auto slopes : {std::pair{.2, 0.}, std::pair{-.2, .15}}) {
      const auto f = test::ObliqueCylinder(slopes.first, slopes.second, seams);
      for (const auto& source : {f, test::RotateAndTranslate(f)}) {
        const auto result = Export(source);
        ASSERT_TRUE(result.ok()) << result.error().message;
        EXPECT_EQ(result.value().statistics.solids, 1);
        EXPECT_EQ(result.value().statistics.faces, 3);
        EXPECT_EQ(result.value().statistics.edges, 2);
      }
    }
  for (const auto& f :
       {test::SteppedCylinderBand(),
        test::RotateAndTranslate(test::SteppedCylinderBand())}) {
    const auto result = Export(f);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.solids, 1);
    EXPECT_EQ(result.value().statistics.faces, 5);
    EXPECT_EQ(result.value().statistics.edges, 12);
    EXPECT_EQ(result.value().statistics.vertices, 10);
    CheckReferences(result.value());
  }
  const auto bytes = test::Serialize(test::SteppedCylinderBand());
  const auto parsed =
      ExportParasolid(bytes.bytes, NodeId{1}, Options(), &bytes.catalog);
  ASSERT_TRUE(parsed.ok()) << parsed.error().message;
  EXPECT_EQ(parsed.value().statistics.solids, 1);
}
TEST(OpenSwStep, IntegratesProfiledCylinderBandsWithTransverseOriginTerms) {
  const auto fixture = test::SteppedCylinderBand();
  const auto model = ModelBuilder::Build(fixture.report);
  ASSERT_TRUE(model.ok());
  const auto binding =
      BindBodyGeometry(model.value(), NodeId{1}, Options().tolerance);
  ASSERT_TRUE(binding.ok()) << binding.error().message;
  std::vector<std::vector<internal::PlanarCurve>> loops;
  for (const auto& face : binding.value().faces)
    if (face.face.value == 304)
      for (const auto& loop : face.loops) {
        std::vector<internal::PlanarCurve> curves;
        for (const auto& fin : loop.fins) {
          const auto* node = model.value().FindNode(fin.curve);
          curves.push_back({&model.value().geometry()[*node->geometry].payload,
                            fin.start, fin.end});
        }
        loops.push_back(std::move(curves));
      }
  CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 1, {1, 0, 0}};
  uint64_t remaining = 11;
  const auto band =
      internal::ValidateCylinderBand(loops, cylinder, true, 1e-7, remaining);
  ASSERT_TRUE(band.ok()) << band.error().message;
  EXPECT_EQ(remaining, 0);
  EXPECT_NEAR(band.value().height_integral, 5.5 * std::numbers::pi, 1e-12);
  EXPECT_NEAR(band.value().radial_integral[0], -.2 * std::numbers::pi, 1e-12);
  EXPECT_NEAR(band.value().radial_integral[1], 1, 1e-12);
  EXPECT_NEAR(internal::CylinderBandVolume6(cylinder, band.value(), {}),
              11 * std::numbers::pi, 1e-12);
  EXPECT_NEAR(internal::CylinderBandVolume6(cylinder, band.value(), {1, 2, 3}),
              11.4 * std::numbers::pi - 4, 1e-12);
  remaining = 10;
  const auto limited =
      internal::ValidateCylinderBand(loops, cylinder, true, 1e-7, remaining);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, PreservesProfiledCylinderAxisSenseAndRejectsAmbiguousRanges) {
  auto reverse = test::ObliqueCylinder();
  for (auto& node : reverse.report.nodes)
    if (node.index == 702) node.fields[1].values = {0., 0., -1.};
  ASSERT_TRUE(Export(reverse).ok());
  auto inward = test::ObliqueCylinder(.2, 0, false, true);
  test::Set(inward, 302, "sense", '-');
  for (const auto ids : {std::pair{1000u, 1001u}, std::pair{1003u, 1002u}}) {
    const auto loop = test::PointerValue(inward, ids.first, "loop");
    test::Set(inward, ids.first, "loop", 0);
    test::Set(inward, ids.first, "forward", 0);
    test::Set(inward, ids.first, "backward", 0);
    test::Set(inward, ids.second, "loop", loop);
    test::Set(inward, ids.second, "forward", ids.second);
    test::Set(inward, ids.second, "backward", ids.second);
    test::Set(inward, loop, "halfedge", ids.second);
  }
  const auto sheet = Export(inward);
  ASSERT_TRUE(sheet.ok()) << sheet.error().message;
  EXPECT_EQ(sheet.value().statistics.solids, 0);
  // Parallel oblique cuts whose heights overlap need the general region check.
  const auto parallel = Export(test::ObliqueCylinder(.6, .6));
  ASSERT_TRUE(parallel.ok()) << parallel.error().message;
  EXPECT_EQ(parallel.value().statistics.solids, 1);
  // These cuts cross.
  EXPECT_FALSE(Export(test::ObliqueCylinder(.6, -.6)).ok());
  auto options = Options();
  options.max_polygon_checks = 3;
  ASSERT_TRUE(Export(test::ObliqueCylinder(), options).ok());
  options.max_polygon_checks = 2;
  const auto limited = Export(test::ObliqueCylinder(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, RejectsNoncylindricalProfilesBeforeEmittingPartialOutput) {
  const GeometryPayload bad =
      EllipseGeometry{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, 2, 1};
  const GeometryPayload top =
      CircleGeometry{{0, 0, 3}, {0, 0, 1}, {1, 0, 0}, 1};
  std::vector<std::vector<internal::PlanarCurve>> loops{
      {{&bad, 0, 2 * std::numbers::pi}}, {{&top, 2 * std::numbers::pi, 0}}};
  uint64_t remaining = 10;
  const auto wrong = internal::ValidateCylinderBand(
      loops, {{0, 0, 0}, {0, 0, 1}, 1, {1, 0, 0}}, true, 1e-7, remaining);
  ASSERT_FALSE(wrong.ok());
  EXPECT_EQ(wrong.error().code, ErrorCode::kInvalidRecord);
  EXPECT_NE(wrong.error().message.find("project to the cylinder circle"),
            std::string::npos);
  const GeometryPayload foreign = IntersectionCurveGeometry{};
  loops[0][0] = {&foreign, 0, 1};
  remaining = 10;
  const auto unsupported = internal::ValidateCylinderBand(
      loops, {{0, 0, 0}, {0, 0, 1}, 1, {1, 0, 0}}, true, 1e-7, remaining);
  ASSERT_FALSE(unsupported.ok());
  EXPECT_EQ(unsupported.error().code, ErrorCode::kUnsupportedFormat);
  loops[0] = {{&top, 0, std::numbers::pi}, {&top, std::numbers::pi, 0}};
  remaining = 10;
  const auto fold = internal::ValidateCylinderBand(
      loops, {{0, 0, 0}, {0, 0, 1}, 1, {1, 0, 0}}, true, 1e-7, remaining);
  ASSERT_FALSE(fold.ok());
  EXPECT_NE(fold.error().message.find("not monotone"), std::string::npos);
}
TEST(OpenSwStep, ExportsCertifiedConcaveMinorArcContoursWithExactSourceArea) {
  for (const auto& f :
       {test::ConcaveMinorArcFace(), test::ConcaveMinorArcFace(1.79),
        test::RotateAndTranslate(test::ConcaveMinorArcFace())}) {
    const auto result = Export(f);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
    EXPECT_EQ(result.value().statistics.edges, 8);
    EXPECT_NE(result.value().text.find("CIRCLE("), std::string::npos);
  }
  auto options = Options();
  options.max_polygon_checks = 48;
  ASSERT_TRUE(Export(test::ConcaveMinorArcFace(), options).ok());
  options.max_polygon_checks = 47;
  const auto limited = Export(test::ConcaveMinorArcFace(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  ASSERT_TRUE(Export(test::ConcaveMinorArcFace(1.8)).ok());
  for (const double bottom : {1.95}) {
    const auto rejected = Export(test::ConcaveMinorArcFace(bottom));
    ASSERT_FALSE(rejected.ok());
    EXPECT_EQ(rejected.error().code, ErrorCode::kUnsupportedFormat);
    EXPECT_NE(rejected.error().message.find("certificate"), std::string::npos);
  }
  const auto cones = Export(test::ConcaveMinorArcFace(0, 1));
  ASSERT_TRUE(cones.ok()) << cones.error().message;
}
TEST(OpenSwStep, ExportsNarrowFacesNextToInaccurateEdges) {
  constexpr double kCoarse = .1, kFine = .03, kHeight = .15, kRadius = 100;
  // A flat triangle, narrower than the coarse tolerance allows. One of its
  // edges is an arc that bends inwards.
  auto f =
      test::PlanarFace({{0, 0, 0}, {4, 0, 0}, {2, kHeight, 0}}, {{0, 1, 2}});
  const double chord = std::hypot(2, kHeight);
  const double offset = std::sqrt(kRadius * kRadius - chord * chord / 4);
  test::CircleBasis(
      f, 4001,
      {3 + offset * kHeight / chord, kHeight / 2 + offset * 2 / chord, 0},
      kRadius, '-');
  auto options = Options();
  options.use_source_edge_tolerances = true;
  options.tolerance = kCoarse;
  const auto shape = [&](double fine_tolerance) {
    const auto model = ModelBuilder::Build(f.report);
    return internal::ExportShape(model.value(), NodeId{1}, options,
                                 fine_tolerance);
  };
  const auto coarse = shape(0);
  ASSERT_FALSE(coarse.ok());
  EXPECT_NE(coarse.error().message.find("area is degenerate"),
            std::string::npos)
      << coarse.error().message;
  const auto narrow = shape(kFine);
  ASSERT_TRUE(narrow.ok()) << narrow.error().message;
  EXPECT_EQ(narrow.value().statistics.faces, 1);
  // Too narrow for both of them.
  EXPECT_FALSE(shape(.08).ok());
  // A vertex beside its edges needs the tolerance that one of them stores.
  options.tolerance = kFine;
  for (auto& node : f.report.nodes)
    if (node.index == 500) node.fields[0].values[2] = .09;
  const auto retried = [&] {
    const auto model = ModelBuilder::Build(f.report);
    return internal::ExportShapeWithRetries(model.value(), NodeId{1}, options,
                                            0);
  };
  EXPECT_FALSE(retried().ok());
  for (auto& node : f.report.nodes) {
    if (node.index != 100) continue;
    std::vector<test::ModelField> fields;
    const auto& definitions =
        f.report.schemas[node.schema_index].definition.fields;
    for (std::size_t i = 0; i < node.fields.size(); ++i)
      fields.push_back({definitions[i], node.fields[i].values});
    fields.push_back(test::Numbers("tolerance", {kCoarse}));
    test::RemoveNode(f, 100);
    f.Add(16, 100, std::move(fields));
    break;
  }
  const auto result = retried();
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_GE(result.value().uncertainty, kCoarse);
}
TEST(OpenSwStep, ExportsCurvesThatMissTheirVertexToOppositeSides) {
  constexpr double kTolerance = .01;
  const auto exported = [&](double height) {
    auto f = test::PlanarFace({{0, 0, 0}, {4, 0, 0}, {2, 3, 0}}, {{0, 1, 2}});
    // Two lines run above and below the plane of the face.
    for (auto& node : f.report.nodes) {
      if (node.index == 4000) node.fields[0].values[2] = height;
      if (node.index == 4001) node.fields[0].values[2] = -height;
    }
    auto options = Options();
    options.tolerance = kTolerance;
    options.use_source_edge_tolerances = true;
    const auto model = ModelBuilder::Build(f.report);
    EXPECT_FALSE(internal::ExportShape(model.value(), NodeId{1}, options).ok());
    return internal::ExportShapeWithRetries(model.value(), NodeId{1}, options,
                                            0);
  };
  const auto near = exported(.8 * kTolerance);
  ASSERT_TRUE(near.ok()) << near.error().message;
  EXPECT_EQ(near.value().statistics.faces, 1);
  EXPECT_FALSE(exported(1.2 * kTolerance).ok());
}
TEST(OpenSwStep, ExportsEllipsesAndNotchedHolesInPolygons) {
  const auto square = [] {
    return test::PlanarFace({{-8, -8, 0},
                             {8, -8, 0},
                             {8, 8, 0},
                             {-8, 8, 0},
                             // An arc bends into this hole.
                             {-3, -3, 0},
                             {-3, 3, 0},
                             {3, 3, 0},
                             {3, -3, 0}},
                            {{0, 1, 2, 3}, {4, 5, 6, 7}});
  };
  for (const double radius : {5., 3.05}) {
    auto f = square();
    const double height = std::sqrt(radius * radius - 9);
    // The last edge runs against the loop.
    test::CircleBasis(f, 4007, {0, -3 - height, 0}, radius, '-');
    const auto result = Export(f);
    ASSERT_TRUE(result.ok()) << radius << ": " << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
    EXPECT_EQ(result.value().statistics.edges, 8);
    CheckReferences(result.value());
  }
  for (const double x : {5.5, 7.}) {
    // The second ellipse crosses the outer loop.
    test::ConicLoopSpec hole;
    hole.ellipse = true;
    hole.reverse_curve = true;
    hole.center = {x, 0, 0};
    hole.major = 2;
    auto f = square();
    test::AppendFaceLoops(f, test::ConicSheet({hole}), 300, true, 10000);
    const auto result = Export(f);
    EXPECT_EQ(result.ok(), x < 6)
        << (result.ok() ? "" : result.error().message);
  }
}
TEST(OpenSwStep, ExportsArchesWhoseChordsCrossOtherEdges) {
  // The chord of the outer arc crosses both legs.
  for (const double top : {.2, 7.4}) {
    auto f = test::PlanarFace({{7.5, .1, 0},
                               {-7.5, .1, 0},
                               {-7.5, -1, 0},
                               {-7, -1, 0},
                               {-7, .2, 0},
                               {7, .2, 0},
                               {7, -1, 0},
                               {7.5, -1, 0}},
                              {{0, 1, 2, 3, 4, 5, 6, 7}});
    test::CircleBasis(f, 4000, {}, std::hypot(7.5, .1));
    // The other inner arc rises above the outer one.
    const double center = top < 1 ? 0 : 1.2;
    test::CircleBasis(f, 4004, {0, center, 0}, std::hypot(7., .2 - center),
                      '-');
    const auto result = Export(f);
    EXPECT_EQ(result.ok(), center == 0)
        << (result.ok() ? "" : result.error().message);
  }
}
TEST(OpenSwStep, ExportsOuterLoopsOfInwardArcsAroundCurvedHoles) {
  // Every arc of the outer loop bends inwards, like the arcs of a hole.
  auto f = test::PlanarFace(
      {{-8, -8, 0}, {8, -8, 0}, {8, 8, 0}, {-8, 8, 0}}, {{0, 1, 2, 3}});
  constexpr double height = 20;
  const double radius = std::hypot(8., height);
  const std::array<Vector3, 4> centers{{{0, -8 - height, 0},
                                        {8 + height, 0, 0},
                                        {0, 8 + height, 0},
                                        {-8 - height, 0, 0}}};
  for (uint32_t i = 0; i < 4; ++i)
    // The last edge runs against the loop.
    test::CircleBasis(f, 4000 + i, centers[i], radius, i == 3 ? '+' : '-');
  test::AppendFaceLoops(
      f, test::TranslateProfile(test::RoundedRectangle(true), {-2, -1.5, 0}),
      300, true, 10000);
  for (const auto& fixture : {f, test::RotateAndTranslate(f)}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
    EXPECT_EQ(result.value().statistics.edges, 12);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ExportsEllipticCurvedHolesWithOriginalFramesAndMixedLoops) {
  for (const bool mixed : {false, true})
    for (const bool circular_outer : {false, true})
      for (const bool rotated : {false, true}) {
        SCOPED_TRACE(::testing::Message()
                     << "mixed=" << mixed << " circular_outer="
                     << circular_outer << " rotated=" << rotated);
        const auto f =
            test::EllipticRoundedHole(mixed, circular_outer, rotated);
        const auto model = ModelBuilder::Build(f.report);
        ASSERT_TRUE(model.ok());
        const auto binding =
            BindBodyGeometry(model.value(), NodeId{1}, Options().tolerance);
        ASSERT_TRUE(binding.ok()) << binding.error().message;
        auto precise = Options();
        for (const auto& face : binding.value().faces)
          for (const auto& loop : face.loops)
            for (const auto& fin : loop.fins)
              precise.fin_intervals.push_back(
                  {fin.use.fin, fin.start, fin.end});
        // Keep the same source intervals after a world transform. Re-inferring
        // near-tangent endpoints at large coordinates can be ambiguous.
        for (const bool transformed : {false, true}) {
          const auto result = transformed
                                  ? Export(test::RotateAndTranslate(f), precise)
                                  : Export(f);
          ASSERT_TRUE(result.ok()) << result.error().message;
          EXPECT_EQ(result.value().statistics.faces, 1);
          EXPECT_EQ(result.value().statistics.edges,
                    (circular_outer ? 1 : 4) + 8 + (mixed ? 5 : 0));
          EXPECT_NE(result.value().text.find("ELLIPSE("), std::string::npos);
          CheckReferences(result.value());
        }
      }
  const auto disk = Export(test::EllipticDiskHole());
  ASSERT_TRUE(disk.ok()) << disk.error().message;
  EXPECT_EQ(disk.value().statistics.edges, 8);
}
TEST(OpenSwStep, PreservesEllipticHoleMajorArcsSeamsAndEccentricity) {
  for (const bool major : {false, true})
    for (const bool rotated : {false, true})
      for (const double stretch : {2., 100.}) {
        const auto result =
            Export(test::EllipticSegmentHole(major, rotated, stretch));
        ASSERT_TRUE(result.ok()) << result.error().message;
        EXPECT_EQ(result.value().statistics.edges, 6);
        EXPECT_EQ(result.value().statistics.vertices, 6);
      }
  const auto fixture =
      test::Serialize(test::EllipticRoundedHole(true, true, true));
  const auto parsed =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(parsed.ok()) << parsed.error().message;
  EXPECT_EQ(parsed.value().statistics.edges, 14);
}
TEST(OpenSwStep, ChecksCompleteEllipseHoleExtremaAndConservativeSeparation) {
  // These endpoints fit, but the major elliptic arc extends to x=-2, y=-1.
  auto escaped = test::PlanarFace(
      {{-.1, -.1, 0}, {2.1, -.1, 0}, {2.1, 1.1, 0}, {-.1, 1.1, 0}},
      {{0, 1, 2, 3}});
  test::AppendFaceLoops(
      escaped,
      test::ClockwiseHole(test::EllipticProfile(test::MajorCircularSegment())),
      300, false, 10000);
  const auto outside = Export(escaped);
  ASSERT_FALSE(outside.ok());
  EXPECT_EQ(outside.error().code, ErrorCode::kUnsupportedFormat);
  EXPECT_NE(outside.error().message.find("envelopes cannot certify"),
            std::string::npos);
  // The 2x1 ellipse lies inside this circle, but its rectangle does not.
  test::ConicLoopSpec circle;
  circle.major = 2.1;
  auto close = test::ConicSheet({circle});
  test::AppendFaceLoops(
      close, test::ClockwiseHole(test::EllipticProfile(test::SplitCircle())),
      300, false, 10000);
  const auto certified = Export(close);
  ASSERT_TRUE(certified.ok()) << certified.error().message;
  EXPECT_EQ(certified.value().statistics.edges, 5);
}
TEST(OpenSwStep, RetainsEllipseHoleProfileValidationAndWorkLimits) {
  auto options = Options();
  options.max_polygon_checks = 30;
  const auto fixture = test::EllipticSegmentHole();
  ASSERT_TRUE(Export(fixture, options).ok());
  options.max_polygon_checks = 29;
  const auto limited = Export(fixture, options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  auto tilted = fixture;
  for (auto& node : tilted.report.nodes)
    if (node.node_type == 32)
      node.fields[1].values = {0., std::sin(1e-5), std::cos(1e-5)};
  const auto outside = Export(tilted);
  ASSERT_FALSE(outside.ok());
  EXPECT_EQ(outside.error().code, ErrorCode::kInvalidRecord);
  auto unordered = fixture;
  for (auto& node : unordered.report.nodes)
    if (node.node_type == 32) node.fields[3].values = {.5};
  ASSERT_FALSE(Export(unordered).ok());
  auto nonconvex = test::PlanarFace(
      {{-10, -10, 0}, {10, -10, 0}, {10, 10, 0}, {-10, 10, 0}}, {{0, 1, 2, 3}});
  test::AppendFaceLoops(
      nonconvex,
      test::ClockwiseHole(test::EllipticProfile(test::ConcaveArcFace())), 300,
      false, 10000);
  const auto rejected = Export(nonconvex);
  ASSERT_TRUE(rejected.ok()) << rejected.error().message;
}
TEST(OpenSwStep, ExportsCompleteToroidalFacesWithoutInventingSourceBounds) {
  for (const bool solid : {false, true}) {
    const auto f = test::CompleteTorus(solid);
    for (const auto& source : {f, test::RotateAndTranslate(f)}) {
      auto options = Options();
      options.max_polygon_checks = 1;
      const auto result = Export(source, options);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, 1);
      EXPECT_EQ(result.value().statistics.edges, 0);
      EXPECT_EQ(result.value().statistics.vertices, 0);
      EXPECT_EQ(result.value().statistics.solids, solid ? 1 : 0);
      EXPECT_NE(result.value().text.find("TOROIDAL_SURFACE("),
                std::string::npos);
      EXPECT_EQ(result.value().text.find("EDGE_LOOP("), std::string::npos);
      CheckReferences(result.value());
    }
    const auto bytes = test::Serialize(f);
    const auto binary =
        ExportParasolid(bytes.bytes, NodeId{1}, Options(), &bytes.catalog);
    ASSERT_TRUE(binary.ok()) << binary.error().message;
  }
  ASSERT_TRUE(Export(test::CompleteTorus(false, true)).ok());
  ASSERT_FALSE(Export(test::CompleteTorus(true, true)).ok());
  for (const double radius : {.5, 1., 1. + 1e-8}) {
    auto invalid = test::CompleteTorus();
    for (auto& node : invalid.report.nodes)
      if (node.index == 702) node.fields[2].values = {radius};
    const auto rejected = Export(invalid);
    ASSERT_FALSE(rejected.ok());
    EXPECT_EQ(rejected.error().code, ErrorCode::kUnsupportedFormat);
  }
  auto unbounded = test::CompleteTorus();
  test::RemoveNode(unbounded, 702);
  unbounded.Add(50, 702,
                {test::Numbers("origin", {0, 0, 0}, FieldType::kVector),
                 test::Numbers("normal", {0, 0, 1}, FieldType::kVector),
                 test::Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
                 test::ByteValue("sense", '+', FieldType::kCharacter)});
  ASSERT_FALSE(Export(unbounded).ok());
}
TEST(OpenSwStep, ExportsCompleteToriThatAreStoredAsSpunCircles) {
  for (const bool reverse_profile : {false, true})
    for (const bool reverse_axis : {false, true}) {
      const auto result = Export(test::SpunToroidalBand(
          test::CompleteTorus(), reverse_profile, reverse_axis));
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, 1);
      EXPECT_EQ(result.value().statistics.edges, 0);
      EXPECT_EQ(result.value().statistics.solids, 1);
      EXPECT_NE(result.value().text.find("TOROIDAL_SURFACE("),
                std::string::npos);
      CheckReferences(result.value());
    }
}
TEST(OpenSwStep, ExportsCompleteSpheresWithMarkedPoles) {
  for (const double height : {5., 4.9}) {
    auto f = test::CompleteSphere();
    // Both poles are loops of a single vertex.
    for (const uint32_t i : {0u, 1u}) {
      const uint32_t point = 8000 + i, vertex = 8010 + i, fin = 8020 + i,
                     loop = 8030 + i;
      f.Add(29, point,
            {test::Numbers("position", {1, 2, i ? 1. : height},
                           FieldType::kVector)});
      f.Add(
          18, vertex,
          {test::Pointer("owner", 1, 1029), test::Pointer("halfedge", fin, 17),
           test::Pointer("previous", i ? 8010 : 0, 18),
           test::Pointer("next", i ? 0 : 8011, 18),
           test::Pointer("point", point, 29)});
      f.Add(
          17, fin,
          {test::Pointer("edge", 0, 16), test::Pointer("vertex", vertex, 18),
           test::Pointer("other", 0, 17), test::Pointer("loop", loop, 15),
           test::Pointer("forward", fin, 17),
           test::Pointer("backward", fin, 17), test::Pointer("curve", 0, 1008),
           test::Pointer("next_at_vx", 0, 17),
           test::ByteValue("sense", '+', FieldType::kCharacter)});
      f.Add(15, loop,
            {test::Pointer("face", 302, 14), test::Pointer("halfedge", fin, 17),
             test::Pointer("next", i ? 0 : 8031, 15)});
    }
    test::Set(f, 1, "vertex", 8010);
    test::Set(f, 302, "loop", 8030);
    const auto result = Export(f);
    // A mark beside the sphere is an error.
    ASSERT_EQ(result.ok(), height == 5)
        << (result.ok() ? "" : result.error().message);
    if (!result.ok()) continue;
    EXPECT_EQ(result.value().statistics.faces, 1);
    EXPECT_EQ(result.value().statistics.edges, 0);
    EXPECT_EQ(result.value().statistics.vertices, 1);
    EXPECT_EQ(result.value().statistics.solids, 1);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ExportsCompleteSpheres) {
  for (const bool solid : {false, true}) {
    const auto f = test::CompleteSphere(solid);
    for (const auto& source : {f, test::RotateAndTranslate(f)}) {
      const auto result = Export(source);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, 1);
      EXPECT_EQ(result.value().statistics.edges, 0);
      EXPECT_EQ(result.value().statistics.vertices, 1);
      EXPECT_EQ(result.value().statistics.solids, solid ? 1 : 0);
      EXPECT_NE(result.value().text.find("=SPHERICAL_SURFACE("),
                std::string::npos);
      EXPECT_NE(result.value().text.find("=VERTEX_LOOP("), std::string::npos);
      CheckReferences(result.value());
    }
  }
  EXPECT_TRUE(Export(test::CompleteSphere(false, true)).ok());
  EXPECT_FALSE(Export(test::CompleteSphere(true, true)).ok());
}
TEST(OpenSwStep, ExportsSplineSurfacesAlongParameterLines) {
  for (const double top : {0., .005, .02, .03})
    for (const bool transposed : {false, true}) {
      SCOPED_TRACE(::testing::Message() << top << ' ' << transposed);
      const auto f = test::SplineConeQuarter(top, transposed);
      const auto result = Export(f);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, top > 0 ? 5 : 4);
      EXPECT_EQ(result.value().statistics.solids, 1);
      EXPECT_NE(result.value().text.find("RATIONAL_B_SPLINE_SURFACE("),
                std::string::npos);
      CheckReferences(result.value());
      // The surface sense decides which side of the face is the material.
      auto wrong = f;
      test::Set(wrong, top > 0 ? 704 : 703, "sense", transposed ? '+' : '-');
      EXPECT_FALSE(Export(wrong).ok());
      const auto bytes = test::Serialize(f);
      const auto binary =
          ExportParasolid(bytes.bytes, NodeId{1}, Options(), &bytes.catalog);
      EXPECT_TRUE(binary.ok()) << binary.error().message;
    }
}
TEST(OpenSwStep, ContinuesSplineSurfacesThatEndBeforeTheirFace) {
  constexpr double kFrom = .1, kTo = .95;  // of the height of the face
  auto f = test::SplineConeQuarter(.005);
  for (auto& node : f.report.nodes) {
    if (node.index != 8002) continue;
    auto& values = node.fields[0].values;
    // Each four values belong to a point; the points alternate below and above.
    for (std::size_t i = 0; i < values.size(); i += 8)
      for (std::size_t k = i; k < i + 4; ++k) {
        const double low = std::get<double>(values[k]),
                     high = std::get<double>(values[k + 4]);
        values[k] = std::lerp(low, high, kFrom);
        values[k + 4] = std::lerp(low, high, kTo);
      }
  }
  const auto result = Export(f);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 5);
  EXPECT_EQ(result.value().statistics.solids, 1);
  CheckReferences(result.value());
}
TEST(OpenSwStep, ExportsOffsetsOfSplineSurfaces) {
  // The side of a cone frustum as the offset of a B-surface further inside.
  constexpr double kBase = .02, kTop = .005, kHeight = .03, kDistance = .001;
  const double length = std::hypot(kHeight, kBase - kTop),
               inwards = kDistance * kHeight / length,
               down = kDistance * (kBase - kTop) / length;
  auto f = test::SplineConeQuarter(kTop);
  constexpr uint32_t kSide = 704, kBasis = 8010;
  for (auto& node : f.report.nodes) {
    if (node.index == kSide) node.index = kBasis;
    if (node.index != 8002) continue;
    auto& values = node.fields[0].values;
    for (std::size_t i = 0; i < values.size(); i += 4) {
      const double w = std::get<double>(values[i + 3]),
                   radius = i % 8 ? kTop : kBase;
      for (const std::size_t k : {i, i + 1})
        values[k] = std::get<double>(values[k]) * (radius - inwards) / radius;
      values[i + 2] = std::get<double>(values[i + 2]) - down * w;
    }
  }
  const auto with = [&](double distance) {
    auto out = f;
    out.Add(60, kSide,
            {test::Pointer("surface", kBasis, 1006),
             test::Numbers("offset", {distance}),
             test::ByteValue("sense", '+', FieldType::kCharacter)});
    return out;
  };
  const auto result = Export(with(kDistance));
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 5);
  EXPECT_EQ(result.value().statistics.solids, 1);
  CheckReferences(result.value());
  EXPECT_FALSE(Export(with(-kDistance)).ok());
}
TEST(OpenSwStep, ExportsRationalSplinesWithEqualWeights) {
  auto f = test::RationalSplineFace();
  test::RemoveNode(f, 8001);
  f.Add(45, 8001,
        {test::Array("vertices", FieldType::kDouble,
                     {1., 0., 0., 1., 0., 2., 0., 1., -1., 0., 0., 1.})});
  const auto result = Export(f);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 1);
  CheckReferences(result.value());
}
TEST(OpenSwStep, ExportsSplinesTrimmedJustBesideAKnot) {
  // The trim starts at 2.5, the knot differs by a rounding error.
  for (const double beside : {-1e-13, 0., 1e-13}) {
    const auto result = Export(test::MultiSpanQuadraticSplineFace(
        true, true, false, false, .1 + beside));
    ASSERT_TRUE(result.ok()) << beside << ": " << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
  }
}
TEST(OpenSwStep, ExportsLoftsWithTolerantEdges) {
  for (const bool edge_curves : {false, true})
    for (const double aside : {0., 4e-8}) {
      const auto result = Export(test::TwistedPrism(aside, edge_curves));
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, 6);
      EXPECT_EQ(result.value().statistics.edges, 12);
      EXPECT_EQ(result.value().statistics.vertices, 8);
      EXPECT_EQ(result.value().statistics.solids, 1);
      EXPECT_NE(result.value().text.find("=B_SPLINE_SURFACE_WITH_KNOTS("),
                std::string::npos);
      // The straight edges stay lines.
      EXPECT_EQ(result.value().text.find("B_SPLINE_CURVE"), std::string::npos);
      CheckReferences(result.value());
    }
  const auto backward = Export(test::TwistedPrism(0, true, 0, true));
  EXPECT_TRUE(backward.ok()) << backward.error().message;
  // Beyond the tolerance, and across the parameter lines.
  EXPECT_FALSE(Export(test::TwistedPrism(3e-7)).ok());
  EXPECT_FALSE(Export(test::TwistedPrism(0, true, 1e-3)).ok());
  auto options = Options();
  options.max_polygon_checks = 40;
  const auto limited = Export(test::TwistedPrism(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit)
      << limited.error().message;
}
TEST(OpenSwStep, ExportsConvexCurvedHolesWithPolygonalAndCircularOuterBounds) {
  for (const bool two : {false, true})
    for (const bool mixed : {false, true})
      for (const bool first : {false, true})
        for (const bool concave : {false, true}) {
          const auto f = test::ConvexCurvedHoles(two, mixed, first, concave);
          for (const auto& source : {f, test::RotateAndTranslate(f)}) {
            const auto result = Export(source);
            ASSERT_TRUE(result.ok()) << result.error().message;
            EXPECT_EQ(result.value().statistics.faces, 1);
            EXPECT_EQ(result.value().statistics.edges,
                      (concave ? 8 : 4) + (two ? 16 : 8) + (mixed ? 5 : 0));
            CheckReferences(result.value());
          }
        }
  const auto circle = Export(test::CircularOuterCurvedHole());
  ASSERT_TRUE(circle.ok()) << circle.error().message;
  EXPECT_EQ(circle.value().statistics.faces, 1);
  EXPECT_EQ(circle.value().statistics.edges, 9);
  EXPECT_EQ(circle.value().statistics.vertices, 9);
}
TEST(OpenSwStep, ExportsRoundedThroughBoresWithoutReplacingCurvedBoundaries) {
  for (const auto& source :
       {test::RoundedBorePrism(),
        test::RotateAndTranslate(test::RoundedBorePrism())}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.solids, 1);
    EXPECT_EQ(result.value().statistics.faces, 14);
    EXPECT_EQ(result.value().statistics.edges, 36);
    EXPECT_EQ(result.value().statistics.vertices, 24);
  }
}
TEST(OpenSwStep, BoundsCompleteCurvedHoleArcsIncludingMajorAndPeriodicSpans) {
  for (const bool major : {false, true})
    for (const bool phase : {false, true}) {
      const auto result = Export(test::CircularSegmentHole(major, phase));
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.edges, 6);
      EXPECT_EQ(result.value().statistics.vertices, 6);
    }
  // Endpoints fit inside this square, but the major arc extends to (-1,-1).
  auto escaped = test::PlanarFace(
      {{-.1, -.1, 0}, {1.1, -.1, 0}, {1.1, 1.1, 0}, {-.1, 1.1, 0}},
      {{0, 1, 2, 3}});
  test::AppendFaceLoops(escaped,
                        test::ClockwiseHole(test::MajorCircularSegment()), 300,
                        false, 10000);
  const auto result = Export(escaped);
  ASSERT_FALSE(result.ok());
  EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
  EXPECT_NE(result.error().message.find("envelopes cannot certify"),
            std::string::npos);
}
TEST(OpenSwStep, RejectsUncertifiedCurvedHoleEnvelopeSeparation) {
  for (const auto translation : {Vector3{2, 0, 0}, Vector3{4, 0, 0},
                                 Vector3{.5, .5, 0}, Vector3{20, 0, 0}}) {
    auto f = test::ConvexCurvedHoles();
    test::AppendFaceLoops(
        f, test::TranslateProfile(test::RoundedRectangle(true), translation),
        300, false, 20000);
    const auto result = Export(f);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
    EXPECT_NE(result.error().message.find("envelopes cannot certify"),
              std::string::npos);
  }
  // Actual touching, crossing and exterior conics must still be rejected.
  for (const bool elliptic : {false, true}) {
    const double radius = elliptic ? 2 : 1;
    for (const double outer : {radius, radius - .1, radius + 1e-8}) {
      const auto result = Export(test::TightConicHole(elliptic, outer));
      ASSERT_FALSE(result.ok());
      EXPECT_EQ(result.error().code, ErrorCode::kUnsupportedFormat);
    }
  }
  auto mixed = test::ConvexCurvedHoles();
  test::ConicLoopSpec disk;
  disk.center = {2, 1.5, 0};
  disk.major = .25;
  disk.reverse_fin = true;
  test::AddConicFaceLoops(mixed, 300, {disk}, false, false, 20000);
  const auto nested = Export(mixed);
  ASSERT_FALSE(nested.ok());
  EXPECT_EQ(nested.error().code, ErrorCode::kUnsupportedFormat);
}
TEST(OpenSwStep, CertifiesCurvedHolesBeyondRectangularEnvelopes) {
  for (const bool elliptic : {false, true}) {
    const auto f = test::TightConicHole(elliptic);
    for (const auto& source : {f, test::RotateAndTranslate(f)}) {
      const auto result = Export(source);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, 1);
      EXPECT_EQ(result.value().statistics.edges, 5);
      CheckReferences(result.value());
    }
    const auto bytes = test::Serialize(f);
    ASSERT_TRUE(
        ExportParasolid(bytes.bytes, NodeId{1}, Options(), &bytes.catalog)
            .ok());
    auto options = Options();
    options.max_polygon_checks = 100;
    const auto limited = Export(f, options);
    ASSERT_FALSE(limited.ok());
    EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  }
  test::SplineHoleOptions hole;
  hole.top = 1.5;  // Curve maximum is 1, but its original control reaches 2.
  const auto result =
      Export(test::WithSplineHole(test::QuadraticSplineFace(), hole));
  ASSERT_TRUE(result.ok()) << result.error().message;
}
TEST(OpenSwStep, BoundsCurvedHoleEnvelopeWorkAndPreservesSourceErrors) {
  auto options = Options();
  options.max_polygon_checks = 30;
  const auto f = test::CircularSegmentHole();
  ASSERT_TRUE(Export(f, options).ok());
  options.max_polygon_checks = 29;
  const auto limited = Export(f, options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  auto miswound = test::ConvexCurvedHoles();
  // Change only the effective face normal; the original outer polygon is
  // then miswound and must not become an accepted envelope-based export.
  test::Set(miswound, 300, "sense", '-');
  ASSERT_FALSE(Export(miswound).ok());
  const auto bytes =
      test::Serialize(test::ConvexCurvedHoles(true, true, true, true));
  const auto parsed =
      ExportParasolid(bytes.bytes, NodeId{1}, Options(), &bytes.catalog);
  ASSERT_TRUE(parsed.ok()) << parsed.error().message;
  EXPECT_EQ(parsed.value().statistics.faces, 1);
}
TEST(OpenSwStep, LocatesAnalyticArcExtremaWithoutLargePhaseCancellation) {
  for (const double start : {0., 7 * std::numbers::pi / 4, 1e12, -1e12}) {
    const long double mid = static_cast<long double>(start) + .5;
    const auto a = std::cos(mid), b = std::sin(mid);
    EXPECT_NEAR(internal::MaximumArcProjection(a, b, start, start + 1), 1,
                1e-15);
    EXPECT_NEAR(internal::MaximumArcProjection(a, b, start + 1, start), 1,
                1e-15);
    EXPECT_NEAR(internal::MaximumArcProjection(-a, -b, start, start + 1),
                -std::cos(.5L), 1e-15);
  }
}
TEST(OpenSwStep, ExportsPolygonAndMixedHolesInConvexCurvedContours) {
  for (const bool mixed : {false, true})
    for (const bool concave : {false, true})
      for (const bool first : {false, true})
        for (const bool inward : {false, true}) {
          const auto f =
              test::RoundedPolygonHoles(mixed, concave, first, inward, true);
          for (const auto& source : {f, test::RotateAndTranslate(f)}) {
            const auto result = Export(source);
            ASSERT_TRUE(result.ok()) << result.error().message;
            EXPECT_EQ(result.value().statistics.faces, 1);
            EXPECT_EQ(result.value().statistics.edges,
                      8 + (concave ? 6 : 8) + (mixed ? 1 : 0));
            CheckReferences(result.value());
          }
        }
}
TEST(OpenSwStep, PreservesPolygonBoresThroughCurvedSolidCaps) {
  for (const auto& f :
       {test::CylinderSectorWithPolygonBore(),
        test::RotateAndTranslate(test::CylinderSectorWithPolygonBore())}) {
    const auto result = Export(f);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.solids, 1);
    EXPECT_EQ(result.value().statistics.faces, 9);
    EXPECT_EQ(result.value().statistics.edges, 21);
    EXPECT_EQ(result.value().statistics.vertices, 14);
  }
  const auto fixture = test::Serialize(test::CylinderSectorWithPolygonBore());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.solids, 1);
}
TEST(OpenSwStep, RejectsPolygonHolesOutsideOrTouchingCurvedContours) {
  for (const auto& hole : std::vector<std::vector<Vector3>>{
           {{3.5, .1, 0}, {3.5, .3, 0}, {3.7, .3, 0}, {3.7, .1, 0}},
           {{1, 0, 0}, {1, .2, 0}, {2, .2, 0}, {2, 0, 0}},
           {{1, 1e-7, 0}, {1, .2, 0}, {2, .2, 0}, {2, 1e-7, 0}},
           {{4.1, 1, 0}, {4.1, 2, 0}, {4.2, 2, 0}, {4.2, 1, 0}}}) {
    const auto result = Export(test::RoundedPolygonFace({hole}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
    EXPECT_NE(result.error().message.find("convex curved contour"),
              std::string::npos)
        << result.error().message;
  }
  ASSERT_TRUE(
      Export(test::RoundedPolygonFace(
                 {{{1, 3e-7, 0}, {1, .2, 0}, {2, .2, 0}, {2, 3e-7, 0}}}))
          .ok());
}
TEST(OpenSwStep, RejectsCrossingTouchingNestedAndMiswoundCurvedPolygonHoles) {
  const std::vector<Vector3> square{{1, 1, 0}, {1, 2, 0}, {2, 2, 0}, {2, 1, 0}};
  for (const auto& other : std::vector<std::vector<Vector3>>{
           {{1.5, 1.5, 0}, {1.5, 2.5, 0}, {2.5, 2.5, 0}, {2.5, 1.5, 0}},
           {{2, 1, 0}, {2, 2, 0}, {3, 2, 0}, {3, 1, 0}},
           {{1.2, 1.2, 0}, {1.2, 1.8, 0}, {1.8, 1.8, 0}, {1.8, 1.2, 0}},
           {{1, 1, 0}, {2, 1, 0}, {2, 2, 0}, {1, 2, 0}}}) {
    const auto result = Export(test::RoundedPolygonFace({square, other}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  }
  const auto crossed = Export(test::RoundedPolygonFace(
      {{{1, 1, 0}, {1, 2, 0}, {3, 1, 0}, {3, 1.5, 0}}}));
  ASSERT_FALSE(crossed.ok());
  EXPECT_NE(crossed.error().message.find("cross, touch"), std::string::npos)
      << crossed.error().message;
}
TEST(OpenSwStep, RejectsMixedHoleIntersectionAndNestingInCurvedContours) {
  const std::vector<Vector3> square{{1, 1, 0}, {1, 2, 0}, {2, 2, 0}, {2, 1, 0}};
  for (const auto& spec :
       std::vector<std::pair<Vector3, double>>{{{1.5, 1.5, 0}, .1},
                                               {{1.5, 1.5, 0}, .8},
                                               {{2.1, 1.5, 0}, .2},
                                               {{2.25, 1.5, 0}, .25}}) {
    auto f = test::RoundedPolygonFace({square});
    test::ConicLoopSpec hole;
    hole.center = spec.first;
    hole.major = spec.second;
    hole.reverse_fin = true;
    test::AddConicFaceLoops(f, 300, {hole});
    const auto result = Export(f);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
    EXPECT_NE(result.error().message.find("polygon"), std::string::npos)
        << result.error().message;
  }
}
TEST(OpenSwStep, BoundsPolygonHoleChecksInsideCurvedContours) {
  const auto f =
      test::RoundedPolygonFace({{{1, 1, 0}, {1, 2, 0}, {2, 2, 0}, {2, 1, 0}}});
  auto options = Options();
  // Eight outer corners, two nonadjacent polygon pairs, 4*8 support tests.
  options.max_polygon_checks = 42;
  ASSERT_TRUE(Export(f, options).ok());
  options.max_polygon_checks = 41;
  const auto limited = Export(f, options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  const auto mixed = test::RoundedPolygonHoles(true);
  // 8 corners + 8 circle/outer + 16 disk/segment/containment + 28 polygon
  // segment/containment comparisons + 8*8 vertex/outer comparisons.
  options.max_polygon_checks = 124;
  ASSERT_TRUE(Export(mixed, options).ok());
  options.max_polygon_checks = 123;
  const auto shared = Export(mixed, options);
  ASSERT_FALSE(shared.ok());
  EXPECT_EQ(shared.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, ExportsConvexCurvedContoursWithCircularHoles) {
  for (const bool inward : {false, true})
    for (const bool first : {false, true})
      for (const bool seams : {false, true}) {
        const auto fixture =
            test::RoundedRectangleWithCircularHoles(inward, first, seams);
        for (const auto& source :
             {fixture, test::RotateAndTranslate(fixture)}) {
          const auto result = Export(source);
          ASSERT_TRUE(result.ok()) << result.error().message;
          EXPECT_EQ(result.value().statistics.faces, 1);
          EXPECT_EQ(result.value().statistics.edges, 10);
          EXPECT_EQ(result.value().statistics.vertices, 10);
          CheckReferences(result.value());
        }
      }
  for (const auto& source :
       {test::WithCircularHole(test::Stadium(), {-1, 0, 0}),
        test::WithCircularHole(test::HalfDisk(), {0, .5, 0}),
        test::WithCircularHole(test::MajorCircularSegment(), {0, 0, 0}),
        test::WithCircularHole(test::CircularLens(), {0, 0, 0}),
        test::WithCircularHole(test::SplitCircle(), {0, 0, 0}),
        test::WithCircularHole(
            test::RotateLineProfile(test::MajorCircularSegment(),
                                    7 * std::numbers::pi / 4),
            {0, 0, 0})}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
  }
}
TEST(OpenSwStep, ExportsCurvedCapsAndCylindricalThroughBores) {
  for (const bool seams : {false, true}) {
    const auto fixture = test::CylinderSectorWithBore(seams);
    for (const auto& source : {fixture, test::RotateAndTranslate(fixture)}) {
      const auto result = Export(source);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.solids, 1);
      EXPECT_EQ(result.value().statistics.faces, 6);
      EXPECT_EQ(result.value().statistics.edges, 11);
    }
  }
  const auto fixture = test::Serialize(test::CylinderSectorWithBore());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.solids, 1);
}
TEST(OpenSwStep, RejectsCircularHolesOutsideOrTouchingCurvedContours) {
  // The first disk crosses an interior arc point while staying inside all
  // endpoint tangent half-planes. Testing only arc endpoints would accept it.
  for (const auto center : {Vector3{1.6, .6, 0}, Vector3{1.75, 0, 0},
                            Vector3{0, .75, 0}, Vector3{3, 0, 0}}) {
    const auto result = Export(test::WithCircularHole(test::Stadium(), center));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
    EXPECT_NE(result.error().message.find("outside or touches"),
              std::string::npos)
        << result.error().message;
  }
  const auto near =
      Export(test::WithCircularHole(test::Stadium(), {1.75 - 1e-7, 0, 0}));
  ASSERT_FALSE(near.ok());
  ASSERT_TRUE(
      Export(test::WithCircularHole(test::Stadium(), {1.75 - 3e-7, 0, 0}))
          .ok());
}
TEST(OpenSwStep, RejectsOverlappingNestedOrIncorrectlyWoundCurvedHoles) {
  for (const double second_x : {1., 1.25, 1.5, 1.5 + 1e-7}) {
    auto f = test::Stadium();
    test::ConicLoopSpec a;
    a.center = {1, 0, 0};
    a.major = .25;
    a.reverse_fin = true;
    auto b = a;
    b.center.x = second_x;
    test::AddConicFaceLoops(f, 300, {a, b});
    const auto result = Export(f);
    ASSERT_FALSE(result.ok());
    EXPECT_NE(result.error().message.find("overlap, touch or are nested"),
              std::string::npos)
        << result.error().message;
  }
  auto nested = test::WithCircularHole(test::Stadium(), {0, 0, 0}, .5);
  test::ConicLoopSpec inner;
  inner.major = .1;
  inner.reverse_fin = true;
  test::AddConicFaceLoops(nested, 300, {inner}, false, false, 20000);
  ASSERT_FALSE(Export(nested).ok());
  auto wrong = test::WithCircularHole(test::Stadium(), {0, 0, 0});
  test::Set(wrong, 11001, "loop", 0);
  test::Set(wrong, 11001, "forward", 0);
  test::Set(wrong, 11001, "backward", 0);
  test::Set(wrong, 11000, "loop", 10600);
  test::Set(wrong, 11000, "forward", 11000);
  test::Set(wrong, 11000, "backward", 11000);
  test::Set(wrong, 10600, "halfedge", 11000);
  const auto result = Export(wrong);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("correctly wound"), std::string::npos);
}
TEST(OpenSwStep, BoundsCurvedHoleChecksAndExportsGeneralConicHoles) {
  auto options = Options();
  options.max_polygon_checks = 8;
  const auto fixture = test::WithCircularHole(test::Stadium(), {0, 0, 0});
  ASSERT_TRUE(Export(fixture, options).ok());
  options.max_polygon_checks = 7;
  const auto limited = Export(fixture, options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  options.max_polygon_checks = 25;
  ASSERT_TRUE(Export(test::RoundedRectangleWithCircularHoles(), options).ok());
  options.max_polygon_checks = 24;
  const auto paired =
      Export(test::RoundedRectangleWithCircularHoles(), options);
  ASSERT_FALSE(paired.ok());
  EXPECT_EQ(paired.error().code, ErrorCode::kResourceLimit);
  const auto elliptic_outer =
      Export(test::WithCircularHole(test::HalfEllipse(), {0, .5, 0}, .1));
  ASSERT_TRUE(elliptic_outer.ok()) << elliptic_outer.error().message;
  auto elliptic_hole = test::Stadium();
  test::ConicLoopSpec hole;
  hole.ellipse = true;
  hole.major = .25;
  hole.minor = .2;
  hole.reverse_fin = true;
  test::AddConicFaceLoops(elliptic_hole, 300, {hole});
  const auto elliptic = Export(elliptic_hole);
  ASSERT_TRUE(elliptic.ok()) << elliptic.error().message;
  const auto nonconvex =
      Export(test::WithCircularHole(test::AnnularSector(), {1.5, 1.5, 0}, .1));
  ASSERT_TRUE(nonconvex.ok()) << nonconvex.error().message;
}
TEST(OpenSwStep, ExportsExactConePatchesAndClosedSectors) {
  for (const double slope : {1., -0.25}) {
    for (const double span :
         {std::numbers::pi / 2, std::numbers::pi, 1.5 * std::numbers::pi})
      for (const bool inward : {false, true}) {
        const auto fixture = test::ConePatchFixture(span, inward, slope);
        for (const auto& source :
             {fixture, test::RotateAndTranslate(fixture)}) {
          const auto result = Export(source);
          ASSERT_TRUE(result.ok()) << result.error().message;
          EXPECT_EQ(result.value().statistics.faces, 1);
          EXPECT_EQ(result.value().statistics.edges, 4);
          EXPECT_EQ(result.value().statistics.vertices, 4);
          CheckReferences(result.value());
        }
      }
    for (const auto& source :
         {test::ConeSector(slope),
          test::RotateAndTranslate(test::ConeSector(slope))}) {
      const auto result = Export(source);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.solids, 1);
      EXPECT_EQ(result.value().statistics.faces, 5);
      EXPECT_EQ(result.value().statistics.edges, 9);
    }
  }
  ASSERT_TRUE(Export(test::RotateLineProfile(test::ConePatchFixture(),
                                             7 * std::numbers::pi / 4))
                  .ok());
}
TEST(OpenSwStep, ChecksConePatchProfilesGeneratorsAndSharedBudget) {
  auto options = Options();
  options.max_polygon_checks = 5;
  ASSERT_TRUE(Export(test::ConePatchFixture(), options).ok());
  options.max_polygon_checks = 4;
  const auto limited = Export(test::ConePatchFixture(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  // The skew edge is less than 2e-9 away from the surface, far below the
  // tolerance. The patch check rejects it, the general region check does not.
  const auto twisted =
      Export(test::ConePatchFixture(std::numbers::pi / 2, false, 1, 1e-4));
  ASSERT_TRUE(twisted.ok()) << twisted.error().message;
  auto tilted = test::ConePatchFixture(std::numbers::pi);
  for (auto& node : tilted.report.nodes)
    if (node.index == 4000)
      node.fields[1].values = {0., std::sin(1e-7), std::cos(1e-7)};
  const auto outside = Export(tilted);
  ASSERT_FALSE(outside.ok());
  EXPECT_NE(outside.error().message.find("coaxial profile"), std::string::npos)
      << outside.error().message;
}
TEST(OpenSwStep, PreservesConePatchAxisReferenceAndLoopOrder) {
  auto reverse = test::ConePatchFixture();
  for (auto& node : reverse.report.nodes)
    if (node.index == 700) {
      node.fields[1].values = {0., 0., -1.};
      node.fields[3].values[0] = -std::get<double>(node.fields[3].values[0]);
    }
  ASSERT_TRUE(Export(reverse).ok());
  auto reordered = test::ConePatchFixture();
  test::Set(reordered, 600, "halfedge", 1004);
  ASSERT_TRUE(Export(reordered).ok());
  auto apex = test::ConePatchFixture();
  for (auto& node : apex.report.nodes)
    if (node.index == 700) {
      node.fields[0].values = {0., 0., -1.};
      node.fields[2].values[0] = 0.;
    }
  ASSERT_TRUE(Export(apex).ok());
}
TEST(OpenSwStep, IntegratesConePatchFluxWithAxialAndTransverseOffsets) {
  const double q = std::sqrt(0.5);
  ConeGeometry cone{{0, 0, 0}, {0, 0, 1}, 1, q, q, {1, 0, 0}};
  internal::ConePatch patch{
      2, std::numbers::pi / 2, 1, 3, {1, 0, 0}, {0, 1, 0}, {1, 0, 0}};
  EXPECT_NEAR(internal::ConePatchVolume6(cone, patch, {}), 4 * std::numbers::pi,
              1e-12);
  EXPECT_NEAR(internal::ConePatchVolume6(cone, patch, {1, 0, 0}),
              4 * std::numbers::pi - 8, 1e-12);
  EXPECT_NEAR(internal::ConePatchVolume6(cone, patch, {0, 1, 2}),
              12 * std::numbers::pi - 8, 1e-12);
  cone.origin = {1e6, -2e6, 3e6};
  EXPECT_NEAR(internal::ConePatchVolume6(cone, patch, {1e6, -2e6 + 1, 3e6 + 2}),
              12 * std::numbers::pi - 8, 1e-12);
  cone.axis = {0, 0, -1};
  cone.sin_half_angle = -q;
  std::swap(patch.first_direction, patch.last_direction);
  std::swap(patch.lower_radius, patch.upper_radius);
  EXPECT_NEAR(internal::ConePatchVolume6(cone, patch, {1e6, -2e6 + 1, 3e6 + 2}),
              12 * std::numbers::pi - 8, 1e-12);
}
TEST(OpenSwStep, RejectsUnsupportedOrMismatchedConePatchArcs) {
  const GeometryPayload intersection = IntersectionCurveGeometry{};
  std::array<internal::PlanarCurve, 4> curves;
  curves.fill({&intersection, 0, 1});
  uint64_t remaining = 5;
  const double q = std::sqrt(0.5);
  const auto foreign = internal::ValidateConePatch(
      curves, {{0, 0, 0}, {0, 0, 1}, 1, q, q, {1, 0, 0}}, true, 1e-7,
      remaining);
  ASSERT_FALSE(foreign.ok());
  EXPECT_EQ(foreign.error().code, ErrorCode::kUnsupportedFormat);
  auto wrong = test::ConePatchFixture();
  test::Set(wrong, 4002, "sense", '+');
  const auto result = Export(wrong);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("winding"), std::string::npos);
  auto inverted = test::ConeSector();
  for (uint32_t i = 0; i < 5; ++i) {
    test::Set(inverted, 300 + i, "shell", 4);
    test::Set(inverted, 300 + i, "front_shell", 5);
  }
  test::Set(inverted, 4, "face", 300);
  test::Set(inverted, 4, "front_face", 0);
  test::Set(inverted, 5, "face", 0);
  test::Set(inverted, 5, "front_face", 300);
  const auto negative = Export(inverted);
  ASSERT_FALSE(negative.ok());
  EXPECT_NE(negative.error().message.find("signed volume"), std::string::npos);
}
TEST(OpenSwStep, ParsesConePatchesThroughBinaryEntryPoint) {
  const auto fixture = test::Serialize(test::ConeSector());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.solids, 1);
}
TEST(OpenSwStep, ExportsExactCylinderPatchesAndClosedSectors) {
  for (const auto& fixture :
       {test::CylinderPatchFixture(),
        test::CylinderPatchFixture(std::numbers::pi),
        test::CylinderPatchFixture(1.5 * std::numbers::pi),
        test::CylinderPatchFixture(std::numbers::pi / 2, true),
        test::PhaseShiftedCylinderPatch(),
        test::RotateAndTranslate(test::CylinderPatchFixture())}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
    EXPECT_EQ(result.value().statistics.edges, 4);
    EXPECT_EQ(result.value().statistics.vertices, 4);
    CheckReferences(result.value());
  }
  for (const auto& fixture :
       {test::CylinderSector(),
        test::RotateAndTranslate(test::CylinderSector())}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.solids, 1);
    EXPECT_EQ(result.value().statistics.faces, 5);
    EXPECT_EQ(result.value().statistics.edges, 9);
  }
}
TEST(OpenSwStep, ChecksCylinderPatchProfileGeneratorsAndSharedBudget) {
  auto options = Options();
  options.max_polygon_checks = 5;
  ASSERT_TRUE(Export(test::CylinderPatchFixture(), options).ok());
  options.max_polygon_checks = 4;
  const auto limited = Export(test::CylinderPatchFixture(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  // The skew edge is less than 2e-9 away from the surface, far below the
  // tolerance. The patch check rejects it, the general region check does not.
  const auto twisted =
      Export(test::CylinderPatchFixture(std::numbers::pi / 2, false, 1e-4));
  ASSERT_TRUE(twisted.ok()) << twisted.error().message;
  auto tilted = test::CylinderPatchFixture(std::numbers::pi);
  for (auto& node : tilted.report.nodes)
    if (node.index == 4000)
      node.fields[1].values = {0., std::sin(1e-6), std::cos(1e-6)};
  // The tilted arc still lies on the cylinder within 1e-12.
  const auto outside = Export(tilted);
  ASSERT_TRUE(outside.ok()) << outside.error().message;
  tilted = test::CylinderPatchFixture(std::numbers::pi);
  for (auto& node : tilted.report.nodes)
    if (node.index == 4000)
      node.fields[1].values = {0., std::sin(1e-3), std::cos(1e-3)};
  EXPECT_FALSE(Export(tilted).ok());
}
TEST(OpenSwStep, PreservesCylinderPatchAxisLoopOrderAndVolumeSense) {
  auto reverse = test::CylinderPatchFixture();
  for (auto& node : reverse.report.nodes)
    if (node.index == 700) node.fields[1].values = {0., 0., -1.};
  ASSERT_TRUE(Export(reverse).ok());
  auto reordered = test::CylinderPatchFixture();
  test::Set(reordered, 600, "halfedge", 1004);
  ASSERT_TRUE(Export(reordered).ok());
  auto inverted = test::CylinderSector();
  for (uint32_t i = 0; i < 5; ++i) {
    test::Set(inverted, 300 + i, "shell", 4);
    test::Set(inverted, 300 + i, "front_shell", 5);
  }
  test::Set(inverted, 4, "face", 300);
  test::Set(inverted, 4, "front_face", 0);
  test::Set(inverted, 5, "face", 0);
  test::Set(inverted, 5, "front_face", 300);
  const auto result = Export(inverted);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("signed volume"), std::string::npos);
}
TEST(OpenSwStep, IntegratesPartialCylinderFluxWithTransverseTranslations) {
  CylinderGeometry cylinder{{0, 0, 0}, {0, 0, 1}, 1, {1, 0, 0}};
  internal::CylinderPatch patch{
      2, std::numbers::pi / 2, {1, 0, 0}, {0, 1, 0}, {1, 0, 0}};
  EXPECT_NEAR(internal::CylinderPatchVolume6(cylinder, patch, {}),
              2 * std::numbers::pi, 1e-12);
  EXPECT_NEAR(internal::CylinderPatchVolume6(cylinder, patch, {1, 0, 0}),
              2 * std::numbers::pi - 4, 1e-12);
  EXPECT_NEAR(internal::CylinderPatchVolume6(cylinder, patch, {0, 1, 100}),
              2 * std::numbers::pi - 4, 1e-12);
  cylinder.origin = {1e6, -2e6, 3e6};
  EXPECT_NEAR(
      internal::CylinderPatchVolume6(cylinder, patch, {1e6 + 1, -2e6, 3e6}),
      2 * std::numbers::pi - 4, 1e-12);
  cylinder.axis = {0, 0, -1};
  std::swap(patch.first_direction, patch.last_direction);
  EXPECT_NEAR(
      internal::CylinderPatchVolume6(cylinder, patch, {1e6 + 1, -2e6, 3e6}),
      2 * std::numbers::pi - 4, 1e-12);
}
TEST(OpenSwStep, PreservesObliqueEllipticCylinderBounds) {
  for (const auto& fixture :
       {test::ObliqueCutCylinderPatch(),
        test::RotateAndTranslate(test::ObliqueCutCylinderPatch())}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
    EXPECT_EQ(result.value().statistics.edges, 4);
    EXPECT_EQ(result.value().statistics.vertices, 4);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, SupportsEllipticCylinderBoundsAndRejectsMismatches) {
  // Reject foreign bases before invoking evaluators that require a solver.
  const GeometryPayload intersection = IntersectionCurveGeometry{};
  std::array<internal::PlanarCurve, 4> curves;
  curves.fill({&intersection, 0, 1});
  uint64_t remaining = 5;
  const auto foreign = internal::ValidateCylinderPatch(
      curves, {{0, 0, 0}, {0, 0, 1}, 1, {1, 0, 0}}, true, 1e-7, remaining);
  ASSERT_FALSE(foreign.ok());
  EXPECT_EQ(foreign.error().code, ErrorCode::kUnsupportedFormat);
  auto ellipse = test::CylinderPatchFixture();
  test::RemoveNode(ellipse, 4000);
  ellipse.Add(
      32, 4000,
      {test::Numbers("center", {0, 0, 0}, FieldType::kVector),
       test::Numbers("normal", {0, 0, 1}, FieldType::kVector),
       test::Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
       test::Numbers("major_radius", {1}), test::Numbers("minor_radius", {1}),
       test::ByteValue("sense", '+', FieldType::kCharacter)});
  const auto supported = Export(ellipse);
  ASSERT_TRUE(supported.ok()) << supported.error().message;
  CheckReferences(supported.value());
  for (auto& node : ellipse.report.nodes)
    if (node.index == 4000) node.fields[3].values = {1.1};
  EXPECT_FALSE(Export(ellipse).ok());
  auto wrong = test::CylinderPatchFixture();
  test::Set(wrong, 4002, "sense", '+');
  const auto result = Export(wrong);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("winding"), std::string::npos);
}
TEST(OpenSwStep, ParsesCylinderPatchesThroughBinaryEntryPoint) {
  const auto fixture = test::Serialize(test::CylinderSector());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.solids, 1);
}
TEST(OpenSwStep, ExportsSphericalCapsAndHemispheresWithoutInventingSourceCuts) {
  for (const double level : {-3., 0., 3.})
    for (const bool north : {false, true})
      for (const bool seams : {false, true})
        for (const bool solid : {false, true}) {
          const auto result =
              Export(test::SphericalCap(level, north, seams, solid));
          ASSERT_TRUE(result.ok()) << result.error().message;
          EXPECT_EQ(result.value().statistics.faces, solid ? 2 : 1);
          EXPECT_EQ(result.value().statistics.edges, 1);
          EXPECT_EQ(result.value().statistics.vertices, 1);
          EXPECT_EQ(result.value().statistics.solids, solid ? 1 : 0);
          CheckReferences(result.value());
        }
}
TEST(OpenSwStep, PreservesSphericalCapSenseAxisAndAnalyticVolume) {
  for (const auto& fixture :
       {test::InwardSphericalCap(), test::ReversedSphericalCap(),
        test::RotateAndTranslate(test::SphericalCap())}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
  }
  auto inverted = test::SphericalCap();
  for (uint32_t i = 0; i < 2; ++i) {
    test::Set(inverted, 300 + i, "shell", 4);
    test::Set(inverted, 300 + i, "front_shell", 5);
  }
  test::Set(inverted, 4, "face", 300);
  test::Set(inverted, 4, "front_face", 0);
  test::Set(inverted, 5, "face", 0);
  test::Set(inverted, 5, "front_face", 300);
  const auto result = Export(inverted);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("signed volume"), std::string::npos);
}
// Keep chart parameters deliberately different from circle angles.
test::ModelFixture IntersectionSphericalCap(bool spun, bool swapped,
                                            bool sheet = false) {
  auto fixture = spun ? test::SpunSphericalCap()
                      : test::SphericalCap(3, true, false, !sheet);
  // The sheet has no face on the plane.
  if (sheet)
    fixture.Add(50, 701,
                {test::Numbers("origin", {0, 0, 3}, FieldType::kVector),
                 test::Numbers("normal", {0, 0, 1}, FieldType::kVector),
                 test::Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
                 test::ByteValue("sense", '+', FieldType::kCharacter)});
  test::RemoveNode(fixture, 4000);
  fixture.Add(
      38, 4000,
      {{{"surface", FieldType::kPointer, 1006, 2, true},
        swapped != sheet
            ? std::vector<ScalarValue>{uint64_t{701}, uint64_t{700}}
            : std::vector<ScalarValue>{uint64_t{700}, uint64_t{701}}},
       test::Pointer("chart", 9100, 40),
       test::Pointer("start", 9101, 41),
       test::Pointer("end", 9101, 41),
       test::ByteValue("sense", swapped ? '-' : '+', FieldType::kCharacter)});
  constexpr std::size_t kSegments = 16;
  std::vector<ScalarValue> points;
  for (std::size_t i = 0; i <= kSegments; ++i) {
    const double angle = (swapped ? -1 : 1) * 2 * std::numbers::pi *
                         static_cast<double>(i) /
                         static_cast<double>(kSegments);
    points.emplace_back(i == kSegments ? 4. : 4 * std::cos(angle));
    points.emplace_back(i == kSegments ? 0. : 4 * std::sin(angle));
    points.emplace_back(3.);
  }
  fixture.Add(40, 9100,
              {test::Numbers("base_parameter", {7}),
               test::Numbers("base_scale", {2.5}),
               test::Integer("chart_count", kSegments + 1),
               test::Numbers("chordal_error", {.1}),
               test::Numbers("angular_error", {1}),
               {{"parameter_error", FieldType::kDouble, 0, 2, true},
                {std::monostate{}, std::monostate{}}},
               test::Array("positions", FieldType::kIntersectionPoint,
                           std::move(points))});
  fixture.Add(
      41, 9101,
      {test::ByteValue("type", 'H', FieldType::kCharacter),
       test::Array("positions", FieldType::kIntersectionPoint, {4., 0., 3.})});
  return fixture;
}
TEST(OpenSwStep,
     ExportsClosedSpherePlaneIntersectionsWithoutFittingOrSourceChanges) {
  for (bool spun : {false, true})
    for (bool swapped : {false, true}) {
      const auto fixture = IntersectionSphericalCap(spun, swapped);
      const auto model = ModelBuilder::Build(fixture.report);
      ASSERT_TRUE(model.ok()) << model.error().message;
      auto options = Options();
      options.binding.intersection = IntersectionEvaluationOptions{1e-7, 1e-9};
      const auto result = ExportBody(model.value(), NodeId{1}, options);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.solids, 1);
      EXPECT_EQ(result.value().statistics.faces, 2);
      EXPECT_EQ(result.value().statistics.edges, 1);
      EXPECT_NE(result.value().text.find("=CIRCLE("), std::string::npos);
      EXPECT_EQ(result.value().text.find("=B_SPLINE_CURVE"), std::string::npos);
      EXPECT_DOUBLE_EQ(result.value().statistics.length_uncertainty,
                       options.tolerance);
      const auto* original = model.value().FindNode(NodeId{4000});
      ASSERT_NE(original, nullptr);
      ASSERT_TRUE(original->geometry.has_value());
      EXPECT_TRUE(std::holds_alternative<IntersectionCurveGeometry>(
          model.value().geometry()[*original->geometry].payload));
      CheckReferences(result.value());
    }
}
TEST(OpenSwStep, ExportsIntersectionEdgesOfSheetsWithOneFace) {
  auto options = Options();
  options.binding.intersection = IntersectionEvaluationOptions{1e-7, 1e-9};
  for (const bool swapped : {false, true}) {
    const auto result =
        Export(IntersectionSphericalCap(false, swapped, true), options);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.solids, 0u);
    EXPECT_EQ(result.value().statistics.faces, 1u);
    EXPECT_EQ(result.value().statistics.edges, 1u);
    EXPECT_NE(result.value().text.find("=CIRCLE("), std::string::npos);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ExportsClosedTolerantEdgesOfSplineFaces) {
  auto options = Options();
  options.tolerance = 1e-6;
  const auto result = Export(test::SplineMantleCylinder(), options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 3u);
  EXPECT_EQ(result.value().statistics.edges, 2u);
  EXPECT_EQ(result.value().statistics.solids, 1u);
  CheckReferences(result.value());
  // The upper edge leaves the mantle.
  EXPECT_FALSE(Export(test::SplineMantleCylinder(1e-3), options).ok());
}
TEST(OpenSwStep, ExportsSpindleBandsWithArcsUpToTheAxis) {
  for (const auto& source :
       {test::SpunSpindleBand(),
        test::RotateAndTranslate(test::SpunSpindleBand())}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 3u);
    EXPECT_EQ(result.value().statistics.solids, 1u);
    CheckReferences(result.value());
  }
  // Other bounded arcs are not mapped.
  EXPECT_FALSE(Export(test::SpunSpindleBand(true, .1)).ok());
}
TEST(OpenSwStep, ExportsSpunLemonsAndHorns) {
  for (const auto& source :
       {test::SpunBarrelBand(),
        test::RotateAndTranslate(test::SpunBarrelBand())}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 3u);
    EXPECT_EQ(result.value().statistics.solids, 1u);
    EXPECT_NE(result.value().text.find("=DEGENERATE_TOROIDAL_SURFACE("),
              std::string::npos);
    EXPECT_NE(result.value().text.find(",0.5,1.,.F.)"), std::string::npos);
    CheckReferences(result.value());
  }
  EXPECT_FALSE(Export(test::SpunBarrelBand(true, .1)).ok());
  const auto horn = Export(test::SpunHornBand());
  ASSERT_TRUE(horn.ok()) << horn.error().message;
  EXPECT_NE(horn.value().text.find("=TOROIDAL_SURFACE("), std::string::npos);
  CheckReferences(horn.value());
}
TEST(OpenSwStep, ExportsHolesThatTouchTheirOuterLoopAtAVertex) {
  for (const auto& source :
       {test::TouchingTube(), test::RotateAndTranslate(test::TouchingTube())}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    const auto& text = result.value().text;
    EXPECT_EQ(result.value().statistics.faces, 2u);
    EXPECT_EQ(result.value().statistics.edges, 7u);
    EXPECT_EQ(result.value().statistics.vertices, 6u);
    // The plate has an outer loop and a hole.
    EXPECT_NE(text.find("=FACE_OUTER_BOUND("), std::string::npos);
    std::size_t loops = 0;
    for (auto at = text.find("=EDGE_LOOP("); at != std::string::npos;
         at = text.find("=EDGE_LOOP(", at + 1))
      ++loops;
    EXPECT_EQ(loops, 4u);
    CheckReferences(result.value());
  }
  // The circle crosses the edge at the vertex.
  for (const double turn : {.1, -.1, 1e-3})
    EXPECT_FALSE(Export(test::TouchingTube(turn)).ok()) << turn;
  // It also touches or crosses the opposite edge.
  for (const double depth : {2 + 1e-8, 2., 1.5})
    EXPECT_FALSE(Export(test::TouchingTube(0, depth)).ok()) << depth;
  EXPECT_TRUE(Export(test::TouchingTube(0, 2 + 1e-5)).ok());
  auto options = Options();
  options.max_polygon_checks = 3;
  const auto limited = Export(test::TouchingTube(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, ExportsWindowsThatTouchTheBoundaryOfACylinder) {
  auto options = Options();
  options.tolerance = 1e-5;
  for (const auto& source : {test::PinchedMantle(),
                             test::RotateAndTranslate(test::PinchedMantle())}) {
    const auto result = Export(source, options);
    ASSERT_TRUE(result.ok()) << result.error().message;
    const auto& text = result.value().text;
    EXPECT_EQ(result.value().statistics.faces, 2u);
    EXPECT_EQ(result.value().statistics.edges, 10u);
    EXPECT_EQ(result.value().statistics.vertices, 9u);
    std::size_t loops = 0;
    for (auto at = text.find("=EDGE_LOOP("); at != std::string::npos;
         at = text.find("=EDGE_LOOP(", at + 1))
      ++loops;
    EXPECT_EQ(loops, 3u);
    CheckReferences(result.value());
  }
  EXPECT_FALSE(Export(test::PinchedMantle(1e-3), options).ok());
}
TEST(OpenSwStep, KeepsRingsThatTouchInOneLoop) {
  for (const auto& source : {test::TouchingRings(),
                             test::RotateAndTranslate(test::TouchingRings())}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    const auto& text = result.value().text;
    EXPECT_EQ(result.value().statistics.faces, 1u);
    EXPECT_EQ(result.value().statistics.edges, 6u);
    EXPECT_EQ(result.value().statistics.vertices, 5u);
    const auto loop = text.find("=EDGE_LOOP(");
    ASSERT_NE(loop, std::string::npos);
    EXPECT_EQ(text.find("=EDGE_LOOP(", loop + 1), std::string::npos);
    const auto uses = text.substr(loop, text.find(';', loop) - loop);
    EXPECT_EQ(std::count(uses.begin(), uses.end(), '#'), 6);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, SplitsClosedEdgesAtTheEndOfTheirLoop) {
  for (const auto& source :
       {test::TouchingRings(true),
        test::RotateAndTranslate(test::TouchingRings(true))}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1u);
    EXPECT_EQ(result.value().statistics.edges, 4u);
    EXPECT_EQ(result.value().statistics.vertices, 3u);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ExportsWholeRingsWithAWindow) {
  for (const bool window : {false, true})
    for (const auto& source :
         {test::RingWithWindow(window),
          test::RotateAndTranslate(test::RingWithWindow(window))}) {
      const auto result = Export(source);
      ASSERT_TRUE(result.ok()) << result.error().message;
      const auto& text = result.value().text;
      EXPECT_EQ(result.value().statistics.faces, 1u);
      EXPECT_EQ(result.value().statistics.edges, 4u);
      // Nothing encloses the ring.
      EXPECT_EQ(text.find("=FACE_OUTER_BOUND(") != std::string::npos, window);
      EXPECT_EQ(text.find("=FACE_BOUND(") != std::string::npos, !window);
      CheckReferences(result.value());
    }
}
TEST(OpenSwStep, LeavesPointsOnCylindersOut) {
  for (const auto& source :
       {test::MantleWithPoint(),
        test::RotateAndTranslate(test::MantleWithPoint())}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1u);
    EXPECT_EQ(result.value().statistics.vertices, 5u);
    CheckReferences(result.value());
  }
  EXPECT_FALSE(Export(test::MantleWithPoint(1e-3)).ok());
}
TEST(OpenSwStep, LeavesPointsInPlanesOut) {
  for (const auto& source : {test::DiskWithPoint(),
                             test::RotateAndTranslate(test::DiskWithPoint())}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 2u);
    EXPECT_EQ(result.value().statistics.solids, 1u);
    EXPECT_EQ(result.value().statistics.vertices, 3u);
    CheckReferences(result.value());
  }
  EXPECT_FALSE(Export(test::DiskWithPoint(1e-3)).ok());
}
// The curves on the planes are up to 20 um beside the straight ones.
TEST(OpenSwStep, ExportsEdgesWithinTheirOwnToleranceOnRequest) {
  constexpr double kBow = 2e-5;
  const auto loft = [](double bow, double tolerance) {
    auto f = test::TwistedPrism(0, false, 0, false, bow);
    std::vector<uint32_t> edges;
    for (const auto& node : f.report.nodes)
      if (node.node_type == 16) edges.push_back(node.index);
    for (const auto id : edges) {
      const auto at = [&](const char* name) {
        return test::PointerValue(f, id, name);
      };
      std::vector<test::ModelField> fields{
          test::Pointer("owner", at("owner"), 1029),
          test::Pointer("previous", at("previous"), 16),
          test::Pointer("next", at("next"), 16),
          test::Pointer("halfedge", at("halfedge"), 17),
          test::Pointer("curve", at("curve"), 1008),
          test::Numbers("tolerance", {tolerance})};
      test::RemoveNode(f, id);
      f.Add(16, id, std::move(fields));
    }
    return f;
  };
  auto options = Options();
  options.tolerance = 1e-6;
  EXPECT_FALSE(Export(loft(kBow, 2.1e-5), options).ok());
  options.max_edge_tolerance = 5e-5;
  for (const double bow : {kBow, -kBow}) {
    const auto result = Export(loft(bow, 2.1e-5), options);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 6u);
    EXPECT_EQ(result.value().statistics.edges, 12u);
    EXPECT_EQ(result.value().statistics.solids, 1u);
    EXPECT_GE(result.value().statistics.length_uncertainty, 2.1e-5);
    EXPECT_LT(result.value().statistics.length_uncertainty, 2.5e-5);
    // Only the straight curves are written.
    EXPECT_EQ(result.value().text.find("B_SPLINE_CURVE"), std::string::npos);
    CheckReferences(result.value());
  }
  // Edges that meet the tolerance do not use their own.
  const auto accurate = Export(loft(0, 2.1e-5), options);
  ASSERT_TRUE(accurate.ok()) << accurate.error().message;
  EXPECT_EQ(accurate.value().statistics.length_uncertainty, 1e-6);
  // Both curves can be off by the stored value.
  const auto apart = Export(loft(kBow, 1e-5), options);
  ASSERT_TRUE(apart.ok()) << apart.error().message;
  EXPECT_GE(apart.value().statistics.length_uncertainty, 2.1e-5);
  EXPECT_LT(apart.value().statistics.length_uncertainty, 2.5e-5);
  // The gap is much wider than stored, or the stored one than allowed.
  EXPECT_FALSE(Export(loft(kBow, 4e-6), options).ok());
  EXPECT_FALSE(Export(loft(6e-5, 7e-5), options).ok());
  options.use_source_edge_tolerances = false;
  EXPECT_FALSE(Export(loft(kBow, 2.1e-5), options).ok());
  options.use_source_edge_tolerances = true;
  for (const double invalid : {-1., std::numeric_limits<double>::infinity()}) {
    options.max_edge_tolerance = invalid;
    EXPECT_FALSE(Export(loft(0, 2.1e-5), options).ok());
  }
}
// A vertex lies beside the ends of its edges.
TEST(OpenSwStep, ExportsVerticesWithinTheirOwnToleranceOnRequest) {
  constexpr uint32_t kVertex = 204;
  constexpr double kAway = 2e-5, kStored = 2.5e-5, kMost = 5e-5;
  const auto prism = [](double away, double stored) {
    auto f = test::TwistedPrism(0, false);
    const auto at = [&](const char* name) {
      return test::PointerValue(f, kVertex, name);
    };
    const auto point = at("point");
    std::vector<test::ModelField> fields{
        test::Pointer("owner", at("owner"), 12),
        test::Pointer("previous", at("previous"), 18),
        test::Pointer("next", at("next"), 18),
        test::Pointer("halfedge", at("halfedge"), 17),
        test::Pointer("point", point, 29),
        test::Numbers("tolerance", {stored})};
    test::RemoveNode(f, kVertex);
    f.Add(18, kVertex, std::move(fields));
    for (auto& node : f.report.nodes)
      if (node.index == point)
        for (auto& field : node.fields)
          if (field.values.size() == 3)
            field.values[0] = std::get<double>(field.values[0]) + away;
    return f;
  };
  auto options = Options();
  options.tolerance = 1e-6;
  EXPECT_FALSE(Export(prism(kAway, kStored), options).ok());
  options.max_edge_tolerance = kMost;
  const auto accurate = Export(prism(0, kStored), options);
  ASSERT_TRUE(accurate.ok()) << accurate.error().message;
  EXPECT_EQ(accurate.value().statistics.length_uncertainty, options.tolerance);
  for (const double away : {kAway, -kAway}) {
    const auto result = Export(prism(away, kStored), options);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 6u);
    EXPECT_EQ(result.value().statistics.edges, 12u);
    EXPECT_EQ(result.value().statistics.vertices, 8u);
    EXPECT_GE(result.value().statistics.length_uncertainty, kAway);
    EXPECT_LT(result.value().statistics.length_uncertainty, kStored);
    CheckReferences(result.value());
  }
  // Farther away than stored, or than allowed.
  EXPECT_FALSE(Export(prism(kAway, 1e-5), options).ok());
  EXPECT_FALSE(Export(prism(6e-5, 7e-5), options).ok());
  options.use_source_edge_tolerances = false;
  EXPECT_FALSE(Export(prism(kAway, kStored), options).ok());
}
// The parameter lines of the sides are rational, which planes do not support.
// The curves on the planes serve as edges instead.
TEST(OpenSwStep, ExportsTolerantEdgesBetweenPlanesAndRationalSurfaces) {
  auto f = test::TwistedPrism(0, false);
  constexpr std::array<double, 4> kWeights{1, 1.5, 2, 1.25};
  std::map<uint32_t, std::vector<openparasolid::ScalarValue>> weighted;
  for (auto& node : f.report.nodes) {
    const auto& names = f.report.schemas[node.schema_index].definition.fields;
    if (node.node_type == 126)
      for (std::size_t i = 0; i < names.size(); ++i) {
        if (names[i].name == "rational") node.fields[i].values = {true};
        if (names[i].name == "vertex_dim") node.fields[i].values = {int64_t{4}};
      }
    if (node.node_type != 45 || node.fields[0].values.size() != 12) continue;
    auto& controls = weighted[node.index];
    for (std::size_t i = 0; i < kWeights.size(); ++i) {
      for (std::size_t k = 0; k < 3; ++k)
        controls.emplace_back(
            std::get<double>(node.fields[0].values[3 * i + k]) * kWeights[i]);
      controls.emplace_back(kWeights[i]);
    }
  }
  ASSERT_EQ(weighted.size(), 4u);
  for (auto& [id, controls] : weighted) {
    test::RemoveNode(f, id);
    f.Add(45, id,
          {test::Array("vertices", openparasolid::FieldType::kDouble,
                       std::move(controls))});
  }
  auto options = Options();
  options.tolerance = 1e-6;
  const auto result = Export(f, options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 6u);
  EXPECT_EQ(result.value().statistics.edges, 12u);
  EXPECT_NE(result.value().text.find("RATIONAL_B_SPLINE_SURFACE"),
            std::string::npos);
  EXPECT_EQ(result.value().text.find("RATIONAL_B_SPLINE_CURVE"),
            std::string::npos);
  CheckReferences(result.value());
}
TEST(OpenSwStep, AcceptsTrimsThatEndJustBesideTheKnots) {
  const auto prism = [](double beyond) {
    auto f = test::TwistedPrism(0, false);
    for (auto& node : f.report.nodes) {
      if (node.node_type != 133) continue;
      const auto& names = f.report.schemas[node.schema_index].definition.fields;
      for (std::size_t i = 0; i < names.size(); ++i)
        if (names[i].name == "parm_2") node.fields[i].values = {1 + beyond};
    }
    return f;
  };
  auto options = Options();
  options.tolerance = 1e-6;
  const auto exact = Export(prism(0), options);
  ASSERT_TRUE(exact.ok()) << exact.error().message;
  const auto beside = Export(prism(2e-6), options);
  ASSERT_TRUE(beside.ok()) << beside.error().message;
  EXPECT_EQ(beside.value().text, exact.value().text);
  EXPECT_FALSE(Export(prism(1e-3), options).ok());
}
TEST(OpenSwStep, ExportsSliversThatEndAtOneVertex) {
  auto options = Options();
  options.tolerance = 1e-6;
  const auto result = Export(test::Sliver(), options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 1u);
  EXPECT_EQ(result.value().statistics.edges, 6u);
  CheckReferences(result.value());
  // Lines that touch within their own accuracy.
  EXPECT_FALSE(Export(test::Sliver(5e-8), options).ok());
}
TEST(OpenSwStep,
     ClosedIntersectionRecognitionRetainsBudgetsAndRejectsInvalidCharts) {
  auto options = Options();
  options.binding.intersection = IntersectionEvaluationOptions{1e-7, 1e-9};
  options.max_polygon_checks = 1;
  const auto limited = Export(IntersectionSphericalCap(false, false), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  options.max_polygon_checks = 1000000;
  auto incomplete = IntersectionSphericalCap(false, false);
  test::Set(incomplete, 9101, "type", 'L');
  EXPECT_FALSE(Export(incomplete, options).ok());
  auto wrong_sense = IntersectionSphericalCap(false, false);
  test::Set(wrong_sense, 4000, "sense", '-');
  EXPECT_FALSE(Export(wrong_sense, options).ok());
}
TEST(OpenSwStep, ParsesSphericalCapsAndRetainsCutValidation) {
  auto options = Options();
  options.max_polygon_checks = 1;
  const auto fixture = test::Serialize(test::SphericalCap(-3));
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, options, &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.solids, 1);
  const auto limited = Export(test::PartitionedSphere(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  options.max_polygon_checks = 2;
  const auto sphere = Export(test::PartitionedSphere(3, true), options);
  ASSERT_TRUE(sphere.ok()) << sphere.error().message;
  EXPECT_EQ(sphere.value().statistics.faces, 2);
  EXPECT_EQ(sphere.value().statistics.edges, 1);
  EXPECT_EQ(sphere.value().statistics.solids, 1);
  auto tilted = test::SphericalCap(0, true, false, false);
  constexpr double angle = 1e-6;
  for (auto& node : tilted.report.nodes)
    if (node.index == 4000)
      node.fields[1].values = {0., std::sin(angle), std::cos(angle)};
  const auto great_circle_cap = Export(tilted);
  ASSERT_TRUE(great_circle_cap.ok()) << great_circle_cap.error().message;
  // A cap of radius 3e-4 around the pole of the source frame.
  const auto pole = Export(test::SphericalCap(5 - 1e-8, true, false, false));
  ASSERT_TRUE(pole.ok()) << pole.error().message;
}
TEST(OpenSwStep, ExportsExactSphericalBandsAndClosedTruncatedSpheres) {
  for (const auto& fixture :
       {test::SphericalBand(), test::SphericalBand(0, 3, false, true),
        test::SphericalBand(-3, 3), test::SphericalBand(-3, 0),
        test::SphericalBand(0, 3, true), test::SphericalBand(0, 3, true, true),
        test::ReversedSphericalBand(), test::ReversedSphericalBand(true),
        test::RotateAndTranslate(test::SphericalBand())}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.solids, 1);
    EXPECT_NE(result.value().text.find("=SPHERICAL_SURFACE("),
              std::string::npos);
    CheckReferences(result.value());
  }
  for (const auto& fixture :
       {test::InwardSphericalBand(),
        test::SphericalBand(0, 3, false, false, false, true)}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
    EXPECT_EQ(result.value().statistics.edges, 2);
  }
}
TEST(OpenSwStep, ReframesObliqueSphereCapsAndBandsWithoutMovingSourceCuts) {
  for (const bool solid : {false, true})
    for (const bool band : {false, true}) {
      const auto source = test::ObliqueSphereCut(solid, band);
      const auto result = Export(source);
      ASSERT_TRUE(result.ok()) << result.error().message;
      EXPECT_EQ(result.value().statistics.faces, solid ? (band ? 3 : 2) : 1);
      EXPECT_EQ(result.value().statistics.edges, band ? 2 : 1);
      EXPECT_EQ(result.value().statistics.solids, solid ? 1 : 0);
      const auto bytes = test::Serialize(source);
      ASSERT_TRUE(
          ExportParasolid(bytes.bytes, NodeId{1}, Options(), &bytes.catalog)
              .ok());
    }
}
TEST(OpenSwStep, ChargesWholeSphereAndCutFrameErrorToExistingTolerance) {
  const SphereGeometry sphere{{0, 0, 0}, 5, {0, 0, 1}, {1, 0, 0}};
  const std::array<internal::ConicBoundary, 1> cuts{{{{0, 1.8, 2.4},
                                                      {0, .6, .8},
                                                      {1, 0, 0},
                                                      4,
                                                      4,
                                                      0,
                                                      2 * std::numbers::pi,
                                                      true}}};
  for (const bool distorted_cut : {false, true}) {
    auto source = sphere;
    auto changed = cuts;
    if (distorted_cut)
      changed[0].x_axis.x += 1e-12;
    else
      source.axis.z += 1e-12;
    const auto accepted = internal::ReframeSphereCuts(changed, source, 1e-7);
    ASSERT_TRUE(accepted.ok()) << accepted.error().message;
    EXPECT_GT(accepted.value().remaining_tolerance, 0);
    EXPECT_LT(accepted.value().remaining_tolerance, 1e-7);
    EXPECT_EQ(accepted.value().geometry.center.x, source.center.x);
    EXPECT_EQ(accepted.value().geometry.radius, source.radius);
    EXPECT_FALSE(internal::ReframeSphereCuts(changed, source, 1e-15).ok());
  }
  EXPECT_FALSE(internal::ReframeSphereCuts(cuts, sphere, 0).ok());
  auto partial = cuts;
  partial[0].end = std::numbers::pi;
  const auto framed = internal::ReframeSphereCuts(partial, sphere, 1e-7);
  ASSERT_TRUE(framed.ok());
  uint64_t checks = 1;
  EXPECT_FALSE(
      internal::ValidateSphereLoops(partial, framed.value().geometry, true,
                                    framed.value().remaining_tolerance, checks)
          .ok());
}
TEST(OpenSwStep, RejectsInvalidSphereCutsAndBoundsPairChecks) {
  auto options = Options();
  options.max_polygon_checks = 1;
  const auto result = Export(test::SphericalBand(), options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  auto two_bands = test::SphericalBand(0, 3, true);
  const auto limited = Export(two_bands, options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  for (const auto& fixture :
       {test::SphericalBand(0, 0, false, false, false, true),
        test::SphericalBand(0, 1e-7, false, false, false, true)}) {
    const auto invalid = Export(fixture);
    ASSERT_FALSE(invalid.ok());
    EXPECT_EQ(invalid.error().code, ErrorCode::kInvalidRecord);
  }
  auto wrong = test::SphericalBand(0, 3, false, false, false, true);
  test::Set(wrong, 4001, "sense", '-');
  EXPECT_FALSE(Export(wrong).ok());
  auto outside = test::SphericalBand(0, 3, false, false, false, true);
  for (auto& node : outside.report.nodes)
    if (node.index == 4001) node.fields[3].values = {4.01};
  EXPECT_FALSE(Export(outside).ok());
}
TEST(OpenSwStep, ChecksEntireSphereLatitudeCutsAndRejectsTinyAndEllipseCuts) {
  // A tilted great circle still lies on the sphere; sampled surface membership
  // cannot establish that its whole supporting circle is a latitude cut.
  auto tilted = test::SphericalBand(0, 3, false, false, false, true);
  constexpr double angle = 1e-6;
  for (auto& node : tilted.report.nodes)
    if (node.index == 4000)
      node.fields[1].values = {0., std::sin(angle), std::cos(angle)};
  // The band check rejects the cut, the general region check proves it.
  const auto valid = Export(tilted);
  ASSERT_TRUE(valid.ok()) << valid.error().message;
  // A hole around the pole with a radius of 3e-4 is proven in another frame.
  const auto small =
      Export(test::SphericalBand(0, 5 - 1e-8, false, false, false, true));
  EXPECT_TRUE(small.ok()) << small.error().message;
  // This one is smaller than the tolerance.
  EXPECT_FALSE(
      Export(test::SphericalBand(0, 5 - 1e-15, false, false, false, true))
          .ok());
  auto ellipse = test::SphericalBand(0, 3, false, false, false, true);
  test::RemoveNode(ellipse, 4000);
  ellipse.Add(
      32, 4000,
      {test::Numbers("center", {0, 0, 0}, FieldType::kVector),
       test::Numbers("normal", {0, 0, 1}, FieldType::kVector),
       test::Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
       test::Numbers("major_radius", {5}), test::Numbers("minor_radius", {5}),
       test::ByteValue("sense", '+', FieldType::kCharacter)});
  // With equal radii, the ellipse is a circle on the sphere.
  const auto round = Export(ellipse);
  ASSERT_TRUE(round.ok()) << round.error().message;
  for (auto& node : ellipse.report.nodes)
    if (node.index == 4000) node.fields[4].values = {4.9};
  EXPECT_FALSE(Export(ellipse).ok());
}
TEST(OpenSwStep, RejectsInvertedSphericalSolidsUsingAnalyticVolume) {
  auto inverted = test::SphericalBand();
  for (uint32_t i = 0; i < 3; ++i) {
    test::Set(inverted, 300 + i, "shell", 4);
    test::Set(inverted, 300 + i, "front_shell", 5);
  }
  test::Set(inverted, 4, "face", 300);
  test::Set(inverted, 4, "front_face", 0);
  test::Set(inverted, 5, "face", 0);
  test::Set(inverted, 5, "front_face", 300);
  const auto result = Export(inverted);
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().message.find("signed volume"), std::string::npos);
}
TEST(OpenSwStep, ParsesSphericalBandsThroughBinaryEntryPoint) {
  const auto fixture = test::Serialize(test::SphericalBand());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.faces, 3);
  EXPECT_EQ(result.value().statistics.solids, 1);
}
TEST(OpenSwStep, ExportsCircularFacesWithPolygonalAndCircularHoles) {
  for (const bool two : {false, true})
    for (const bool circle : {false, true})
      for (const bool first : {false, true})
        for (const bool seams : {false, true}) {
          const auto result =
              Export(test::CircularPolygonHoles(two, circle, first, seams));
          ASSERT_TRUE(result.ok()) << result.error().message;
          const auto edges = (two ? 8 : 4) + (circle ? 2 : 1);
          EXPECT_EQ(result.value().statistics.faces, 1);
          EXPECT_EQ(result.value().statistics.edges, edges);
          EXPECT_EQ(result.value().statistics.vertices, edges);
          CheckReferences(result.value());
        }
  for (const auto& fixture :
       {test::CircularPolygonHoles(false, true, false, false, true),
        test::ReorderedCircularPolygonHoles(),
        test::RotateAndTranslate(test::CircularPolygonHoles(true, true))}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
  }
}
TEST(OpenSwStep, PreservesMixedCircleOuterOrientationAndSharedBudget) {
  auto negative = test::CircularPolygonHoles();
  test::Set(negative, 300, "sense", '-');
  for (auto& node : negative.report.nodes)
    if (node.index == 700) node.fields[1].values = {0., 0., -1.};
  const auto result = Export(negative);
  ASSERT_TRUE(result.ok()) << result.error().message;
  auto reversed = test::CircularPolygonHoles();
  test::Set(reversed, 14000, "sense", '-');
  for (auto& node : reversed.report.nodes)
    if (node.index == 14000) node.fields[1].values = {0., 0., -1.};
  ASSERT_TRUE(Export(reversed).ok());
  auto options = Options();
  // Four vertex-to-circle tests and two nonadjacent polygon edge pairs.
  options.max_polygon_checks = 6;
  ASSERT_TRUE(Export(test::CircularPolygonHoles(), options).ok());
  options.max_polygon_checks = 5;
  const auto limited = Export(test::CircularPolygonHoles(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
}
TEST(OpenSwStep, RejectsPolygonHolesOutsideOrTouchingOuterCircle) {
  for (const double radius : {1., std::sqrt(2.), std::sqrt(2.) + 1e-7}) {
    auto fixture = test::CircularPolygonHoles();
    for (auto& node : fixture.report.nodes)
      if (node.index == 14000) node.fields[3].values = {radius};
    const auto result = Export(fixture);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  }
}
TEST(OpenSwStep, RejectsIntersectingOrNestedHolesInsideCircularFaces) {
  for (const Vector3 center : {Vector3{0, 0, 0}, Vector3{0, 1.5, 0},
                               Vector3{0, 2, 0}, Vector3{0, 2 + 1e-7, 0}}) {
    auto fixture = test::CircularPolygonHoles(false, true);
    for (auto& node : fixture.report.nodes)
      if (node.index == 14001)
        node.fields[0].values = {center.x, center.y, center.z};
    const auto result = Export(fixture);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  }
  // A large circular hole enclosing a polygon hole has no edge crossings.
  auto enclosing = test::CircularPolygonHoles(false, true);
  for (auto& node : enclosing.report.nodes)
    if (node.index == 14001) {
      node.fields[0].values = {0., 0., 0.};
      node.fields[3].values = {2.};
    }
  EXPECT_FALSE(Export(enclosing).ok());
  auto nested_circle = test::CircularPolygonHoles(false, true);
  for (auto& node : nested_circle.report.nodes)
    if (node.index == 14001) {
      node.fields[0].values = {0., 0., 0.};
      node.fields[3].values = {.25};
    }
  const auto nested = Export(nested_circle);
  ASSERT_FALSE(nested.ok());
  EXPECT_NE(nested.error().message.find("nested inside"), std::string::npos);
  // Both polygon holes are strictly inside the circle, but one encloses the
  // other without any edge intersections.
  auto nested_polygons = test::PlanarFace({{-3, -3, 0},
                                           {-3, 3, 0},
                                           {3, 3, 0},
                                           {3, -3, 0},
                                           {-1, -1, 0},
                                           {-1, 1, 0},
                                           {1, 1, 0},
                                           {1, -1, 0}},
                                          {{0, 1, 2, 3}, {4, 5, 6, 7}});
  test::ConicLoopSpec outer;
  outer.major = 6;
  test::AddConicFaceLoops(nested_polygons, 300, {outer});
  const auto nested_result = Export(nested_polygons);
  ASSERT_FALSE(nested_result.ok());
  EXPECT_NE(nested_result.error().message.find("Nested hole loops"),
            std::string::npos);
  // Two valid hole profiles become touching or crossing when shifted.
  for (const double shift : {2., 3.}) {
    auto fixture = test::CircularPolygonHoles(true);
    for (auto& node : fixture.report.nodes)
      if (node.node_type == 29 && node.index >= 504 && node.index <= 507)
        node.fields[0].values[0] =
            std::get<double>(node.fields[0].values[0]) - shift;
    for (auto& node : fixture.report.nodes)
      if (node.node_type == 30 && node.index >= 4004 && node.index <= 4007)
        node.fields[0].values[0] =
            std::get<double>(node.fields[0].values[0]) - shift;
    EXPECT_FALSE(Export(fixture).ok());
  }
}
TEST(OpenSwStep, ParsesCircularPolygonHolesThroughBinaryEntryPoint) {
  const auto fixture = test::Serialize(test::ReorderedCircularPolygonHoles());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.edges, 6);
}
TEST(OpenSwStep, ExportsPolygonFacesWithCircularAndPolygonalHoles) {
  for (const bool polygon_hole : {false, true})
    for (const bool hole_first : {false, true})
      for (const bool seams : {false, true}) {
        const auto result =
            Export(test::PolygonCircularHoles(polygon_hole, hole_first, seams));
        ASSERT_TRUE(result.ok()) << result.error().message;
        EXPECT_EQ(result.value().statistics.faces, 1);
        EXPECT_EQ(result.value().statistics.edges, polygon_hole ? 10 : 6);
        EXPECT_EQ(result.value().statistics.vertices, polygon_hole ? 10 : 6);
        EXPECT_NE(result.value().text.find("=FACE_OUTER_BOUND("),
                  std::string::npos);
        CheckReferences(result.value());
      }
  for (const auto& fixture :
       {test::PolygonCircularHoles(true, true, true, true),
        test::RotateAndTranslate(test::PolygonCircularHoles(true))}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
  }
}
TEST(OpenSwStep, ExportsCircularThroughBoresWithExactPlanarCaps) {
  for (const bool seams : {false, true}) {
    const auto result = Export(test::CubeWithCircularBore(seams));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 7);
    EXPECT_EQ(result.value().statistics.edges, 14);
    EXPECT_EQ(result.value().statistics.solids, 1);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, RejectsCircularHolesOutsideOrTouchingPolygonMaterial) {
  for (const Vector3 center :
       {Vector3{-2, 4, 0}, Vector3{1, 4, 0}, Vector3{1 + 1e-7, 4, 0},
        Vector3{6, 4, 0}, Vector3{4.5, 4, 0}}) {
    auto fixture = test::PolygonCircularHoles(true);
    for (auto& node : fixture.report.nodes)
      if (node.index == 14000)
        node.fields[0].values = {center.x, center.y, center.z};
    const auto result = Export(fixture);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  }
  // A circle may enclose an entire polygon hole without crossing its edges.
  auto enclosing = test::PolygonCircularHoles(true);
  for (auto& node : enclosing.report.nodes)
    if (node.index == 14000) {
      node.fields[0].values = {6., 4., 0.};
      node.fields[3].values = {2.};
    }
  ASSERT_FALSE(Export(enclosing).ok());
}
TEST(OpenSwStep, RejectsOverlappingNestedOrIncorrectlyWoundMixedHoles) {
  for (const double radius : {1., .25}) {
    auto fixture = test::PolygonCircularHoles();
    for (auto& node : fixture.report.nodes)
      if (node.index == 14001) {
        node.fields[0].values = {3.5, 4., 0.};
        node.fields[3].values = {radius};
      }
    const auto result = Export(fixture);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::kInvalidRecord);
  }
  auto wrong = test::PolygonCircularHoles();
  test::Set(wrong, 14000, "sense", '+');
  const auto outward = Export(wrong);
  ASSERT_FALSE(outward.ok());
  EXPECT_EQ(outward.error().code, ErrorCode::kInvalidRecord);
  auto negative = test::PolygonCircularHoles(true, true);
  test::Set(negative, 300, "sense", '-');
  for (auto& node : negative.report.nodes)
    if (node.index == 700) node.fields[1].values = {0., 0., -1.};
  const auto result = Export(negative);
  ASSERT_TRUE(result.ok()) << result.error().message;
}
TEST(OpenSwStep, ExportsEllipsesButNoNonplanarMixedConicHoles) {
  auto ellipse = test::PolygonCircularHoles();
  test::RemoveNode(ellipse, 14000);
  ellipse.Add(
      32, 14000,
      {test::Numbers("center", {3, 4, 0}, FieldType::kVector),
       test::Numbers("normal", {0, 0, 1}, FieldType::kVector),
       test::Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
       test::Numbers("major_radius", {1}), test::Numbers("minor_radius", {.5}),
       test::ByteValue("sense", '-', FieldType::kCharacter)});
  const auto exported = Export(ellipse);
  ASSERT_TRUE(exported.ok()) << exported.error().message;
  EXPECT_NE(exported.value().text.find("=ELLIPSE("), std::string::npos);
  auto tilted = test::PolygonCircularHoles();
  constexpr double angle = 1e-6;
  for (auto& node : tilted.report.nodes)
    if (node.index == 14000)
      node.fields[1].values = {0., std::sin(angle), std::cos(angle)};
  const auto outside = Export(tilted);
  ASSERT_FALSE(outside.ok());
  EXPECT_EQ(outside.error().code, ErrorCode::kInvalidRecord);
  EXPECT_NE(outside.error().message.find("Complete conic boundary"),
            std::string::npos);
  for (const double span : {-std::numbers::pi, -4 * std::numbers::pi}) {
    auto options = Options();
    options.fin_intervals = {{NodeId{11000}, 0, span}};
    EXPECT_FALSE(Export(test::PolygonCircularHoles(), options).ok());
  }
  for (const auto center : {Vector3{6, 7.5, 0}, Vector3{3.5, 5.5, 0}}) {
    auto concave = test::PolygonCircularHoles(false, false, false, true);
    for (auto& node : concave.report.nodes)
      if (node.index == 14000)
        node.fields[0].values = {center.x, center.y, center.z};
    EXPECT_FALSE(Export(concave).ok());
  }
}
TEST(OpenSwStep, BoundsMixedHoleChecksAndParsesBinarySources) {
  auto options = Options();
  // Square self-comparisons: 2; two circles: 2*(4 distances+4 ray tests);
  // one circle-pair comparison: 1. All share the same per-body budget.
  options.max_polygon_checks = 19;
  const auto result = Export(test::PolygonCircularHoles(), options);
  ASSERT_TRUE(result.ok()) << result.error().message;
  options.max_polygon_checks = 18;
  const auto limited = Export(test::PolygonCircularHoles(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  const auto fixture = test::Serialize(test::CubeWithCircularBore());
  const auto binary =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(binary.ok()) << binary.error().message;
  EXPECT_EQ(binary.value().statistics.solids, 1);
}
TEST(OpenSwStep, ExportsConvexLineArcAndSplitCircleBoundariesExactly) {
  for (const auto& fixture :
       {test::RoundedRectangle(), test::RoundedRectangle(true),
        test::HalfDisk(), test::CircularLens(), test::MajorCircularSegment(),
        test::SplitCircle()}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
    CheckReferences(result.value());
  }
  const auto rectangle = Export(test::RoundedRectangle());
  ASSERT_TRUE(rectangle.ok());
  EXPECT_EQ(rectangle.value().statistics.vertices, 8);
  EXPECT_EQ(rectangle.value().statistics.edges, 8);
  const auto half = Export(test::HalfDisk());
  ASSERT_TRUE(half.ok());
  EXPECT_EQ(half.value().statistics.vertices, 2);
  EXPECT_EQ(half.value().statistics.edges, 2);
}
TEST(OpenSwStep, BoundsCornerChecksAndExportsCertifiedConcaveContours) {
  auto options = Options();
  options.max_polygon_checks = 8;
  const auto exact = Export(test::RoundedRectangle(), options);
  ASSERT_TRUE(exact.ok()) << exact.error().message;
  options.max_polygon_checks = 7;
  const auto limited = Export(test::RoundedRectangle(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  const auto concave = Export(test::ConcaveArcFace());
  ASSERT_TRUE(concave.ok()) << concave.error().message;
  const auto repeated = Export(test::SplitCircle(true));
  ASSERT_FALSE(repeated.ok());
  EXPECT_EQ(repeated.error().code, ErrorCode::kInvalidRecord);
}
TEST(OpenSwStep, UsesGeneralCertificateForSimpleConcaveEllipticBounds) {
  const auto fixture = test::EllipticProfile(test::ConcaveArcFace());
  uint64_t checks = 1000;
  const auto convex = ValidateSplineFace(fixture, checks);
  ASSERT_FALSE(convex.ok());
  ASSERT_EQ(convex.error().code, ErrorCode::kUnsupportedFormat);
  const auto result = Export(fixture);
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto binary = test::Serialize(fixture);
  const auto parsed =
      ExportParasolid(binary.bytes, NodeId{1}, Options(), &binary.catalog);
  ASSERT_TRUE(parsed.ok()) << parsed.error().message;
  EXPECT_EQ(parsed.value().text, result.value().text);
}
TEST(OpenSwStep, HandlesConvexArcsOnTranslatedAndNegativelySensedPlanes) {
  auto negative = test::RoundedRectangle();
  test::Set(negative, 300, "sense", '-');
  for (auto& node : negative.report.nodes)
    if (node.index == 700) node.fields[1].values = {0., 0., -1.};
  for (const auto& fixture :
       {negative, test::RotateAndTranslate(test::RoundedRectangle())}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
  }
}
TEST(OpenSwStep, ExportsConvexEllipseArcsWithoutApproximation) {
  for (const auto& fixture :
       {test::HalfEllipse(), test::MixedConicLens(),
        test::EllipticProfile(test::RoundedRectangle()),
        test::EllipticProfile(test::RoundedRectangle(true)),
        test::EllipticProfile(test::CircularLens()),
        test::EllipticProfile(test::MajorCircularSegment()),
        test::EllipticProfile(test::SplitCircle()),
        test::RotateAndTranslate(test::HalfEllipse()),
        test::EllipticProfile(test::HalfDisk(), 100)}) {
    const auto result = Export(fixture);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1);
    EXPECT_NE(result.value().text.find("=ELLIPSE("), std::string::npos);
    CheckReferences(result.value());
  }
}
TEST(OpenSwStep, ValidatesEllipseCurvaturePlaneAndSharedCornerBudget) {
  const auto concave = Export(test::EllipticProfile(test::ConcaveArcFace()));
  ASSERT_TRUE(concave.ok()) << concave.error().message;
  const auto repeated = Export(test::EllipticProfile(test::SplitCircle(true)));
  ASSERT_FALSE(repeated.ok());
  EXPECT_EQ(repeated.error().code, ErrorCode::kInvalidRecord);
  auto options = Options();
  options.max_polygon_checks = 2;
  ASSERT_TRUE(Export(test::HalfEllipse(), options).ok());
  options.max_polygon_checks = 1;
  const auto limited = Export(test::HalfEllipse(), options);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  auto negative = test::HalfEllipse();
  test::Set(negative, 300, "sense", '-');
  for (auto& node : negative.report.nodes)
    if (node.index == 700) node.fields[1].values = {0., 0., -1.};
  ASSERT_TRUE(Export(negative).ok());
  auto reversed_normal = test::HalfEllipse();
  test::Set(reversed_normal, 4001, "sense", '-');
  for (auto& node : reversed_normal.report.nodes)
    if (node.index == 4001) node.fields[1].values = {0., 0., -1.};
  ASSERT_TRUE(Export(reversed_normal).ok());
  auto tilted = test::HalfEllipse();
  for (auto& node : tilted.report.nodes)
    if (node.index == 4001)
      node.fields[1].values = {0., std::sqrt(.5), std::sqrt(.5)};
  const auto outside = Export(tilted);
  ASSERT_FALSE(outside.ok());
  EXPECT_EQ(outside.error().code, ErrorCode::kInvalidRecord);
}
TEST(OpenSwStep, ParsesConvexEllipseFacesThroughTheBinaryEntryPoint) {
  const auto fixture =
      test::Serialize(test::EllipticProfile(test::CircularLens()));
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.edges, 2);
}
TEST(OpenSwStep, ParsesConvexArcFacesThroughTheBinaryEntryPoint) {
  const auto fixture = test::Serialize(test::RoundedRectangle());
  const auto result =
      ExportParasolid(fixture.bytes, NodeId{1}, Options(), &fixture.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  EXPECT_EQ(result.value().statistics.edges, 8);
}
class StepFileTest : public testing::Test {
 protected:
  std::filesystem::path root;
  void SetUp() override {
    root = std::filesystem::path(testing::TempDir()) /
           ("openswstep-" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
  }
  void TearDown() override {
    std::error_code error;
    std::filesystem::remove_all(root, error);
  }
};
TEST_F(StepFileTest, ExportsModernSolidWorksContainerAndWritesStepFile) {
  const auto source = test::Serialize(test::Square());
  const auto compressed = openswx::test::DeflateZlib(source.bytes);
  std::vector<uint8_t> wrapped{0x23, 0x1d, 0xd5, 0x71, 0xda, 0x81, 0x48, 0xa2,
                               0xa8, 0x58, 0x98, 0xb2, 0x1b, 0x89, 0xef, 0x99};
  openswx::test::AppendU32Le(&wrapped,
                             static_cast<uint32_t>(source.bytes.size()));
  openswx::test::AppendU32Le(&wrapped,
                             static_cast<uint32_t>(compressed.size()));
  wrapped.insert(wrapped.end(), compressed.begin(), compressed.end());
  const auto file =
      openswx::test::MakeModernChunkFile("SectionBodies/View-0", wrapped);
  const auto path = root / "sample.sldprt";
  {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(file.data()),
              static_cast<std::streamsize>(file.size()));
  }
  const auto result =
      ExportSolidWorksFile(path, 0, NodeId{1}, Options(), &source.catalog);
  ASSERT_TRUE(result.ok()) << result.error().message;
  const auto written = WriteStepFile(result.value(), root / "sample.step");
  ASSERT_TRUE(written.ok());
  EXPECT_EQ(written.value(), result.value().text.size());
  std::ifstream input(root / "sample.step", std::ios::binary);
  const std::string contents((std::istreambuf_iterator<char>(input)), {});
  EXPECT_EQ(contents, result.value().text);
  EXPECT_FALSE(
      ExportSolidWorksFile(path, 1, NodeId{1}, Options(), &source.catalog)
          .ok());
  auto options = Options();
  options.parsing.max_input_bytes = 1;
  const auto limited =
      ExportSolidWorksFile(path, 0, NodeId{1}, options, &source.catalog);
  ASSERT_FALSE(limited.ok());
  EXPECT_EQ(limited.error().code, ErrorCode::kResourceLimit);
  EXPECT_FALSE(
      WriteStepFile(result.value(), root / "missing" / "sample.step").ok());
}
TEST(OpenSwStep, ExportsToriUpToTheirPolesOnTheAxis) {
  for (const double major : {.5, -.5}) {
    const auto source = test::SpindleCap(major);
    for (const auto& f : {source, test::RotateAndTranslate(source)}) {
      const auto result = Export(f);
      ASSERT_TRUE(result.ok()) << major << ": " << result.error().message;
      EXPECT_EQ(result.value().statistics.solids, 1u);
      EXPECT_EQ(result.value().statistics.faces, 2u);
      EXPECT_EQ(result.value().statistics.edges, 1u);
      // STEP has no torus with a negative major radius.
      EXPECT_NE(result.value().text.find(major > 0 ? "=TOROIDAL_SURFACE("
                                                   : "=DEGENERATE_TOROIDAL_"
                                                     "SURFACE("),
                std::string::npos);
      CheckReferences(result.value());
    }
    // The vertex is beside the pole, or at the other one.
    for (const double z : {0., .8, -std::sqrt(.75)}) {
      auto wrong = source;
      for (auto& node : wrong.report.nodes)
        if (node.index == 8000) node.fields[0].values = {0., 0., z};
      EXPECT_FALSE(Export(wrong).ok()) << major << ' ' << z;
    }
  }
}
TEST(OpenSwStep, EnclosesTheVolumeOfToriUpToTheirPoles) {
  constexpr double kPi = std::numbers::pi;
  for (const double major : {.5, -.5})
    for (const int side : {1, -1}) {
      const TorusGeometry torus{{}, {0, 0, 1}, major, 1, {1, 0, 0}};
      const double radius = major + std::sqrt(.75);
      const GeometryPayload circle =
          CircleGeometry{{0, 0, side * .5}, {0, 0, 1}, {1, 0, 0}, radius};
      const std::vector<std::vector<internal::PlanarCurve>> loops{
          {{&circle, side > 0 ? 0 : 2 * kPi, side > 0 ? 2 * kPi : 0}}};
      // Between the cut and the pole, and the cone from there to the origin.
      double expected = 0;
      const double from = kPi / 6, to = std::acos(-major);
      constexpr unsigned kSteps = 20000;
      for (unsigned i = 0; i < kSteps; ++i) {
        const double v = std::lerp(from, to, (i + .5) / kSteps),
                     r = major + std::cos(v);
        expected += kPi * r * r * std::cos(v) * (to - from) / kSteps;
      }
      expected += kPi * radius * radius * .5 / 3;
      uint64_t checks = 10000000;
      const auto region = internal::ValidateAnalyticRegion(
          loops, torus, true, {}, 1e-7, checks, nullptr, side);
      ASSERT_TRUE(region.ok()) << region.error().message;
      const auto& volume = region.value().patch.volume6;
      EXPECT_LE(volume.low, 6 * expected + 1e-6);
      EXPECT_GE(volume.high, 6 * expected - 1e-6);
      EXPECT_LT(volume.high - volume.low, .1 * expected);
      // The region lies on the other side of the circle.
      for (const auto& [natural, pole] :
           {std::pair{true, -side}, std::pair{false, side}})
        EXPECT_FALSE(internal::ValidateAnalyticRegion(
                         loops, torus, natural, {}, 1e-7, checks, nullptr, pole)
                         .ok());
    }
  // A ring has no pole.
  const TorusGeometry ring{{}, {0, 0, 1}, 3, 1, {1, 0, 0}};
  const GeometryPayload circle =
      CircleGeometry{{0, 0, 1}, {0, 0, 1}, {1, 0, 0}, 3};
  const std::vector<std::vector<internal::PlanarCurve>> loops{
      {{&circle, 0, 2 * kPi}}};
  uint64_t checks = 10000000;
  EXPECT_FALSE(internal::ValidateAnalyticRegion(loops, ring, true, {}, 1e-7,
                                                checks, nullptr, 1)
                   .ok());
}
TEST(OpenSwStep, ExportsNarrowFacesOfFlatCones) {
  // The face is only a tolerance high along the axis, but a hundred wide.
  constexpr double kPi = std::numbers::pi, kSlope = 100, kWidth = 1e-5;
  const double length = std::hypot(1, kSlope);
  const ConeGeometry cone{{},         {0, 0, 1}, 1, kSlope / length,
                          1 / length, {1, 0, 0}};
  const GeometryPayload inner = CircleGeometry{{}, {0, 0, 1}, {1, 0, 0}, 1},
                        outer = CircleGeometry{{0, 0, kWidth / kSlope},
                                               {0, 0, 1},
                                               {1, 0, 0},
                                               1 + kWidth};
  const auto validate = [&](const GeometryPayload& far) {
    const std::vector<std::vector<internal::PlanarCurve>> loops{
        {{&inner, 0, 2 * kPi}}, {{&far, 2 * kPi, 0}}};
    uint64_t checks = 10000000;
    return internal::ValidateAnalyticRegion(loops, cone, true, {}, 1e-7,
                                            checks);
  };
  const auto region = validate(outer);
  ASSERT_TRUE(region.ok()) << region.error().message;
  EXPECT_FALSE(validate(inner).ok());
}
TEST(OpenSwStep, ExportsTurnedFacesWithSplineProfiles) {
  using test::SpunProfile;
  for (const auto kind : {SpunProfile::kQuadratic, SpunProfile::kQuartic,
                          SpunProfile::kRational}) {
    SCOPED_TRACE(static_cast<int>(kind));
    const auto source = test::SpunSplineQuarter(kind);
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.solids, 1u);
    EXPECT_EQ(result.value().statistics.faces, 5u);
    EXPECT_EQ(result.value().statistics.edges, 9u);
    EXPECT_NE(result.value().text.find("RATIONAL_B_SPLINE_SURFACE("),
              std::string::npos);
    CheckReferences(result.value());
    auto wrong = source;
    test::Set(wrong, 704, "sense", '+');
    EXPECT_FALSE(Export(wrong).ok());
  }
}
TEST(OpenSwStep, ExportsCompleteTurnsOfSplineProfiles) {
  // A barrel with the radius 3 at its ends and `middle` as the middle control.
  const auto barrel = [](double middle, double end, char sense) {
    auto f = test::Cylinder();
    test::RemoveNode(f, 702);
    test::AddBCurve(f, 9000, 2, 3, {3., 0., 0., middle, 0., 1., end, 0., 2.},
                    {0., 1.});
    const auto null_vector = [](const char* name) -> test::ModelField {
      return {{name, FieldType::kVector},
              {std::monostate{}, std::monostate{}, std::monostate{}}};
    };
    const auto null_number = [](const char* name) -> test::ModelField {
      return {{name, FieldType::kDouble}, {std::monostate{}}};
    };
    f.Add(68, 702,
          {test::Pointer("profile", 9000, 1008),
           test::Numbers("base", {0, 0, 0}, FieldType::kVector),
           test::Numbers("axis", {0, 0, 1}, FieldType::kVector),
           null_vector("start"), null_vector("end"), null_vector("x_axis"),
           null_number("start_param"), null_number("end_param"),
           null_number("scale"),
           test::ByteValue("sense", sense, FieldType::kCharacter)});
    return f;
  };
  for (const double middle : {2., 4.}) {
    SCOPED_TRACE(middle);
    const auto result = Export(barrel(middle, 3, '-'));
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.solids, 1u);
    EXPECT_EQ(result.value().statistics.faces, 3u);
    EXPECT_NE(result.value().text.find("RATIONAL_B_SPLINE_SURFACE("),
              std::string::npos);
    CheckReferences(result.value());
    // Turned inside out, and with an edge beside the surface.
    EXPECT_FALSE(Export(barrel(middle, 3, '+')).ok());
    EXPECT_FALSE(Export(barrel(middle, 3.001, '-')).ok());
  }
}
// A cone face between two generators from the apex and an arc of radius 3.
test::ModelFixture ConeTip(double span, bool inward, bool narrowing,
                           double shift = 0) {
  constexpr double kRadius = 3, kHeight = 2;
  const double base = narrowing ? -kHeight : kHeight;
  auto f = test::Polyhedron(
      {{shift, 0, 0},
       {kRadius, 0, base},
       {kRadius * std::cos(span), kRadius * std::sin(span), base}},
      {inward == narrowing ? std::vector<unsigned>{0, 2, 1}
                           : std::vector<unsigned>{0, 1, 2}});
  for (const auto& node : f.report.nodes)
    if (node.node_type == 16) {
      const auto fin = test::PointerValue(f, node.index, "halfedge");
      const auto a = test::PointerValue(f, test::PointerValue(f, fin, "other"),
                                        "vertex"),
                 b = test::PointerValue(f, fin, "vertex");
      if (a == 200 || b == 200) continue;
      test::CircleBasis(f, test::PointerValue(f, node.index, "curve"),
                        {0, 0, base}, kRadius);
      break;
    }
  test::ConeBasis(f, 700, (narrowing ? -1 : 1) * kRadius / kHeight);
  for (auto& node : f.report.nodes)
    if (node.index == 700) node.fields[2].values = {0.};
  test::Set(f, 300, "sense", inward ? '-' : '+');
  return f;
}
TEST(OpenSwStep, ExportsConeFacesWithACornerAtTheApex) {
  for (const double span :
       {std::numbers::pi / 2, std::numbers::pi, 1.5 * std::numbers::pi})
    for (const bool inward : {false, true})
      for (const bool narrowing : {false, true}) {
        SCOPED_TRACE(::testing::Message() << span << inward << narrowing);
        const auto fixture = ConeTip(span, inward, narrowing);
        for (const auto& source :
             {fixture, test::RotateAndTranslate(fixture)}) {
          const auto result = Export(source);
          ASSERT_TRUE(result.ok()) << result.error().message;
          EXPECT_EQ(result.value().statistics.faces, 1u);
          EXPECT_EQ(result.value().statistics.edges, 3u);
          EXPECT_EQ(result.value().statistics.vertices, 3u);
          CheckReferences(result.value());
        }
      }
  // The edges meet beside the apex and leave the cone.
  EXPECT_FALSE(Export(ConeTip(std::numbers::pi, false, false, 1e-3)).ok());
}
// A cone face between the circle z = 1 and the plane z = x / 4 + 3 / 2. The
// origin of the cone is its apex, which the face does not reach.
test::ModelFixture ObliqueCutCone() {
  constexpr double kTurn = 1.2, kSlope = .25, kLevel = 1.5;
  const double x = std::cos(kTurn), y = std::sin(kTurn);
  // The axis passes a focus of the ellipse, seen along the axis.
  const double top = kLevel / (1 - kSlope * x), front = kLevel / (1 - kSlope),
               major = kLevel / (1 - kSlope * kSlope),
               minor = kLevel / std::sqrt(1 - kSlope * kSlope),
               middle = major * kSlope, length = std::hypot(1., kSlope);
  auto f = test::Polyhedron(
      {{1, 0, 1}, {x, y, 1}, {top * x, top * y, top}, {front, 0, front}},
      {{0, 1, 2, 3}});
  test::ConeBasis(f, 700, 1);
  for (auto& node : f.report.nodes)
    if (node.index == 700) node.fields[2].values = {0.};
  test::Set(f, 300, "sense", '+');
  test::CircleBasis(f, 4000, {0, 0, 1});
  test::RemoveNode(f, 4002);
  f.Add(32, 4002,
        {test::Numbers("center", {middle, 0, kLevel + middle * kSlope},
                       FieldType::kVector),
         test::Numbers("normal", {-kSlope / length, 0, 1 / length},
                       FieldType::kVector),
         test::Numbers("x_axis", {1 / length, 0, kSlope / length},
                       FieldType::kVector),
         test::Numbers("major_radius", {major * length}),
         test::Numbers("minor_radius", {minor}),
         test::ByteValue("sense", '-', FieldType::kCharacter)});
  return f;
}
TEST(OpenSwStep, ExportsObliqueCutConesWithTheirOriginAtTheApex) {
  const auto fixture = ObliqueCutCone();
  for (const auto& source : {fixture, test::RotateAndTranslate(fixture)}) {
    const auto result = Export(source);
    ASSERT_TRUE(result.ok()) << result.error().message;
    EXPECT_EQ(result.value().statistics.faces, 1u);
    EXPECT_EQ(result.value().statistics.edges, 4u);
    CheckReferences(result.value());
  }
}
Result<internal::BodyShape> Shape(const test::ModelFixture& f, double tolerance,
                                  double fine_tolerance) {
  const auto model = ModelBuilder::Build(f.report);
  if (!model.ok()) return Result<internal::BodyShape>::Err(model.error());
  auto options = Options();
  options.tolerance = tolerance;
  return internal::ExportShape(model.value(), NodeId{1}, options,
                               fine_tolerance);
}
TEST(OpenSwStep, ProvesNarrowBandsWithTheFineTolerance) {
  constexpr double kCoarse = 2.5e-6, kFine = 1e-7;
  const auto thin = [](double height) {
    auto disk = test::Cylinder();
    for (auto& node : disk.report.nodes)
      if (node.index == 4001 || node.index == 701)
        node.fields[0].values = {0., 0., height};
    return disk;
  };
  EXPECT_FALSE(Shape(thin(kCoarse), kCoarse, 0).ok());
  const auto fine = Shape(thin(kCoarse), kCoarse, kFine);
  ASSERT_TRUE(fine.ok()) << fine.error().message;
  EXPECT_EQ(fine.value().statistics.faces, 3u);
  // It is even narrower than the fine tolerance.
  EXPECT_FALSE(Shape(thin(kFine / 2), kCoarse, kFine).ok());
}
// A rectangle whose loop visits the vertex 0 twice: the second time, it runs
// around a circular hole that begins at this distance from the edge.
test::ModelFixture PinchedPlate(double gap) {
  auto f = test::Polyhedron({{0, 0, 0},
                             {2, 0, 0},
                             {2, 3, 0},
                             {-2, 3, 0},
                             {-2, 0, 0},
                             {-1, 1 + gap, 0},
                             {0, 2 + gap, 0}},
                            {{0, 1, 2, 3, 4, 0, 5, 6}});
  std::vector<std::pair<uint32_t, char>> arcs;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = test::PointerValue(f, node.index, "halfedge");
    const std::pair ends{
        test::PointerValue(f, test::PointerValue(f, fin, "other"), "vertex"),
        test::PointerValue(f, fin, "vertex")};
    if (ends.second >= 205)
      arcs.emplace_back(test::PointerValue(f, node.index, "curve"),
                        ends == std::pair{200u, 206u} ? '+' : '-');
  }
  for (const auto& [curve, sense] : arcs)
    test::CircleBasis(f, curve, {0, 1 + gap, 0}, 1, sense);
  return f;
}
TEST(OpenSwStep, SplitsPlanarLoopsThatVisitAVertexTwice) {
  constexpr double kCoarse = 1e-6, kFine = 1e-7;
  const auto shape = Shape(PinchedPlate(6e-7), kCoarse, kFine);
  ASSERT_TRUE(shape.ok()) << shape.error().message;
  EXPECT_EQ(shape.value().statistics.faces, 1u);
  EXPECT_EQ(shape.value().statistics.edges, 8u);
  EXPECT_EQ(shape.value().statistics.vertices, 7u);
  // Curves that touch or cross each other are not proven.
  for (const double gap : {0., -6e-7})
    EXPECT_FALSE(Shape(PinchedPlate(gap), kCoarse, kFine).ok()) << gap;
}
}  // namespace
}  // namespace openswstep
