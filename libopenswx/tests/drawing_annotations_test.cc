// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswx/drawing_annotations.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "internal/message_pack.h"
#include "internal/record_database.h"
#include "modern_file_builder.h"
#include "record_database_builder.h"
#include "reference_writer.h"

namespace openswx {
namespace {
using internal::MessageValue;
using internal::ReadMessagePack;
using internal::ReadRecordDatabase;
using test::AppendAll;
using test::AppendU16;
using test::AppendU32;
using test::Bytes;
using test::Flag;
using test::kDatabasePage;
using test::List;
using test::MakeDatabase;
using test::Map;
using test::Members;
using test::PutBig;
using test::Real;
using test::Small;
using test::Text;

Bytes Dimension(uint32_t number, std::string_view name,
                const std::vector<Bytes>& items) {
  return Map({{"annoType", Small(1)},
              {"iDString", Text("<objID=" + std::to_string(number) + ">")},
              {"cadText", Text(name)},
              {"dimItems", List(items)},
              {"instanceCount", Small(1)}});
}
Bytes Item(std::string_view type, double value) {
  return Map({{"dimSubType", Text(type)}, {"value", Real(value)}});
}

DrawingAnnotations Parse(const std::vector<Bytes>& records) {
  auto result = ParseDrawingAnnotations(MakeDatabase(records));
  EXPECT_TRUE(result.ok()) << result.error();
  return result.ok() ? std::move(result).value() : DrawingAnnotations{};
}
template <typename Content>
Content ParseOne(const Bytes& record) {
  const auto result = Parse({record});
  if (result.annotations.size() != 1 ||
      !std::holds_alternative<Content>(result.annotations[0].content)) {
    ADD_FAILURE() << "not one annotation of the expected type";
    return {};
  }
  return std::get<Content>(result.annotations[0].content);
}

TEST(MessagePackTest, ReadsNumbersOfAllSizes) {
  const auto integer = [](Bytes bytes) {
    const auto value = ReadMessagePack(bytes);
    const auto* number = value ? std::get_if<int64_t>(&value->data) : nullptr;
    return number ? *number : int64_t{-99999};
  };
  EXPECT_EQ(integer({0x7f}), 127);
  EXPECT_EQ(integer({0xff}), -1);
  EXPECT_EQ(integer({0xe0}), -32);
  EXPECT_EQ(integer({0xcc, 0xff}), 255);
  EXPECT_EQ(integer({0xcd, 1, 0}), 256);
  EXPECT_EQ(integer({0xce, 0xff, 0xff, 0xff, 0xff}), 0xffffffff);
  EXPECT_EQ(integer({0xcf, 0, 0, 0, 1, 0, 0, 0, 0}), int64_t{1} << 32);
  EXPECT_EQ(integer({0xd0, 0x80}), -128);
  EXPECT_EQ(integer({0xd1, 0xff, 0}), -256);
  EXPECT_EQ(integer({0xd2, 0xff, 0xff, 0xff, 0xfe}), -2);
  EXPECT_EQ(integer({0xd3, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfd}),
            -3);
  const auto real = ReadMessagePack(Bytes{0xca, 0x3f, 0, 0, 0});
  ASSERT_TRUE(real);
  EXPECT_EQ(std::get<double>(real->data), 0.5);
}

TEST(MessagePackTest, ReadsShortForms) {
  // {"a": [null, true, "bc"]}
  const auto value =
      ReadMessagePack(Bytes{0x81, 0xa1, 'a', 0x93, 0xc0, 0xc3, 0xa2, 'b', 'c'});
  ASSERT_TRUE(value);
  const auto* member = value->Find("a");
  ASSERT_NE(member, nullptr);
  const auto& list = std::get<MessageValue::List>(member->data);
  ASSERT_EQ(list.size(), 3u);
  EXPECT_TRUE(std::holds_alternative<std::monostate>(list[0].data));
  EXPECT_TRUE(std::get<bool>(list[1].data));
  EXPECT_EQ(std::get<std::string>(list[2].data), "bc");
  EXPECT_EQ(value->Find("b"), nullptr);
}

TEST(MessagePackTest, RejectsBrokenData) {
  const Bytes whole = Dimension(1, "D1", {Item("Linear", 1)});
  ASSERT_TRUE(ReadMessagePack(whole));
  for (std::size_t size = 0; size < whole.size(); ++size)
    EXPECT_FALSE(ReadMessagePack(std::span(whole).first(size))) << size;
  Bytes longer = whole;
  longer.push_back(0);
  EXPECT_FALSE(ReadMessagePack(longer));
  EXPECT_FALSE(ReadMessagePack(Bytes{0x81, 1, 1}));  // key is no text
  EXPECT_FALSE(ReadMessagePack(Bytes{0xc4, 1, 1}));  // binary data
  EXPECT_FALSE(ReadMessagePack(Bytes{0xdd, 0xff, 0xff, 0xff, 0xff}));
  EXPECT_FALSE(ReadMessagePack(
      Bytes{0xcf, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}));
  EXPECT_FALSE(ReadMessagePack(Bytes(100'000, 0x91)));  // nested lists
}

TEST(RecordDatabaseTest, ReadsLocalAndOverflowingRecords) {
  const std::vector<Bytes> records = {
      {1, 2, 3}, Bytes(kDatabasePage - 21, 7), Bytes(3 * kDatabasePage, 8), {}};
  const auto result = ReadRecordDatabase(MakeDatabase(records));
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value(), records);
}

TEST(RecordDatabaseTest, FollowsCellsAndPagesOfABucket) {
  Bytes data = MakeDatabase({{1}, {2}});
  // A second cell in the first bucket, and the second bucket as its next page.
  PutBig(data, 2 * kDatabasePage + 28, 100, 2);
  PutBig(data, 2 * kDatabasePage + 108, 1, 8);
  PutBig(data, 2 * kDatabasePage + 126, 3, 1);
  PutBig(data, 2 * kDatabasePage + 4, 3, 8);
  PutBig(data, kDatabasePage + 40, 1, 4);
  const auto result = ReadRecordDatabase(data);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value(), (std::vector<Bytes>{{1}, {3}, {2}}));
}

TEST(RecordDatabaseTest, FollowsPagesOfTheMap) {
  Bytes data = MakeDatabase({{1}, {2}});
  data.resize(5 * kDatabasePage);
  PutBig(data, kDatabasePage + 40, 1, 4);
  PutBig(data, kDatabasePage + 32, 4, 8);
  PutBig(data, 4 * kDatabasePage + 8, 1, 4);
  PutBig(data, 4 * kDatabasePage + 20, 3, 8);
  const auto result = ReadRecordDatabase(data);
  ASSERT_TRUE(result.ok()) << result.error();
  EXPECT_EQ(result.value(), (std::vector<Bytes>{{1}, {2}}));
}

struct Damage {
  std::string_view name;
  std::size_t at;
  uint64_t value;
  int size;
};
class DamagedDatabaseTest : public testing::TestWithParam<Damage> {};
TEST_P(DamagedDatabaseTest, Fails) {
  Bytes data = MakeDatabase({{1}, Bytes(2 * kDatabasePage, 5)});
  ASSERT_TRUE(ReadRecordDatabase(data).ok());
  const auto& damage = GetParam();
  PutBig(data, damage.at, damage.value, damage.size);
  EXPECT_FALSE(ReadRecordDatabase(data).ok());
  EXPECT_FALSE(ParseDrawingAnnotations(data).ok());
}
INSTANTIATE_TEST_SUITE_P(
    All, DamagedDatabaseTest,
    testing::Values(
        Damage{"Mark", 0, 0, 1}, Damage{"PageSizeZero", 19, 0, 4},
        Damage{"PageSizeOdd", 19, 4095, 4},
        Damage{"PageSizeHuge", 19, 0x80000000, 4},
        Damage{"Magic", kDatabasePage, 0, 4},
        Damage{"BucketCount", kDatabasePage + 40, 1000, 4},
        Damage{"MapCircle", kDatabasePage + 32, 1, 8},
        Damage{"BucketOutside", kDatabasePage + 52, 99, 8},
        Damage{"BucketTwice", kDatabasePage + 52, 3, 8},
        Damage{"CellInHead", 2 * kDatabasePage, 3, 2},
        Damage{"CellOutside", 2 * kDatabasePage, kDatabasePage - 5, 2},
        Damage{"CellCircle", 2 * kDatabasePage + 28, 12, 2},
        Damage{"PageCircle", 2 * kDatabasePage + 4, 2, 8},
        Damage{"KeyTooLong", 2 * kDatabasePage + 16, 0xffffffff, 4},
        Damage{"DataTooLong", 2 * kDatabasePage + 20, kDatabasePage, 8},
        Damage{"DataHuge", 2 * kDatabasePage + 20, ~uint64_t{0}, 8},
        Damage{"OverflowOutside", 3 * kDatabasePage + 30, 99, 8},
        Damage{"OverflowEnds", 4 * kDatabasePage, 0, 8},
        Damage{"OverflowCircle", 4 * kDatabasePage, 4, 8}),
    [](const auto& test) { return std::string(test.param.name); });

TEST(RecordDatabaseTest, RejectsTruncatedData) {
  const Bytes data = MakeDatabase({{1}, {2}});
  for (const std::size_t size :
       {std::size_t{0}, std::size_t{10}, std::size_t{22}, kDatabasePage,
        2 * kDatabasePage, 3 * kDatabasePage, data.size() - 1})
    EXPECT_FALSE(ReadRecordDatabase(std::span(data).first(size)).ok()) << size;
}

TEST(DrawingAnnotationsTest, ReadsDimensionWithTolerance) {
  const auto dimension = ParseOne<DimensionAnnotation>(
      Map({{"annoType", Small(1)},
           {"cadText", Text("D1@Sketch3")},
           {"prefixText", Text("<MOD-DIAM>")},
           {"suffixText", Text("deep")},
           {"topText", Text("above")},
           {"bottomText", Text("below")},
           {"instanceCount", Small(4)},
           {"dimItems", List({Map({{"dimSubType", Text("Diameter")},
                                   {"value", Real(0.02)},
                                   {"isInspection", Flag(true)},
                                   {"isReferenceOnly", Flag(true)},
                                   {"tolType", Small(2)},
                                   {"minVariation", Real(-0.001)},
                                   {"maxVariation", Real(0.002)}})})}}));
  EXPECT_EQ(dimension.name, "D1");
  EXPECT_EQ(dimension.owner, "Sketch3");
  EXPECT_EQ(dimension.prefix, "<MOD-DIAM>");
  EXPECT_EQ(dimension.suffix, "deep");
  EXPECT_EQ(dimension.text_above, "above");
  EXPECT_EQ(dimension.text_below, "below");
  EXPECT_EQ(dimension.instance_count, 4u);
  ASSERT_EQ(dimension.values.size(), 1u);
  const auto& value = dimension.values[0];
  EXPECT_EQ(value.quantity, AnnotationQuantity::kDiameter);
  EXPECT_EQ(value.value, 0.02);
  EXPECT_TRUE(value.is_inspection);
  EXPECT_TRUE(value.is_reference);
  EXPECT_EQ(value.tolerance,
            (AnnotationTolerance{AnnotationToleranceType::kBilateral, -0.001,
                                 0.002, "", ""}));
}

TEST(DrawingAnnotationsTest, ReadsKindsOfTolerances) {
  const auto tolerance = [](Members members) {
    const auto dimension = ParseOne<DimensionAnnotation>(
        Dimension(1, "RD1", {Map(std::move(members))}));
    return dimension.values.empty() ? std::nullopt
                                    : dimension.values[0].tolerance;
  };
  EXPECT_FALSE(tolerance({}));
  EXPECT_FALSE(tolerance({{"tolType", Small(0)}}));
  // A fit without text is stored for dimensions without a tolerance.
  EXPECT_FALSE(tolerance({{"tolType", Small(7)}}));
  const auto fit = tolerance({{"tolType", Small(7)},
                              {"holeFit", Text("H7")},
                              {"shaftFit", Text("g6")}});
  ASSERT_TRUE(fit);
  EXPECT_EQ(fit->type, AnnotationToleranceType::kFit);
  EXPECT_EQ(fit->hole_fit, "H7");
  EXPECT_EQ(fit->shaft_fit, "g6");
  const auto basic = tolerance({{"isBasic", Flag(true)}});
  ASSERT_TRUE(basic);
  EXPECT_EQ(basic->type, AnnotationToleranceType::kBasic);
  const auto unknown = tolerance({{"tolType", Small(99)}});
  ASSERT_TRUE(unknown);
  EXPECT_EQ(unknown->type, AnnotationToleranceType::kUnknown);
}

TEST(DrawingAnnotationsTest, ReadsSizeAndAngleOfChamfer) {
  // The angle follows a copy of the size.
  const Bytes angle = Map({{"dimSubType", Text("Chamfer Size")},
                           {"value", Real(0.001)},
                           {"dimSubType", Text("Chamfer Angle")},
                           {"value", Real(0.75)}});
  const auto dimension = ParseOne<DimensionAnnotation>(
      Dimension(1, "RD1", {Item("Chamfer Size", 0.001), angle}));
  ASSERT_EQ(dimension.values.size(), 2u);
  EXPECT_EQ(dimension.values[0].quantity, AnnotationQuantity::kChamferSize);
  EXPECT_EQ(dimension.values[0].value, 0.001);
  EXPECT_EQ(dimension.values[1].quantity, AnnotationQuantity::kChamferAngle);
  EXPECT_EQ(dimension.values[1].value, 0.75);
}

TEST(DrawingAnnotationsTest, KeepsUnknownQuantitiesAndDropsInvalidValues) {
  const auto dimension = ParseOne<DimensionAnnotation>(Dimension(
      1, "RD1",
      {Item("Depth", std::numeric_limits<double>::quiet_NaN()), Map({})}));
  ASSERT_EQ(dimension.values.size(), 2u);
  EXPECT_EQ(dimension.values[0].quantity, AnnotationQuantity::kOther);
  EXPECT_EQ(dimension.values[0].quantity_name, "Depth");
  EXPECT_FALSE(dimension.values[0].value);
  EXPECT_FALSE(dimension.values[1].value);
}

TEST(DrawingAnnotationsTest, ReadsBothFormsOfGeometricTolerances) {
  const auto read = [](const Bytes& tolerance, const Bytes& datum) {
    return ParseOne<GeometricToleranceAnnotation>(
        Map({{"annoType", Small(3)},
             {"belowFrame", Text("below")},
             {"allAround", Flag(true)},
             {"frameInfo", Map({{"symbolType", Small(21)},
                                {"IsComposite", Flag(false)},
                                {"frameTol1info", tolerance},
                                {"primaryDatum", datum}})}}));
  };
  const auto older =
      read(Map({{"tolValue", Text("0,1")}}), Map({{"datum", Text("A")}}));
  EXPECT_EQ(older.characteristic, GeometricCharacteristic::kPerpendicularity);
  EXPECT_EQ(older.symbol, 21u);
  EXPECT_EQ(older.tolerances, std::vector<std::string>{"0,1"});
  EXPECT_EQ(older.datums, std::vector<std::string>{"A"});
  EXPECT_EQ(older.text_below, "below");
  EXPECT_TRUE(older.is_all_around);
  const auto newer =
      read(Map({{"ToleranceRangeInfo",
                 Map({{"PrimaryToleranceValue", Text("0,1")}})}}),
           Map({{"DatumDetail", Map({{"DatumLetter", Text("A")}})}}));
  EXPECT_EQ(newer, older);
}

TEST(DrawingAnnotationsTest, ReadsDatumsAndSurfaceFinish) {
  EXPECT_EQ(ParseOne<DatumAnnotation>(
                Map({{"annoType", Small(6)}, {"label", Text("B")}}))
                .label,
            "B");
  const auto finish =
      ParseOne<SurfaceFinishAnnotation>(Map({{"annoType", Small(8)},
                                             {"sfSymType", Small(2)},
                                             {"roughnessValue2", Text("two")},
                                             {"minRough", Text("min")},
                                             {"sampLen", Text("Ra 3,2")},
                                             {"prodMethod", Text("ground")}}));
  EXPECT_EQ(finish.symbol, 2u);
  EXPECT_EQ(finish.roughness_values[1], "two");
  EXPECT_EQ(finish.minimum_roughness, "min");
  EXPECT_EQ(finish.sampling_length, "Ra 3,2");
  EXPECT_EQ(finish.production_method, "ground");
}

TEST(DrawingAnnotationsTest, CountsRecordsThatAreNotUnderstood) {
  const auto result = Parse({{0xc1},                          // no value
                             Small(1),                        // no map
                             Map({{"annoType", Small(77)}}),  // unknown type
                             Map({{"annoType", Small(1)}}),   // without values
                             Map({{"annoType", Small(3)}}),   // without a frame
                             Dimension(5, "RD1", {})});
  EXPECT_TRUE(result.is_stored);
  EXPECT_EQ(result.unreadable, 5u);
  EXPECT_EQ(result.annotations.size(), 1u);
}

TEST(DrawingAnnotationsTest, SortsByNumber) {
  const auto result = Parse({Dimension(0, "RD3", {}), Dimension(9, "RD2", {}),
                             Dimension(4, "RD1", {})});
  ASSERT_EQ(result.annotations.size(), 3u);
  EXPECT_EQ(result.annotations[0].number, 4u);
  EXPECT_EQ(result.annotations[1].number, 9u);
  EXPECT_FALSE(result.annotations[2].number);
}

TEST(DrawingAnnotationsTest, ReadsStreamOfFile) {
  const auto read = [](const test::Streams& streams) {
    const Bytes file = test::MakeModernFile(streams);
    const auto inspection = InspectContainer(std::span<const uint8_t>(file));
    EXPECT_TRUE(inspection.ok()) << inspection.error();
    return ReadDrawingAnnotations(inspection.value());
  };
  const auto stored = read({{"Contents/PMISemanticDataDB",
                             MakeDatabase({Dimension(4, "RD1", {})})}});
  ASSERT_TRUE(stored.ok()) << stored.error();
  EXPECT_TRUE(stored.value().is_stored);
  EXPECT_EQ(stored.value().annotations.size(), 1u);
  const auto absent = read({{"Contents/Definition", {1, 2, 3}}});
  ASSERT_TRUE(absent.ok()) << absent.error();
  EXPECT_FALSE(absent.value().is_stored);
  EXPECT_FALSE(read({{"Contents/PMISemanticDataDB", {1, 2, 3}}}).ok());
}

void AppendHead(Bytes& out, uint32_t number) {
  AppendAll(out, {0xff, 0xff, 5, 0});
  out.insert(out.end(), 9, uint8_t{1});
  AppendAll(out, {0, 0, 0x80, 0xbf, 0, 0, 0, 0});
  AppendU32(out, number);
  out.insert(out.end(), 6, uint8_t{0});
  AppendU16(out, 18000);
  AppendAll(out, {7, 7});
}

struct LinkResult {
  AnnotationLink link;
  std::optional<std::size_t> reference;
  friend bool operator==(const LinkResult&, const LinkResult&) = default;
};
class LinkTest : public testing::Test {
 protected:
  // The dimension "RD1" with the number 12 and references at an offset.
  LinkResult Link(uint64_t offset, std::string_view name = "RD1",
                  uint32_t number = 12) const {
    std::vector<DimensionReferences> references(1);
    references[0].name = name;
    references[0].source_offset = offset;
    auto annotations = Parse({Dimension(number, "RD1", {})}).annotations;
    LinkDimensionReferences(definition_, references, annotations);
    return {annotations.at(0).link, annotations.at(0).reference};
  }
  Bytes definition_;
};

TEST_F(LinkTest, FindsReferencesBehindTheHead) {
  definition_.resize(100);
  AppendHead(definition_, 12);
  definition_.resize(3000);
  AppendHead(definition_, 13);
  EXPECT_EQ(Link(800), (LinkResult{AnnotationLink::kLinked, 0}));
  const LinkResult none{AnnotationLink::kNoReferences, std::nullopt};
  EXPECT_EQ(Link(50), none);
  EXPECT_EQ(Link(2500), none);        // too far away
  EXPECT_EQ(Link(800, "RD2"), none);  // another dimension
  EXPECT_EQ(Link(800, "RD1", 14),
            (LinkResult{AnnotationLink::kNotFound, std::nullopt}));
  EXPECT_EQ(Link(800, "RD1", 0),
            (LinkResult{AnnotationLink::kNoNumber, std::nullopt}));
}

TEST_F(LinkTest, IgnoresReferencesOfTheNextAnnotation) {
  AppendHead(definition_, 12);
  AppendHead(definition_, 13);
  EXPECT_EQ(Link(500).link, AnnotationLink::kNoReferences);
}

TEST_F(LinkTest, RejectsNumbersThatOccurTwice) {
  AppendHead(definition_, 12);
  definition_.resize(1000);
  AppendHead(definition_, 12);
  EXPECT_EQ(Link(500).link, AnnotationLink::kAmbiguous);
}

TEST_F(LinkTest, RejectsDamagedHeads) {
  AppendHead(definition_, 12);
  const Bytes whole = definition_;
  for (const std::size_t at : {0u, 1u, 3u, 13u, 16u, 20u, 25u, 30u, 32u}) {
    definition_ = whole;
    definition_[at] ^= 0xff;
    EXPECT_EQ(Link(500).link, AnnotationLink::kNotFound) << at;
  }
  definition_.assign(whole.begin(), whole.begin() + 30);
  EXPECT_EQ(Link(500).link, AnnotationLink::kNotFound);
}

// Annotations of dimensions that are stored in sketches.
class SketchLinkTest : public testing::Test {
 protected:
  void AddHead(uint32_t number, uint16_t sketch, uint16_t dimension) {
    AppendHead(definition_, number);
    definition_.resize(definition_.size() + 500, uint8_t{1});
    AppendU32(definition_, 0);
    for (const uint32_t value :
         {uint32_t{sketch}, uint32_t{dimension}, 0U, 1U, 1U, 0U})
      AppendU16(definition_, value);
    for (int i = 0; i < 4; ++i) AppendAll(definition_, {0xff, 0xfe, 0xff, 0});
    definition_.resize(definition_.size() + 50, uint8_t{1});
  }
  void AddStored(std::string_view name, double value, uint64_t sketch) {
    DimensionReferences stored;
    stored.name = name;
    stored.value = value;
    stored.source_offset = references_.size();
    stored.sketch = sketch;
    references_.push_back(std::move(stored));
  }
  // Links annotations with the given names and the numbers 1, 2, ... All of
  // them have the value 0.5.
  std::vector<LinkResult> Link(const std::vector<std::string>& names) const {
    std::vector<DrawingAnnotation> annotations;
    for (const auto& name : names) {
      DimensionAnnotation content;
      content.name = name;
      content.values.emplace_back().value = 0.5;
      DrawingAnnotation annotation;
      annotation.number = static_cast<uint32_t>(annotations.size() + 1);
      annotation.content = std::move(content);
      annotations.push_back(std::move(annotation));
    }
    LinkDimensionReferences(definition_, references_, annotations);
    std::vector<LinkResult> result;
    for (const auto& annotation : annotations)
      result.push_back({annotation.link, annotation.reference});
    return result;
  }
  static constexpr LinkResult kAmbiguous{AnnotationLink::kAmbiguous, {}};
  static constexpr LinkResult kNone{AnnotationLink::kNoReferences, {}};

  Bytes definition_;
  std::vector<DimensionReferences> references_;
};
LinkResult Linked(std::size_t reference) {
  return {AnnotationLink::kLinked, reference};
}

TEST_F(SketchLinkTest, FindsTheSketchWithAllDimensions) {
  AddHead(1, 40, 1);
  AddHead(2, 40, 3);
  AddHead(3, 50, 1);
  AddStored("D1", 0.5, 100);  // without D2
  AddStored("D1", 0.5, 200);
  AddStored("D2", -0.5, 200);
  AddStored("D3", 0.5, 300);
  AddStored("D3", 0.7, 400);
  EXPECT_EQ(Link({"D1", "D2", "D3"}),
            (std::vector{Linked(1), Linked(2), Linked(3)}));
}

TEST_F(SketchLinkTest, ReportsSeveralPossibleSketches) {
  AddHead(1, 40, 1);
  AddStored("D1", 0.5, 100);
  AddStored("D1", 0.5, 200);
  EXPECT_EQ(Link({"D1"}), std::vector{kAmbiguous});
}

TEST_F(SketchLinkTest, RejectsContradictions) {
  AddHead(1, 40, 2);
  AddHead(2, 40, 1);
  AddStored("D1", 0.5, 100);
  AddStored("D2", 0.5, 100);
  // The order differs from that of the numbers.
  EXPECT_EQ(Link({"D1", "D2"}), (std::vector{kAmbiguous, kAmbiguous}));
  // No sketch has both.
  references_[1].sketch = 200;
  EXPECT_EQ(Link({"D1", "D2"}), (std::vector{kAmbiguous, kAmbiguous}));
}

TEST_F(SketchLinkTest, NeedsNameValueAndLink) {
  AddHead(1, 40, 1);
  AddStored("D1", 0.6, 100);
  EXPECT_EQ(Link({"D1"}), std::vector{kNone});
  EXPECT_EQ(Link({"D2"}), std::vector{kNone});
  references_[0].value = 0.5;
  EXPECT_EQ(Link({"D1"}), std::vector{Linked(0)});
  AddStored("D1", 0.5, 200);
  EXPECT_EQ(Link({"D1"}), std::vector{kAmbiguous});
  for (const auto& [sketch, dimension] :
       {std::pair{0, 1}, std::pair{40, 0}, std::pair{0x7fff, 1}}) {
    definition_.clear();
    AddHead(1, static_cast<uint16_t>(sketch), static_cast<uint16_t>(dimension));
    EXPECT_EQ(Link({"D1"}), std::vector{kNone}) << sketch << ", " << dimension;
  }
}

// Dimensions whose numbers do not lead to their references.
class RemainingLinkTest : public testing::Test {
 protected:
  void AddStored(std::string_view name, double value) {
    DimensionReferences stored;
    stored.name = name;
    stored.value = value;
    stored.source_offset = 10 * references_.size();
    references_.push_back(std::move(stored));
  }
  void AddShown(std::string_view name, double value) {
    DimensionAnnotation content;
    content.name = name;
    content.values.emplace_back().value = value;
    DrawingAnnotation annotation;
    annotation.content = std::move(content);
    annotations_.push_back(std::move(annotation));
  }
  std::vector<std::optional<std::size_t>> Link() {
    LinkDimensionReferences({}, references_, annotations_);
    std::vector<std::optional<std::size_t>> result;
    for (const auto& annotation : annotations_) {
      const auto expected = annotation.reference ? AnnotationLink::kLinked
                                                 : AnnotationLink::kNoNumber;
      EXPECT_EQ(annotation.link, expected);
      result.push_back(annotation.reference);
    }
    return result;
  }
  using References = std::vector<std::optional<std::size_t>>;
  std::vector<DimensionReferences> references_;
  std::vector<DrawingAnnotation> annotations_;
};

TEST_F(RemainingLinkTest, FindsTheOnlyOneWithNameAndValue) {
  AddStored("RD1", 0.5);
  AddStored("RD1", -0.7);
  AddStored("RD2", 0.5);
  AddShown("RD1", 0.7);
  AddShown("RD2", 0.5);
  AddShown("RD2", 0.6);
  EXPECT_EQ(Link(), (References{1, 2, std::nullopt}));
}

TEST_F(RemainingLinkTest, IgnoresSymbolsAtDimensions) {
  AddStored("RD1", 0.5);
  AddShown("RD1", 0.5);
  for (const std::size_t reference : {0u, 99u}) {
    DrawingAnnotation symbol;
    symbol.content = SurfaceFinishAnnotation{};
    symbol.reference = reference;
    annotations_.push_back(symbol);
  }
  LinkDimensionReferences({}, references_, annotations_);
  EXPECT_EQ(annotations_[0].reference, 0u);
  EXPECT_EQ(annotations_[1].reference, 0u);
}

TEST_F(RemainingLinkTest, DoesNotChoose) {
  // Two references for one annotation.
  AddStored("RD1", 0.5);
  AddStored("RD1", 0.5);
  AddShown("RD1", 0.5);
  // Two annotations for one reference.
  AddStored("RD2", 0.5);
  AddShown("RD2", 0.5);
  AddShown("RD2", 0.5);
  EXPECT_EQ(Link(), (References{std::nullopt, std::nullopt, std::nullopt}));
}

TEST_F(LinkTest, LeavesOtherAnnotationsAlone) {
  auto annotations =
      Parse({Map({{"annoType", Small(6)}, {"label", Text("A")}})}).annotations;
  LinkDimensionReferences(definition_, {}, annotations);
  EXPECT_EQ(annotations.at(0).link, AnnotationLink::kNotRead);
}

// Symbols with the number 12 and what they are attached to.
class SymbolTest : public testing::Test {
 protected:
  void SetUp() override { AppendHead(definition_, 12); }
  void AddName(uint32_t points, uint32_t object = 0) {
    definition_.resize(definition_.size() + 600, uint8_t{1});
    test::AppendText(definition_, "Detail1");
    AppendAll(definition_,
              {0, 0, 0, 0, 0, 0, 0, 0x40, 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0});
    test::AppendText(definition_, "");
    AppendU16(definition_, 0);
    AppendU16(definition_, object);
    AppendU16(definition_, points);
  }
  void AddPosition(double x) {
    for (const double value : {x, 0.2, 0.3})
      test::AppendF64(definition_, value);
  }
  void AddFreePoint(double again = 0.1) {
    test::AppendClass(definition_, {"moAbsolutePoint_c"});
    AddPosition(0.1);
    AddPosition(again);
    test::AppendZeros(definition_, 300);
  }
  void AddModelPoint(const test::Class& type, std::size_t distance = 200) {
    test::AppendClass(definition_, type);
    AddPosition(0.1);
    AddPosition(0.4);
    definition_.resize(definition_.size() + distance, uint8_t{1});
    const test::Step side{{"moFromSktEntSurfIdRep_c"}, 41, {1}};
    const test::Step end{{"moEndFaceSurfIdRep_c"}, 42, {0, 1}};
    test::AppendEdge(definition_, {{side, end}});
  }
  // A dimension as it is stored in a symbol.
  DimensionReferences StoredAt(uint64_t offset) const {
    DimensionReferences result;
    result.name = "RD1";
    result.source_offset = offset;
    return result;
  }
  DrawingAnnotation Link(
      uint32_t number = 12,
      const std::vector<DimensionReferences>& references = {}) const {
    std::vector<DrawingAnnotation> annotations(1);
    annotations[0].number = number;
    annotations[0].content = SurfaceFinishAnnotation{};
    const auto linked =
        LinkSymbols(definition_, 18000, references, annotations);
    EXPECT_TRUE(linked.ok()) << linked.error();
    const bool is_linked = annotations[0].link == AnnotationLink::kLinked;
    EXPECT_EQ(linked.value(), is_linked ? 1u : 0u);
    EXPECT_EQ(
        annotations[0].attached_to || annotations[0].reference.has_value(),
        is_linked);
    return annotations[0];
  }
  Bytes definition_;
};

TEST_F(SymbolTest, FindsTheEdge) {
  for (const auto& type :
       {test::Class{"moParametricPoint_c"}, test::Class{"", 30}}) {
    definition_.clear();
    AppendHead(definition_, 12);
    AddName(1, 20);
    AddModelPoint(type);
    const auto result = Link();
    ASSERT_EQ(result.link, AnnotationLink::kLinked);
    EXPECT_TRUE(result.attached_to->complete);
    ASSERT_EQ(result.attached_to->edges.size(), 1u);
    const auto& faces = result.attached_to->edges[0].faces;
    EXPECT_EQ(faces[0].steps.at(0).feature, 41u);
    EXPECT_EQ(faces[1].steps.at(0).feature, 42u);
  }
}

TEST_F(SymbolTest, FindsFreeSymbols) {
  AddName(1);
  AddFreePoint();
  EXPECT_EQ(Link().link, AnnotationLink::kNotAttached);
}

TEST_F(SymbolTest, NeedsAllPointsToBeFree) {
  const auto add_points = [&](bool second_is_free) {
    definition_.clear();
    AppendHead(definition_, 12);
    AddName(2);
    for (const bool is_free : {true, second_is_free}) {
      AppendU16(definition_, 0x8000 | 30);
      AddPosition(0.1);
      AddPosition(is_free ? 0.1 : 0.4);
      AppendU32(definition_, 0);
      AppendU32(definition_, 77);
      test::AppendZeros(definition_, 47);
    }
  };
  add_points(true);
  EXPECT_EQ(Link().link, AnnotationLink::kNotAttached);
  add_points(false);
  EXPECT_EQ(Link().link, AnnotationLink::kNoReferences);
}

TEST_F(SymbolTest, FindsTheDimensionInThePoint) {
  AddName(1, 20);
  const auto begin = definition_.size();
  AddModelPoint({"moDimPoint_c"}, 700);
  const auto result = Link(12, {StoredAt(begin - 200), StoredAt(begin + 350)});
  EXPECT_EQ(result.link, AnnotationLink::kLinked);
  EXPECT_EQ(result.reference, 1u);
  EXPECT_FALSE(result.attached_to);
  // Too far away, and in the next annotation.
  EXPECT_EQ(Link(12, {StoredAt(begin + 900)}).link,
            AnnotationLink::kNoReferences);
  definition_.resize(begin + 100);
  AppendHead(definition_, 13);
  definition_.resize(begin + 900);
  EXPECT_EQ(Link(12, {StoredAt(begin + 350)}).link,
            AnnotationLink::kNoReferences);
}

TEST_F(SymbolTest, NeedsTheSamePositionTwiceForFreeSymbols) {
  AddName(1);
  AddFreePoint(0.5);
  EXPECT_EQ(Link().link, AnnotationLink::kNoReferences);
}

TEST_F(SymbolTest, ReportsFurtherPoints) {
  AddName(2, 20);
  AddModelPoint({"moParametricPoint_c"});
  const auto result = Link();
  ASSERT_EQ(result.link, AnnotationLink::kLinked);
  EXPECT_FALSE(result.attached_to->complete);
}

TEST_F(SymbolTest, IgnoresReferencesOfOthers) {
  AddName(1, 20);
  const Bytes name = definition_;
  // As in a dimension that the symbol is attached to.
  AddModelPoint({"moDimPoint_c"}, 700);
  EXPECT_EQ(Link().link, AnnotationLink::kNoReferences);

  definition_ = name;
  test::AppendClass(definition_, {"moParametricPoint_c"});
  AppendHead(definition_, 13);
  AddModelPoint({"", 30}, 20);
  EXPECT_EQ(Link().link, AnnotationLink::kNoReferences);
}

TEST_F(SymbolTest, RejectsDamagedLists) {
  const auto without_points = Link();
  EXPECT_EQ(without_points.link, AnnotationLink::kNoReferences);
  AddName(0, 20);
  AddModelPoint({"moParametricPoint_c"});
  EXPECT_EQ(Link().link, AnnotationLink::kNoReferences);

  definition_.clear();
  AppendHead(definition_, 12);
  AddName(1, 20);
  const std::size_t end_of_name = definition_.size();
  AddModelPoint({"moParametricPoint_c"});
  const Bytes whole = definition_;
  for (std::size_t size = end_of_name; size < end_of_name + 60; ++size) {
    definition_.assign(whole.begin(),
                       whole.begin() + static_cast<std::ptrdiff_t>(size));
    EXPECT_EQ(Link().link, AnnotationLink::kNoReferences) << size;
  }
}

TEST_F(SymbolTest, ReportsMissingNumbers) {
  EXPECT_EQ(Link(13).link, AnnotationLink::kNotFound);
  AppendHead(definition_, 12);
  EXPECT_EQ(Link().link, AnnotationLink::kAmbiguous);
  std::vector<DrawingAnnotation> annotations(2);
  annotations[0].content = DatumAnnotation{};
  ASSERT_TRUE(LinkSymbols(definition_, 18000, {}, annotations).ok());
  EXPECT_EQ(annotations[0].link, AnnotationLink::kNoNumber);
  // The second one is a dimension.
  EXPECT_EQ(annotations[1].link, AnnotationLink::kNotRead);
}

TEST_F(SymbolTest, RejectsOldVersions) {
  EXPECT_FALSE(LinkSymbols(definition_, 9000, {}, {}).ok());
}

TEST(DrawingAnnotationsTest, NamesValues) {
  EXPECT_EQ(ToString(AnnotationToleranceType::kFit), "fit");
  EXPECT_EQ(ToString(AnnotationQuantity::kChamferSize), "chamfer size");
  EXPECT_EQ(ToString(AnnotationLink::kNoNumber), "no number");
  EXPECT_EQ(ToString(AnnotationLink::kNotAttached), "not attached");
  EXPECT_EQ(ToString(GeometricCharacteristic::kFlatness), "flatness");
}

}  // namespace
}  // namespace openswx
