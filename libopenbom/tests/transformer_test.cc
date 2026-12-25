// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "openbom/transformer.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "modern_file_builder.h"
#include "openbom/json_writer.h"

namespace openbom {
namespace {

using openswx::test::Bytes;
using openswx::test::Streams;
using Names = std::vector<std::string>;

Bytes ToBytes(const std::string& text) { return {text.begin(), text.end()}; }

// Properties in the format of docProps/custom.xml.
Bytes PropertyXml(const std::map<std::string, std::string>& properties) {
  std::string xml =
      "<Properties><propertySection name=\"UserDefinedProperties\">";
  for (const auto& [name, value] : properties)
    xml += "<property name=\"" + name + "\"><vt:lpwstr>" + value +
           "</vt:lpwstr></property>";
  return ToBytes(xml + "</propertySection></Properties>");
}

struct TestComponent {
  std::string name;  // document name without the instance number
  std::string number;
  std::string file;  // file name in C:\cad, may be empty
  std::string configuration = "Default";
  std::string attributes = {};  // replaces the visibility flags
};

// Component tree of an assembly with the configurations "Default" and "Other".
// "Other" has no components.
Bytes ComponentTree(const std::vector<TestComponent>& components) {
  std::string files = "<swFile id=\"1\" swPath=\"C:\\cad\\self.SLDASM\"/>";
  std::string models;
  std::string references;
  int id = 100;
  for (const TestComponent& c : components) {
    const std::string file_id = std::to_string(id++);
    const std::string model_id = std::to_string(id++);
    const std::string path = c.file.empty() ? "" : "C:\\cad\\" + c.file;
    files += "<swFile id=\"" + file_id + "\" swPath=\"" + path + "\"/>";
    models += "<swModel id=\"" + model_id + "\" swFileRef=\"" + file_id +
              "\" swConfigurationId=\"0\" swConfigurationName=\"" +
              c.configuration + "\"/>";
    references +=
        "<swReference swName=\"" + c.name + "\" swReferenceNumber=\"" +
        c.number + "\" swConfigurationName=\"" + c.configuration + "\" " +
        (c.attributes.empty()
             ? "swSuppressed=\"NO\" swHidden=\"NO\" swExcludeFromBOM=\"NO\""
             : c.attributes) +
        " swModelRef=\"" + model_id + "\"/>";
  }
  return ToBytes(
      "<swSolidWorks><swHeader>" + files + "</swHeader><swModelList>" +
      "<swModel id=\"10\" swFileRef=\"1\" swConfigurationId=\"0\" "
      "swConfigurationName=\"Default\">" + references + "</swModel>"
      "<swModel id=\"11\" swFileRef=\"1\" swConfigurationId=\"1\" "
      "swConfigurationName=\"Other\"/>" + models +
      "</swModelList></swSolidWorks>");
}

Names ChildNames(const BomItem& item) {
  Names names;
  for (const BomItem& child : item.children) names.push_back(child.name);
  return names;
}

// Every test has its own folder, which stands for C:\cad.
class BomTransformerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    folder_ = std::filesystem::temp_directory_path() /
              (std::string("openbom-") +
               ::testing::UnitTest::GetInstance()->current_test_info()->name());
    std::filesystem::remove_all(folder_);
    std::filesystem::create_directories(folder_);
    config_.path_resolver.substitutions = {{"C:\\cad\\", folder_.string()}};
  }
  void TearDown() override {
    std::error_code ec;
    std::filesystem::remove_all(folder_, ec);
  }

  void WriteFile(const std::string& name, const Bytes& contents) const {
    std::filesystem::create_directories((folder_ / name).parent_path());
    std::ofstream out(folder_ / name, std::ios::binary);
    out.write(reinterpret_cast<const char*>(contents.data()),
              static_cast<std::streamsize>(contents.size()));
    ASSERT_TRUE(out.good());
  }
  void WritePart(const std::string& name, Streams streams = {}) const {
    streams.emplace_back(
        "swXmlContents/COMPINSTANCETREE",
        ToBytes("<swSolidWorks><swModelList>"
                "<swModel swConfigurationId=\"0\" "
                "swConfigurationName=\"Default\"/>"
                "<swModel swConfigurationId=\"1\" "
                "swConfigurationName=\"Long\"/>"
                "</swModelList></swSolidWorks>"));
    streams.emplace_back("Contents/Config-0", ToBytes("x"));
    streams.emplace_back("Contents/Config-1", ToBytes("x"));
    WriteFile(name, openswx::test::MakeModernFile(streams));
  }
  void WriteAssembly(const std::string& name,
                     const std::vector<TestComponent>& components) const {
    WriteFile(name, openswx::test::MakeModernFile(
                        {{"swXmlContents/COMPINSTANCETREE",
                          ComponentTree(components)},
                         {"Contents/Config-0", ToBytes("x")},
                         {"Contents/Config-1", ToBytes("x")}}));
  }
  Bom Build(const std::string& name) const {
    auto result = BomTransformer(config_).Build(folder_ / name);
    EXPECT_TRUE(result.ok()) << (result.ok() ? "" : result.error());
    return result.ok() ? std::move(result).value() : Bom{};
  }

