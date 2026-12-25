// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "internal/xml_readers.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace openswx::internal {
namespace {

std::vector<uint8_t> ToBytes(const std::string& text) {
  return std::vector<uint8_t>(text.begin(), text.end());
}

// A minimal but structurally real COMPINSTANCETREE: one assembly swFile
// (id=1, the document itself — always the first <swFile> entry) owning one
// assembly-level <swModel> (swFileRef="1") with three <swReference>
// children:
//   - "part-1-1": a normal, fully-specified component with a non-identity
//     swTransform. Its document is named "part-1".
//   - "part-1-12": an abbreviated (suppressed) component, missing swSuppressed
//     and swTransform entirely.
//   - "part-3": without an instance number and with a malformed swTransform (wrong
//     token count), which must also fall back to the identity default.
const char kCompInstanceTree[] = R"(<?xml version="1.0" encoding="UTF-8"?>
<swSolidWorks>
  <swHeader>
    <swFile id="1" swDocType="ASSEMBLY" swPath="C:\assembly.SLDASM"/>
    <swFile id="2" swDocType="PART" swPath="C:\part.SLDPRT"/>
  </swHeader>
  <swModelList>
    <swModel id="10" swFileRef="1" swConfigurationId="0" swConfigurationName="Standard">
      <swReference id="20" swName="part-1" swReferenceNumber="1"
          swComponentReference=""
          swConfigurationId="0" swConfigurationName="Standard"
          swSuppressed="NO" swHidden="NO" swExcludeFromBOM="NO"
          swModelRef="11"
          swTransform="1 0 0 0 0 1 0 0 0 0 1 0 2 3 4 1" swTransformStamp="1"/>
      <swReference id="21" swName="part-1" swReferenceNumber="12" swModelRef="11"/>
      <swReference id="22" swName="part-3" swComponentReference=""
          swConfigurationId="0" swConfigurationName="Standard"
          swSuppressed="NO" swHidden="NO" swExcludeFromBOM="NO"
          swModelRef="11"
          swTransform="1 2 3" swTransformStamp="1"/>
    </swModel>
    <swModel id="11" swFileRef="2" swConfigurationId="0" swConfigurationName="Standard"/>
  </swModelList>
</swSolidWorks>
)";

