// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cfb_builder.h"
#include "oleps_builder.h"
#include "openswx/document.h"
#include "test_helpers.h"

namespace openswx {
namespace {

class TempFile {
 public:
  TempFile(std::string filename, std::span<const uint8_t> contents)
      : path_(std::filesystem::temp_directory_path() / std::move(filename)) {
    std::ofstream stream(path_, std::ios::binary | std::ios::trunc);
    stream.write(reinterpret_cast<const char*>(contents.data()),
                 static_cast<std::streamsize>(contents.size()));
    stream.close();
  }

  ~TempFile() {
    std::error_code ec;
    std::filesystem::remove(path_, ec);
  }

  [[nodiscard]] const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

TEST(SwxDocumentTest, RejectsZipOpcInputGracefully) {
  const std::array<uint8_t, 4> zip_magic = {0x50, 0x4B, 0x03, 0x04};
  TempFile file("openswx-zipopc-test.SLDPRT", zip_magic);

  const auto result = SwxDocument::Open(file.path());
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().find("ZIP/OPC"), std::string::npos);
}

TEST(SwxDocumentTest, RejectsDamagedOle2InputGracefully) {
  const std::array<uint8_t, 8> ole_magic = {
      0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
  TempFile file("openswx-ole2-test.SLDASM", ole_magic);

  const auto result = SwxDocument::Open(file.path());
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().find("pre-2015"), std::string::npos);
}

// Builds a legacy file with the given root streams.
std::vector<uint8_t> MakeLegacyFile(
    const std::vector<std::pair<std::string, std::vector<uint8_t>>>& streams) {
  test::CfbBuilder cfb;
  cfb.SetHeader(56, 0);  // store small streams in regular sectors
  cfb.AddEntry("Root Entry", test::kRoot);
  cfb.SetLinks(0, test::kFree, test::kFree, 1);
  for (std::size_t i = 0; i < streams.size(); ++i) {
    const auto& [name, data] = streams[i];
    const uint32_t entry =
        cfb.AddEntry(name, test::kStream, cfb.AddChain(data), data.size());
    cfb.SetLinks(entry, test::kFree,
                 i + 1 < streams.size() ? entry + 1 : test::kFree, test::kFree);
  }
  cfb.WriteDirectory();
  return cfb.file();
}

TEST(SwxDocumentTest, ReadsLegacyPartMetadata) {
  test::OlepsBuilder custom(std::nullopt);
  custom.AddNames({{2, "Material"}, {3, "Author"}, {4, "Finish"}});
  custom.AddText(2, "Steel");
  custom.AddText(3, "custom author");
  custom.AddText(4, "none");
  test::OlepsBuilder summary(std::nullopt);
  summary.AddText(2, "Bracket");
  summary.AddText(4, "summary author");
  test::OlepsBuilder config(std::nullopt);
  config.AddNames({{2, "Material"}, {3, "Configuration"}});
  config.AddText(2, "Aluminium");
  config.AddText(3, "Default");
  test::OlepsBuilder info(std::nullopt);
  info.AddNames({{2, "SW-MassProp-Config-3"}});
  info.AddText(2, "1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0, 0");

  TempFile file("openswx-legacy-test.SLDPRT",
                MakeLegacyFile({{"\x05" "DocumentSummaryInformation",
                                 custom.Build()},
                                {"\x05" "SummaryInformation",
                                 summary.Build(/*summary=*/true)},
                                {"Config-3-Properties", config.Build()},
                                {"ISolidWorksInformation", info.Build()}}));
  const auto result = SwxDocument::Open(file.path());
  ASSERT_TRUE(result.ok()) << result.error();
  const Document& doc = result.value().doc();
  using Properties = std::map<std::string, std::string>;
  EXPECT_EQ(doc.global_properties, (Properties{{"Material", "Steel"},
                                               {"Author", "custom author"},
                                               {"Finish", "none"},
                                               {"Title", "Bracket"}}));
  ASSERT_EQ(doc.configurations.size(), 1u);
  const Configuration& cfg = doc.configurations[0];
  EXPECT_EQ(cfg.index, 3);
  EXPECT_EQ(cfg.name, "Default");
  EXPECT_EQ(cfg.properties, (Properties{{"Material", "Aluminium"},
                                        {"Author", "custom author"},
                                        {"Finish", "none"},
                                        {"Configuration", "Default"}}));
  // Typed properties keep both levels apart, including overridden values.
  ASSERT_EQ(doc.typed_properties.size(), 3u);
  EXPECT_EQ(doc.typed_properties[0].name, "Material");
  EXPECT_EQ(doc.typed_properties[0].raw_value, "Steel");
  ASSERT_EQ(cfg.typed_properties.size(), 2u);
  EXPECT_EQ(cfg.typed_properties[0].name, "Material");
  EXPECT_EQ(cfg.typed_properties[0].raw_value, "Aluminium");
  ASSERT_TRUE(cfg.mass_properties.has_value());
  EXPECT_DOUBLE_EQ(cfg.mass_properties->volume, 4.0);
  EXPECT_DOUBLE_EQ(cfg.mass_properties->mass, 6.0);
}

TEST(SwxDocumentTest, ReadsComponentsOfOldAssemblies) {
  const std::string xml = R"(<swSolidWorks><swHeader>
    <swFile id="3" swDocType="ASSEMBLY" swPath="C:\a.sldasm"/>
    <swFile id="6" swDocType="PART" swPath="C:\b.sldprt"/></swHeader>
    <swModelList><swModel id="5" swName="b" swConfigurationId="0" swFileRef="6"/>
    <swModel id="2" swName="a" swConfigurationName="Default"
      swConfigurationId="0" swFileRef="3">
      <swReference id="4" swName="b" swReferenceNumber="2"
        swConfigurationName="Long" swSuppressed="NO" swHidden="YES"
        swModelRef="5" swTransform="1 0 0 0 0 1 0 0 0 0 1 0 7 8 9 1"/>
    </swModel></swModelList></swSolidWorks>)";
  const auto stream = test::Implode(test::Bytes(xml));
  test::CfbBuilder cfb;
  cfb.SetHeader(56, 0);  // store small streams in regular sectors
  cfb.AddEntry("Root Entry", test::kRoot);
  const uint32_t storage = cfb.AddEntry("swXmlContents", test::kStorage);
  const uint32_t tree = cfb.AddEntry("COMPINSTANCETREE__Zip", test::kStream,
                                     cfb.AddChain(stream), stream.size());
  cfb.SetLinks(0, test::kFree, test::kFree, storage);
  cfb.SetLinks(storage, test::kFree, test::kFree, tree);
  cfb.WriteDirectory();
  const auto result = SwxDocument::Parse(cfb.file(), DocumentType::kAssembly);
  ASSERT_TRUE(result.ok()) << result.error();
  ASSERT_EQ(result.value().configurations().size(), 1u);
  const auto& components = result.value().configurations()[0].components;
  ASSERT_EQ(components.size(), 1u);
  EXPECT_EQ(components[0].name, "b-2");
  EXPECT_EQ(components[0].path, "C:\\b.sldprt");
  EXPECT_EQ(components[0].configuration_name, "Long");
  EXPECT_TRUE(components[0].is_hidden);
  EXPECT_FALSE(components[0].is_suppressed);
  EXPECT_EQ(components[0].transform[13], 8);
}

TEST(SwxDocumentTest, ReadsLegacyDrawingSheetNames) {
  const auto sheet_names = [](std::string_view property,
                              std::string_view value) {
    test::OlepsBuilder info(std::nullopt);
    info.AddNames({{2, property}});
    info.AddText(2, value);
    TempFile file("openswx-legacy-test.SLDDRW",
                  MakeLegacyFile({{"ISolidWorksInformation", info.Build()}}));
    const auto result = SwxDocument::Open(file.path());
    std::vector<std::string> names;
    if (result.ok())
      for (const auto& sheet : result.value().sheets())
        names.push_back(sheet.name);
    return names;
  };
  EXPECT_EQ(sheet_names("SW-All Sheet Names", "Blatt1@Blatt2@"),
            (std::vector<std::string>{"Blatt1", "Blatt2"}));
  EXPECT_EQ(sheet_names("SW-Sheet Name", "Sheet1"),
            std::vector<std::string>{"Sheet1"});
}

TEST(SwxDocumentTest, RejectsModernFileWithoutRecoverableStreams) {
  const std::array<uint8_t, 1> payload = {0x42};
  std::vector<uint8_t> file_data =
      test::MakeModernChunkFile("PreviewPNG", payload);
  const std::size_t name_size_offset = 8 + 0x1A;
  file_data[name_size_offset] = 0xFF;
  file_data[name_size_offset + 1] = 0x02;
  file_data[name_size_offset + 2] = 0x00;
  file_data[name_size_offset + 3] = 0x00;
  TempFile file("openswx-empty-streams-test.SLDDRW", file_data);

  const auto result = SwxDocument::Open(file.path());
  ASSERT_FALSE(result.ok());
  EXPECT_NE(result.error().find("No streams found"), std::string::npos);
}

TEST(SwxDocumentTest, ParsesDocumentsFromMemory) {
  const std::string xml =
      "<Properties xmlns:vt='vt'><propertySection name='UserDefinedProperties'>"
      "<property name='Material' pid='2'><vt:lpstr>Steel</vt:lpstr></property>"
      "</propertySection></Properties>";
  test::OlepsBuilder custom(std::nullopt);
  custom.AddNames({{2, "Material"}});
  custom.AddText(2, "Steel");
  std::vector<std::vector<uint8_t>> files = {
      test::MakeModernChunkFile(
          "docProps/custom.xml",
          {reinterpret_cast<const uint8_t*>(xml.data()), xml.size()}),
      MakeLegacyFile(
          {{"\x05" "DocumentSummaryInformation", custom.Build()}})};
  for (auto& bytes : files) {
    auto result = SwxDocument::Parse(bytes, DocumentType::kAssembly);
    ASSERT_TRUE(result.ok()) << result.error();
    // The result must not refer to the input.
    std::fill(bytes.begin(), bytes.end(), uint8_t{0});
    EXPECT_EQ(result.value().type(), DocumentType::kAssembly);
    EXPECT_EQ(result.value().global_properties().at("Material"), "Steel");
    EXPECT_EQ(result.value().configurations().size(), 1u);
  }
}

TEST(SwxDocumentTest, ReportsSameErrorsForFilesAndMemory) {
  const std::vector<std::vector<uint8_t>> inputs = {
      {0x50, 0x4B, 0x03, 0x04},
      {0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1},
      {1, 2, 3},
      MakeLegacyFile({})};
  for (const auto& bytes : inputs) {
    TempFile file("openswx-memory-error-test.SLDPRT", bytes);
    const auto opened = SwxDocument::Open(file.path());
    const auto parsed = SwxDocument::Parse(bytes, DocumentType::kPart);
    ASSERT_FALSE(opened.ok());
    ASSERT_FALSE(parsed.ok());
    EXPECT_EQ(parsed.error(), opened.error());
  }
  EXPECT_FALSE(SwxDocument::Parse({}, DocumentType::kPart).ok());
}

TEST(SwxDocumentTest, ReadsBitmapPreviews) {
  // One black pixel with a two-colour palette, preceded by the bitmap size.
  std::vector<uint8_t> stream;
  for (const uint32_t value : {52u, 40u, 1u, 1u}) test::AppendU32Le(&stream, value);
  stream.insert(stream.end(), {1, 0, 1, 0});  // planes, bits per pixel
  for (int i = 0; i < 6; ++i) test::AppendU32Le(&stream, 0);
  stream.insert(stream.end(), {0, 0, 0, 0, 255, 255, 255, 0, 0, 0, 0, 0});
  const auto file = MakeLegacyFile({{"Preview", stream},
                                    {"Config-2-Preview", stream},
                                    {"Config-2-Properties", {0}}});
  const auto result = SwxDocument::Parse(file, DocumentType::kPart);
  ASSERT_TRUE(result.ok()) << result.error();
  const auto& bmp = result.value().doc().preview_bmp;
  ASSERT_EQ(bmp.size(), 66u);
  EXPECT_EQ(std::vector<uint8_t>(bmp.begin(), bmp.begin() + 14),
            (std::vector<uint8_t>{'B', 'M', 66, 0, 0, 0, 0, 0, 0, 0, 62, 0, 0,
                                  0}));
  EXPECT_TRUE(std::equal(bmp.begin() + 14, bmp.end(), stream.begin() + 4,
                         stream.end()));
  ASSERT_EQ(result.value().configurations().size(), 1u);
  EXPECT_EQ(result.value().configurations()[0].preview_bmp, bmp);
  EXPECT_FALSE(result.value().doc().length_unit.has_value());

  // A size that does not match the stream.
  stream[0] = 51;
  const auto damaged = SwxDocument::Parse(MakeLegacyFile({{"Preview", stream}}),
                                          DocumentType::kPart);
  ASSERT_TRUE(damaged.ok()) << damaged.error();
  EXPECT_TRUE(damaged.value().doc().preview_bmp.empty());
}

// Configuration manager with one configuration in the format of old versions.
std::vector<uint8_t> MakeConfigurationManager(const std::string& name,
                                              uint32_t index) {
  std::vector<uint8_t> data;
  const auto add_class = [&](const std::string& class_name) {
    data.insert(data.end(), {0xFF, 0xFF, 1, 0,
                             static_cast<uint8_t>(class_name.size()), 0});
    data.insert(data.end(), class_name.begin(), class_name.end());
  };
  add_class("dmConfigMgrHeader_c");
  data.insert(data.end(), {1, 0});  // number of configurations
  add_class("dmConfigHeader_c");
  test::AppendU32Le(&data, 0);
  data.insert(data.end(), {0xFF, 0xFE, static_cast<uint8_t>(name.size())});
  for (const char c : name)
    data.insert(data.end(), {static_cast<uint8_t>(c), 0});
  test::AppendU32Le(&data, index);
  return data;
}

TEST(SwxDocumentTest, PrefersListedConfigurationsToLeftovers) {
  const auto properties = [](const std::string& material) {
    test::OlepsBuilder out(std::nullopt);
    out.AddNames({{2, "Material"}, {3, "Configuration"}});
    out.AddText(2, material);
    out.AddText(3, "Default");
    return out.Build();
  };
  const auto parse = [&](const std::string& listed_name) {
    return SwxDocument::Parse(
        MakeLegacyFile({{"Contents/CMgrHdr2",
                         MakeConfigurationManager(listed_name, 1)},
                        {"Config-0-Properties", properties("Leftover")},
                        {"Config-1-Properties", properties("Current")},
                        {"Config-2-Properties", properties("Leftover 2")}}),
        DocumentType::kPart);
  };
  const auto same = parse("Default");
  ASSERT_TRUE(same.ok()) << same.error();
  ASSERT_EQ(same.value().configurations().size(), 1u);
  EXPECT_EQ(same.value().configurations()[0].index, 1);
  EXPECT_EQ(same.value().configurations()[0].properties.at("Material"),
            "Current");
  // Without a listed one, the lowest index precedes.
  const auto other = parse("Other");
  ASSERT_TRUE(other.ok()) << other.error();
  ASSERT_EQ(other.value().configurations().size(), 2u);
  EXPECT_EQ(other.value().configurations()[0].index, 0);
  EXPECT_EQ(other.value().configurations()[0].name, "Default");
  EXPECT_EQ(other.value().configurations()[1].name, "Other");
}

TEST(SwxDocumentTest, ReadsLengthUnit) {
  const auto unit = [](const std::string& code) {
    const std::string xml =
        "<Properties xmlns:vt='vt'><propertySection "
        "name='UserDefinedProperties'><property name='SW_UnitsLinear' pid='2'>"
        "<vt:i4>" + code + "</vt:i4></property></propertySection></Properties>";
    const auto file = test::MakeModernChunkFile(
        "docProps/ISolidWorksInformation.xml",
        {reinterpret_cast<const uint8_t*>(xml.data()), xml.size()});
    auto result = SwxDocument::Parse(file, DocumentType::kPart);
    EXPECT_TRUE(result.ok());
    return result.value().doc().length_unit;
  };
  EXPECT_EQ(unit("0"), LengthUnit::kMillimeter);
  EXPECT_EQ(unit("3"), LengthUnit::kInch);
  EXPECT_FALSE(unit("11").has_value());
  EXPECT_FALSE(unit("x").has_value());
}

}  // namespace
}  // namespace openswx
