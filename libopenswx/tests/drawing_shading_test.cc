// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "openswx/drawing_geometry.h"

namespace openswx {
namespace {

using Bytes = std::vector<uint8_t>;
using Rgb = std::array<uint8_t, 3>;

template <typename T>
void Append(Bytes& data, T value) {
  const std::size_t offset = data.size();
  data.resize(offset + sizeof(value));
  std::memcpy(data.data() + offset, &value, sizeof(value));
}

void AppendRaw(Bytes& data, std::initializer_list<uint8_t> bytes) {
  data.insert(data.end(), bytes);
}

void AppendText(Bytes& data, std::string_view text) {
  data.insert(data.end(), text.begin(), text.end());
}

void AppendString(Bytes& data, std::string_view text) {
  AppendRaw(data, {0xFF, 0xFE, 0xFF, static_cast<uint8_t>(text.size())});
  for (const char c : text) AppendRaw(data, {static_cast<uint8_t>(c), 0});
}

/// A colour that only reflects diffuse light, behind its object tag.
void AppendMaterial(Bytes& data, Rgb rgb) {
  AppendRaw(data, {0x10, 0x80, rgb[0], rgb[1], rgb[2], 0, 0, 0, 0, 0, 0xC0,
                   0xC0, 0xC0, 0});
  AppendString(data, "");
  AppendString(data, "");
  for (const double factor : {1.0, 1.0, 0.0, 0.5, 0.0, 0.0})
    Append(data, factor);
}

/// The values in front of each reference to a material.
void AppendReferenceMark(Bytes& data) {
  AppendRaw(data, {1, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF});
}

void AppendDescriptor(Bytes& data, uint32_t size, uint32_t kind,
                      uint32_t count) {
  for (const uint32_t value : {size, kind, 2u, count}) Append(data, value);
}

/// The square from (x, 0, 0) to (x + 1, 1, 0) that faces +Z.
void AppendSquare(Bytes& data, float x) {
  AppendDescriptor(data, 4u, 8u, 1u);
  Append(data, uint32_t{4});
  AppendDescriptor(data, 12u, 100u, 4u);
  for (const float value :
       {x, 0.F, 0.F, x + 1.F, 0.F, 0.F, x, 1.F, 0.F, x + 1.F, 1.F, 0.F})
    Append(data, value);
  AppendDescriptor(data, 12u, 100u, 4u);
  for (int corner = 0; corner < 4; ++corner) {
    for (const float value : {0.F, 0.F, 1.F}) Append(data, value);
  }
  AppendDescriptor(data, 4u, 8u, 0u);
  AppendDescriptor(data, 4u, 8u, 1u);
  Append(data, uint32_t{6});
  AppendDescriptor(data, 1u, 8u, 0u);
}

void AppendFaceClass(Bytes& data) {
  constexpr std::string_view kClass = "uoTempFaceTessData_c";
  AppendRaw(data, {0xFF, 0xFF, 1, 0, kClass.size(), 0});
  AppendText(data, kClass);
  Append(data, uint32_t{2});
  Append(data, uint32_t{1});
}

void AppendBodyProperties(Bytes& data) {
  constexpr std::string_view kClass = "uoBodyPropInfo_c";
  AppendReferenceMark(data);
  AppendRaw(data, {0xFF, 0xFF, 1, 0, kClass.size(), 0});
  AppendText(data, kClass);
}

struct Component {
  std::string_view name;
  std::optional<std::array<double, 9>> rotation;
  Vec3 translation;
  double scale = 1.0;
  std::optional<Rgb> colour;
  /// The record of the top assembly in this configuration precedes it.
  std::string_view top_configuration = {};
  std::optional<std::array<Vec3, 2>> box = {};
  std::string_view document = "part";
  /// The centre of the sphere around the model, otherwise that of the box.
  std::optional<Vec3> centre = {};
  double radius = 0.0;
  /// A mesh of its own, one square at `cut_x`, as a section assembly has.
  std::optional<float> cut_x = {};
};

void AppendComponent(Bytes& data, const Component& component) {
  // The first one follows the name of its class, the others refer to that.
  if (data.back() != 'c') AppendRaw(data, {0x0F, 0x80});
  AppendString(data, component.name);
  data.push_back(component.rotation ? 1u : 0u);
  if (component.rotation) {
    for (const double value : *component.rotation) Append(data, value);
  }
  for (const double value : {component.translation.x, component.translation.y,
                             component.translation.z, component.scale})
    Append(data, value);
  const std::size_t box = data.size() + 1u;
  data.resize(data.size() + 81u, 0u);
  if (component.box) {
    const auto& [a, b] = *component.box;
    const Vec3 centre = component.centre.value_or(
        Vec3{(a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2});
    const std::array<double, 10> values = {
        centre.x, centre.y, centre.z, a.x, a.y, a.z,
        b.x,      b.y,      b.z,      component.radius};
    std::memcpy(data.data() + box, values.data(), sizeof(values));
  }
  if (component.colour)
    AppendMaterial(data, *component.colour);
  else
    AppendRaw(data, {0, 0});
  AppendString(data, "Default");
  AppendString(data, component.document);
  AppendString(data,
               "C:\\models\\" + std::string(component.document) + ".SLDPRT");
}

constexpr std::array<double, 9> kQuarterTurn = {0, 1, 0, -1, 0, 0, 0, 0, 1};
constexpr std::array<double, 9> kMirrored = {-1, 0, 0, 0, 1, 0, 0, 0, 1};
constexpr Rgb kRed = {200, 0, 0};
constexpr Rgb kGreen = {0, 200, 0};
constexpr Rgb kBlue = {0, 0, 200};

/// Whether the component is the record of a subassembly.
bool IsSubassembly(const Component& component) {
  return component.document == "sub";
}

/// One view of an assembly with the given components. The first part contains
/// the mesh, a square with a colour of its own and one with that of the body.
Bytes AssemblyCache(std::span<const Component> components,
                    std::span<const std::string_view> shown) {
  constexpr std::string_view kBucket = "uiViewBucket_c";
  Bytes data{1, 0, 0, 0, 0xFF, 0xFF, 1, 0, kBucket.size(), 0};
  AppendText(data, kBucket);
  for (const double value : {0.0, 0.0, 1.0, 1.0, 10.0}) Append(data, value);
  // An edge behind all faces.
  AppendRaw(data, {0, 0, 0x21, 3, 0, 0, 2, 0, 0, 0});
  for (const double value : {0.2, 0.5, -0.3, 0.4, 0.5, -0.3})
    Append(data, value);
  AppendString(data, "asm@View1");
  for (const std::string_view name : shown) {
    AppendString(data, name);
    data.push_back(2u);
  }
  // The first class after the views ends them. The record of a subassembly has
  // another one than that of a part.
  const std::string_view record_class =
      !components.empty() && IsSubassembly(components.front())
          ? "uoTempSubAssemblySHDData_c"
          : "uoTempAssemblySHDData_c";
  AppendRaw(data,
            {0xFF, 0xFF, 1, 0, static_cast<uint8_t>(record_class.size()), 0});
  AppendText(data, record_class);
  bool first = true;
  for (const Component& component : components) {
    if (!component.top_configuration.empty()) {
      AppendString(data, "asm");
      data.push_back(0u);
      for (const double value : {0.0, 0.0, 0.0, 1.0}) Append(data, value);
      data.resize(data.size() + 83u, 0u);
      AppendString(data, component.top_configuration);
    }
    AppendComponent(data, component);
    if (component.cut_x) {
      AppendFaceClass(data);
      AppendSquare(data, *component.cut_x);
      AppendReferenceMark(data);
      AppendRaw(data, {0, 0});
      AppendBodyProperties(data);
      AppendReferenceMark(data);
      AppendMaterial(data, kBlue);
      continue;
    }
    if (!first || IsSubassembly(component)) continue;
    first = false;
    AppendFaceClass(data);
    AppendSquare(data, 0.F);
    AppendReferenceMark(data);
    AppendMaterial(data, kRed);
    AppendSquare(data, 1.F);
    AppendReferenceMark(data);
    AppendRaw(data, {0, 0});
    AppendBodyProperties(data);
    AppendReferenceMark(data);
    AppendMaterial(data, kGreen);
  }
  return data;
}

void AppendLight(Bytes& data, std::string_view class_name,
                 std::array<double, 3> factors, bool fixed_to_model,
                 std::string_view name, Vec3 direction) {
  AppendText(data, class_name);
  for (const double value : factors) Append(data, value);
  Append(data, uint32_t{0x00FFFFFF});
  Append(data, uint32_t{0});
  Append(data, uint32_t{fixed_to_model ? 1u : 0u});
  Append(data, uint32_t{0});
  Append(data, uint32_t{1});
  AppendString(data, name);
  AppendString(data, name);
  data.resize(data.size() + 40u, 0u);
  for (const double value : {direction.x, direction.y, direction.z})
    Append(data, value);
}

/// A view in the scale 1:10 whose origin is at (0.1, 0.1) on the sheet.
Bytes Definition(DrawingDisplayMode mode, const std::array<double, 9>& matrix) {
  Bytes data(520u, 0u);
  const auto set = [&data](std::size_t offset, double value) {
    std::memcpy(data.data() + offset, &value, sizeof(value));
  };
  const Bytes name = {0x09, 0x89, 0xFF, 0xFE, 0xFF, 5, 'V', 0,
                      'i',  0,    'e',  0,    'w',  0, '1', 0};
  std::copy(name.begin(), name.end(), data.begin());
  for (std::size_t index = 0; index < matrix.size(); ++index)
    set(83u + index * 8u, matrix[index]);
  set(155u, 0.1);
  set(163u, 0.1);
  set(179u, 0.1);
  const std::array<double, 11> placement = {0.02, 0.01, 0.35, 0.27, 0.03, 0.02,
                                            0.34, 0.26, 0.1,  0.1,  0.0};
  for (std::size_t index = 0; index < placement.size(); ++index)
    set(400u + index * 8u, placement[index]);
  const Bytes record = {static_cast<uint8_t>(mode),
                        0,
                        0,
                        0,
                        0,
                        0,
                        1,
                        0,
                        2,
                        0,
                        0,
                        0,
                        0,
                        0,
                        0xFF,
                        0xFF,
                        0xFF,
                        0xFF};
  std::copy(record.begin(), record.end(), data.begin() + 490);
  return data;
}

constexpr std::array<double, 9> kIdentity = {1, 0, 0, 0, 1, 0, 0, 0, 1};

DrawingSheetGeometry Sheet(
    const Bytes& cache, DrawingDisplayMode mode = DrawingDisplayMode::kShaded,
    const std::array<double, 9>& matrix = kIdentity,
    std::string_view configuration = {}) {
  const std::string keywords =
      "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
      "<View Name=\"View1\" Description=\"" +
      std::string(configuration) +
      "\">C:\\models\\asm.SLDASM</View></Sheet></Keywords>";
  auto sheet = DrawingGeometryReader::ReadCachedSheet(
      {reinterpret_cast<const uint8_t*>(keywords.data()), keywords.size()},
      Definition(mode, matrix), cache, {}, "List1");
  EXPECT_TRUE(sheet.ok()) << sheet.error();
  return sheet.ok() ? std::move(sheet).value() : DrawingSheetGeometry{};
}

/// The colour that the image of the sheet shows at a point of the model.
std::optional<Rgb> ColourAt(const DrawingSheetGeometry& sheet, double x,
                            double y) {
  for (const DrawingEntity& entity : sheet.entities) {
    const auto* image = std::get_if<RasterImage2D>(&entity);
    if (image == nullptr) continue;
    const double column = (0.1 + 0.1 * x - image->bottom_left.x) /
                          image->width * image->pixel_width;
    const double row = (image->bottom_left.y + image->height - 0.1 - 0.1 * y) /
                       image->height * image->pixel_height;
    if (column < 0 || row < 0 || column >= image->pixel_width ||
        row >= image->pixel_height)
      return std::nullopt;
    const std::size_t offset =
        4u * (static_cast<std::size_t>(row) * image->pixel_width +
              static_cast<std::size_t>(column));
    if (image->rgba[offset + 3u] == 0u) return std::nullopt;
    return Rgb{image->rgba[offset], image->rgba[offset + 1u],
               image->rgba[offset + 2u]};
  }
  return std::nullopt;
}

TEST(DrawingShadingTest, ReadsMaterialsOfFacesAndBody) {
  Bytes data;
  AppendString(data, "C:\\models\\part.SLDPRT");
  AppendFaceClass(data);
  const auto reference = [&data](uint16_t number) {
    AppendReferenceMark(data);
    Append(data, number);
  };
  AppendSquare(data, 0.F);
  AppendReferenceMark(data);
  AppendMaterial(data, kRed);
  AppendSquare(data, 1.F);
  reference(20);
  AppendSquare(data, 2.F);
  AppendReferenceMark(data);
  AppendMaterial(data, kBlue);
  AppendSquare(data, 3.F);
  reference(24);
  AppendSquare(data, 4.F);
  reference(20);
  AppendSquare(data, 5.F);
  reference(0);
  AppendSquare(data, 6.F);
  reference(22);  // never defined
  AppendBodyProperties(data);
  AppendReferenceMark(data);
  AppendMaterial(data, kGreen);

  const auto faces = DrawingGeometryReader::ReadFaceTessellations(data);

  ASSERT_TRUE(faces.ok()) << faces.error();
  std::vector<uint32_t> colours;
  for (const FaceTessellation& face : faces.value())
    colours.push_back(face.material ? face.material->rgb : 0u);
  EXPECT_EQ(colours,
            (std::vector<uint32_t>{0xC80000u, 0xC80000u, 0x0000C8u, 0x0000C8u,
                                   0xC80000u, 0x00C800u, 0x00C800u}));
  EXPECT_DOUBLE_EQ(faces.value().front().material->specular, 0.0);
  EXPECT_DOUBLE_EQ(faces.value().front().material->shininess, 0.5);
}

/// Two bodies as in version 3800, or 3100 with more zeros.
void ReadsOldMaterials(std::size_t zeros) {
  Bytes data;
  AppendFaceClass(data);
  const auto end_face = [&data, zeros] {
    AppendDescriptor(data, 12u, 100u, 0u);
    AppendDescriptor(data, 12u, 100u, 0u);
    data.resize(data.size() + 4u + zeros, 0u);
  };
  const auto next_face = [&data] {
    AppendRaw(data, {0x28, 0x80, 2, 0, 0, 0, 1, 0, 0, 0});
  };
  const auto end_body = [&data](Rgb rgb) {
    AppendRaw(data, {0, 0, 0x6B, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    AppendMaterial(data, rgb);
    data.resize(data.size() + 200u, 0u);
  };
  AppendSquare(data, 0.F);
  end_face();
  AppendMaterial(data, kRed);
  data.resize(data.size() + 48u, 0u);
  next_face();
  AppendSquare(data, 1.F);
  end_face();
  AppendRaw(data, {20, 0});
  next_face();
  AppendSquare(data, 2.F);
  end_face();
  AppendRaw(data, {0, 0});
  end_body(kGreen);
  next_face();
  AppendSquare(data, 3.F);
  end_face();
  AppendRaw(data, {0, 0});
  end_body(kBlue);

  const auto faces = DrawingGeometryReader::ReadFaceTessellations(data);

  ASSERT_TRUE(faces.ok()) << faces.error();
  std::vector<uint32_t> colours;
  for (const FaceTessellation& face : faces.value())
    colours.push_back(face.material ? face.material->rgb : 0u);
  EXPECT_EQ(colours, (std::vector<uint32_t>{0xC80000u, 0xC80000u, 0x00C800u,
                                            0x0000C8u}));
}

/// The end of the header of a face that contains the bytes of a mark.
void AppendHeaderLikeMark(Bytes& data, uint32_t value) {
  AppendReferenceMark(data);
  for (const uint32_t entry : {value, 22u, 22u, 1u}) Append(data, entry);
  AppendDescriptor(data, 8u, 100u, 0u);
}

TEST(DrawingShadingTest, IgnoresHeaderThatLooksLikeMaterialReference) {
  // Read as a reference, the header would be the properties of the body or
  // the material of the face.
  for (const uint32_t value : {0xBC47C647u, 0x11u}) {
    Bytes data;
    AppendFaceClass(data);
    AppendSquare(data, 0.F);
    AppendReferenceMark(data);
    AppendRaw(data, {0, 0});
    AppendSquare(data, 1.F);
    AppendReferenceMark(data);
    AppendMaterial(data, kRed);
    AppendSquare(data, 2.F);
    AppendHeaderLikeMark(data, value);
    AppendReferenceMark(data);
    AppendRaw(data, {0x68, 0});
    AppendSquare(data, 3.F);
    AppendReferenceMark(data);
    AppendRaw(data, {0, 0});
    AppendBodyProperties(data);
    AppendReferenceMark(data);
    AppendMaterial(data, kGreen);

    const auto meshes = DrawingGeometryReader::ReadFaceTessellations(data);
    ASSERT_TRUE(meshes.ok()) << meshes.error();
    ASSERT_EQ(meshes.value().size(), 4u);
    std::vector<uint32_t> colours;
    for (const FaceTessellation& face : meshes.value())
      colours.push_back(face.material ? face.material->rgb : 0u);
    EXPECT_EQ(colours, (std::vector<uint32_t>{0x00C800u, 0xC80000u, 0xC80000u,
                                              0x00C800u}))
        << value;
  }
}

TEST(DrawingShadingTest, FindsMaterialBeforeKnownOne) {
  Bytes data;
  AppendFaceClass(data);
  auto face = [&data, x = 0.F](std::optional<Rgb> rgb,
                               uint16_t number) mutable {
    AppendSquare(data, x++);
    AppendReferenceMark(data);
    if (rgb)
      AppendMaterial(data, *rgb);
    else
      Append(data, number);
  };
  face(kRed, 0);
  face(kGreen, 0);
  face({}, 22);
  face({}, 20);
  face({}, 20);
  // Nothing tells which one of these two the number 24 means.
  face(kRed, 0);
  face(kGreen, 0);
  face(kBlue, 0);
  face({}, 28);
  face({}, 24);

  const auto faces = DrawingGeometryReader::ReadFaceTessellations(data);

  ASSERT_TRUE(faces.ok()) << faces.error();
  ASSERT_EQ(faces.value().size(), 10u);
  EXPECT_EQ(faces.value()[2].material->rgb, 0x00C800u);
  EXPECT_EQ(faces.value()[3].material->rgb, 0xC80000u);
  EXPECT_EQ(faces.value()[4].material->rgb, 0xC80000u);
  EXPECT_EQ(faces.value()[8].material->rgb, 0x0000C8u);
  EXPECT_FALSE(faces.value()[9].material);
}

TEST(DrawingShadingTest, ReadsMaterialsOfVersion3800) { ReadsOldMaterials(0u); }

TEST(DrawingShadingTest, ReadsMaterialsOfVersion3100) { ReadsOldMaterials(2u); }

TEST(DrawingShadingTest, ReadsPlacementOfComponents) {
  const std::array components = {
      Component{"part-1@asm", {}, {1, 2, 3}, 1.0, {}},
      Component{"sub-1@asm/part-2@sub", kQuarterTurn, {4, 5, 6}, 2.0, kBlue}};
  const auto read =
      DrawingGeometryReader::ReadComponents(AssemblyCache(components, {}));

  ASSERT_EQ(read.size(), 2u);
  EXPECT_EQ(read[0].name, "part-1@asm");
  EXPECT_EQ(read[0].referenced_document, "part");
  EXPECT_EQ(read[0].configuration, "Default");
  EXPECT_EQ(read[0].rotation, kIdentity);
  // Components that are not turned are moved nevertheless.
  EXPECT_EQ(read[0].translation.x, 1.0);
  EXPECT_EQ(read[0].translation.z, 3.0);
  EXPECT_FALSE(read[0].material);
  EXPECT_EQ(read[1].name, "sub-1@asm/part-2@sub");
  EXPECT_EQ(read[1].rotation, kQuarterTurn);
  EXPECT_EQ(read[1].translation.y, 5.0);
  EXPECT_EQ(read[1].scale, 2.0);
  ASSERT_TRUE(read[1].material);
  EXPECT_EQ(read[1].material->rgb, 0x0000C8u);
}

TEST(DrawingShadingTest, RejectsDamagedPlacement) {
  const std::array components = {
      Component{"part-1@asm",
                std::array<double, 9>{1, 1, 0, 0, 1, 0, 0, 0, 1},
                {},
                1.0,
                {}},
      Component{"part-2@asm", {}, {}, 0.0, {}}};
  EXPECT_TRUE(
      DrawingGeometryReader::ReadComponents(AssemblyCache(components, {}))
          .empty());
}

TEST(DrawingShadingTest, ShadesComponentsAtTheirPlace) {
  const std::array components = {
      Component{"part-1@asm", {}, {0, 0, 0}, 1.0, {}},
      Component{"part-2@asm", kQuarterTurn, {-0.2, 0, 0}, 0.5, {}},
      Component{"part-3@asm", kMirrored, {2, -0.8, 0}, 0.5, kBlue},
      Component{"part-4@asm", {}, {0, 1.2, 0}, 0.5, {}}};
  constexpr std::array<std::string_view, 3> kShown = {
      "part-1@asm", "part-2@asm", "part-3@asm"};
  Bytes cache = AssemblyCache(components, kShown);
  AppendLight(cache, "moAmbientLight_c", {0.2, 1.0, 0.0}, false, "Ambient", {});
  AppendLight(cache, "moDirectionLight_c", {0.1, 0.5, 0.0}, false, "Light",
              {0, 0, 2});
  const DrawingSheetGeometry sheet = Sheet(cache);

  // 200 * (0.2 + 0.1 + 0.5)
  EXPECT_EQ(ColourAt(sheet, 0.5, 0.5), (Rgb{160, 0, 0}));
  EXPECT_EQ(ColourAt(sheet, 1.5, 0.5), (Rgb{0, 160, 0}));
  // Turned: x becomes y, y becomes -x.
  EXPECT_EQ(ColourAt(sheet, -0.45, 0.25), (Rgb{160, 0, 0}));
  EXPECT_EQ(ColourAt(sheet, -0.45, 0.75), (Rgb{0, 160, 0}));
  // The colour of the component replaces those of its faces.
  EXPECT_EQ(ColourAt(sheet, 1.75, -0.55), (Rgb{0, 0, 160}));
  EXPECT_EQ(ColourAt(sheet, 1.25, -0.55), (Rgb{0, 0, 160}));
  // The view does not show the last component.
  EXPECT_EQ(ColourAt(sheet, 0.25, 1.45), std::nullopt);
  // The edge is behind the first component.
  EXPECT_TRUE(std::none_of(sheet.entities.begin(), sheet.entities.end(),
                           [](const auto& entity) {
                             return std::holds_alternative<Line2D>(entity);
                           }));
}

TEST(DrawingShadingTest, TurnsLightsWithTheModelOnlyIfFixedToIt) {
  const std::array components = {Component{"part-1@asm", {}, {}, 1.0, {}}};
  constexpr std::array<std::string_view, 1> kShown = {"part-1@asm"};
  // The view looks at the square from an angle of 60 degrees.
  constexpr double kSine = 0.8660254037844386;
  const std::array<double, 9> tilted = {0.5, 0, -kSine, 0, 1, 0, kSine, 0, 0.5};
  const auto brightest = [&](bool fixed) {
    Bytes cache = AssemblyCache(components, kShown);
    AppendLight(cache, "moDirectionLight_c", {0.0, 1.0, 0.0}, fixed, "Light",
                {0, 0, 1});
    const DrawingSheetGeometry sheet =
        Sheet(cache, DrawingDisplayMode::kShaded, tilted);
    int red = 0;
    for (const DrawingEntity& entity : sheet.entities) {
      if (const auto* image = std::get_if<RasterImage2D>(&entity)) {
        for (std::size_t at = 0; at + 3u < image->rgba.size(); at += 4u)
          red = std::max(red, int{image->rgba[at]});
      }
    }
    return red;
  };
  EXPECT_EQ(brightest(true), 200);
  EXPECT_EQ(brightest(false), 100);
}

TEST(DrawingShadingTest, KeepsEdgesWhereSolidWorksRemovedTheHiddenOnes) {
  const std::array components = {Component{"part-1@asm", {}, {}, 1.0, {}}};
  constexpr std::array<std::string_view, 1> kShown = {"part-1@asm"};
  const DrawingSheetGeometry sheet =
      Sheet(AssemblyCache(components, kShown),
            DrawingDisplayMode::kHiddenLinesRemoved);

  ASSERT_EQ(sheet.entities.size(), 1u);
  EXPECT_TRUE(std::holds_alternative<Line2D>(sheet.entities.front()));
}

TEST(DrawingShadingTest, ShadesViewWithoutComponentNamesByConfiguration) {
  const auto cache = [](Vec3 third) {
    const std::array components = {
        Component{"part-1@asm", {}, {}, 1.0, {}, "Closed"},
        Component{"part-2@asm", {}, {0, -0.7, 0}, 0.5, {}},
        Component{"part-1@asm", {}, {}, 1.0, kBlue, "Open"},
        Component{"part-1@asm", {}, third, 1.0, kBlue, "Open"}};
    return AssemblyCache(components, {});
  };
  const auto components = DrawingGeometryReader::ReadComponents(cache({}));
  ASSERT_EQ(components.size(), 4u);
  EXPECT_EQ(components[0].top_configuration, "Closed");
  EXPECT_EQ(components[1].top_configuration, "Closed");
  EXPECT_EQ(components[2].top_configuration, "Open");

  const auto shade = [](const Bytes& data, std::string_view configuration) {
    return Sheet(data, DrawingDisplayMode::kShaded, kIdentity, configuration);
  };
  const DrawingSheetGeometry closed = shade(cache({}), "Closed");
  EXPECT_TRUE(ColourAt(closed, 0.5, 0.5));
  EXPECT_TRUE(ColourAt(closed, 0.25, -0.45));
  // The same state twice is no contradiction.
  const DrawingSheetGeometry open = shade(cache({}), "Open");
  EXPECT_TRUE(ColourAt(open, 0.5, 0.5));
  EXPECT_FALSE(ColourAt(open, 0.25, -0.45));
  EXPECT_FALSE(ColourAt(shade(cache({0.5, 0, 0}), "Open"), 0.5, 0.5));
  EXPECT_FALSE(ColourAt(shade(cache({}), "Other"), 0.5, 0.5));
}

/// The definition of a view that is cropped to the square from (0.25, 0.25) to
/// (0.75, 0.75).
Bytes CroppedDefinition() {
  Bytes data = Definition(DrawingDisplayMode::kShaded, kIdentity);
  for (const double value : {0.25, 0.25, 0.75, 0.75, 0.25, 0.75, 0.75, 0.25})
    Append(data, value);
  constexpr std::string_view kClass = "moDetailCircle_c";
  AppendRaw(data, {0xFF, 0xFF, 1, 0, kClass.size(), 0});
  AppendText(data, kClass);
  AppendRaw(data, {0x12, 0x82});
  AppendString(data, "Crop");
  AppendRaw(data, {4, 0});
  for (uint8_t entity = 0; entity < 4u; ++entity)
    AppendRaw(data,
              {0x73, 0x82, entity, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0});
  for (const double value : {0.5, 0.5, 0.0, 0.75, 0.5, 0.0})
    Append(data, value);
  Append(data, uint32_t{2});
  data.resize(data.size() + 64u, 0u);
  return data;
}

TEST(DrawingShadingTest, ShadesCroppedViewOfKnownConfiguration) {
  const std::array components = {
      Component{"part-1@asm", {}, {}, 1.0, {}, "Closed"}};
  const auto read = [&](std::string_view configuration) {
    const std::string keywords =
        "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
        "<View Name=\"View1\" Description=\"" +
        std::string(configuration) +
        "\">C:\\models\\asm.SLDASM</View></Sheet></Keywords>";
    Bytes cache = AssemblyCache(components, {});
    // The edge belongs to another view with another scale.
    Bytes name;
    AppendString(name, "asm@View1");
    const auto found =
        std::search(cache.begin(), cache.end(), name.begin(), name.end());
    EXPECT_NE(found, cache.end());
    *(found + static_cast<std::ptrdiff_t>(name.size()) - 2) = '2';
    const double scale = 20.0;
    constexpr std::size_t kScaleOffset = 10u + 14u + 4u * sizeof(double);
    std::memcpy(cache.data() + kScaleOffset, &scale, sizeof(scale));
    auto sheet = DrawingGeometryReader::ReadCachedSheet(
        {reinterpret_cast<const uint8_t*>(keywords.data()), keywords.size()},
        CroppedDefinition(), cache, {}, "List1", Bytes(64u));
    return sheet.ok() ? std::move(sheet).value() : DrawingSheetGeometry{};
  };
  const DrawingSheetGeometry sheet = read("Closed");
  EXPECT_TRUE(ColourAt(sheet, 0.5, 0.5));
  EXPECT_FALSE(ColourAt(sheet, 0.1, 0.1));
  // The model is behind the whole outline.
  const auto outline_lines = std::count_if(
      sheet.entities.begin(), sheet.entities.end(),
      [](const DrawingEntity& entity) {
        const auto* line = std::get_if<Line2D>(&entity);
        return line != nullptr &&
               line->source_table.find("moDetailCircle_c") != std::string::npos;
      });
  EXPECT_EQ(outline_lines, 4);
  EXPECT_TRUE(sheet.views_without_edges.empty());

  // Nothing else is on the sheet.
  EXPECT_TRUE(read("Open").entities.empty());
}

TEST(DrawingShadingTest, ShadesCroppedViewOfNamedAssembly) {
  // The list of the views does not tell the configuration, but the object of
  // the view names the component that it shows.
  const auto shade = [](std::string_view named,
                        std::optional<double> second_place) {
    std::vector<Component> components = {
        Component{"part-1@asm", {}, {}, 1.0, {}, "Closed"}};
    if (second_place)
      components.push_back(
          Component{"part-1@asm", {}, {*second_place, 0, 0}, 1.0, {}, "Open"});
    Bytes definition = CroppedDefinition();
    Bytes name;
    AppendString(name, named);
    std::copy(name.begin(), name.end(), definition.begin() + 30);
    // No view has cached edges.
    Bytes cache = AssemblyCache(components, {});
    const double scale = 20.0;
    constexpr std::size_t kScaleOffset = 10u + 14u + 4u * sizeof(double);
    std::memcpy(cache.data() + kScaleOffset, &scale, sizeof(scale));
    Bytes owner;
    AppendString(owner, "asm@View1");
    const auto found =
        std::search(cache.begin(), cache.end(), owner.begin(), owner.end());
    EXPECT_NE(found, cache.end());
    *(found + static_cast<std::ptrdiff_t>(owner.size()) - 2) = '2';
    const std::string keywords =
        "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
        "<View Name=\"View1\"></View></Sheet></Keywords>";
    auto sheet = DrawingGeometryReader::ReadCachedSheet(
        {reinterpret_cast<const uint8_t*>(keywords.data()), keywords.size()},
        definition, cache, {}, "List1", Bytes(64u));
    // Without the model, nothing is on the sheet.
    return sheet.ok() && ColourAt(sheet.value(), 0.5, 0.5).has_value();
  };
  EXPECT_TRUE(shade("asm-1", std::nullopt));
  EXPECT_FALSE(shade("other-1", std::nullopt));
  EXPECT_FALSE(shade("asm", std::nullopt));
  // The cache does not tell which one of the two states the view shows.
  EXPECT_FALSE(shade("asm-1", 1.0));
  // The same state twice is no contradiction.
  EXPECT_TRUE(shade("asm-1", 0.0));
}

TEST(DrawingShadingTest, ShadesCroppedViewIfAllViewsHaveOneConfiguration) {
  // Old versions do not store the configuration of the assembly.
  const std::array components = {Component{"part-1@asm", {}, {}, 1.0, {}}};
  const auto read = [&](std::string_view other_configuration) {
    const std::string keywords =
        "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
        "<View Name=\"View1\" Description=\"Closed\">C:\\models\\asm.SLDASM"
        "</View><View Name=\"View2\" Description=\"" +
        std::string(other_configuration) +
        "\">C:\\models\\asm.SLDASM</View></Sheet></Keywords>";
    Bytes cache = AssemblyCache(components, {});
    Bytes name;
    AppendString(name, "asm@View1");
    const auto found =
        std::search(cache.begin(), cache.end(), name.begin(), name.end());
    EXPECT_NE(found, cache.end());
    *(found + static_cast<std::ptrdiff_t>(name.size()) - 2) = '2';
    const double scale = 20.0;
    constexpr std::size_t kScaleOffset = 10u + 14u + 4u * sizeof(double);
    std::memcpy(cache.data() + kScaleOffset, &scale, sizeof(scale));
    auto sheet = DrawingGeometryReader::ReadCachedSheet(
        {reinterpret_cast<const uint8_t*>(keywords.data()), keywords.size()},
        CroppedDefinition(), cache, {}, "List1", Bytes(64u));
    return sheet.ok() ? std::move(sheet).value() : DrawingSheetGeometry{};
  };
  EXPECT_TRUE(ColourAt(read("Closed"), 0.5, 0.5));
  EXPECT_FALSE(ColourAt(read("Open"), 0.5, 0.5));
}

/// Changes the owner of the cached edges, so that View1 has none.
Bytes CacheOfOtherView(std::span<const Component> components) {
  Bytes cache = AssemblyCache(components, {});
  Bytes name;
  AppendString(name, "asm@View1");
  const auto found =
      std::search(cache.begin(), cache.end(), name.begin(), name.end());
  EXPECT_NE(found, cache.end());
  *(found + static_cast<std::ptrdiff_t>(name.size()) - 2) = '9';
  const double scale = 20.0;
  constexpr std::size_t kScaleOffset = 10u + 14u + 4u * sizeof(double);
  std::memcpy(cache.data() + kScaleOffset, &scale, sizeof(scale));
  return cache;
}

/// The number of the first class in AppendDocument().
constexpr uint8_t kFirstNumber = 100u;

/// Appends the component that a view with this ID shows of asm.SLDASM.
void AppendShownDocument(Bytes& data, uint32_t view_id) {
  AppendString(data, "asm-1");
  for (const uint32_t value : {0u, 0x40000000u, view_id - 2u})
    Append(data, value);
  data.resize(data.size() + 100u, 0u);
  AppendRaw(data, {kFirstNumber + 1u, 0});
  Append(data, uint32_t{2});
  Append(data, uint32_t{5});
  AppendString(data, "Default");
  data.resize(data.size() + 500u, 0u);
}

/// Appends a list of external documents with asm.SLDASM, and the component that
/// a view with this ID shows of it.
void AppendDocument(Bytes& data, uint32_t view_id) {
  const auto declare = [&](std::string_view name) {
    AppendRaw(data, {0xFF, 0xFF, 1, 0, static_cast<uint8_t>(name.size()), 0});
    AppendText(data, name);
  };
  const auto end_entry = [&] {
    Append(data, uint32_t{2});
    AppendString(data, "");
    data.resize(data.size() + 20u, 0u);
  };
  declare("moExtObjectList_c");
  AppendRaw(data, {2, 0});
  declare("moExtObject_c");
  declare("moCStringHandle_c");
  AppendString(data, "C:\\models\\asm.SLDASM");
  AppendRaw(data, {kFirstNumber + 2u, 0x80});
  AppendString(data, "asm");
  end_entry();
  // The numbers of the classes in the second entry tell those of the objects.
  AppendRaw(data, {kFirstNumber, 0x80, kFirstNumber + 2u, 0x80});
  AppendString(data, "C:\\models\\other.SLDPRT");
  AppendRaw(data, {kFirstNumber + 2u, 0x80});
  AppendString(data, "other");
  end_entry();
  AppendShownDocument(data, view_id);
}

/// Sets the ID in what Definition() returns.
void SetViewId(Bytes& definition, uint32_t id) {
  constexpr std::size_t kIdOffset = 24u;
  constexpr uint32_t kFlags = 0x40000000u;
  std::memcpy(definition.data() + kIdOffset - 4u, &kFlags, sizeof(kFlags));
  std::memcpy(definition.data() + kIdOffset, &id, sizeof(id));
}

TEST(DrawingShadingTest, ShadesCroppedViewOfTheOnlyState) {
  // Neither the list of the views nor the name of a component tells the state.
  const auto shade = [](double second_place, bool cropped,
                        double first_place = 0.0) {
    const std::array components = {
        Component{"part-1@asm", {}, {first_place, 0, 0}, 1.0, {}},
        Component{"part-1@asm", {}, {second_place, 0, 0}, 1.0, {}}};
    Bytes definition = cropped
                           ? CroppedDefinition()
                           : Definition(DrawingDisplayMode::kShaded, kIdentity);
    constexpr uint32_t kViewId = 50u;
    SetViewId(definition, kViewId);
    AppendDocument(definition, kViewId);
    constexpr std::string_view kKeywords =
        "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
        "<View Name=\"View1\"></View></Sheet></Keywords>";
    const auto sheet = DrawingGeometryReader::ReadCachedSheet(
        {reinterpret_cast<const uint8_t*>(kKeywords.data()), kKeywords.size()},
        definition, CacheOfOtherView(components), {}, "List1", Bytes(64u));
    // Without the model, nothing is on the sheet.
    return sheet.ok() && ColourAt(sheet.value(), 0.5, 0.5).has_value();
  };
  EXPECT_TRUE(shade(0.0, true));
  EXPECT_FALSE(shade(0.3, true));
  // The model is much smaller than a view that is not cropped.
  EXPECT_FALSE(shade(0.0, false));
  // The model ends within the outline, and apart from it.
  EXPECT_TRUE(shade(0.4, true, 0.4));
  EXPECT_FALSE(shade(0.8, true, 0.8));
}

/// Reads a sheet with View1, which is whole, and the cropped View2.
DrawingSheetGeometry TwoViews(Bytes first, const Bytes& second,
                              const Bytes& cache,
                              std::string_view first_configuration,
                              std::string_view second_configuration) {
  const std::size_t offset = first.size();
  first.insert(first.end(), second.begin(), second.end());
  first[offset + 14u] = '2';
  std::string keywords = "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">";
  for (const auto& [name, configuration] :
       {std::pair{"View1", first_configuration},
        std::pair{"View2", second_configuration}})
    keywords += "<View Name=\"" + std::string(name) + "\" Description=\"" +
                std::string(configuration) + "\">C:\\models\\asm.SLDASM</View>";
  keywords += "</Sheet></Keywords>";
  auto sheet = DrawingGeometryReader::ReadCachedSheet(
      {reinterpret_cast<const uint8_t*>(keywords.data()), keywords.size()},
      first, cache, {}, "List1", Bytes(64u));
  // A sheet without anything on it is an error.
  return sheet.ok() ? std::move(sheet).value() : DrawingSheetGeometry{};
}

TEST(DrawingShadingTest, ShadesCroppedViewByOrderOfTheStates) {
  // The first state is right of what View2 shows. Its box fills View1, which
  // shows -0.7 to 2.4 and -0.8 to 1.6 of the model.
  const Component closed{"part-1@asm",
                         {},
                         {5, 0, 0},
                         1.0,
                         {},
                         {},
                         std::array<Vec3, 2>{Vec3{-2.6, 1.6, 0.1},
                                             Vec3{-5.7, -0.8, 0}}};
  const Component open{
      "part-1@asm", {}, {0.5, 0, 0}, 1.0, {}, {},
      std::array<Vec3, 2>{Vec3{2, 1, 0.1}, Vec3{0, 0, 0}}};
  const auto read = [](const std::vector<Component>& components,
                       std::string_view first, std::string_view second) {
    return TwoViews(Definition(DrawingDisplayMode::kShaded, kIdentity),
                    CroppedDefinition(), CacheOfOtherView(components), first,
                    second);
  };
  EXPECT_TRUE(ColourAt(read({closed, open}, "Closed", "Open"), 0.6, 0.5));

  // The view does not show a component without geometry, although the first
  // state has the mesh of its part.
  Component empty = open;
  empty.name = "part-2@asm";
  empty.translation = {};
  empty.box = {Vec3{1, 1, 1}, Vec3{-1, -1, -1}};
  const auto with_empty = read({closed, open, empty}, "Closed", "Open");
  EXPECT_TRUE(ColourAt(with_empty, 0.6, 0.5));
  EXPECT_FALSE(ColourAt(with_empty, 0.4, 0.5));

  // The size of View1 contradicts the order.
  EXPECT_FALSE(ColourAt(read({open, closed}, "Closed", "Open"), 0.6, 0.5));
  // No size proves the order.
  Component other = closed;
  other.box = {Vec3{-2.5, 1.6, 0.1}, Vec3{-5.7, -0.8, 0}};
  EXPECT_FALSE(ColourAt(read({other, open}, "Closed", "Open"), 0.6, 0.5));
  // There are more states than configurations.
  EXPECT_FALSE(
      ColourAt(read({closed, open, open}, "Closed", "Open"), 0.6, 0.5));
}

TEST(DrawingShadingTest, ShadesWholeViewsByOrderOfTheStates) {
  // Both states have the size that both views show, but only the second one
  // has its part in the middle.
  const Component closed{
      "part-1@asm",
      {},
      {5, 0, 0},
      1.0,
      {},
      {},
      std::array<Vec3, 2>{Vec3{-2.6, 1.6, 0.1}, Vec3{-5.7, -0.8, 0}}};
  Component open = closed;
  open.translation = {0.5, 0, 0};
  open.box = {Vec3{1.9, 1.6, 0.1}, Vec3{-1.2, -0.8, 0}};
  const auto read = [](const std::vector<Component>& components,
                       std::string_view second) {
    const Bytes view = Definition(DrawingDisplayMode::kShaded, kIdentity);
    return TwoViews(view, view, CacheOfOtherView(components), "Closed", second);
  };
  const auto by_order = read({closed, open}, "Open");
  EXPECT_TRUE(ColourAt(by_order, 0.6, 0.5));
  // Nothing but the order tells the states.
  EXPECT_TRUE(std::find(by_order.views_matched_by_order.begin(),
                        by_order.views_matched_by_order.end(),
                        "View2") != by_order.views_matched_by_order.end());

  // The views have another size than the states.
  Component small_closed = closed, small_open = open;
  small_closed.box = {Vec3{-2.7, 1.6, 0.1}, Vec3{-5.7, -0.8, 0}};
  small_open.box = {Vec3{1.8, 1.6, 0.1}, Vec3{-1.2, -0.8, 0}};
  EXPECT_FALSE(ColourAt(read({small_closed, small_open}, "Open"), 0.6, 0.5));
  // There are more states than configurations.
  EXPECT_FALSE(ColourAt(read({closed, open}, "Closed"), 0.6, 0.5));
}

/// The number of images that show the model at this point.
int CountImagesAt(const DrawingSheetGeometry& sheet, double x, double y) {
  int count = 0;
  for (const DrawingEntity& entity : sheet.entities) {
    if (!std::holds_alternative<RasterImage2D>(entity)) continue;
    DrawingSheetGeometry one;
    one.entities.push_back(entity);
    count += ColourAt(one, x, y) ? 1 : 0;
  }
  return count;
}

class StatesOfViewsTest : public testing::Test {
 protected:
  // The drawing does not store the configurations of the views.
  static DrawingSheetGeometry Read(const std::vector<Component>& components,
                                   bool first_mode_is_known = true) {
    constexpr uint32_t kFirstId = 50u, kSecondId = 60u;
    Bytes first = Definition(DrawingDisplayMode::kShaded, kIdentity);
    Bytes second = first;
    SetViewId(first, kFirstId);
    SetViewId(second, kSecondId);
    constexpr std::size_t kModeOffset = 490u;
    if (!first_mode_is_known) first[kModeOffset] = 9u;
    AppendDocument(second, kFirstId);
    AppendShownDocument(second, kSecondId);
    return TwoViews(first, second, CacheOfOtherView(components), "", "");
  }
  // The mode of the first view can be unreadable.
  static DrawingSheetGeometry ReadThreeViews(
      const std::vector<Component>& components, bool first_mode_is_known) {
    Bytes data;
    std::string keywords = "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">";
    for (const uint8_t number : {uint8_t{1}, uint8_t{2}, uint8_t{3}}) {
      const auto digit = static_cast<uint8_t>('0' + number);
      const uint32_t id = 50u + 10u * number;
      Bytes view = Definition(DrawingDisplayMode::kShaded, kIdentity);
      SetViewId(view, id);
      view[14] = digit;
      if (number == 1u) {
        if (!first_mode_is_known) view[490] = 9u;
        AppendDocument(view, id);
      } else {
        AppendShownDocument(view, id);
      }
      data.insert(data.end(), view.begin(), view.end());
      keywords += "<View Name=\"View" + std::string(1u, char(digit)) +
                  "\" Description=\"\">C:\\models\\asm.SLDASM</View>";
    }
    keywords += "</Sheet></Keywords>";
    auto sheet = DrawingGeometryReader::ReadCachedSheet(
        {reinterpret_cast<const uint8_t*>(keywords.data()), keywords.size()},
        data, CacheOfOtherView(components), {}, "List1", Bytes(64u));
    return sheet.ok() ? std::move(sheet).value() : DrawingSheetGeometry{};
  }
  // Both are as wide as the views, and one is above the other.
  const Component low_{"part-1@asm", {}, {-0.6, -0.7, 0}, 1.4, {}};
  const Component high_{"part-1@asm", {}, {-0.6, 0.15, 0}, 1.4, {}};
  static constexpr Vec2 kOnlyLow = {0.5, -0.3}, kOnlyHigh = {0.5, 1.2};
};

TEST_F(StatesOfViewsTest, HaveTheOrderOfTheViews) {
  const auto sheet = Read({low_, high_});
  EXPECT_EQ(CountImagesAt(sheet, kOnlyLow.x, kOnlyLow.y), 1);
  EXPECT_EQ(CountImagesAt(sheet, kOnlyHigh.x, kOnlyHigh.y), 1);
  // Nothing but the order tells the states.
  EXPECT_EQ(sheet.views_matched_by_order,
            (std::vector<std::string>{"View1", "View2"}));
}

TEST_F(StatesOfViewsTest, IncludeViewsOfUnknownMode) {
  const auto sheet = Read({low_, high_}, false);
  EXPECT_EQ(CountImagesAt(sheet, kOnlyLow.x, kOnlyLow.y), 1);
  EXPECT_EQ(CountImagesAt(sheet, kOnlyHigh.x, kOnlyHigh.y), 1);
}

TEST_F(StatesOfViewsTest, LeaveOutViewsOfUnknownModeIfThereAreTooMany) {
  const auto sheet = ReadThreeViews({low_, high_}, false);
  EXPECT_EQ(CountImagesAt(sheet, kOnlyLow.x, kOnlyLow.y), 1);
  EXPECT_EQ(CountImagesAt(sheet, kOnlyHigh.x, kOnlyHigh.y), 1);
  EXPECT_EQ(sheet.views_matched_by_order,
            (std::vector<std::string>{"View2", "View3"}));
  EXPECT_EQ(sheet.views_without_edges, std::vector<std::string>{"View1"});
}

TEST_F(StatesOfViewsTest, CanBeSharedByMoreViews) {
  // The first view has the first state. Either of the others can repeat one.
  const auto sheet = ReadThreeViews({low_, high_}, true);
  EXPECT_EQ(CountImagesAt(sheet, kOnlyLow.x, kOnlyLow.y), 1);
  EXPECT_EQ(CountImagesAt(sheet, kOnlyHigh.x, kOnlyHigh.y), 0);
  EXPECT_EQ(sheet.views_without_edges,
            (std::vector<std::string>{"View2", "View3"}));
}

TEST_F(StatesOfViewsTest, HideSubassembliesWithoutRecord) {
  Component low = low_, high = high_;
  low.name = "sub-1@asm/part-1@sub";
  high.name = "sub-2@asm/part-1@sub";
  Component first = {"sub-1@asm"}, second = {"sub-2@asm"};
  first.document = second.document = "sub";
  // The record of the second subassembly begins the second state.
  const auto hidden = Read({first, low, high, second, high, low});
  EXPECT_EQ(CountImagesAt(hidden, kOnlyLow.x, kOnlyLow.y), 1);
  EXPECT_EQ(CountImagesAt(hidden, kOnlyHigh.x, kOnlyHigh.y), 1);
  const auto shown = Read({first, low, second, high});
  EXPECT_EQ(CountImagesAt(shown, kOnlyLow.x, kOnlyLow.y), 2);
  EXPECT_EQ(CountImagesAt(shown, kOnlyHigh.x, kOnlyHigh.y), 2);
  // Older versions do not have any such record.
  const auto old = Read({low, high});
  EXPECT_EQ(CountImagesAt(old, kOnlyLow.x, kOnlyLow.y), 2);
  EXPECT_EQ(CountImagesAt(old, kOnlyHigh.x, kOnlyHigh.y), 2);
}

TEST_F(StatesOfViewsTest, AreSharedIfThereIsOnlyOne) {
  const auto sheet = Read({low_});
  EXPECT_EQ(CountImagesAt(sheet, kOnlyLow.x, kOnlyLow.y), 2);
  EXPECT_TRUE(sheet.views_matched_by_order.empty());
}

TEST_F(StatesOfViewsTest, AreUnknownIfSomethingContradicts) {
  Component outside = low_;
  outside.translation.x = 1.0;
  // Another number of states, and one that is larger than the view.
  EXPECT_TRUE(Read({low_, high_, low_}).entities.empty());
  EXPECT_TRUE(Read({low_, outside}).entities.empty());
  EXPECT_TRUE(Read({outside, low_}).entities.empty());
}

/// The definition of a view that is cropped to a pentagon around (0.5, 0.5).
Bytes FreelyCroppedDefinition(uint32_t colours) {
  Bytes data = Definition(DrawingDisplayMode::kShaded, kIdentity);
  Append(data, colours);
  for (uint32_t colour = 1; colour <= colours; ++colour) {
    Append(data, colour);
    Append(data, uint32_t{0x00C0C0C0});
  }
  const std::array<Vec2, 5> corners = {Vec2{-0.7, -0.8}, Vec2{2.4, -0.8},
                                       Vec2{2.4, 0.7}, Vec2{0.7, 1.6},
                                       Vec2{-0.7, 1.6}};
  for (const Vec2 corner : corners) {
    AppendRaw(data, {0, 0, 0, 0, 0x1E, 0});
    Append(data, corner.x);
    Append(data, corner.y);
  }
  for (uint8_t line = 0; line < 5u; ++line) {
    AppendRaw(data, {line, 0, static_cast<uint8_t>((line + 1u) % 5u), 0, 0, 0,
                     0, 0});
    Append(data, -1.0);
  }
  constexpr std::string_view kClass = "moDetailCircle_c";
  AppendRaw(data, {0xFF, 0xFF, 1, 0, kClass.size(), 0});
  AppendText(data, kClass);
  AppendRaw(data, {0x12, 0x82});
  AppendString(data, "Crop");
  AppendRaw(data, {5, 0});
  for (uint8_t entity = 0; entity < 5u; ++entity)
    AppendRaw(data,
              {0x73, 0x82, entity, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0});
  for (const double value : {0.85, 0.4, 0.0, 2.4, 0.4, 0.0})
    Append(data, value);
  Append(data, uint32_t{2});
  data.resize(data.size() + 64u, 0u);
  return data;
}

TEST(DrawingShadingTest, ShadesFreelyCroppedView) {
  const std::array components = {
      Component{"part-1@asm", {}, {}, 1.0, {}, "Closed"}};
  const auto read = [&](uint32_t first_colours, uint32_t second_colours) {
    Bytes first = Definition(DrawingDisplayMode::kShaded, kIdentity);
    // The model is outside of View1.
    const double far_away = 10.0;
    std::memcpy(first.data() + 155u, &far_away, sizeof(far_away));
    Append(first, first_colours);
    for (uint32_t colour = 1; colour <= first_colours; ++colour) {
      Append(first, colour);
      Append(first, uint32_t{0x00C0C0C0});
    }
    return TwoViews(first, FreelyCroppedDefinition(second_colours),
                    CacheOfOtherView(components), "Closed", "Closed");
  };
  const DrawingSheetGeometry sheet = read(6, 6);
  EXPECT_TRUE(ColourAt(sheet, 0.5, 0.5));
  // The model has this corner, the pentagon does not.
  EXPECT_FALSE(ColourAt(sheet, 1.95, 0.97));
  EXPECT_TRUE(ColourAt(sheet, 1.95, 0.9));

  // View2 hides a part. Which one it is is not known.
  EXPECT_FALSE(ColourAt(read(6, 5), 0.5, 0.5));
}

TEST(DrawingShadingTest, ReadsBoxWithSphereAroundTheModel) {
  // The sphere around a model can have another centre than its box.
  const auto has_box = [](Vec3 centre, double radius) {
    const std::array components = {
        Component{"part-1@asm",
                  {},
                  {},
                  1.0,
                  {},
                  {},
                  std::array<Vec3, 2>{Vec3{2, 1, 1}, Vec3{0, 0, 0}},
                  "part",
                  centre,
                  radius}};
    const auto read =
        DrawingGeometryReader::ReadComponents(AssemblyCache(components, {}));
    EXPECT_EQ(read.size(), 1u);
    return !read.empty() && read.front().box.has_value();
  };
  EXPECT_TRUE(has_box({1, 0.5, 0.5}, 0.0));
  EXPECT_TRUE(has_box({1.1, 0.5, 0.5}, 1.2));
  EXPECT_FALSE(has_box({1.1, 0.5, 0.5}, 0.9));
  EXPECT_FALSE(has_box({1.1, 0.5, 0.5}, 2.0));
  EXPECT_FALSE(has_box({2.1, 0.5, 0.5}, 1.5));
}

TEST(DrawingShadingTest, ShadesAssemblyWithSubassembly) {
  // The subassembly itself has neither a mesh nor a box.
  const auto shade = [](std::string_view subassembly) {
    const std::array components = {
        Component{subassembly, {}, {}, 1.0, {}, {}, {}, "sub"},
        Component{
            "sub-1@asm/part-1@sub",
            {},
            {},
            1.0,
            {},
            {},
            std::array<Vec3, 2>{Vec3{2.4, 1.6, 0.1}, Vec3{-0.7, -0.8, 0}}}};
    return ColourAt(Sheet(AssemblyCache(components, {})), 0.5, 0.5);
  };
  EXPECT_TRUE(shade("sub-1@asm"));
  // The faces of another component are missing.
  EXPECT_FALSE(shade("sub-2@asm"));
}

TEST(DrawingShadingTest, ReadsNoComponentsFromListsOfNames) {
  const Component part{"part-1@asm", {}, {}};
  const Bytes cache = AssemblyCache(std::array{part, part}, {});
  EXPECT_EQ(DrawingGeometryReader::ReadComponents(cache).size(), 2u);
  // No class precedes the last name.
  Bytes list = cache;
  const Bytes reference = {0x0F, 0x80, 0xFF, 0xFE, 0xFF};
  const auto last = std::find_end(list.begin(), list.end(), reference.begin(),
                                  reference.end());
  ASSERT_NE(last, list.end());
  std::fill_n(last, 2, uint8_t{0});
  EXPECT_EQ(DrawingGeometryReader::ReadComponents(list).size(), 1u);
}

TEST(DrawingShadingTest, ShadesViewThatStoredBoxesFill) {
  // The view is much larger than the mesh, but the boxes fill it: it shows
  // -0.7 to 2.4 and -0.8 to 1.6 of the model.
  const auto shade = [](double right) {
    const std::array components = {
        Component{"part-1@asm",
                  {},
                  {},
                  1.0,
                  {},
                  {},
                  std::array<Vec3, 2>{Vec3{right, 1.6, 0.1}, Vec3{0, 0, 0}}},
        Component{"part-2@asm",
                  kQuarterTurn,
                  {0, 0, 0},
                  0.5,
                  {},
                  {},
                  std::array<Vec3, 2>{Vec3{0, 1.4, 0}, Vec3{-1.6, 0, 0}}}};
    const Bytes cache = AssemblyCache(components, {});
    const auto read = DrawingGeometryReader::ReadComponents(cache);
    EXPECT_EQ(read.size(), 2u);
    EXPECT_TRUE(read.front().box);
    return ColourAt(Sheet(cache), 0.5, 0.5);
  };
  EXPECT_TRUE(shade(2.4));
  EXPECT_FALSE(shade(2.0));
}

// The rectangle of a view can be larger than its model.
TEST(DrawingShadingTest, ShadesModelWithinTheView) {
  constexpr std::string_view kKeywords =
      "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
      "<View Name=\"View1\" Description=\"Closed\">C:\\models\\asm.SLDASM"
      "</View></Sheet></Keywords>";
  const auto is_shaded = [&](Vec3 place, bool is_section) {
    const std::array components = {
        Component{"part-1@asm", {}, place, 1.0, {}, "Closed"}};
    Bytes cache = AssemblyCache(components, {});
    // The edge belongs to another view with another scale.
    Bytes name;
    AppendString(name, "asm@View1");
    const auto found =
        std::search(cache.begin(), cache.end(), name.begin(), name.end());
    EXPECT_NE(found, cache.end());
    *(found + static_cast<std::ptrdiff_t>(name.size()) - 2) = '2';
    const double scale = 20.0;
    constexpr std::size_t kScaleOffset = 10u + 14u + 4u * sizeof(double);
    std::memcpy(cache.data() + kScaleOffset, &scale, sizeof(scale));
    Bytes definition = Definition(DrawingDisplayMode::kShaded, kIdentity);
    constexpr std::size_t kIdOffset = 24u;
    constexpr uint8_t kId = 7u;
    definition[kIdOffset] = kId;
    if (is_section) {
      // The history: the assembly, its eight entries and its view.
      for (int entry = 0; entry < 10; ++entry) {
        AppendString(definition, "Created");
        Append(definition, uint32_t{entry == 9 ? kId : 99u});
        AppendString(definition,
                     entry == 0 ? "asm-SectionAssembly-1" : "Entry");
      }
    }
    const auto sheet = DrawingGeometryReader::ReadCachedSheet(
        {reinterpret_cast<const uint8_t*>(kKeywords.data()), kKeywords.size()},
        definition, cache, {}, "List1");
    // A sheet without any geometry is an error.
    return sheet.ok() && ColourAt(sheet.value(), place.x + 0.5, place.y + 0.5);
  };
  EXPECT_TRUE(is_shaded({0.2, 0.1, 0}, false));
  // A part of the model is outside.
  EXPECT_FALSE(is_shaded({1.9, 0.1, 0}, false));
  // A section does not show the whole model.
  EXPECT_FALSE(is_shaded({0.2, 0.1, 0}, true));
}

TEST(DrawingShadingTest, ShadesViewThatStoredBoxesFillWithOldMargin) {
  // The view shows 3.1 x 2.4 of the model around (0.85, 0.4).
  const auto shade = [](double enlargement, double empty_size) {
    const double x = 1.55 / enlargement, y = 1.2 / enlargement;
    const std::array components = {
        Component{"part-1@asm",
                  {},
                  {},
                  1.0,
                  {},
                  {},
                  std::array<Vec3, 2>{Vec3{0.85 + x, 0.4 + y, 0.1},
                                      Vec3{0.85 - x, 0.4 - y, 0}}},
        // It has no mesh, and its box has the initial size.
        Component{"other-1@asm",
                  {},
                  {},
                  1.0,
                  {},
                  {},
                  std::array<Vec3, 2>{Vec3{empty_size, 1, 1}, Vec3{-1, -1, -1}},
                  "other"}};
    return ColourAt(Sheet(AssemblyCache(components, {})), 0.5, 0.5);
  };
  EXPECT_TRUE(shade(1.0, 1.0));
  EXPECT_TRUE(shade(1.2, 1.0));
  EXPECT_FALSE(shade(1.1, 1.0));
  // The faces of the other component are missing.
  EXPECT_FALSE(shade(1.0, 0.9));
}

TEST(DrawingShadingTest, ShadesViewThatBoxOfSubassemblyFills) {
  // The box of the part is smaller than that of its assembly.
  const auto shade = [](double right) {
    const std::array components = {
        Component{
            "sub-1@asm",
            {},
            {},
            1.0,
            {},
            {},
            std::array<Vec3, 2>{Vec3{right, 1.6, 0.1}, Vec3{-0.7, -0.8, 0}},
            "sub"},
        Component{"sub-1@asm/part-1@sub",
                  {},
                  {},
                  1.0,
                  {},
                  {},
                  std::array<Vec3, 2>{Vec3{2, 1, 0.1}, Vec3{0, 0, 0}}}};
    return ColourAt(Sheet(AssemblyCache(components, {})), 0.5, 0.5);
  };
  EXPECT_TRUE(shade(2.4));
  EXPECT_FALSE(shade(2.0));
}

TEST(DrawingShadingTest, LeavesOutComponentThatTheViewHides) {
  const auto draw = [](double right) {
    const std::array components = {
        Component{"part-1@asm",
                  {},
                  {},
                  1.0,
                  {},
                  {},
                  std::array<Vec3, 2>{Vec3{right, 1.6, 0.1},
                                      Vec3{-0.7, -0.8, 0}}},
        // Its box reaches beyond the view.
        Component{"part-2@asm",
                  {},
                  {0, -0.75, 0},
                  1.0,
                  {},
                  {},
                  std::array<Vec3, 2>{Vec3{2, 1, 0.1}, Vec3{0, -0.5, 0}}}};
    return Sheet(AssemblyCache(components, {}));
  };
  const DrawingSheetGeometry sheet = draw(2.4);
  EXPECT_TRUE(ColourAt(sheet, 0.5, 0.5));
  EXPECT_FALSE(ColourAt(sheet, 0.5, -0.5));
  // The other one does not fill the view either.
  EXPECT_FALSE(ColourAt(draw(2.0), 0.5, 0.5));
}

TEST(DrawingShadingTest, ShowsWholePartThatSectionCuts) {
  const std::array<Vec3, 2> box = {Vec3{2.4, 1.6, 0.1}, Vec3{-0.7, -0.8, 0}};
  std::array components = {
      Component{"part-1@asm", {}, {}, 1.0, {}, {}, box},
      Component{"asm-1@asm-SectionAssembly-1/part-1@asm",
                {},
                {},
                1.0,
                {},
                {},
                std::array<Vec3, 2>{Vec3{9, 9, 0.1}, Vec3{0, 0, 0}}}};
  components[1].cut_x = 8.F;
  const Bytes cache = AssemblyCache(components, {});
  const auto faces = DrawingGeometryReader::ReadFaceTessellations(cache);
  ASSERT_TRUE(faces.ok()) << faces.error();
  ASSERT_EQ(faces.value().size(), 3u);
  const DrawingSheetGeometry sheet = Sheet(cache);
  EXPECT_TRUE(ColourAt(sheet, 0.5, 0.5));
  EXPECT_TRUE(ColourAt(sheet, 1.5, 0.5));
}

class ShadedSectionTest : public testing::Test {
 protected:
  static constexpr uint32_t kViewId = 50u;
  static constexpr std::string_view kCutPart =
      "asm-1@asm-SectionAssembly-1/part-1@asm";

  /// A cache without any edge. The bucket does not name its view, but the
  /// component of the section assembly if it has the hatch.
  static Bytes Cache(std::span<const Component> components, bool hatched) {
    const std::array<std::string_view, 1> shown = {kCutPart};
    Bytes cache =
        AssemblyCache(components, std::span(shown).first(hatched ? 1u : 0u));
    Bytes hatch(24u, 0u);
    Append(hatch, uint32_t{hatched ? 1u : 0u});
    if (hatched) {
      for (const uint32_t value : {0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 2u})
        Append(hatch, value);
      for (const float value : {0.375F, 0.5F, 0.F, 0.625F, 0.5F, 0.F})
        Append(hatch, value);
      hatch.resize(hatch.size() + 25u, 0u);
    }
    constexpr std::ptrdiff_t kEdge = 64, kEdgeBytes = 58, kNameBytes = 22;
    cache.erase(cache.begin() + kEdge,
                cache.begin() + kEdge + kEdgeBytes + kNameBytes);
    cache.insert(cache.begin() + kEdge, hatch.begin(), hatch.end());
    return cache;
  }

  /// Appends the section assembly, its folders and its view to the history.
  static void AppendHistory(Bytes& data, std::string_view assembly) {
    const auto append_entry = [&data](uint32_t id, std::string_view name) {
      data.insert(data.end(), 12u, uint8_t{0x0A});
      AppendString(data, "Created");
      Append(data, id);
      AppendString(data, name);
    };
    append_entry(0u, assembly);
    for (int folder = 0; folder < 8; ++folder)
      append_entry(kViewId + 100u, "Folder");
    append_entry(kViewId, "View");
  }

  static DrawingSheetGeometry Read(Bytes definition, const Bytes& cache,
                                   std::string_view assembly) {
    SetViewId(definition, kViewId);
    AppendDocument(definition, kViewId);
    if (!assembly.empty()) AppendHistory(definition, assembly);
    constexpr std::string_view kKeywords =
        "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
        "<View Name=\"View1\"></View></Sheet></Keywords>";
    auto sheet = DrawingGeometryReader::ReadCachedSheet(
        {reinterpret_cast<const uint8_t*>(kKeywords.data()), kKeywords.size()},
        definition, cache, {}, "List1", Bytes(64u));
    // A sheet without anything on it is an error.
    return sheet.ok() ? std::move(sheet).value() : DrawingSheetGeometry{};
  }

  static bool IsCut(const DrawingSheetGeometry& sheet) {
    return !ColourAt(sheet, 0.4, 0.45) && ColourAt(sheet, 0.6, 0.45);
  }

  static bool HasHatch(const DrawingSheetGeometry& sheet) {
    return std::any_of(sheet.entities.begin(), sheet.entities.end(),
                       [](const DrawingEntity& entity) {
                         const auto* line = std::get_if<Line2D>(&entity);
                         return line != nullptr &&
                                std::abs(line->start.x - 0.1375) < 1e-6 &&
                                std::abs(line->start.y - 0.15) < 1e-6;
                       });
  }

  /// The whole part, and the cut one, which begins at x = 0.5.
  static std::array<Component, 2> Components(double cut_scale = 1.0) {
    std::array components = {
        Component{"part-1@asm", {}, {}, 1.0, {}},
        Component{kCutPart, {}, {0.5, 0, 0}, cut_scale, {}}};
    components[1].cut_x = 0.F;
    return components;
  }
};

TEST_F(ShadedSectionTest, ShowsTheCutModel) {
  const auto components = Components();
  for (const bool hatched : {false, true}) {
    const auto sheet = Read(CroppedDefinition(), Cache(components, hatched),
                            "asm-SectionAssembly-1");
    EXPECT_TRUE(IsCut(sheet));
    EXPECT_EQ(HasHatch(sheet), hatched);
    EXPECT_TRUE(sheet.views_without_edges.empty());
  }
}

TEST_F(ShadedSectionTest, NeverShowsTheWholeModelInstead) {
  const auto components = Components();
  const auto whole = std::span(components).first(1u);
  EXPECT_TRUE(
      ColourAt(Read(CroppedDefinition(), Cache(whole, false), {}), 0.5, 0.45));
  EXPECT_FALSE(ColourAt(
      Read(CroppedDefinition(), Cache(whole, false), "asm-SectionAssembly-1"),
      0.5, 0.45));
  // The cache only has another section.
  EXPECT_FALSE(ColourAt(Read(CroppedDefinition(), Cache(components, false),
                             "asm-SectionAssembly-2"),
                        0.5, 0.45));
}

TEST_F(ShadedSectionTest, LeavesOutTheHatchOfAnotherSection) {
  auto components = Components();
  const Bytes cache = Cache(components, true);
  EXPECT_TRUE(
      HasHatch(Read(CroppedDefinition(), cache, "asm-SectionAssembly-1")));
  EXPECT_FALSE(
      HasHatch(Read(CroppedDefinition(), cache, "asm-SectionAssembly-2")));
}

TEST_F(ShadedSectionTest, IsNamedByTheHatchWithoutHistory) {
  const auto components = Components();
  const auto sheet = Read(CroppedDefinition(), Cache(components, true), {});
  EXPECT_TRUE(IsCut(sheet));
  EXPECT_TRUE(HasHatch(sheet));
}

TEST_F(ShadedSectionTest, MustFitTheViewWithoutOutline) {
  const Bytes definition = Definition(DrawingDisplayMode::kShaded, kIdentity);
  const auto fits = [&](double scale) {
    return IsCut(Read(definition, Cache(Components(scale), false),
                      "asm-SectionAssembly-1"));
  };
  EXPECT_TRUE(fits(1.58));
  EXPECT_FALSE(fits(1.0));
  EXPECT_FALSE(fits(3.0));
}

TEST(DrawingShadingTest, AcceptsReferencePointOutsideTheSheetPlane) {
  const auto count = [](double depth, double left_inset) {
    Bytes definition = Definition(DrawingDisplayMode::kShaded, kIdentity);
    constexpr std::size_t kLeft = 400u + 4u * 8u, kDepth = 400u + 10u * 8u;
    const double left = 0.02 + left_inset;
    std::memcpy(definition.data() + kLeft, &left, sizeof(left));
    std::memcpy(definition.data() + kDepth, &depth, sizeof(depth));
    const std::array<std::string, 1> names = {"View1"};
    const auto placements =
        DrawingGeometryReader::ReadViewPlacements(definition, names);
    return placements.ok() ? placements.value().size() : 0u;
  };
  EXPECT_EQ(count(0.0, 0.01), 1u);
  EXPECT_EQ(count(0.0, 0.02), 1u);
  EXPECT_EQ(count(0.04, 0.01), 1u);
  // Only equal insets tell it from other numbers.
  EXPECT_EQ(count(0.04, 0.02), 0u);
  EXPECT_EQ(count(5.0, 0.01), 0u);
}

TEST(DrawingShadingTest, PrefersModelToFlatEdgesWithoutView) {
  // Turned around x, the view shows -0.7 to 2.4 and -1.6 to 0.8 of the model.
  constexpr std::array<double, 9> kTurned = {1, 0, 0, 0, -1, 0, 0, 0, -1};
  const auto draw = [&](double right) {
    const std::array components = {Component{
        "part-1@asm",
        kTurned,  // Its faces face the viewer.
        {},
        1.0,
        {},
        {},
        std::array<Vec3, 2>{Vec3{right, 1.6, 0.1}, Vec3{-0.7, -0.8, 0}}}};
    Bytes cache = AssemblyCache(components, {});
    // An edge in the plane of the sheet, and the name of no view.
    constexpr std::size_t kEdge = 74u;
    const std::array<double, 6> edge = {0.01, 0.02, 0, 0.03, 0.05, 0};
    std::memcpy(cache.data() + kEdge, edge.data(), sizeof(edge));
    const Bytes name = {'w', 0, '1', 0};
    const auto found =
        std::search(cache.begin(), cache.end(), name.begin(), name.end());
    if (found != cache.end()) *(found + 2) = '9';
    // Only views on the sheet are shaded, so it needs a size.
    Bytes definition = Definition(DrawingDisplayMode::kShaded, kTurned);
    for (const double value : {0.297, 0.210, 0.0, 0.0})
      Append(definition, value);
    AppendString(definition, "List1");
    constexpr std::string_view kKeywords =
        "<Keywords><Sheet Name=\"List1\" Type=\"Sheet\">"
        "<View Name=\"View1\">C:\\models\\asm.SLDASM</View></Sheet></Keywords>";
    auto sheet = DrawingGeometryReader::ReadCachedSheet(
        {reinterpret_cast<const uint8_t*>(kKeywords.data()), kKeywords.size()},
        definition, cache, {}, "List1");
    EXPECT_TRUE(sheet.ok()) << sheet.error();
    return sheet.ok() ? std::move(sheet).value() : DrawingSheetGeometry{};
  };
  const auto has_edge = [](const DrawingSheetGeometry& sheet) {
    return std::any_of(sheet.entities.begin(), sheet.entities.end(),
                       [](const DrawingEntity& entity) {
                         const auto* line = std::get_if<Line2D>(&entity);
                         return line != nullptr &&
                                std::abs(line->start.x - 0.11) < 1e-9 &&
                                std::abs(line->start.y - 0.12) < 1e-9;
                       });
  };
  const DrawingSheetGeometry shaded = draw(2.4);
  EXPECT_FALSE(has_edge(shaded));
  EXPECT_TRUE(ColourAt(shaded, 0.5, 0.5));
  // Without a model that fills the view, the edges are better than nothing.
  const DrawingSheetGeometry flat = draw(2.0);
  EXPECT_TRUE(has_edge(flat));
  EXPECT_TRUE(flat.views_without_edges.empty());
}

TEST(DrawingShadingTest, HidesComponentsWithoutEdgesInCroppedView) {
  const std::array components = {
      Component{"part-1@asm", {}, {0, 0, -0.3}, 1.0, {}},
      Component{"part-2@asm", {}, {0, 0, 0.2}, 1.0, kBlue}};
  constexpr std::array<std::string_view, 2> kShown = {"part-1@asm",
                                                      "part-2@asm"};
  // The bucket has the default direction, so it has all edges of the model.
  const std::array<double, 9> tilted = {0.8, 0, -0.6, 0, 1, 0, 0.6, 0, 0.8};
  const auto shows_blue = [&](Vec3 start, Vec3 end, const auto& matrix) {
    Bytes cache = AssemblyCache(components, kShown);
    AppendLight(cache, "moDirectionLight_c", {0.0, 1.0, 0.0}, true, "Light",
                {0, 0, 1});
    constexpr std::size_t kEdge = 74u;
    const std::array<double, 6> edge = {start.x, start.y, start.z,
                                        end.x,   end.y,   end.z};
    std::memcpy(cache.data() + kEdge, edge.data(), sizeof(edge));
    const DrawingSheetGeometry sheet =
        Sheet(cache, DrawingDisplayMode::kShaded, matrix);
    bool blue = false;
    for (const DrawingEntity& entity : sheet.entities) {
      if (const auto* image = std::get_if<RasterImage2D>(&entity)) {
        for (std::size_t at = 0; at + 3u < image->rgba.size(); at += 4u)
          blue |= image->rgba[at + 2u] > 100u && image->rgba[at] == 0u;
      }
    }
    return blue;
  };
  // An edge of the first component only.
  EXPECT_FALSE(shows_blue({0, 0, -0.3}, {1, 0, -0.3}, tilted));
  // The edge of another shape tells nothing.
  EXPECT_TRUE(shows_blue({0.2, 0.5, -0.3}, {0.4, 0.5, -0.3}, tilted));
  // Other views can lack edges.
  EXPECT_TRUE(shows_blue({0, 0, -0.3}, {1, 0, -0.3}, kIdentity));
}

}  // namespace
}  // namespace openswx