constexpr std::array<double, 16> kIdentityTransform = {
    1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

TEST(XmlReadersTest, ParseComponentsExtractsTransform) {
  const std::vector<Component> components =
      ParseComponents(ToBytes(kCompInstanceTree), /*config_index=*/0);

  ASSERT_EQ(components.size(), 3u);

  const Component& normal = components[0];
  EXPECT_EQ(normal.name, "part-1-1");
  EXPECT_EQ(normal.path, "C:\\part.SLDPRT");
  const std::array<double, 16> expected = {1, 0, 0, 0, 0, 1, 0, 0,
                                           0, 0, 1, 0, 2, 3, 4, 1};
  EXPECT_EQ(normal.transform, expected);
}

TEST(XmlReadersTest, ParseComponentsDefaultsToIdentityWhenAttributeAbsent) {
  const std::vector<Component> components =
      ParseComponents(ToBytes(kCompInstanceTree), /*config_index=*/0);

  ASSERT_EQ(components.size(), 3u);

  const Component& suppressed = components[1];
  EXPECT_EQ(suppressed.name, "part-1-12");
  EXPECT_TRUE(suppressed.is_suppressed);
  EXPECT_EQ(suppressed.transform, kIdentityTransform);
}

TEST(XmlReadersTest, ParseComponentsDefaultsToIdentityOnMalformedTransform) {
  const std::vector<Component> components =
      ParseComponents(ToBytes(kCompInstanceTree), /*config_index=*/0);

  ASSERT_EQ(components.size(), 3u);

  const Component& malformed = components[2];
  EXPECT_EQ(malformed.name, "part-3");
  EXPECT_FALSE(malformed.is_suppressed);
  EXPECT_EQ(malformed.transform, kIdentityTransform);
}

TEST(XmlReadersTest, ParseKeywordsAcceptsLocalizedSheetsAndSkipsSheetFormats) {
  const auto sheets = ParseKeywordsXml(ToBytes(R"(<Keywords>
    <Sheet Type="Sheet" Name="English"/>
    <Sheet Type="Blatt" Name="German"/>
    <Sheet Type="List" Name="CzechSlovak"/>
    <Sheet Type="Formát listu" Name="Format"/>
  </Keywords>)"));

  ASSERT_EQ(sheets.size(), 3u);
  EXPECT_EQ(sheets[0].name, "English");
  EXPECT_EQ(sheets[1].name, "German");
  EXPECT_EQ(sheets[2].name, "CzechSlovak");
}

TypedProperty Find(const std::vector<TypedProperty>& properties,
                   const std::string& name) {
  for (const auto& property : properties)
    if (property.name == name) return property;
  ADD_FAILURE() << "missing property " << name;
  return {};
}

TEST(XmlReadersTest, ParsesTypedProperties) {
  const std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<Properties xmlns:vt="vt">
<propertySection name="DocumentSummaryInformation">
  <property name="hidden" pid="2"><vt:lpstr>x</vt:lpstr></property>
</propertySection>
<propertySection name="UserDefinedProperties">
  <property name="" pid="1"><vt:i2>65001</vt:i2></property>
  <property name="Text" pid="3"><vt:lpstr> a &amp; b </vt:lpstr><FPVals><vt:lpstr>shown</vt:lpstr></FPVals></property>
  <property name="Mass" pid="4"><vt:lpstr>0.10</vt:lpstr></property>
  <property name="" pid="16777220"><vt:lpstr>"SW-Mass@part.SLDPRT"</vt:lpstr></property>
  <property name="Count" pid="5"><vt:i4>-10</vt:i4></property>
  <property name="Ratio" pid="6"><vt:r8>2.5</vt:r8></property>
  <property name="Approved" pid="7"><vt:bool>Yes</vt:bool></property>
  <property name="Date" pid="8"><vt:filetime>2011-11-11T11:00:00Z</vt:filetime></property>
  <property name="Links" pid="9"><vt:blob>AAAA</vt:blob></property>
  <property name="Broken" pid="10"><vt:i4>12 mm</vt:i4></property>
  <property name="Space" pid="11"><vt:lpstr> </vt:lpstr></property>
  <property name="Text" pid="12"><vt:lpstr>duplicate</vt:lpstr></property>
</propertySection></Properties>)";
  const auto properties = ParseTypedPropertyXml(
      {reinterpret_cast<const uint8_t*>(xml.data()), xml.size()});
  ASSERT_EQ(properties.size(), 9u);
  EXPECT_EQ(properties[0].name, "Text");

  const auto text = Find(properties, "Text");
  EXPECT_EQ(text.type, PropertyType::kText);
  EXPECT_EQ(text.stored_type, "lpstr");
  EXPECT_EQ(text.value, PropertyValue(std::string(" a & b ")));
  EXPECT_FALSE(text.expression.has_value());

  const auto mass = Find(properties, "Mass");
  EXPECT_EQ(mass.raw_value, "0.10");
  EXPECT_EQ(mass.expression, "\"SW-Mass@part.SLDPRT\"");

  EXPECT_EQ(Find(properties, "Count").value, PropertyValue(int64_t{-10}));
  EXPECT_EQ(Find(properties, "Ratio").value, PropertyValue(2.5));
  EXPECT_EQ(Find(properties, "Approved").value, PropertyValue(true));
  EXPECT_EQ(Find(properties, "Approved").raw_value, "Yes");
  EXPECT_EQ(Find(properties, "Date").type, PropertyType::kDate);
  EXPECT_EQ(Find(properties, "Space").raw_value, " ");

  const auto links = Find(properties, "Links");
  EXPECT_EQ(links.type, PropertyType::kUnknown);
  EXPECT_EQ(links.stored_type, "blob");
  EXPECT_EQ(links.raw_value, "AAAA");

  const auto broken = Find(properties, "Broken");
  EXPECT_EQ(broken.type, PropertyType::kInteger);
  EXPECT_EQ(broken.value, PropertyValue(std::string("12 mm")));
}

TEST(XmlReadersTest, ParsesTypedCutListProperties) {
  const auto items = ParseCutlistXml(ToBytes(R"(<Configuration Name="Default">
<Feature Name="Tube&lt;1&gt;">
  <CustomProperty Name="LENGTH" Description="&quot;LENGTH@@@Tube&lt;1&gt;@part.SLDPRT&quot;" Type="Text">150</CustomProperty>
  <CustomProperty Name="Material" Description=" 1.0038 " Type="Text">1.0038</CustomProperty>
  <CustomProperty Name="Coating" Description="" Type="Text"></CustomProperty>
  <CustomProperty Name="Other" Description="5" Type="Special">5</CustomProperty>
  <CustomProperty Name="LENGTH" Description="duplicate" Type="Text">duplicate</CustomProperty>
  <CustomProperty Name="QUANTITY" Description="2" Type="Text">2</CustomProperty>
  <CustomProperty Name="Removed" Description="x" Type="Text" Deleted="1">x</CustomProperty>
  <CustomProperty Name="Count" Description="-7" Type="number">-7</CustomProperty>
  <CustomProperty Name="Factor" Description="1.25" Type="Number">1.25</CustomProperty>
  <CustomProperty Name="Painted" Description="No" Type="Yes or no">No</CustomProperty>
  <CustomProperty Name="Checked" Description="29/02/2024" Type="Date">29/02/2024</CustomProperty>
</Feature></Configuration>)"));
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].quantity, 2);
  EXPECT_EQ(items[0].properties.at("LENGTH"), "150");
  EXPECT_FALSE(items[0].properties.contains("Removed"));

  const auto& properties = items[0].typed_properties;
  ASSERT_EQ(properties.size(), 9u);
  EXPECT_EQ(properties[5].value, PropertyValue(int64_t{-7}));
  EXPECT_EQ(properties[5].stored_type, "number");
  EXPECT_EQ(properties[6].value, PropertyValue(1.25));
  EXPECT_EQ(properties[7].value, PropertyValue(false));
  EXPECT_EQ(properties[8].type, PropertyType::kDate);
  EXPECT_EQ(properties[0].name, "LENGTH");
  EXPECT_EQ(properties[0].type, PropertyType::kText);
  EXPECT_EQ(properties[0].stored_type, "Text");
  EXPECT_EQ(properties[0].raw_value, "150");
  EXPECT_EQ(properties[0].expression, "\"LENGTH@@@Tube<1>@part.SLDPRT\"");
  EXPECT_FALSE(properties[1].expression.has_value());
  EXPECT_EQ(properties[2].raw_value, "");
  EXPECT_FALSE(properties[2].expression.has_value());
  EXPECT_EQ(properties[3].type, PropertyType::kUnknown);
  EXPECT_EQ(properties[3].value, PropertyValue(std::string("5")));
}