  std::filesystem::path folder_;
  BomTransformerConfig config_;
};

TEST_F(BomTransformerTest, KeepsNumbersThatBelongToTheName) {
  WritePart("2452.24-4.SLDPRT");
  WritePart("00000889-_-001.SLDPRT");
  WritePart("Bolt.SLDPRT");
  WriteAssembly("top.SLDASM", {{"2452.24-4", "1", "2452.24-4.SLDPRT"},
                               {"00000889-_-001", "12", "00000889-_-001.SLDPRT"},
                               {"Bolt", "3", "Bolt.SLDPRT"},
                               {"6530-5-6", "2", "missing.SLDPRT"}});
  const Bom bom = Build("top.SLDASM");
  EXPECT_EQ(bom.root.name, "top");
  EXPECT_EQ(bom.root.type, BomItemType::kAssembly);
  EXPECT_EQ(ChildNames(bom.root),
            (Names{"2452.24-4", "00000889-_-001", "Bolt", "6530-5-6"}));
}

TEST_F(BomTransformerTest, CountsInstancesPerFileAndConfiguration) {
  WritePart("a.SLDPRT");
  WritePart("b.SLDPRT");
  WriteAssembly("top.SLDASM", {{"b", "1", "b.SLDPRT"},
                               {"a", "1", "a.SLDPRT"},
                               {"b", "2", "b.SLDPRT"},
                               {"a", "2", "a.SLDPRT", "Long"},
                               {"b", "7", "B.sldprt"}});
  const Bom bom = Build("top.SLDASM");
  EXPECT_TRUE(bom.warnings.empty());
  const auto& items = bom.root.children;
  ASSERT_EQ(items.size(), 3u);  // in the order of the first instances
  EXPECT_EQ(items[0].name, "b");
  EXPECT_EQ(items[0].quantity, 3);
  EXPECT_EQ(items[0].type, BomItemType::kPart);
  EXPECT_EQ(items[0].windows_path, "C:\\cad\\b.SLDPRT");
  EXPECT_EQ(std::filesystem::path(items[0].file_path).filename(), "b.SLDPRT");
  EXPECT_EQ(items[1].configuration, "Default");
  EXPECT_EQ(items[1].quantity, 1);
  EXPECT_EQ(items[2].name, "a");
  EXPECT_EQ(items[2].configuration, "Long");
  EXPECT_EQ(items[2].quantity, 1);
}

TEST_F(BomTransformerTest, GroupsComponentsWithoutPathByName) {
  WriteAssembly("top.SLDASM",
                {{"a-1", "1", ""}, {"a-1", "2", ""}, {"a-2", "1", ""}});
  const Bom bom = Build("top.SLDASM");
  ASSERT_EQ(ChildNames(bom.root), (Names{"a-1", "a-2"}));
  EXPECT_EQ(bom.root.children[0].quantity, 2);
  EXPECT_EQ(bom.root.children[1].quantity, 1);
}

TEST_F(BomTransformerTest, FiltersComponents) {
  for (const char* name : {"shown", "suppressed", "hidden", "excluded"})
    WritePart(std::string(name) + ".SLDPRT");
  const std::string yes = "=\"YES\"", no = "=\"NO\" ";
  WriteAssembly(
      "top.SLDASM",
      {{"shown", "1", "shown.SLDPRT"},
       {"suppressed", "1", "suppressed.SLDPRT", "Default",
        "swHidden" + no + "swExcludeFromBOM" + no + "swSuppressed" + yes},
       {"hidden", "1", "hidden.SLDPRT", "Default",
        "swSuppressed" + no + "swExcludeFromBOM" + no + "swHidden" + yes},
       {"excluded", "1", "excluded.SLDPRT", "Default",
        "swSuppressed" + no + "swHidden" + no + "swExcludeFromBOM" + yes}});
  EXPECT_EQ(ChildNames(Build("top.SLDASM").root), Names{"shown"});
  config_.include_suppressed = true;
  EXPECT_EQ(ChildNames(Build("top.SLDASM").root),
            (Names{"shown", "suppressed"}));
  config_.include_suppressed = false;
  config_.include_hidden = true;
  EXPECT_EQ(ChildNames(Build("top.SLDASM").root), (Names{"shown", "hidden"}));
  config_.include_hidden = false;
  config_.include_exclude_from_bom = true;
  EXPECT_EQ(ChildNames(Build("top.SLDASM").root), (Names{"shown", "excluded"}));
}

