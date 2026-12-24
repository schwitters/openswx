// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "openswx/property_editor.h"

#include <gtest/gtest.h>

#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "modern_file_builder.h"

namespace openswx {
namespace {

using Bytes = std::vector<uint8_t>;
constexpr auto kFile = std::nullopt;

Bytes ToBytes(std::string_view text) { return {text.begin(), text.end()}; }

std::string Dictionary(const std::string& name, int id) {
  return "<propertyNameDictionaryElement name=\"" + name + "\" pid=\"" +
         std::to_string(id) + "\"></propertyNameDictionaryElement>";
}

std::string Wrap(const std::string& elements) {
  return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
         "<Properties xmlns:vt=\"types\">"
         "<propertySection name=\"DocumentSummaryInformation\">"
         "<property name=\"\" pid=\"1\"><vt:i2>65001</vt:i2></property>"
         "</propertySection>"
         "<propertySection name=\"UserDefinedProperties\">" +
         elements + "</propertySection></Properties>\r\n";
}

const std::string kCodePage =
    "<property name=\"\" pid=\"1\"><vt:i2>65001</vt:i2></property>";

// Creates a file and replaces its streams by the given property streams.
ContainerEditor MakeEditor(const std::string& custom,
                           const std::string& config = {}) {
  auto parsed = ContainerEditor::Parse(test::MakeModernFile({{"First", ToBytes("one")}}));
  if (!parsed.ok()) throw std::runtime_error(parsed.error());
  auto editor = std::move(parsed).value();
  if (!editor.SetStream("docProps/custom.xml", ToBytes(custom)).ok())
    throw std::runtime_error("custom.xml");
  if (!config.empty() &&
      !editor.SetStream("docProps/Config-2-Properties.xml", ToBytes(config))
           .ok())
    throw std::runtime_error("configuration");
  return editor;
}

std::string Xml(const ContainerEditor& editor,
                const char* name = "docProps/custom.xml") {
  const auto stream = editor.ReadStream(name);
  if (!stream.ok()) throw std::runtime_error(stream.error());
  return {stream.value().begin(), stream.value().end()};
}

TypedProperty Read(const ContainerEditor& editor, std::string_view name) {
  const auto properties = ReadProperties(editor);
  if (!properties.ok()) throw std::runtime_error(properties.error());
  for (const auto& property : properties.value())
    if (property.name == name) return property;
  throw std::runtime_error("missing " + std::string(name));
}

const std::string kMass =
    "<property name=\"Mass\" pid=\"4\"><vt:lpstr>0.10</vt:lpstr><FPVals>"
    "<CSVal name=\"A\"><vt:lpstr>x</vt:lpstr></CSVal></FPVals></property>";
const std::string kFormula =
    "<property name=\"\" pid=\"16777220\"><vt:lpstr>\"SW-Mass@a\"</vt:lpstr>"
    "</property>";
const std::string kNumber =
    "<property name=\"Länge\" pid=\"7\"><vt:i4>10</vt:i4>"
    "<FPVals><vt:i4>10</vt:i4></FPVals></property>";
const std::string kNames =
    Dictionary("", 0) + Dictionary("Länge", 7) + Dictionary("Mass", 4);

TEST(PropertyEditorTest, ReplacesValueAndFormula) {
  auto editor =
      MakeEditor(Wrap(kCodePage + kMass + kFormula + kNumber + kNames));
  const auto replaced = SetProperty(editor, kFile, "Mass", "a<b> & \"c\"");
  ASSERT_TRUE(replaced.ok()) << replaced.error();
  EXPECT_TRUE(replaced.value());
  const std::string text = "<vt:lpstr>a&lt;b&gt; &amp; \"c\"</vt:lpstr>";
  EXPECT_EQ(Xml(editor),
            Wrap(kCodePage + "<property name=\"Mass\" pid=\"4\">" + text +
                 "<FPVals>" + text + "</FPVals></property>" + kNumber +
                 kNames));
  EXPECT_EQ(Read(editor, "Mass").raw_value, "a<b> & \"c\"");
  EXPECT_FALSE(Read(editor, "Mass").expression);
}

TEST(PropertyEditorTest, AddsPropertyAndDictionaryElement) {
  auto editor = MakeEditor(Wrap(kCodePage + kNumber + kNames));
  const auto added = SetProperty(editor, kFile, "A&\"B\"", 5);
  ASSERT_TRUE(added.ok()) << added.error();
  EXPECT_FALSE(added.value());
  EXPECT_EQ(Xml(editor),
            Wrap(kCodePage + kNumber +
                 "<property name=\"A&amp;&quot;B&quot;\" pid=\"8\">"
                 "<vt:i4>5</vt:i4><FPVals><vt:i4>5</vt:i4></FPVals>"
                 "</property>" +
                 kNames + Dictionary("A&amp;&quot;B&quot;", 8)));
  EXPECT_EQ(Read(editor, "A&\"B\"").value, PropertyValue(int64_t{5}));

  // Removing it again restores the original stream.
  const auto removed = RemoveProperty(editor, kFile, "a&\"b\"");
  ASSERT_TRUE(removed.ok());
  EXPECT_TRUE(removed.value());
  EXPECT_EQ(Xml(editor), Wrap(kCodePage + kNumber + kNames));
}

TEST(PropertyEditorTest, AddsBehindPropertiesThatFollowTheDictionary) {
  auto editor = MakeEditor(Wrap(kCodePage + kNames + kNumber));
  ASSERT_TRUE(SetProperty(editor, kFile, "New", true).ok());
  EXPECT_EQ(Xml(editor),
            Wrap(kCodePage + kNames + kNumber +
                 "<property name=\"New\" pid=\"8\"><vt:bool>Yes</vt:bool>"
                 "<FPVals><vt:bool>Yes</vt:bool></FPVals></property>" +
                 Dictionary("New", 8)));
}

TEST(PropertyEditorTest, FollowsTheFormOfTheStream) {
  // Older files have neither attributes nor <FPVals>.
  auto old_file = MakeEditor(Wrap(
      "<property name=\"P\" pid=\"3\"><vt:lpstr>v</vt:lpstr></property>" +
      Dictionary("P", 3)));
  ASSERT_TRUE(SetProperty(old_file, kFile, "P", "w").ok());
  EXPECT_NE(Xml(old_file).find("<property name=\"P\" pid=\"3\">"
                               "<vt:lpstr>w</vt:lpstr></property>"),
            std::string::npos);

  auto new_file = MakeEditor(Wrap(
      "<property name=\"P\" pid=\"3\" IsEquation=\"False\" TypeID=\"30\">"
      "<vt:lpstr></vt:lpstr></property>" +
      Dictionary("P", 3)));
  ASSERT_TRUE(SetProperty(new_file, kFile, "P", " ").ok());
  ASSERT_TRUE(SetProperty(new_file, kFile, "D", 0.5).ok());
  const std::string xml = Xml(new_file);
  const std::string blank = "<vt:lpstr xml:space=\"preserve\"> </vt:lpstr>";
  EXPECT_NE(xml.find("<property name=\"P\" pid=\"3\" IsEquation=\"False\" "
                     "TypeID=\"30\">" +
                     blank + "<FPVals>" + blank + "</FPVals></property>"),
            std::string::npos);
  EXPECT_NE(xml.find("<property name=\"D\" pid=\"4\" TypeID=\"3\">"
                     "<vt:r8>0.5</vt:r8><FPVals><vt:r8>0.5</vt:r8></FPVals>"),
            std::string::npos);
}

TEST(PropertyEditorTest, StoresAllTypes) {
  using namespace std::chrono_literals;
  auto editor = MakeEditor(Wrap(kCodePage + kNames));
  ASSERT_TRUE(SetProperty(editor, kFile, "Text", "  ä €\nb ").ok());
  ASSERT_TRUE(SetProperty(editor, kFile, "Empty", "").ok());
  ASSERT_TRUE(SetProperty(editor, kFile, "Int", -7).ok());
  ASSERT_TRUE(SetProperty(editor, kFile, "Double", 0.1).ok());
  ASSERT_TRUE(SetProperty(editor, kFile, "No", false).ok());
  ASSERT_TRUE(SetProperty(editor, kFile, "Date", 2024y / 2 / 29).ok());
  EXPECT_EQ(Read(editor, "Text").value, PropertyValue("  ä €\nb "));
  EXPECT_EQ(Read(editor, "Empty").value, PropertyValue(""));
  EXPECT_EQ(Read(editor, "Int").value, PropertyValue(int64_t{-7}));
  EXPECT_EQ(Read(editor, "Double").value, PropertyValue(0.1));
  EXPECT_EQ(Read(editor, "No").value, PropertyValue(false));
  EXPECT_EQ(Read(editor, "Date").type, PropertyType::kDate);
  EXPECT_EQ(Read(editor, "Date").raw_value, "2024-02-29T11:00:00Z");
}

TEST(PropertyEditorTest, IgnoresCaseOfNames) {
  auto editor =
      MakeEditor(Wrap(kCodePage + kMass + kFormula + kNumber + kNames));
  const auto replaced = SetProperty(editor, kFile, "LÄNGE", 11);
  ASSERT_TRUE(replaced.ok());
  EXPECT_TRUE(replaced.value());
  EXPECT_EQ(Read(editor, "Länge").value, PropertyValue(int64_t{11}));
  const auto removed = RemoveProperty(editor, kFile, "MASS");
  ASSERT_TRUE(removed.ok());
  EXPECT_TRUE(removed.value());
  EXPECT_EQ(Xml(editor).find("SW-Mass"), std::string::npos);
  EXPECT_EQ(Xml(editor).find("\"Mass\""), std::string::npos);
  const auto missing = RemoveProperty(editor, kFile, "Mass");
  ASSERT_TRUE(missing.ok());
  EXPECT_FALSE(missing.value());
}

TEST(PropertyEditorTest, EditsOnlyTheGivenConfiguration) {
  const std::string custom = Wrap(kCodePage + kNumber + kNames);
  auto editor = MakeEditor(custom, Wrap(Dictionary("", 0)));
  ASSERT_TRUE(SetProperty(editor, 2, "Länge", "x").ok());
  EXPECT_EQ(Xml(editor), custom);
  const auto properties = ReadProperties(editor, 2);
  ASSERT_TRUE(properties.ok());
  ASSERT_EQ(properties.value().size(), 1u);
  EXPECT_EQ(properties.value()[0].value, PropertyValue("x"));
  EXPECT_NE(Xml(editor, "docProps/Config-2-Properties.xml").find("pid=\"3\""),
            std::string::npos);

  EXPECT_FALSE(SetProperty(editor, 1, "Länge", "x").ok());
  EXPECT_FALSE(RemoveProperty(editor, 1, "Länge").ok());
  EXPECT_FALSE(ReadProperties(editor, 1).ok());
  EXPECT_FALSE(editor.Contains("docProps/Config-1-Properties.xml"));
}

TEST(PropertyEditorTest, RejectsInvalidNamesAndValues) {
  using namespace std::chrono_literals;
  const std::string xml = Wrap(kCodePage + kNames);
  auto editor = MakeEditor(xml);
  for (const char* name : {"", "a\nb", "\x01", "\xFF", "\xC3"})
    EXPECT_FALSE(SetProperty(editor, kFile, name, "x").ok());
  for (const char* text : {"\x02", "\xC0\x80", "\xED\xA0\x80", "\xEF\xBF\xBF",
                           "\xF4\x90\x80\x80", "\xE2\x82"})
    EXPECT_FALSE(SetProperty(editor, kFile, "P", text).ok());
  EXPECT_FALSE(SetProperty(editor, kFile, "P", std::string(1, '\0')).ok());
  EXPECT_FALSE(
      SetProperty(editor, kFile, "P", std::numeric_limits<double>::infinity())
          .ok());
  EXPECT_FALSE(SetProperty(editor, kFile, "P", 2023y / 2 / 29).ok());
  const auto removed = RemoveProperty(editor, kFile, "");
  ASSERT_TRUE(removed.ok());
  EXPECT_FALSE(removed.value());
  EXPECT_EQ(Xml(editor), xml);
}

TEST(PropertyEditorTest, RejectsUnexpectedStructure) {
  for (const std::string& xml :
       {std::string(), std::string("<Properties>"), Wrap(""),
        Wrap(kCodePage + "<!-- </property> -->" + kNames),
        Wrap(kCodePage + "<other/>"),
        // Nested properties.
        Wrap("<property name=\"P\" pid=\"3\"><vt:lpstr/>"
             "<property name=\"Q\" pid=\"4\"></property></property>"), Wrap("<property name=\"P\" pid=\"3\"/>"),
        Wrap("<property name=\"P\"><vt:lpstr/></property>"),
        Wrap(Dictionary("P", 0x00FFFFFF))}) {
    auto editor = MakeEditor(xml);
    EXPECT_FALSE(SetProperty(editor, kFile, "New", "x").ok()) << xml;
    EXPECT_EQ(Xml(editor), xml);
  }
}

}  // namespace
}  // namespace openswx
