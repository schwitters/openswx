// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswstep/assembly.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../../libopenparasolid/src/base_catalog.h"
#include "../../libopenswfeat/tests/stream_writer.h"
#include "../../libopenswx/tests/modern_file_builder.h"
#include "../src/assembly_bodies.h"
#include "fixtures.h"

namespace openswstep {
namespace {
using openparasolid::FieldType;
using openparasolid::Vector3;
using openswx::test::AppendAll;
using openswx::test::AppendU16;
using openswx::test::AppendU32;
using openswx::test::Bytes;
using openswx::test::Streams;
using Kind = ModelExportIssueKind;

Bytes Text(std::string_view text) { return {text.begin(), text.end()}; }

// Writes the nodes in the built-in layout, so that no catalog is needed.
// Fields that the fixture does not set are null.
Bytes Partition(const test::ModelFixture& fixture) {
  openparasolid::SchemaCatalog catalog;
  openparasolid::internal::AddValueAndTopologyDefinitions(catalog);
  openparasolid::internal::AddGeometryDefinitions(catalog);
  openparasolid::internal::AddSplineAndListDefinitions(catalog);
  openparasolid::internal::AddProceduralDefinitions(catalog);
  Bytes out{'P', 'S', 0, 0};
  const std::string_view description =
      ": TRANSMIT FILE (partition) created by modeller version 1234567";
  const std::string_view schema = "SCH_1234567_12345_13006";
  test::U16(out, static_cast<uint16_t>(description.size()));
  AppendAll(out, Text(description));
  out.push_back(static_cast<uint8_t>(schema.size()));
  AppendAll(out, Text(schema));
  test::U16(out, 204);
  test::U32(out, 0);
  std::map<uint16_t, bool> defined;
  for (const auto& node : fixture.report.nodes) {
    const auto definition = std::find_if(
        catalog.base_types.begin(), catalog.base_types.end(),
        [&](const auto& type) { return type.node_type == node.node_type; });
    if (definition == catalog.base_types.end()) return {};
    test::U16(out, node.node_type);
    if (!defined[node.node_type]) out.push_back(255);
    defined[node.node_type] = true;
    const bool variable =
        !definition->fields.empty() && definition->fields.back().elements == 1;
    const auto length = variable ? node.fields.back().values.size() : 0;
    if (variable) test::U32(out, static_cast<uint32_t>(length));
    test::CompactIndex(out, node.index);
    const auto& names =
        fixture.report.schemas[node.schema_index].definition.fields;
    for (const auto& field : definition->fields) {
      if (!field.transmitted) continue;
      const openparasolid::DecodedField* found = nullptr;
      for (std::size_t i = 0; i < names.size(); ++i)
        if (names[i].name == field.name) found = &node.fields[i];
      const std::size_t count =
          field.elements == 1 ? length
                              : std::max<uint32_t>(field.elements, 1) *
                                    openparasolid::ComponentCount(field.type);
      for (std::size_t i = 0; i < count; ++i) {
        const auto* value =
            found && i < found->values.size() ? &found->values[i] : nullptr;
        const auto* number = value ? std::get_if<uint64_t>(value) : nullptr;
        const auto *integer = value ? std::get_if<int64_t>(value) : nullptr;
        const auto *logical = value ? std::get_if<bool>(value) : nullptr;
        if (field.type == FieldType::kPointer) {
          test::CompactIndex(out, number ? static_cast<uint32_t>(*number) : 0);
        } else if (field.type == FieldType::kByte ||
                   field.type == FieldType::kCharacter) {
          out.push_back(number ? static_cast<uint8_t>(*number) : 0);
        } else if (field.type == FieldType::kLogical) {
          out.push_back(logical && *logical ? 1 : 0);
        } else if (field.type == FieldType::kShort) {
          test::U16(out, integer ? static_cast<uint16_t>(*integer) : 0);
        } else if (field.type == FieldType::kInteger) {
          test::U32(out, integer ? static_cast<uint32_t>(*integer) : 0);
        } else {
          test::F64(out, value ? std::get<double>(*value)
                               : std::bit_cast<double>(0xc2bc928f996e0000ULL));
        }
      }
    }
  }
  test::U16(out, 1);
  test::CompactIndex(out, 0);
  Bytes wrapped{0x23, 0x1d, 0xd5, 0x71, 0xda, 0x81, 0x48, 0xa2,
                0xa8, 0x58, 0x98, 0xb2, 0x1b, 0x89, 0xef, 0x99};
  const auto compressed = openswx::test::DeflateZlib(out);
  AppendU32(wrapped, out.size());
  AppendU32(wrapped, compressed.size());
  AppendAll(wrapped, compressed);
  return wrapped;
}
// A box with one corner at (x, 0, 0) and the given height.
test::ModelFixture Box(double x = 0, double height = 1) {
  std::vector<Vector3> points;
  for (const double z : {0., height})
    for (const auto& [px, py] :
         {std::pair{0., 0.}, {1., 0.}, {1., 1.}, {0., 1.}})
      points.push_back({x + px, py, z});
  return test::Polyhedron(points,
                          {{3, 2, 1, 0},
                           {4, 5, 6, 7},
                           {0, 1, 5, 4},
                           {1, 2, 6, 5},
                           {2, 3, 7, 6},
                           {3, 0, 4, 7}},
                          true);
}

// Both bodies in one stream; the nodes of the second one get new numbers.
test::ModelFixture Both(test::ModelFixture first,
                        const test::ModelFixture& second) {
  constexpr uint32_t kOffset = 10000;
  for (const auto& node : second.report.nodes) {
    std::vector<openparasolid::test::ModelField> fields;
    const auto& definition =
        second.report.schemas[node.schema_index].definition;
    for (std::size_t i = 0; i < node.fields.size(); ++i) {
      auto values = node.fields[i].values;
      if (definition.fields[i].type == FieldType::kPointer)
        if (auto& id = std::get<uint64_t>(values[0]); id != 0) id += kOffset;
      fields.push_back({definition.fields[i], std::move(values)});
    }
    first.Add(node.node_type, node.index + kOffset, std::move(fields));
  }
  return first;
}

struct Child {
  std::string name;  // "part-1"
  std::string path;  // stored path
  std::string configuration = "Default";
  std::string transform = "1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1";
  std::string attributes = "";
  bool suppressed = false;
  bool hidden = false;
};
std::string Tree(const std::vector<Child>& children, const std::string& type,
                 const std::vector<std::string>& configurations) {
  std::string files =
      R"(<swFile id="1" swDocType=")" + type + R"(" swPath="C:\own"/>)";
  std::string references, models, own;
  for (std::size_t i = 0; i < children.size(); ++i) {
    const auto& child = children[i];
    const auto id = std::to_string(i);
    const auto dash = child.name.rfind('-');
    files += "<swFile id=\"5" + id + "\" swDocType=\"PART\" swPath=\"" +
             child.path + "\"/>";
    models += "<swModel id=\"7" + id + "\" swFileRef=\"5" + id +
              "\" swConfigurationId=\"0\"/>";
    references += "<swReference id=\"9" + id + "\" swName=\"" +
                  child.name.substr(0, dash) + "\" swReferenceNumber=\"" +
                  child.name.substr(dash + 1) + "\" swConfigurationName=\"" +
                  child.configuration + "\" swSuppressed=\"" +
                  (child.suppressed ? "YES" : "NO") + "\" swHidden=\"" +
                  (child.hidden ? "YES" : "NO") + "\" swModelRef=\"7" + id +
                  "\" swTransform=\"" + child.transform + "\" " +
                  child.attributes + "/>";
  }
  for (std::size_t i = 0; i < configurations.size(); ++i)
    own += "<swModel id=\"3" + std::to_string(i) +
           "\" swFileRef=\"1\" swConfigurationId=\"" + std::to_string(i) +
           "\" swConfigurationName=\"" + configurations[i] + "\">" +
           references + "</swModel>";
  return "<swSolidWorks><swHeader>" + files + "</swHeader><swModelList>" + own +
         models + "</swModelList></swSolidWorks>";
}
Streams PartStreams(const test::ModelFixture& body) {
  return {
      {"swXmlContents/COMPINSTANCETREE", Text(Tree({}, "PART", {"Default"}))},
      {"swXmlContents/KeyWords",
       Text("<Keywords><Configuration Name='Default' id='0' "
            "SourceIndex='0'/></Keywords>")},
      {"Contents/Config-0-Partition", Partition(body)}};
}
Streams AssemblyStreams(const std::vector<Child>& children,
                        const std::vector<std::string>& configurations = {
                            "Default"}) {
  Streams streams{{"swXmlContents/COMPINSTANCETREE",
                   Text(Tree(children, "ASSEMBLY", configurations))}};
  for (std::size_t i = 0;
       configurations.size() > 1 && i < configurations.size(); ++i)
    streams.push_back({"Contents/Config-" + std::to_string(i), Text("data")});
  return streams;
}

// Versions of SolidWorks that write different fields.
enum class TableVersion { kOld, kMiddle, kNew };

// The table of changed bodies as an MFC archive.
class Table {
 public:
  explicit Table(std::size_t entries, TableVersion version = TableVersion::kNew)
      : version_(version) {
    Tag("moAttachment_c");
    AppendU32(bytes, 0);
    Tag("suObArray");
    AppendU16(bytes, entries);
  }
  void Entry(const std::vector<std::string>& component,
             const std::string& stream) {
    Tag("moComponentAttachment_c");
    const bool is_old = version_ == TableVersion::kOld;
    Tag("moChainComponent_c");
    AppendU16(bytes, is_old ? 2 : 0);
    Tag("moReferenceChain_c");
    AppendU16(bytes, is_old ? 2 : 0);
    Tag("moExtFeatureList_c");
    AppendU32(bytes, component.size());
    for (const auto& name : component) {
      if (features_.contains(name)) {
        AppendU16(bytes, features_[name]);  // reference to an earlier object
        continue;
      }
      features_[name] = Tag("moExtFeature_c");
      Document();
      if (!is_old) bytes.push_back(0);
      String(is_old ? "Default" : "");
      AppendU32(bytes, is_old ? 0 : 0xffffffff);
      bytes.insert(bytes.end(), 5, 0);
      Handle(name);
      AppendU16(bytes, 0);
      AppendU32(bytes, is_old ? 0x203 : 0xffffffff);
    }
    AppendU32(bytes, 7);
    String("");
    AppendU32(bytes, 0xffffffff);
    AppendU32(bytes, 7);
    Tag("suObList");
    AppendU16(bytes, stream.empty() ? 0 : 1);
    if (!stream.empty()) {
      Tag("moExtObject_c");
      Document();
      bytes.insert(bytes.end(), is_old ? 17 : 18, 0);
      String("Default");
      bytes.insert(bytes.end(), version_ == TableVersion::kNew ? 16 : 12, 0);
    }
    String(stream.empty() ? "__NullBody__" : "");
    AppendU32(bytes, 34);
    if (stream.empty())
      AppendU16(bytes, 0);
    else
      Position();
    if (is_old && !stream.empty()) {
      Tag("suObArray");
      AppendU16(bytes, 1);
      Position();
    } else {
      AppendU16(bytes, 0);
    }
    bytes.insert(bytes.end(), 12, 0);
    // Old files have no stream and no pairs without a body.
    const bool has_pairs = !is_old || !stream.empty();
    String(stream.empty() && has_pairs ? "Config-0_unused" : stream);
    const uint32_t bodies = stream.empty() ? 0 : 1;
    AppendU32(bytes, has_pairs ? bodies + 1 : 0);
    if (has_pairs) {
      AppendU32(bytes, 0xffffffff);
      AppendU32(bytes, 2);
      bytes.insert(bytes.end(), 8 * bodies, 1);
    }
    AppendU32(bytes, 0);
    AppendU32(bytes, 0xffffffff);
    AppendU32(bytes, 3);
    const bool has_more = version_ == TableVersion::kMiddle;
    AppendU32(bytes, has_more ? 1 : 0);
    if (has_more) bytes.insert(bytes.end(), 8, 1);
    AppendU32(bytes, bodies);
    if (bodies) {
      AppendU32(bytes, 6);
      Tag("suObArray");
      AppendU16(bytes, 1);
      Position();
    }
    AppendU32(bytes, bodies);
    if (bodies) {
      AppendU32(bytes, 1);
      bytes.insert(bytes.end(), 8, 1);
    }
    AppendU32(bytes, 0);
  }
  Bytes bytes;