TEST_F(BomTransformerTest, ListsSuppressedAndExcludedInstancesSeparately) {
  WritePart("part.SLDPRT");
  const std::string suppressed =
      "swSuppressed=\"YES\" swHidden=\"NO\" swExcludeFromBOM=\"NO\"";
  const std::string excluded =
      "swSuppressed=\"NO\" swHidden=\"NO\" swExcludeFromBOM=\"YES\"";
  std::vector<TestComponent> components;
  for (const char* name : {"part", "gone"}) {
    const std::string file = std::string(name) + ".SLDPRT";
    components.push_back({name, "1", file});
    components.push_back({name, "2", file, "Default", suppressed});
    components.push_back({name, "3", file, "Default", excluded});
    components.push_back({name, "4", file, "Default", suppressed});
  }
  WriteAssembly("top.SLDASM", components);
  config_.include_suppressed = true;
  config_.include_exclude_from_bom = true;
  const Bom bom = Build("top.SLDASM");
  Names items;
  for (const BomItem& item : bom.root.children)
    items.push_back(item.name + " " + std::to_string(item.quantity) +
                    (item.is_suppressed ? " suppressed" : "") +
                    (item.exclude_from_bom ? " excluded" : ""));
  EXPECT_EQ(items, (Names{"part 1", "part 2 suppressed", "part 1 excluded",
                          "gone 1", "gone 2 suppressed", "gone 1 excluded"}));
}

TEST_F(BomTransformerTest, KeepsMissingAndUnreadableFiles) {
  WriteFile("broken.SLDPRT", ToBytes("no SolidWorks file"));
  WriteAssembly("top.SLDASM", {{"gone", "1", "gone.SLDPRT", "Long"},
                               {"gone", "2", "gone.SLDPRT", "Long"},
                               {"broken", "1", "broken.SLDPRT"}});
  const Bom bom = Build("top.SLDASM");
  ASSERT_EQ(ChildNames(bom.root), (Names{"gone", "broken"}));
  const BomItem& gone = bom.root.children[0];
  EXPECT_EQ(gone.quantity, 2);
  EXPECT_EQ(gone.file_path, "");
  EXPECT_EQ(gone.windows_path, "C:\\cad\\gone.SLDPRT");
  EXPECT_EQ(gone.configuration, "Long");
  ASSERT_EQ(bom.warnings.size(), 2u);
  EXPECT_EQ(bom.warnings[0], "Component not resolved: C:\\cad\\gone.SLDPRT");
  EXPECT_NE(bom.warnings[1].find("broken.SLDPRT"), std::string::npos);

  EXPECT_FALSE(BomTransformer().Build(folder_ / "gone.SLDASM").ok());
  EXPECT_FALSE(BomTransformer().Build(folder_ / "broken.SLDPRT").ok());
}

TEST_F(BomTransformerTest, StopsAtReferenceCycles) {
  WritePart("part.SLDPRT");
  WriteAssembly("a.SLDASM", {{"b", "1", "b.SLDASM"}});
  WriteAssembly("b.SLDASM",
                {{"a", "1", "a.SLDASM"}, {"part", "1", "part.SLDPRT"}});
  const Bom bom = Build("a.SLDASM");
  ASSERT_EQ(ChildNames(bom.root), Names{"b"});
  const BomItem& b = bom.root.children[0];
  ASSERT_EQ(ChildNames(b), (Names{"a", "part"}));
  EXPECT_TRUE(b.children[0].children.empty());
  ASSERT_EQ(bom.warnings.size(), 1u);
  EXPECT_NE(bom.warnings[0].find("cycle"), std::string::npos);
}

