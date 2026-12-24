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

}  // namespace
}  // namespace openswx