 private:
  uint32_t Tag(const std::string& name) {
    if (classes_.contains(name)) {
      AppendU16(bytes, 0x8000 | classes_[name]);
    } else {
      AppendU16(bytes, 0xffff);
      AppendU16(bytes, 1);
      AppendU16(bytes, name.size());
      AppendAll(bytes, Text(name));
      classes_[name] = next_++;
    }
    return next_++;
  }
  void String(const std::string& text) {
    AppendAll(bytes, {0xff, 0xfe, 0xff, static_cast<uint8_t>(text.size())});
    for (const char ch : text) AppendU16(bytes, static_cast<uint8_t>(ch));
  }
  void Handle(const std::string& text) {
    Tag("moCStringHandle_c");
    String(text);
  }
  void Document() {
    Handle("C:\\path");
    Handle("name");
    bytes.insert(bytes.end(), 7, 0);
    for (int i = 0; i < 3; ++i) String("");
  }
  void Position() {
    Tag("moReplaceBodyPosition_c");
    bytes.insert(bytes.end(), 12, 0xff);
  }
  TableVersion version_;
  uint32_t next_ = 1;
  std::map<std::string, uint32_t> classes_, features_;
};

std::size_t Count(const std::string& text, std::string_view part) {
  std::size_t count = 0;
  for (auto at = text.find(part); at != text.npos; at = text.find(part, at + 1))
    ++count;
  return count;
}

class AssemblyTest : public testing::Test {
 protected:
  std::filesystem::path root;
  void SetUp() override {
    root = std::filesystem::path(testing::TempDir()) /
           ("openswstep-assembly-" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
  }
  void TearDown() override {
    std::error_code error;
    std::filesystem::remove_all(root, error);
  }
  void Write(const std::filesystem::path& name, const Streams& streams) {
    WriteBytes(name, openswx::test::MakeModernFile(streams));
  }
  void WriteBytes(const std::filesystem::path& name, const Bytes& bytes) {
    std::filesystem::create_directories((root / name).parent_path());
    std::ofstream out(root / name, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    out.close();
    ASSERT_TRUE(out.good()) << "Cannot write " << (root / name);
  }
  ModelDocument Export(const std::string& name = "top.sldasm",
                       const ModelExportOptions& options = {}) {
    auto result = ExportModel(root / name, options);
    EXPECT_TRUE(result.ok()) << result.error().message;
    return result.ok() ? std::move(result).value() : ModelDocument{};
  }
  // The kinds of all issues; each must name the expected component.
  static std::vector<Kind> Kinds(const ModelDocument& document) {
    std::vector<Kind> kinds;
    for (const auto& issue : document.issues) kinds.push_back(issue.kind);
    return kinds;
  }
};
using Issues = std::vector<Kind>;

TEST_F(AssemblyTest, ExportsPart) {
  Write("box.sldprt", PartStreams(Box()));
  const auto document = Export("box.sldprt");
  EXPECT_TRUE(document.complete());
  EXPECT_EQ(Kinds(document), Issues{});
  EXPECT_EQ(document.statistics.parts, 1u);
  EXPECT_EQ(document.statistics.bodies, 1u);
  EXPECT_EQ(document.statistics.assemblies, 0u);
  EXPECT_EQ(Count(document.text, "=ADVANCED_FACE("), 6u);
  EXPECT_NE(document.text.find("PRODUCT('box [Default]','box'"),
            std::string::npos);
  const auto written = WriteStepFile(document, root / "box.step");
  ASSERT_TRUE(written.ok());
  EXPECT_EQ(written.value(), document.text.size());
  EXPECT_FALSE(WriteStepFile(ModelDocument{}, root / "empty.step").ok());
}
// A part with cosmetic threads. The first one can be suppressed.
Streams ThreadedPart(const test::ModelFixture& body,
                     const std::vector<openswfeat::test::StoredThread>& threads,
                     bool is_suppressed = false) {
  openswfeat::test::ThreadWriter in;
  in.Feature("moSensorFolder_c", 22, "Sensors");
  uint32_t id = 30;
  for (const auto& thread : threads) {
    in.Feature("moCosmeticThread_c", id, "Thread", is_suppressed && id == 30);
    in.Thread(thread);
    ++id;
  }
  auto streams = PartStreams(body);
  streams.push_back({"Contents/CMgrHdr2",
                     openswfeat::test::ConfigurationList({{"Default", 0}})});
  streams.push_back({"Contents/Config-0-ResolvedFeatures", in.out});
  return streams;
}
ModelExportOptions WithThreads() {
  ModelExportOptions options;
  options.include_threads = true;
  return options;
}
// On the outside of test::Cylinder().
const openswfeat::test::StoredThread kOuterThread{.depth = .5,
                                                  .length = 1.5,
                                                  .internal = 0,
                                                  .radius = 3,
                                                  .callout = "M6000x250 it's"};
// In the hole of test::CubeWithCircularBore().
const openswfeat::test::StoredThread kInnerThread{.depth = .05,
                                                  .length = .5,
                                                  .start = {.5, .5, 1},
                                                  .direction = {0, 0, -1},
                                                  .radius = .25,
                                                  .callout = "G1/4"};

TEST_F(AssemblyTest, ExportsThreads) {
  Write("bolt.sldprt", ThreadedPart(test::Cylinder(), {kOuterThread}));
  const auto plain = Export("bolt.sldprt");
  EXPECT_EQ(plain.text.find("THREAD"), std::string::npos);
  EXPECT_EQ(plain.text.find("SHAPE_ASPECT"), std::string::npos);
  const auto document = Export("bolt.sldprt", WithThreads());
  EXPECT_EQ(Kinds(document), Issues{});
  const auto& text = document.text;
  EXPECT_EQ(Count(text, "=ADVANCED_FACE("), 3u);
  EXPECT_EQ(Count(text,
                  "=ADVANCED_FACE('THREAD:M6000x250;D=6000;CORE=5000;"
                  "DEPTH=1500;SIDE=EXTERNAL',"),
            1u);
  EXPECT_EQ(Count(text, "=SHAPE_ASPECT('M6000x250','thread',"), 1u);
  EXPECT_EQ(Count(text, "=PROPERTY_DEFINITION('thread','',"), 1u);
  EXPECT_EQ(Count(text, "=GEOMETRIC_ITEM_SPECIFIC_USAGE("), 1u);
  EXPECT_EQ(Count(text, "('designation','M6000x250')"), 1u);
  EXPECT_EQ(Count(text, "('callout','M6000x250 it''s')"), 1u);
  // The usage refers to the named face.
  const auto face = text.find("=ADVANCED_FACE('THREAD");
  const auto line = text.rfind('\n', face) + 1;
  EXPECT_EQ(Count(text, ',' + text.substr(line, face - line) + ");\n"), 1u);
}
TEST_F(AssemblyTest, FindsThreadsInHoles) {
  auto thread = kInnerThread;
  thread.copies = {{.translation = {.25, 0, 0}}};
  Write("nut.sldprt", ThreadedPart(test::CubeWithCircularBore(), {thread}));
  const auto document = Export("nut.sldprt", WithThreads());
  // The copy has no face.
  EXPECT_EQ(Kinds(document), Issues{Kind::kMissingThreads});
  EXPECT_TRUE(document.complete());
  EXPECT_EQ(
      Count(document.text, "('THREAD:;D=600;CORE=500;DEPTH=500;SIDE=INTERNAL'"),
      1u);
}
TEST_F(AssemblyTest, DoesNotPutThreadsOnOtherFaces) {
  auto above = kInnerThread, aside = kInnerThread, narrow = kInnerThread,
       across = kInnerThread, outside = kInnerThread;
  above.direction = {0, 0, 1};
  aside.start = {.501, .5, 1};
  narrow.radius = .2499;
  across.direction = {0, 1, 0};
  outside.internal = 0;
  for (const auto& thread : {above, aside, narrow, across, outside}) {
    Write("nut.sldprt", ThreadedPart(test::CubeWithCircularBore(), {thread}));
    const auto document = Export("nut.sldprt", WithThreads());
    EXPECT_EQ(Kinds(document), Issues{Kind::kMissingThreads});
    EXPECT_EQ(document.text.find("THREAD"), std::string::npos);
    EXPECT_EQ(document.text.find("SHAPE_ASPECT"), std::string::npos);
  }
}
TEST_F(AssemblyTest, LeavesOutSuppressedThreads) {
  Write("nut.sldprt",
        ThreadedPart(test::CubeWithCircularBore(), {kInnerThread}, true));
  const auto document = Export("nut.sldprt", WithThreads());
  EXPECT_EQ(Kinds(document), Issues{});
  EXPECT_EQ(document.text.find("THREAD"), std::string::npos);
}
TEST_F(AssemblyTest, DoesNotNameFacesWithDifferentThreads) {
  auto other = kInnerThread;
  other.depth = .04;
  Write("nut.sldprt",
        ThreadedPart(test::CubeWithCircularBore(), {kInnerThread, other}));
  const auto document = Export("nut.sldprt", WithThreads());
  EXPECT_EQ(document.text.find("THREAD"), std::string::npos);
  EXPECT_EQ(Count(document.text, "=SHAPE_ASPECT("), 2u);
}
TEST_F(AssemblyTest, ReportsUnreadableThreads) {
  auto damaged = kInnerThread;
  damaged.end = 9;
  Write("nut.sldprt", ThreadedPart(test::CubeWithCircularBore(), {damaged}));
  EXPECT_EQ(Kinds(Export("nut.sldprt", WithThreads())),
            Issues{Kind::kMissingThreads});
  EXPECT_EQ(Kinds(Export("nut.sldprt")), Issues{});
  // Without the features
  Write("nut.sldprt", PartStreams(test::CubeWithCircularBore()));
  EXPECT_EQ(Kinds(Export("nut.sldprt", WithThreads())),
            Issues{Kind::kMissingThreads});
}
TEST_F(AssemblyTest, ExportsThreadsOfComponents) {
  Write("bolt.sldprt", ThreadedPart(test::Cylinder(), {kOuterThread}));
  Write("nut.sldprt",
        ThreadedPart(test::CubeWithCircularBore(), {kInnerThread}));
  Write("top.sldasm", AssemblyStreams({{"bolt-1", "C:\\bolt.sldprt"},
                                       {"bolt-2", "C:\\bolt.sldprt"},
                                       {"nut-1", "C:\\nut.sldprt"}}));
  const auto document = Export("top.sldasm", WithThreads());
  EXPECT_EQ(Kinds(document), Issues{});
  EXPECT_EQ(Count(document.text, "=ADVANCED_FACE('THREAD:"), 2u);
  EXPECT_EQ(Count(document.text, "=GEOMETRIC_ITEM_SPECIFIC_USAGE("), 2u);
}
// The stream "Contents/Config-N" of a part up to the units.
Bytes PartHeader(uint32_t colour, bool complete = true) {
  Bytes out;
  const auto name = [&](std::string_view text) {
    AppendU16(out, 0xffff);
    AppendU16(out, 1);
    AppendU16(out, text.size());
    AppendAll(out, Text(text));
  };
  name("moPart_c");
  AppendAll(out, Bytes(20));
  if (complete) name("moVisualProperties_c");
  AppendU32(out, colour);
  AppendAll(out, Bytes(12));
  name("moUnitsTable_c");
  name("moVisualProperties_c");  // of a feature
  AppendU32(out, 0x0000ff);
  return out;
}
// The colour of each styled item, by the name of its entity.
std::multiset<std::string> Styles(const std::string& text) {
  const auto entity = [&](const std::string& id) {
    const auto at = text.find("\n" + id + "=") + id.size() + 2;
    return text.substr(at, text.find(';', at) - at);
  };
  std::multiset<std::string> result;
  for (auto at = text.find("=STYLED_ITEM("); at != text.npos;
       at = text.find("=STYLED_ITEM(", at + 1)) {
    const auto item = text.substr(at, text.find(';', at) - at);
    const auto second = item.rfind('#');
    const auto kind = entity(item.substr(second, item.size() - second - 1));
    auto style = item.substr(0, second);
    while (!style.starts_with("COLOUR_RGB")) {
      const auto first = style.find('#');
      if (first == style.npos) return {};
      style = entity(style.substr(
          first, style.find_first_not_of("0123456789", first + 1) - first));
    }
    result.insert(kind.substr(0, kind.find('(')) + style.substr(14));
  }
  return result;
}
using StyleSet = std::multiset<std::string>;
TEST_F(AssemblyTest, ExportsColours) {
  const auto styles = [&](const test::ModelFixture& body, const Bytes& header) {
    auto streams = PartStreams(body);
    if (!header.empty()) streams.push_back({"Contents/Config-0", header});
    Write("box.sldprt", streams);
    const auto document = Export("box.sldprt");
    EXPECT_TRUE(document.complete());
    return Styles(document.text);
  };
  const auto blue = PartHeader(0xff0000);
  // Nothing is assumed without a colour or without its known place.
  EXPECT_EQ(styles(Box(), {}), StyleSet{});
  EXPECT_EQ(styles(Box(), PartHeader(0xff0000, false)), StyleSet{});
  EXPECT_EQ(styles(Box(), PartHeader(0x01ff0000)), StyleSet{});
  EXPECT_EQ(styles(Box(), blue), StyleSet{"MANIFOLD_SOLID_BREP0.,0.,1.)"});

  std::vector<uint32_t> faces;
  uint32_t solid = 0;
  for (const auto& node : Box().report.nodes) {
    if (node.node_type == 14) faces.push_back(node.index);
    if (node.node_type == 12) solid = node.index;
  }
  ASSERT_EQ(faces.size(), 6u);
  auto body = Box();
  body.Colour(20000, solid, "SDL/TYSA_COLOUR_2", {0, 1, 0});
  EXPECT_EQ(styles(body, blue), StyleSet{"MANIFOLD_SOLID_BREP0.,1.,0.)"});
  auto face = body;
  face.Colour(20010, faces[0], "SDL/TYSA_COLOUR", {1, 0, 0});
  face.Colour(20020, faces[1], "SDL/TYSA_COLOUR", {0, 1, 0});
  EXPECT_EQ(styles(face, blue), (StyleSet{"ADVANCED_FACE1.,0.,0.)",
                                          "MANIFOLD_SOLID_BREP0.,1.,0.)"}));
  auto single = Box();
  single.Colour(20000, faces[2], "SDL/TYSA_COLOUR", {1, 0, 0});
  EXPECT_EQ(styles(single, {}), StyleSet{"ADVANCED_FACE1.,0.,0.)"});
  auto all = body;
  for (uint32_t i = 0; i < 6; ++i)
    all.Colour(20100 + 10 * i, faces[i], "SDL/TYSA_COLOUR", {1, 0, 0});
  EXPECT_EQ(styles(all, blue), StyleSet{"MANIFOLD_SOLID_BREP1.,0.,0.)"});
}
// Gives the faces of the fixture the keys from `first` on.
void AddDisplayKeys(test::ModelFixture& body, uint32_t first) {
  std::vector<uint32_t> faces;
  for (const auto& node : body.report.nodes)
    if (node.node_type == 14) faces.push_back(node.index);
  for (uint32_t i = 0; i < faces.size(); ++i)
    body.DisplayKey(20000 + 10 * i, faces[i], first + i);
}
// The stream "Contents/DisplayLists" with the records of these keys.
Bytes Display(const std::vector<uint32_t>& keys) {
  Bytes out(3, 0xaa);
  for (const auto key : keys) {
    AppendAll(out, Bytes(7, 0xaa));
    for (const uint32_t value : {1u, 0u, key, 0u, 1u}) AppendU32(out, value);
  }
  return out;
}
// The stream "Contents/DisplayLists" with the meshes of these bodies. The first
// body announces `extra` faces more than it has.
Bytes DisplayMeshes(const std::vector<std::vector<uint32_t>>& bodies,
                    uint16_t extra = 0) {
  constexpr uint16_t kBodyClass = 0x8123, kFaceClass = kBodyClass + 2;
  Bytes out(3, 0xaa);
  const auto define = [&](std::string_view name) {
    AppendU16(out, 0xffff);
    AppendU16(out, 1);
    AppendU16(out, static_cast<uint16_t>(name.size()));
    AppendAll(out, Text(name));
  };
  bool long_header = false;
  for (std::size_t i = 0; i < bodies.size(); ++i) {
    if (i == 0)
      define("uoTempBodyTessData_c");
    else
      AppendU16(out, kBodyClass);
    AppendU16(out,
              static_cast<uint16_t>(bodies[i].size() + (i == 0 ? extra : 0)));
    for (std::size_t j = 0; j < bodies[i].size(); ++j) {
      if (i == 0 && j == 0)
        define("uoTempFaceTessData_c");
      else
        AppendU16(out, kFaceClass);
      AppendU32(out, 48);
      AppendU32(out, 1);
      if (long_header) AppendAll(out, Bytes(32, 0));
      long_header = !long_header;
      for (const uint32_t value : {4u, 8u, 2u, 1u, 7u}) AppendU32(out, value);
      for (const uint32_t value : {0u, 1u, bodies[i][j], 0u, 1u, 0u, 0u, 0u})
        AppendU32(out, value);
      AppendAll(out, Bytes(5, 0xaa));
    }
  }
  return out;
}
// Gives a part the configurations "Default", which is exported, and "Other".
// If `swapped`, each one has the partition with the number of the other one.
void SetActive(Streams& streams, const std::string& active,
               bool swapped = false) {
  streams[0].second = Text(Tree({}, "PART", {"Default", "Other"}));
  streams[1].second =
      Text(std::string("<Keywords><Configuration Name='Default' id='0' ") +
           "SourceIndex='" + (swapped ? "1" : "0") +
           "'/><Configuration Name='Other' id='1' SourceIndex='" +
           (swapped ? "0" : "1") + "'/></Keywords>");
  streams.push_back({"Contents/Config-1", Text("data")});
  std::string models, configurations;
  for (const std::string name : {"Default", "Other"}) {
    const std::string id = (name == "Default") != swapped ? "0" : "1";
    models += "<swModel id='m" + id + "' swConfigurationName='" + name +
              "' swConfigurationId='" + id + "'/>";
    configurations += "<swConfiguration swName='" + name + "' swID='" + id +
                      "' swModelRef='m" + id + "' swMostRecentConfiguration='" +
                      (name == active ? "YES" : "NO") + "'/>";
  }
  streams.push_back(
      {"swXmlContents/Features",
       Text("<swSolidWorks xmlns='http://www.solidworks.com/sw2003/schema'>"
            "<swModelList>" +
            models + "</swModelList><swConfigurationList>" + configurations +
            "</swConfigurationList></swSolidWorks>")});
}
TEST_F(AssemblyTest, LeavesOutBodiesWithoutMeshes) {
  // The key of a face is a number of the feature and one of the change.
  constexpr uint32_t kFirst = 0x230000 + 90, kStep = 0x10000;
  const auto keys = [](std::vector<uint32_t> features, uint32_t shift = 0) {
    for (auto& key : features) key = kFirst + key * kStep + shift;
    return features;
  };
  const std::vector<uint32_t> current{0, 1, 3, 4, 7, 9};
  const std::vector<uint32_t> outdated{0, 0, 2, 2, 2, 0};
  const auto body = [&](const std::vector<uint32_t>& first,
                        const std::vector<uint32_t>& second) {
    auto result = Both(Box(), Box(5, 2));
    std::vector<uint32_t> faces;
    for (const auto& node : result.report.nodes)
      if (node.node_type == 14) faces.push_back(node.index);
    auto all = first;
    all.insert(all.end(), second.begin(), second.end());
    EXPECT_EQ(faces.size(), all.size());
    for (uint32_t i = 0; i < faces.size() && i < all.size(); ++i)
      result.DisplayKey(20000 + 10 * i, faces[i], all[i]);
    return result;
  };
  const auto run = [&](const test::ModelFixture& fixture,
                       const Bytes& display) {
    auto streams = PartStreams(fixture);
    if (!display.empty()) streams.push_back({"Contents/DisplayLists", display});
    SetActive(streams, "Default");
    Write("part.sldprt", streams);
    ModelExportOptions options;
    options.configuration = "Default";
    auto document = Export("part.sldprt", options);
    EXPECT_TRUE(document.complete());
    return document;
  };
  const auto part = body(keys(current), keys(outdated));
  const auto expect_one = [&](const Bytes& display, const std::string& text) {
    const auto document = run(part, display);
    EXPECT_EQ(Kinds(document), Issues{Kind::kHiddenBodies});
    EXPECT_EQ(document.statistics.bodies, 1u);
    EXPECT_EQ(document.text, text);
  };
  const auto expect_both = [&](const test::ModelFixture& fixture,
                               const Bytes& display) {
    const auto document = run(fixture, display);
    EXPECT_EQ(Kinds(document), Issues{});
    EXPECT_EQ(document.statistics.bodies, 2u);
  };
  const auto first = run(Box(), {}).text;
  // Same keys, although the bodies share some; renumbered; past the end of the
  // numbers.
  expect_one(DisplayMeshes({keys(current)}), first);
  expect_one(DisplayMeshes({keys(current, 0x4500012)}), first);
  expect_one(DisplayMeshes({keys(current, 0u - kFirst - 2 * kStep + 5)}),
             first);
  // Both are displayed, each one with a shift of its own.
  const auto other = body(keys(current), keys({0, 2, 4, 5, 6, 8}));
  expect_both(other, DisplayMeshes({keys({0, 2, 4, 5, 6, 8}, 0x7700003),
                                    keys(current, 0x4500012)}));

  // A mesh is missing, or a body is displayed that is not stored.
  expect_both(part, DisplayMeshes({keys(current, 0x4500012)}, 1));
  expect_both(part, DisplayMeshes({keys(current, 0x4500012), keys({1, 2})}));
  expect_both(part, DisplayMeshes({keys({0, 1, 3, 4, 7, 8}, 0x4500012)}));
  expect_both(part, DisplayMeshes({keys({0, 1, 3, 4, 7}, 0x4500012)}));
  // Too few different keys.
  expect_both(part, DisplayMeshes({keys(outdated, 0x4500012)}));
  // Both bodies fit.
  expect_both(body(keys(current), keys(current, 0x300)),
              DisplayMeshes({keys(current, 0x4500012)}));
  // Damaged at any place.
  const auto display = DisplayMeshes({keys(current, 0x4500012)});
  for (std::size_t size = 0; size < display.size(); size += 7) {
    const auto last = display.begin() + static_cast<std::ptrdiff_t>(size);
    const auto document = run(part, Bytes(display.begin(), last));
    if (size + 5 < display.size() - 32)
      EXPECT_EQ(document.statistics.bodies, 2u) << size;
  }
}
TEST_F(AssemblyTest, LeavesOutHiddenBodies) {
  // Faces 101 to 106 and 107 to 112.
  auto body = Both(Box(), Box(5, 2));
  AddDisplayKeys(body, 101);
  const auto run = [&](const test::ModelFixture& fixture,
                       const std::vector<uint32_t>& keys,
                       const std::string& active = "Default",
                       bool include = false) {
    auto streams = PartStreams(fixture);
    streams.push_back({"Contents/DisplayLists", Display(keys)});
    SetActive(streams, active);
    Write("part.sldprt", streams);
    ModelExportOptions options;
    options.configuration = "Default";
    options.include_hidden_bodies = include;
    auto document = Export("part.sldprt", options);
    EXPECT_TRUE(document.complete());
    return document;
  };
  const std::vector<uint32_t> first{101, 102, 103, 104, 105, 106};
  const auto document = run(body, first);
  EXPECT_EQ(Kinds(document), Issues{Kind::kHiddenBodies});
  EXPECT_EQ(document.statistics.bodies, 1u);
  // The exported body is the displayed one.
  EXPECT_EQ(document.text, run(Box(), {}).text);

  const auto all = [&](const ModelDocument& result) {
    EXPECT_EQ(Kinds(result), Issues{});
    EXPECT_EQ(result.statistics.bodies, 2u);
  };
  all(run(body, first, "Default", true));
  // The display of another configuration proves nothing.
  all(run(body, first, "Other"));
  // Neither does an incomplete display or none at all.
  all(run(body, {101, 102, 103, 104, 105}));
  all(run(body, {101, 102, 103, 104, 105, 106, 107}));
  all(run(body, {}));
  all(run(Both(Box(), Box(5, 2)), first));
}
TEST_F(AssemblyTest, ExportsPartsWithManyConfigurations) {
  const auto run = [&](int configurations) {
    auto streams = PartStreams(Box());
    for (int i = 1; i < configurations; ++i)
      streams.push_back({"Contents/Config-" + std::to_string(i) + "-Partition",
                         Partition(Box())});
    Write("part.sldprt", streams);
    return ExportModel(root / "part.sldprt", {});
  };
  const auto document = run(300);
  ASSERT_TRUE(document.ok()) << document.error().message;
  EXPECT_EQ(Kinds(document.value()), Issues{});
  EXPECT_EQ(document.value().statistics.bodies, 1u);
  // The number is still limited.
  const auto limited = run(4097);
  ASSERT_TRUE(limited.ok()) << limited.error().message;
  EXPECT_EQ(Kinds(limited.value()), Issues{Kind::kUnreadableFile});
}
TEST_F(AssemblyTest, ExportsLargeModels) {
  auto body = Both(Box(), Box(5, 2));
  AddDisplayKeys(body, 101);
  // More nodes than the topology checks accept by default. They belong to no
  // body, as in files with many features.
  const openparasolid::BodyValidationOptions defaults;
  for (uint32_t i = 0; i <= defaults.max_model_nodes; ++i)
    body.Add(29, 1000000 + i,
             {test::Numbers("position", {0, 0, 0},
                            openparasolid::FieldType::kVector)});
  auto streams = PartStreams(body);
  streams.push_back(
      {"Contents/DisplayLists", Display({101, 102, 103, 104, 105, 106})});
  SetActive(streams, "Default");
  Write("part.sldprt", streams);
  const auto document = Export("part.sldprt");
  EXPECT_EQ(Kinds(document), Issues{Kind::kHiddenBodies});
  EXPECT_EQ(document.statistics.bodies, 1u);
}
TEST_F(AssemblyTest, IgnoresFaceColoursThatAreNotDisplayed) {
  auto body = Box();
  AddDisplayKeys(body, 101);
  std::vector<uint32_t> faces;
  for (const auto& node : body.report.nodes)
    if (node.node_type == 14) faces.push_back(node.index);
  ASSERT_EQ(faces.size(), 6u);
  body.Colour(30000, faces[0], "SDL/TYSA_COLOUR", {1, 0, 0});
  body.Colour(30010, faces[1], "SDL/TYSA_COLOUR", {0, 0, 0});
  const std::vector<uint32_t> keys{101, 102, 103, 104, 105, 106};
  // Appearances with these colours, 0x00BBGGRR. The first one defines the
  // class. A renderer record can follow.
  const auto display = [](const std::vector<uint32_t>& shown,
                          const std::vector<uint32_t>& colours,
                          std::optional<uint32_t> renderer = {}) {
    auto out = Display(shown);
    for (std::size_t i = 0; i < colours.size(); ++i) {
      if (i == 0) {
        const std::string name = "moVisualProperties_c";
        AppendAll(out, Bytes{0xff, 0xff, 1, 0, 20, 0});
        AppendAll(out, Text(name));
      } else {
        AppendAll(out, Bytes{0x34, 0x80});
      }
      for (const uint32_t value : {colours[i], 0u, 0xc0c0c0u})
        AppendU32(out, value);
      AppendAll(out, Bytes{0xff, 0xfe, 0xff, 0});
    }
    if (renderer) {
      AppendAll(out, Bytes{0xff, 0xfe, 0xff, 1, 'a', 0, 3});
      AppendU32(out, *renderer);
      AppendU32(out, 0x3f800000);
      AppendAll(out, Bytes(16));
    }
    return out;
  };
  const auto styles = [&](const Bytes& data,
                          const std::string& active = "Default") {
    auto streams = PartStreams(body);
    SetActive(streams, active);
    streams.push_back({"Contents/Config-0", PartHeader(0xff0000)});
    streams.push_back({"Contents/DisplayLists", data});
    Write("part.sldprt", streams);
    ModelExportOptions options;
    options.configuration = "Default";
    const auto document = Export("part.sldprt", options);
    EXPECT_TRUE(document.complete());
    return Styles(document.text);
  };
  const std::string blue = "MANIFOLD_SOLID_BREP0.,0.,1.)";
  const std::string red = "ADVANCED_FACE1.,0.,0.)";
  const std::string black = "ADVANCED_FACE0.,0.,0.)";
  EXPECT_EQ(styles(display(keys, {0xff0000, 0x0000ff, 0})),
            (StyleSet{blue, red, black}));
  EXPECT_EQ(styles(display(keys, {0xff0000, 0x0000ff})), (StyleSet{blue, red}));
  EXPECT_EQ(styles(display(keys, {0xff0000})), StyleSet{blue});
  EXPECT_EQ(styles(display(keys, {0xff0000}, 0x0000ff)), (StyleSet{blue, red}));
  // Without appearances, a record of the face or the display of this
  // configuration, nothing is known.
  EXPECT_EQ(styles(display(keys, {0xff0000}), "Other"),
            (StyleSet{blue, red, black}));
  EXPECT_EQ(styles(display(keys, {})), (StyleSet{blue, red, black}));
  EXPECT_EQ(styles(display({102, 103, 104, 105, 106}, {0xff0000})),
            (StyleSet{blue, red}));
}
TEST_F(AssemblyTest, ExportsSelectedBodiesOfPartsWithOtherDamagedStreams) {
  const auto body = Box();
  const auto solid =
      std::find_if(body.report.nodes.begin(), body.report.nodes.end(),
                   [](const auto& node) { return node.node_type == 12; });
  ASSERT_NE(solid, body.report.nodes.end());
  // The marker of a Parasolid block without a block.
  Bytes damaged{0x23, 0x1d, 0xd5, 0x71, 0xda, 0x81, 0x48, 0xa2,
                0xa8, 0x58, 0x98, 0xb2, 0x1b, 0x89, 0xef, 0x99};
  AppendU32(damaged, 100);
  AppendU32(damaged, 8);
  damaged.resize(damaged.size() + 8, 0xff);
  const auto save = [&](std::size_t payload) {
    return ExportSolidWorksFile(root / "part.sldprt", payload,
                                openparasolid::NodeId{solid->index},
                                SolidWorksExportOptions());
  };
  auto streams = PartStreams(body);
  streams.push_back({"Contents/Config-1-Partition", damaged});
  Write("part.sldprt", streams);
  const auto container = openswx::InspectContainer(root / "part.sldprt");
  ASSERT_TRUE(container.ok());
  const auto extraction = openswx::ExtractParasolidStreams(container.value());
  EXPECT_EQ(extraction.payloads.size(), 1u);
  EXPECT_EQ(extraction.issues.size(), 1u);
  const auto intact = save(0);
  EXPECT_TRUE(intact.ok()) << intact.error().message;
  const auto missing = save(1);
  ASSERT_FALSE(missing.ok());
  EXPECT_EQ(missing.error().code, openparasolid::ErrorCode::kInvalidRecord);
  streams = PartStreams(body);
  AppendAll(streams.back().second, damaged);
  Write("part.sldprt", streams);
  const auto same = save(0);
  ASSERT_FALSE(same.ok());
  EXPECT_EQ(same.error().code, openparasolid::ErrorCode::kInvalidRecord);
}
TEST_F(AssemblyTest, ExportsSelectedBodiesWithTheColoursOfThePart) {
  auto body = Box();
  AddDisplayKeys(body, 101);
  std::vector<uint32_t> faces;
  uint32_t solid = 0;
  for (const auto& node : body.report.nodes) {
    if (node.node_type == 14) faces.push_back(node.index);
    if (node.node_type == 12) solid = node.index;
  }
  ASSERT_EQ(faces.size(), 6u);
  body.Colour(30000, faces[0], "SDL/TYSA_COLOUR", {1, 0, 0});
  const auto styles = [&](const std::string& active, bool shows_red,
                          bool swapped = false) {
    auto display = Display({101, 102, 103, 104, 105, 106});
    AppendAll(display, PartHeader(0xff0000));
    display.resize(display.size() - 4);  // the red colour of the last record
    AppendU32(display, shows_red ? 0x0000ff : 0x00ff00);
    for (const uint32_t value : {0u, 0xc0c0c0u}) AppendU32(display, value);
    AppendAll(display, Bytes{0xff, 0xfe, 0xff, 0});
    // Only a reference or the definition starts an appearance.
    AppendAll(display, Bytes{0x34, 0x80});
    AppendU32(display, shows_red ? 0x0000ff : 0x00ff00);
    for (const uint32_t value : {0u, 0xc0c0c0u}) AppendU32(display, value);
    AppendAll(display, Bytes{0xff, 0xfe, 0xff, 0});
    auto streams = PartStreams(body);
    SetActive(streams, active, swapped);
    for (auto& [name, data] : streams)
      if (name == "Contents/Config-1") data = PartHeader(0x00ff00);
    streams.push_back({"Contents/Config-0", PartHeader(0xff0000)});
    streams.push_back({"Contents/DisplayLists", display});
    Write("part.sldprt", streams);
    ModelExportOptions options;
    const auto result = ExportSolidWorksFile(
        root / "part.sldprt", 0, openparasolid::NodeId{solid}, options.body);
    EXPECT_TRUE(result.ok());
    return result.ok() ? Styles(result.value().text) : StyleSet{};
  };
  const std::string blue = "MANIFOLD_SOLID_BREP0.,0.,1.)";
  const std::string green = "MANIFOLD_SOLID_BREP0.,1.,0.)";
  const std::string red = "ADVANCED_FACE1.,0.,0.)";
  EXPECT_EQ(styles("Default", true), (StyleSet{blue, red}));
  EXPECT_EQ(styles("Default", false), StyleSet{blue});
  EXPECT_EQ(styles("Other", false), (StyleSet{blue, red}));
  // The partition belongs to the configuration with another number.
  EXPECT_EQ(styles("Other", true, true), (StyleSet{green, red}));
}
TEST_F(AssemblyTest, KeepsTheColoursOfEachPart) {
  auto red = PartStreams(Box());
  red.push_back({"Contents/Config-0", PartHeader(0x0000ff)});
  auto blue = PartStreams(Box());
  blue.push_back({"Contents/Config-0", PartHeader(0xff0000)});
  Write("red.sldprt", red);
  Write("blue.sldprt", blue);
  Write("top.sldasm", AssemblyStreams({{"red-1", "D:\\red.sldprt"},
                                       {"blue-1", "D:\\blue.sldprt"},
                                       {"blue-2", "D:\\blue.sldprt"}}));
  const auto document = Export();
  EXPECT_TRUE(document.complete());
  EXPECT_EQ(Styles(document.text), (StyleSet{"MANIFOLD_SOLID_BREP0.,0.,1.)",
                                             "MANIFOLD_SOLID_BREP1.,0.,0.)"}));
  EXPECT_EQ(Count(document.text,
                  "=MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION("),
            1u);
}
TEST_F(AssemblyTest, RepeatsThinBodiesWithTheFallbackTolerance) {
  auto disk = test::Cylinder();
  for (auto& node : disk.report.nodes)
    if (node.index == 4001 || node.index == 701)
      node.fields[0].values = {0., 0., 1.5e-6};
  Write("disk.sldprt", PartStreams(disk));
  const auto path = root / "disk.sldprt";
  const auto thin = ExportModel(path);
  ASSERT_TRUE(thin.ok()) << thin.error().message;
  EXPECT_TRUE(thin.value().complete());
  EXPECT_EQ(thin.value().statistics.bodies, 1u);
  ModelExportOptions options;
  const auto solid =
      std::find_if(disk.report.nodes.begin(), disk.report.nodes.end(),
                   [](const auto& node) { return node.node_type == 12; });
  ASSERT_NE(solid, disk.report.nodes.end());
  const auto single = ExportSolidWorksFile(
      path, 0, openparasolid::NodeId{solid->index}, options.body);
  EXPECT_TRUE(single.ok()) << single.error().message;
  options.fallback_tolerance = 0;
  const auto once = ExportModel(path, options);
  ASSERT_TRUE(once.ok()) << once.error().message;
  EXPECT_FALSE(once.value().complete());
  for (const double invalid : {-1., std::numeric_limits<double>::infinity()}) {
    options.fallback_tolerance = invalid;
    EXPECT_FALSE(ExportModel(path, options).ok());
  }
}
TEST_F(AssemblyTest, RepeatsBodiesWithTheToleranceOfTheirEdges) {
  // The curves of the edges are 2 um beside each other.
  uint32_t body = 0;
  const auto loft = [&body](double tolerance) {
    auto f = test::TwistedPrism(2e-6);
    for (const auto& node : f.report.nodes)
      if (node.node_type == 12) body = node.index;
    std::vector<uint32_t> edges;
    for (const auto &node : f.report.nodes)
      if (node.node_type == 16)
        edges.push_back(node.index);
    for (const auto id : edges) {
      const auto at = [&](const char *name) {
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
    return PartStreams(f);
  };
  for (const auto& [tolerance, complete] :
       // Each curve can be off by the tolerance, or more at small angles.
       {std::pair{4e-7, false}, std::pair{6e-7, true}, std::pair{1.4e-6, true},
        std::pair{3e-6, true}, std::pair{1.1e-5, false}}) {
    Write("loft.sldprt", loft(tolerance));
    const auto document = ExportModel(root / "loft.sldprt");
    ASSERT_TRUE(document.ok()) << document.error().message;
    EXPECT_EQ(document.value().complete(), complete) << tolerance;
    if (!complete)
      EXPECT_EQ(Kinds(document.value()), Issues{Kind::kUnsupportedBody});
    const auto single = ExportSolidWorksFile(root / "loft.sldprt", 0,
                                             openparasolid::NodeId{body},
                                             SolidWorksExportOptions());
    EXPECT_EQ(single.ok(), complete) << tolerance;
    if (single.ok())
      EXPECT_GE(single.value().statistics.length_uncertainty, tolerance);
  }
  Write("loft.sldprt", loft(3e-6));
  ModelExportOptions options;
  options.body.use_source_edge_tolerances = false;
  const auto exact = ExportModel(root / "loft.sldprt", options);
  ASSERT_TRUE(exact.ok()) << exact.error().message;
  EXPECT_FALSE(exact.value().complete());
}
TEST_F(AssemblyTest, KeepsStructureNamesAndPlacements) {
  Write("box.sldprt", PartStreams(Box()));
  Write("sub.sldasm",
        AssemblyStreams({{"box-1", "D:\\old\\box.sldprt"},
                         {"box-2", "D:\\old\\box.sldprt", "Default",
                          "0 1 0 0 -1 0 0 0 0 0 1 0 2 3 4 1"}}));
  Write("top.sldasm", AssemblyStreams({{"sub-1", "D:\\old\\sub.sldasm"},
                                       {"sub-2", "D:\\old\\sub.sldasm"},
                                       {"O'Größe-1", "D:\\old\\BOX.SLDPRT"}}));
  const auto document = Export();
  EXPECT_TRUE(document.complete());
  EXPECT_EQ(document.statistics.parts, 1u);
  EXPECT_EQ(document.statistics.assemblies, 2u);
  EXPECT_EQ(document.statistics.occurrences, 5u);
  EXPECT_EQ(Count(document.text, "=MANIFOLD_SOLID_BREP("), 1u);
  EXPECT_EQ(Count(document.text, "=NEXT_ASSEMBLY_USAGE_OCCURRENCE("), 5u);
  EXPECT_EQ(Count(document.text, "=CONTEXT_DEPENDENT_SHAPE_REPRESENTATION("),
            5u);
  EXPECT_NE(document.text.find(R"('O''Gr\X2\00F6\X0\\X2\00DF\X0\e-1')"),
            std::string::npos);
  // Origin, z axis and x axis of box-2, which is turned around z.
  const auto point = document.text.find("=CARTESIAN_POINT('',(2.,3.,4.))");
  ASSERT_NE(point, std::string::npos);
  const auto placement = document.text.substr(point, 200);
  const auto z = placement.find("=DIRECTION('',(0.,0.,1.))");
  const auto x = placement.find("=DIRECTION('',(0.,1.,0.))");
  EXPECT_LT(z, x);
  EXPECT_LT(x, placement.find("=AXIS2_PLACEMENT_3D("));
  // Every reference has a definition.
  std::set<std::string> defined, used;
  for (std::size_t at = 0;
       (at = document.text.find('#', at)) != document.text.npos;) {
    const auto end = document.text.find_first_not_of("0123456789", at + 1);
    (document.text[end] == '=' ? defined : used)
        .insert(document.text.substr(at, end - at));
    at = end;
  }
  for (const auto& id : used) EXPECT_TRUE(defined.contains(id)) << id;
}
TEST_F(AssemblyTest, DeclaresSelectedSchema) {
  Write("box.sldprt", PartStreams(Box()));
  Write("top.sldasm", AssemblyStreams({{"box-1", "D:\\old\\box.sldprt"}}));
  const auto ap214 = Export();
  EXPECT_EQ(Count(ap214.text, "FILE_SCHEMA(('AUTOMOTIVE_DESIGN'))"), 1u);
  ModelExportOptions options;
  options.body.schema = StepSchema::kAp242;
  const auto ap242 = Export("top.sldasm", options);
  EXPECT_EQ(Count(ap242.text,
                  "FILE_SCHEMA(('AP242_MANAGED_MODEL_BASED_3D_ENGINEERING_"
                  "MIM_LF { 1 0 10303 442 1 1 4 }'))"),
            1u);
  EXPECT_EQ(
      Count(ap242.text, "'ap242_managed_model_based_3d_engineering',2014,"),
      1u);
  EXPECT_EQ(Count(ap242.text, "automotive"), 0u);
  EXPECT_EQ(ap242.statistics.entities, ap214.statistics.entities);
}
TEST_F(AssemblyTest, ReportsEverythingThatIsMissing) {
  Write("box.sldprt", PartStreams(Box()));
  WriteBytes("broken.sldprt", Text("no SolidWorks file"));
  auto empty = PartStreams(Box());
  empty.pop_back();
  Write("empty.sldprt", empty);
  Write("top.sldasm",
        AssemblyStreams({{"box-1", "box.sldprt"},
                         {"gone-1", "C:\\gone.sldprt"},
                         {"gone-2", "C:\\gone.sldprt"},
                         {"broken-1", "broken.sldprt"},
                         {"empty-1", "empty.sldprt"},
                         {"box-2", "box.sldprt", "Unknown"},
                         {"box-3", "box.sldprt", "Default",
                          "-1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1"},
                         {"box-4", "box.sldprt", "Default",
                          "2 0 0 0 0 2 0 0 0 0 2 0 0 0 0 1"},
                         {"top-1", "top.sldasm"},
                         {"lost^top-1", "C:\\temp\\lost^top.sldprt", "Default",
                          "1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1",
                          "swIsVirtualComponent=\"YES\""}}));
  const auto document = Export();
  EXPECT_FALSE(document.complete());
  EXPECT_EQ(document.statistics.occurrences, 1u);
  EXPECT_EQ(Kinds(document),
            (Issues{Kind::kFileNotFound, Kind::kUnreadableFile,
                    Kind::kNoStoredBodies, Kind::kConfigurationNotFound,
                    Kind::kUnsupportedPlacement, Kind::kUnsupportedPlacement,
                    Kind::kCyclicReference, Kind::kFileNotFound}));
  ASSERT_EQ(document.issues.size(), 8u);
  EXPECT_EQ(document.issues[0].component, "gone-1");
  EXPECT_EQ(document.issues[0].file, "C:\\gone.sldprt");
  EXPECT_EQ(document.issues[0].references, 2u);
  for (const auto& issue : document.issues) {
    EXPECT_TRUE(issue.omitted);
    EXPECT_FALSE(issue.message.empty());
    EXPECT_NE(std::string(ToString(issue.kind)), "unknown");
  }
}
TEST_F(AssemblyTest, LeavesOutSuppressedAndOptionallyHiddenComponents) {
  Write("box.sldprt", PartStreams(Box()));
  Child suppressed{"box-1", "box.sldprt"}, hidden{"box-2", "box.sldprt"};
  suppressed.suppressed = true;
  hidden.hidden = true;
  Write("top.sldasm",
        AssemblyStreams({suppressed, hidden, {"box-3", "box.sldprt"}}));
  EXPECT_EQ(Export().statistics.occurrences, 2u);
  ModelExportOptions options;
  options.include_hidden = false;
  const auto document = Export("top.sldasm", options);
  EXPECT_EQ(document.statistics.occurrences, 1u);
  EXPECT_TRUE(document.complete());
}
TEST_F(AssemblyTest, SelectsConfiguration) {
  Write("box.sldprt", PartStreams(Box()));
  auto streams = AssemblyStreams({{"box-1", "box.sldprt"}}, {"One", "Two"});
  Write("top.sldasm", streams);
  EXPECT_NE(Export().text.find("'top [One]'"), std::string::npos);
  ModelExportOptions options;
  options.configuration = "Two";
  EXPECT_NE(Export("top.sldasm", options).text.find("'top [Two]'"),
            std::string::npos);
  options.configuration = "Three";
  const auto missing = Export("top.sldasm", options);
  EXPECT_TRUE(missing.text.empty());
  EXPECT_EQ(Kinds(missing), Issues{Kind::kConfigurationNotFound});
  streams.push_back(
      {"swXmlContents/Features", Text(R"(<swSolidWorks><swConfigurationList>
         <swConfiguration swName="One"/>
         <swConfiguration swName="Two" swMostRecentConfiguration="YES"/>
         </swConfigurationList></swSolidWorks>)")});
  Write("active.sldasm", streams);
  EXPECT_NE(Export("active.sldasm").text.find("'active [Two]'"),
            std::string::npos);
}
TEST_F(AssemblyTest, FindsComponentFiles) {
  Write("a/top.sldasm",
        AssemblyStreams({{"box-1", "C:\\x\\Parts\\Box.sldprt"}}));
  EXPECT_EQ(Kinds(Export("a/top.sldasm")), Issues{Kind::kFileNotFound});
  Write("b/box.SLDPRT", PartStreams(Box()));
  ModelExportOptions options;
  options.search_directories = {root / "b"};
  EXPECT_TRUE(Export("a/top.sldasm", options).complete());
  // A stored subfolder precedes a file of the same name beside the assembly.
  Write("a/parts/box.sldprt", PartStreams(Box(0, 5)));
  Write("a/box.sldprt", PartStreams(Box(0, 9)));
  const auto nested = Export("a/top.sldasm");
  EXPECT_TRUE(nested.complete());
  EXPECT_NE(nested.text.find(",5."), std::string::npos);
  EXPECT_EQ(nested.text.find(",9."), std::string::npos);
  options.resolver = [&](const openswx::Component& component,
                         const std::filesystem::path& assembly)
      -> std::optional<std::filesystem::path> {
    EXPECT_EQ(component.name, "box-1");
    EXPECT_EQ(assembly.filename(), "top.sldasm");
    return root / "a/box.sldprt";
  };
  EXPECT_NE(Export("a/top.sldasm", options).text.find(",9."),
            std::string::npos);
}
TEST_F(AssemblyTest, ReadsVirtualComponents) {
  const Child child{"part^top-1", "C:\\temp\\part^top.sldprt", "Default",
                    "1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1",
                    "swIsVirtualComponent=\"YES\""};
  for (const std::string name : {"part", "part-sldprt"}) {
    auto streams = AssemblyStreams({child});
    streams.push_back({"VirtualComp/" + name,
                       openswx::test::MakeModernFile(PartStreams(Box()))});
    Write("top.sldasm", streams);
    const auto document = Export();
    EXPECT_TRUE(document.complete()) << name;
    EXPECT_EQ(document.statistics.parts, 1u);
  }
}
TEST_F(AssemblyTest, StopsAtLimits) {
  Write("box.sldprt", PartStreams(Box()));
  Write("sub.sldasm", AssemblyStreams({{"box-1", "box.sldprt"}}));
  Write("top.sldasm",
        AssemblyStreams({{"sub-1", "sub.sldasm"}, {"box-1", "box.sldprt"}}));
  ModelExportOptions options;
  options.max_depth = 1;
  const auto flat = Export("top.sldasm", options);
  EXPECT_EQ(Kinds(flat), Issues{Kind::kLimitExceeded});
  // The same part is still exported where the depth is allowed.
  EXPECT_EQ(flat.statistics.occurrences, 1u);
  options = {};
  options.max_occurrences = 2;
  EXPECT_EQ(Kinds(Export("top.sldasm", options)), Issues{Kind::kLimitExceeded});
  options = {};
  options.max_documents = 2;
  EXPECT_EQ(Kinds(Export("top.sldasm", options)),
            (Issues{Kind::kLimitExceeded, Kind::kLimitExceeded}));
  options = {};
  options.max_output_bytes = 1000;
  EXPECT_FALSE(ExportModel(root / "top.sldasm", options).ok());
  options = {};
  options.max_documents = 0;
  EXPECT_FALSE(ExportModel(root / "top.sldasm", options).ok());
  EXPECT_FALSE(ExportModel(root / "missing.sldasm").ok());
}
TEST_F(AssemblyTest, UsesBodiesChangedByTheAssembly) {
  Write("box.sldprt", PartStreams(Box()));
  Write("sub.sldasm",
        AssemblyStreams({{"box-1", "box.sldprt"}, {"box-2", "box.sldprt"}}));
  auto streams = AssemblyStreams({{"box-1", "box.sldprt"},
                                  {"sub-1", "sub.sldasm"},
                                  {"sub-2", "sub.sldasm"}});
  Table table(3);
  table.Entry({"box-1"}, "");
  table.Entry({"sub-1", "box-1"}, "");
  table.Entry({"sub-1", "box-2"}, "Config-0_caBodyPartition_1");
  streams.push_back({"Contents/Config-0-Attachment", table.bytes});
  streams.push_back(
      {"Attachments/Config-0_caBodyPartition_1", Partition(Box(0, 5))});
  Write("top.sldasm", streams);
  const auto document = Export();
  EXPECT_TRUE(document.complete());
  // Only one component differs, and with it one of the two subassemblies.
  EXPECT_EQ(document.statistics.parts, 2u);
  EXPECT_EQ(document.statistics.assemblies, 3u);
  EXPECT_EQ(document.statistics.occurrences, 7u);
  EXPECT_NE(document.text.find(",5."), std::string::npos);

  // Without a usable table, the parts are unchanged, but this is reported.
  auto damaged = streams;
  damaged[1].second.pop_back();
  Write("top.sldasm", damaged);
  const auto unchanged = Export();
  EXPECT_FALSE(unchanged.complete());
  EXPECT_EQ(Kinds(unchanged), Issues{Kind::kUnsupportedAssemblyFeature});
  EXPECT_EQ(unchanged.statistics.occurrences, 5u);
  EXPECT_EQ(unchanged.text.find(",5."), std::string::npos);

  // An unknown component, and a body that cannot be read.
  Table unknown(1);
  unknown.Entry({"other-1"}, "Config-0_caBodyPartition_1");
  streams[1].second = unknown.bytes;
  Write("top.sldasm", streams);
  EXPECT_EQ(Kinds(Export()), Issues{Kind::kUnsupportedAssemblyFeature});
  Table missing(1);
  missing.Entry({"box-1"}, "Config-0_caBodyPartition_2");
  streams[1].second = missing.bytes;
  Write("top.sldasm", streams);
  EXPECT_EQ(Kinds(Export()), Issues{Kind::kUnsupportedAssemblyFeature});
}
TEST_F(AssemblyTest, ReplacesOnlyTheChangedBodyOfAPart) {
  Write("two.sldprt", PartStreams(Both(Box(), Box(3))));
  ASSERT_EQ(Export("two.sldprt").statistics.bodies, 2u);
  auto streams = AssemblyStreams({{"two-1", "two.sldprt"}});
  Table table(1);
  table.Entry({"two-1"}, "Config-0_caBody_1");
  streams.push_back({"Contents/Config-0-Attachment", table.bytes});
  streams.push_back({"Attachments/Config-0_caBody_1", Partition(Box(3, 5))});
  Write("top.sldasm", streams);
  const auto document = Export();
  EXPECT_TRUE(document.complete());
  EXPECT_EQ(document.statistics.bodies, 2u);
  EXPECT_GT(Count(document.text, "CARTESIAN_POINT('',(0.,0.,1.))"), 0u);
  EXPECT_EQ(Count(document.text, "CARTESIAN_POINT('',(3.,0.,1.))"), 0u);
  EXPECT_GT(Count(document.text, "CARTESIAN_POINT('',(3.,0.,5.))"), 0u);

  // It is unknown which body a separate one replaces.
  streams.back().second = Partition(Box(7, 5));
  Write("top.sldasm", streams);
  const auto unknown = Export();
  EXPECT_EQ(Kinds(unknown), Issues{Kind::kUnsupportedAssemblyFeature});
  EXPECT_EQ(unknown.statistics.bodies, 2u);
}
class ChangedBodiesTest : public testing::TestWithParam<TableVersion> {};
INSTANTIATE_TEST_SUITE_P(Versions, ChangedBodiesTest,
                         testing::Values(TableVersion::kOld,
                                         TableVersion::kMiddle,
                                         TableVersion::kNew));

TEST_P(ChangedBodiesTest, ReadsTheCompleteStreamOnly) {
  Table table(3, GetParam());
  table.Entry({"a-1"}, "first");
  table.Entry({"b-1", "a-1"}, "");
  table.Entry({"b-1", "c-1"}, "second");
  const auto bodies = internal::ReadChangedBodies(table.bytes);
  ASSERT_TRUE(bodies);
  ASSERT_EQ(bodies->size(), 2u);
  EXPECT_EQ((*bodies)[0].component, std::vector<std::string>{"a-1"});
  EXPECT_EQ((*bodies)[0].stream, "first");
  EXPECT_EQ((*bodies)[1].component, (std::vector<std::string>{"b-1", "c-1"}));
  EXPECT_EQ((*bodies)[1].stream, "second");
  for (std::size_t size = 0; size < table.bytes.size(); ++size)
    EXPECT_FALSE(
        internal::ReadChangedBodies(std::span(table.bytes).first(size)));
  auto longer = table.bytes;
  longer.push_back(0);
  EXPECT_FALSE(internal::ReadChangedBodies(longer));
  // Damaged data must neither crash nor read outside of the stream.
  for (std::size_t i = 0; i < table.bytes.size(); ++i)
    for (const uint8_t value : {0x00, 0x01, 0x7f, 0x80, 0xff}) {
      auto damaged = table.bytes;
      damaged[i] = value;
      (void)internal::ReadChangedBodies(damaged);
    }
}
}  // namespace
}  // namespace openswstep