TEST_F(BomTransformerTest, ExpandsRepeatedSubassembliesUpToMaxDepth) {
  WritePart("part.SLDPRT");
  WriteAssembly("sub.SLDASM",
                {{"part", "1", "part.SLDPRT"}, {"part", "2", "part.SLDPRT"}});
  WriteAssembly("mid.SLDASM", {{"sub", "1", "sub.SLDASM"}});
  WriteAssembly("top.SLDASM",
                {{"sub", "1", "sub.SLDASM"}, {"mid", "1", "mid.SLDASM"}});
  Bom bom = Build("top.SLDASM");
  EXPECT_TRUE(bom.warnings.empty());
  ASSERT_EQ(ChildNames(bom.root), (Names{"sub", "mid"}));
  // Not a cycle: the same subassembly in two places.
  for (const BomItem& sub :
       {bom.root.children[0], bom.root.children[1].children.at(0)}) {
    ASSERT_EQ(ChildNames(sub), Names{"part"});
    EXPECT_EQ(sub.children[0].quantity, 2);
  }

  config_.max_depth = 1;
  bom = Build("top.SLDASM");
  ASSERT_EQ(ChildNames(bom.root), (Names{"sub", "mid"}));
  EXPECT_TRUE(bom.root.children[0].children.empty());
  EXPECT_TRUE(bom.root.children[1].children.empty());
  EXPECT_EQ(bom.warnings.size(), 2u);
}

TEST_F(BomTransformerTest, SelectsConfigurationAndMergesProperties) {
  WritePart("part.SLDPRT",
            {{"docProps/custom.xml",
              PropertyXml({{"Material", "Steel"}, {"Length", "10"}})},
             {"docProps/Config-1-Properties.xml",
              PropertyXml({{"Length", "20"}})}});
  Bom bom = Build("part.SLDPRT");
  EXPECT_EQ(bom.root.configuration, "Default");
  EXPECT_EQ(bom.root.properties.at("Length"), "10");

  config_.configuration_name = "Long";
  bom = Build("part.SLDPRT");
  EXPECT_TRUE(bom.warnings.empty());
  EXPECT_EQ(bom.root.type, BomItemType::kPart);
  EXPECT_EQ(bom.root.configuration, "Long");
  EXPECT_EQ(bom.root.properties.at("Length"), "20");
  EXPECT_EQ(bom.root.properties.at("Material"), "Steel");

  config_.configuration_name = "None";
  bom = Build("part.SLDPRT");
  EXPECT_EQ(bom.root.configuration, "Default");
  EXPECT_EQ(bom.warnings.size(), 1u);

  WriteAssembly("top.SLDASM", {{"part", "1", "part.SLDPRT", "Long"}});
  config_.configuration_name = "";
  bom = Build("top.SLDASM");
  ASSERT_EQ(bom.root.children.size(), 1u);
  EXPECT_EQ(bom.root.children[0].properties.at("Length"), "20");
  config_.configuration_name = "Other";
  EXPECT_TRUE(Build("top.SLDASM").root.children.empty());
}

TEST_F(BomTransformerTest, ExpandsCutLists) {
  WritePart("frame.SLDPRT",
            {{"docProps/Config-0-Cutlist-Properties.xml",
              ToBytes("<Configuration>"
                      "<Feature Name=\"Tube\"><CustomProperty "
                      "Name=\"QUANTITY\">4</CustomProperty><CustomProperty "
                      "Name=\"LENGTH\">500</CustomProperty></Feature>"
                      "<Feature Name=\"Plate\"/></Configuration>")}});
  Bom bom = Build("frame.SLDPRT");
  ASSERT_EQ(ChildNames(bom.root), (Names{"Tube", "Plate"}));
  const BomItem& tube = bom.root.children[0];
  EXPECT_EQ(tube.type, BomItemType::kCutListItem);
  EXPECT_EQ(tube.quantity, 4);
  EXPECT_EQ(tube.configuration, "Default");
  EXPECT_EQ(tube.properties.at("LENGTH"), "500");
  EXPECT_EQ(tube.file_path, bom.root.file_path);
  EXPECT_EQ(bom.root.children[1].quantity, 1);  // no quantity stored

  config_.expand_cut_lists = false;
  EXPECT_TRUE(Build("frame.SLDPRT").root.children.empty());
}