TEST(XmlReadersTest, ReadsVirtualComponentFlag) {
  std::string xml = kCompInstanceTree;
  const std::string anchor = "swName=\"part-1\"";
  xml.insert(xml.find(anchor), "swIsVirtualComponent=\"YES\" ");
  const auto components = ParseComponents(ToBytes(xml), 0);
  ASSERT_EQ(components.size(), 3u);
  EXPECT_TRUE(components[0].is_virtual);
  EXPECT_FALSE(components[1].is_virtual);
  EXPECT_FALSE(components[2].is_virtual);
}

TEST(XmlReadersTest, ReadsBoundingBoxOfOwnModel) {
  const auto parse = [](const std::string& value, int index) {
    return ParseBoundingBox(
        ToBytes("<swSolidWorks><swHeader><swFile id='1'/><swFile id='2'/>"
                "</swHeader><swModelList>"
                "<swModel swFileRef='2' swConfigurationId='3' "
                "swBoundingBox='9 9 9 9 9 9'/>"
                "<swModel swFileRef='1' swConfigurationId='3' swBoundingBox='" +
                value + "'/></swModelList></swSolidWorks>"),
        index);
  };
  const auto box = parse("-0.5 0 1e-3 0.5 2 3.25", 3);
  ASSERT_TRUE(box.has_value());
  EXPECT_EQ(box->min, (std::array<double, 3>{-0.5, 0, 1e-3}));
  EXPECT_EQ(box->max, (std::array<double, 3>{0.5, 2, 3.25}));
  EXPECT_FALSE(parse("-0.5 0 1e-3 0.5 2 3.25", 0).has_value());
  for (const char* bad : {"", "1 2 3", "0 0 0 1 1 1 1", "0 0 0 1 x 1",
                          "0 0 0 1 nan 1", "2 0 0 1 1 1"})
    EXPECT_FALSE(parse(bad, 3).has_value()) << bad;
}

}  // namespace
}  // namespace openswx::internal
