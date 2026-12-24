// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "openswx/reference_editor.h"

#include <gtest/gtest.h>

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "modern_file_builder.h"

namespace openswx {
namespace {

using Bytes = std::vector<uint8_t>;
using Paths = std::vector<std::string>;

constexpr const char* kReplacements = "SwDocMgrTempStorage/ReplaceRef";
constexpr const char* kTree = "swXmlContents/COMPINSTANCETREE";
constexpr const char* kKeywords = "swXmlContents/KeyWords";

Bytes ToBytes(std::string_view text) { return {text.begin(), text.end()}; }

// Stores a string in the format of SolidWorks.
Bytes Stored(std::u16string_view text) {
  Bytes out = {0xFF, 0xFE, 0xFF};
  if (text.size() < 255) {
    out.push_back(static_cast<uint8_t>(text.size()));
  } else {
    out.push_back(0xFF);
    test::AppendU16(out, text.size());
  }
  for (const char16_t unit : text) test::AppendU16(out, unit);
  return out;
}

Bytes Join(const std::vector<Bytes>& parts) {
  Bytes out;
  for (const Bytes& part : parts) test::AppendAll(out, part);
  return out;
}

ContainerEditor MakeEditor(const test::Streams& streams) {
  auto parsed = ContainerEditor::Parse(test::MakeModernFile(streams));
  if (!parsed.ok()) throw std::runtime_error(parsed.error());
  return std::move(parsed).value();
}

Bytes Read(const ContainerEditor& editor, const std::string& name) {
  auto stream = editor.ReadStream(name);
  if (!stream.ok()) throw std::runtime_error(stream.error());
  return std::move(stream).value();
}

Paths References(const ContainerEditor& editor) {
  auto references = ReadReferences(editor);
  if (!references.ok()) throw std::runtime_error(references.error());
  return std::move(references).value();
}

const Bytes kNoise = {0x41, 0x83, 0x43, 0x83};
const Bytes kStem = {0xFF, 0xFE, 0xFF, 1, 'a', 0};

test::Streams TwoParts() {
  return {{"Header2", Join({kNoise, Stored(u"C:\\old\\a.SLDPRT"), kNoise, kStem,
                            Stored(u"C:\\old\\B\u00D6.sldprt"), kNoise})}};
}

TEST(ReferenceEditorTest, ReadsPathsFromHeader) {
  const auto editor = MakeEditor(
      {{"Header2",
        Join({Stored(u"C:\\a.SLDPRT"), Stored(u"a.SLDPRT"),
              Stored(u"\\\\server\\\u00E4\\b.sldasm"), Stored(u"c:\\A.sldprt"),
              Stored(u"C:\\drawing.SLDDRW"), Stored(u"C:\\\U0001F600.sldprt"),
              Stored(u"C:\\" + std::u16string(300, u'x') + u".sldprt")})}});
  EXPECT_EQ(References(editor),
            (Paths{"C:\\a.SLDPRT", "\\\\server\\\u00E4\\b.sldasm",
                   "C:\\\U0001F600.sldprt",
                   "C:\\" + std::string(300, 'x') + ".sldprt"}));
}

TEST(ReferenceEditorTest, ReplacesHeaderAndRecordsReplacement) {
  auto editor = MakeEditor(TwoParts());
  const auto replaced =
      ReplaceReference(editor, "c:\\OLD\\b\u00F6.SLDPRT",
                       "D:\\neu\\Gr\u00F6\u00DFe \U0001F600.SLDPRT");
  ASSERT_TRUE(replaced.ok()) << replaced.error();
  EXPECT_TRUE(replaced.value());
  const Bytes added = Stored(u"D:\\neu\\Gr\u00F6\u00DFe \U0001F600.SLDPRT");
  EXPECT_EQ(Read(editor, "Header2"), Join({kNoise, Stored(u"C:\\old\\a.SLDPRT"),
                                           kNoise, kStem, added, kNoise}));
  EXPECT_EQ(Read(editor, kReplacements),
            Join({{1, 0, 0, 0}, Stored(u"C:\\old\\B\u00D6.sldprt"), added}));
  EXPECT_FALSE(editor.Contains(kTree));
}

TEST(ReferenceEditorTest, KeepsAndChainsEarlierReplacements) {
  const Bytes other = Stored(u"C:\\" + std::u16string(300, u'x') + u".sldprt");
  auto streams = TwoParts();
  streams.push_back({kReplacements, Join({{2, 0, 0, 0},
                                          other,
                                          other,
                                          Stored(u"C:\\first\\a.SLDPRT"),
                                          Stored(u"C:\\old\\A.SLDPRT")})});
  auto editor = MakeEditor(streams);
  ASSERT_TRUE(
      ReplaceReference(editor, "C:\\old\\a.SLDPRT", "C:\\x.sldprt").value());
  ASSERT_TRUE(ReplaceReference(editor, "C:\\x.sldprt", "C:\\y.sldprt").value());
  EXPECT_EQ(Read(editor, kReplacements), Join({{2, 0, 0, 0},
                                               other,
                                               other,
                                               Stored(u"C:\\first\\a.SLDPRT"),
                                               Stored(u"C:\\y.sldprt")}));
  EXPECT_EQ(References(editor),
            (Paths{"C:\\y.sldprt", "C:\\old\\B\u00D6.sldprt"}));
}

TEST(ReferenceEditorTest, UpdatesXmlStreams) {
  auto streams = TwoParts();
  streams.push_back(
      {kTree,
       ToBytes("<h><swFile id=\"1\" swPath=\"C:\\else&amp;\\A.SLDPRT\"/>"
               "<swFile swPath=\"C:\\old\\ba.SLDPRT\"/><swFile id=\"2\"/>"
               "<swX swPath=\"C:\\old\\a.SLDPRT\"/></h>")});
  streams.push_back(
      {kKeywords,
       ToBytes("\x86<K><View id=\"1\">a.sldprt</View>"
               "<View id=\"2\"/><View id=\"3\">b.sldprt</View></K>")});
  auto editor = MakeEditor(streams);
  ASSERT_TRUE(
      ReplaceReference(editor, "a.sldprt", "C:\\R&D\\new.sldprt").value());
  EXPECT_EQ(Read(editor, kTree),
            ToBytes("<h><swFile id=\"1\" swPath=\"C:\\R&amp;D\\new.sldprt\"/>"
                    "<swFile swPath=\"C:\\old\\ba.SLDPRT\"/><swFile id=\"2\"/>"
                    "<swX swPath=\"C:\\old\\a.SLDPRT\"/></h>"));
  EXPECT_EQ(Read(editor, kKeywords),
            ToBytes("\x86<K><View id=\"1\">new.sldprt</View>"
                    "<View id=\"2\"/><View id=\"3\">b.sldprt</View></K>"));
}

TEST(ReferenceEditorTest, DistinguishesFoldersOfEqualFileNames) {
  auto editor = MakeEditor(
      {{"Header2",
        Join({Stored(u"C:\\1\\a.sldprt"), Stored(u"C:\\2\\a.sldprt")})},
       {kTree, ToBytes("<swFile swPath=\"C:\\1\\a.sldprt\"/>"
                       "<swFile swPath=\"C:\\2\\a.sldprt\"/>")}});
  EXPECT_FALSE(
      ReplaceReference(editor, "C:\\3\\a.sldprt", "C:\\b.sldprt").ok());
  ASSERT_TRUE(
      ReplaceReference(editor, "C:\\2\\a.sldprt", "C:\\b.sldprt").value());
  EXPECT_EQ(References(editor), (Paths{"C:\\1\\a.sldprt", "C:\\b.sldprt"}));
  EXPECT_EQ(Read(editor, kTree), ToBytes("<swFile swPath=\"C:\\1\\a.sldprt\"/>"
                                         "<swFile swPath=\"C:\\b.sldprt\"/>"));
}

TEST(ReferenceEditorTest, ReportsUnknownReferences) {
  auto editor = MakeEditor(TwoParts());
  const auto replaced =
      ReplaceReference(editor, "C:\\old\\c.sldprt", "C:\\d.sldprt");
  ASSERT_TRUE(replaced.ok()) << replaced.error();
  EXPECT_FALSE(replaced.value());
  EXPECT_FALSE(editor.Contains(kReplacements));
}

TEST(ReferenceEditorTest, RejectsInvalidPaths) {
  auto editor = MakeEditor(TwoParts());
  const Bytes before = editor.Serialize().value();
  for (const std::string& path :
       {std::string(), std::string("b.sldprt"), std::string("C:b.sldprt"),
        std::string("C:\\.sldprt"), std::string("C:\\b.slddrw"),
        std::string("C:\\b.sldasm"), std::string("C:\\b"),
        std::string("C:\\x:b.sldprt"), std::string("C:\\b?.sldprt"),
        std::string("C:\\b\".sldprt"), std::string("C:\\b/c.sldprt"),
        std::string("C:\\\xFF.sldprt"), std::string("C:\\b\n.sldprt"),
        "C:\\" + std::string(245, 'x') + ".sldprt"})
    EXPECT_FALSE(ReplaceReference(editor, "C:\\old\\a.SLDPRT", path).ok())
        << path;
  EXPECT_EQ(editor.Serialize().value(), before);
  EXPECT_TRUE(ReplaceReference(editor, "C:\\old\\a.SLDPRT",
                               "C:\\" + std::string(244, 'x') + ".sldprt")
                  .value());
}

TEST(ReferenceEditorTest, RejectsDamagedReplacementsWithoutChanges) {
  for (const Bytes& damaged :
       {Bytes{1, 0}, Bytes{1, 0, 0, 0}, Bytes{0, 0, 0, 0, 7},
        Join({{1, 0, 0, 0}, Stored(u"C:\\a.sldprt")})}) {
    auto streams = TwoParts();
    streams.push_back({kReplacements, damaged});
    auto editor = MakeEditor(streams);
    const Bytes before = editor.Serialize().value();
    EXPECT_FALSE(
        ReplaceReference(editor, "C:\\old\\a.SLDPRT", "C:\\b.sldprt").ok());
    EXPECT_EQ(editor.Serialize().value(), before);
  }
}

TEST(ReferenceEditorTest, RequiresHeader) {
  auto editor = MakeEditor({{"Other", {1}}});
  EXPECT_FALSE(ReadReferences(editor).ok());
  EXPECT_FALSE(ReplaceReference(editor, "C:\\a.sldprt", "C:\\b.sldprt").ok());
}

}  // namespace
}  // namespace openswx