TEST_F(BomTransformerTest, ListsModelsOfDrawingsOnce) {
  WritePart("part.SLDPRT");
  // Drawings store the file name without the folder.
  config_.path_resolver.search_dirs = {folder_};
  const std::string part = ">part.sldprt</View>";
  WriteFile(
      "drawing.SLDDRW",
      openswx::test::MakeModernFile(
          {{"swXmlContents/KeyWords",
            ToBytes("<Keywords><Sheet Type=\"Sheet\" Name=\"1\">"
                    "<View Name=\"v1\" Description=\"Long\"" + part +
                    "<View Name=\"v2\" Description=\"Long\"" + part +
                    "<View Name=\"empty\"/></Sheet>"
                    "<Sheet Type=\"Sheet\" Name=\"2\">"
                    "<View Name=\"v3\" Description=\"Default\"" + part +
                    "<View Name=\"v4\" Description=\"Long\"" + part +
                    "</Sheet></Keywords>")}}));
  int calls = 0;
  config_.item_callback = [&](BomItem&) { ++calls; };
  const Bom bom = Build("drawing.SLDDRW");
  EXPECT_TRUE(bom.warnings.empty());
  EXPECT_EQ(bom.root.type, BomItemType::kDrawing);
  EXPECT_EQ(bom.root.name, "drawing");
  ASSERT_EQ(ChildNames(bom.root), (Names{"part", "part"}));
  EXPECT_EQ(bom.root.children[0].configuration, "Long");
  EXPECT_EQ(bom.root.children[1].configuration, "Default");
  EXPECT_EQ(calls, 3);
}

TEST_F(BomTransformerTest, CallbackCanChangeItems) {
  WritePart("a.SLDPRT");
  WriteAssembly("sub.SLDASM", {{"a", "1", "a.SLDPRT"}});
  WriteAssembly("top.SLDASM",
                {{"sub", "1", "sub.SLDASM"}, {"sub", "2", "sub.SLDASM"}});
  Names calls;
  config_.item_callback = [&](BomItem& item) {
    calls.push_back(item.name + " " + std::to_string(item.quantity) + " " +
                    std::to_string(item.children.size()));
    item.name += "!";
  };
  const Bom bom = Build("top.SLDASM");
  EXPECT_EQ(calls, (Names{"a 1 0", "sub 2 1", "top 1 1"}));
  EXPECT_EQ(bom.root.name, "top!");
  EXPECT_EQ(bom.root.children.at(0).name, "sub!");
  EXPECT_EQ(bom.root.children.at(0).children.at(0).name, "a!");
}

TEST_F(BomTransformerTest, FindsFilesInSearchFolders) {
  WritePart("parts/Bolt.SLDPRT");
  WritePart("deep/er/nut.SLDPRT");
  WriteAssembly("top.SLDASM", {{"Bolt", "1", "elsewhere\\BOLT.sldprt"},
                               {"nut", "1", "elsewhere\\nut.SLDPRT"}});
  config_.path_resolver.search_dirs = {folder_ / "none", folder_ / "parts",
                                       folder_ / "deep"};
  const auto files = [&] {
    Names names;
    for (const BomItem& item : Build("top.SLDASM").root.children)
      names.push_back(
          std::filesystem::path(item.file_path).filename().string());
    return names;
  };
  EXPECT_EQ(files(), (Names{"Bolt.SLDPRT", ""}));
  config_.path_resolver.recursive_search = true;
  EXPECT_EQ(files(), (Names{"Bolt.SLDPRT", "nut.SLDPRT"}));
  config_.path_resolver.case_insensitive = false;
  EXPECT_EQ(files(), (Names{"", "nut.SLDPRT"}));
}

TEST_F(BomTransformerTest, WritesJson) {
  WriteAssembly("top.SLDASM",
                {{"a-1", "1", "a-1.SLDPRT"}, {"a-1", "2", "a-1.SLDPRT"}});
  const Bom bom = Build("top.SLDASM");
  const auto json = nlohmann::json::parse(JsonWriter(false).Write(bom));
  EXPECT_EQ(json.at("bom").at("name"), "top");
  EXPECT_EQ(json.at("bom").at("type"), "assembly");
  const auto& child = json.at("bom").at("children").at(0);
  EXPECT_EQ(child.at("name"), "a-1");
  EXPECT_EQ(child.at("type"), "part");
  EXPECT_EQ(child.at("quantity"), 2);
  EXPECT_EQ(child.at("windows_path"), "C:\\cad\\a-1.SLDPRT");
  EXPECT_TRUE(child.at("children").empty());
  EXPECT_EQ(json.at("warnings").size(), 1u);
}

}  // namespace
}  // namespace openbom
