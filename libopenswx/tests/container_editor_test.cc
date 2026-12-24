// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "openswx/container_editor.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "openswx/container.h"
#include "test_helpers.h"

namespace openswx {
namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
using Streams = std::vector<std::pair<std::string, Bytes>>;

Bytes ToBytes(std::string_view text) { return {text.begin(), text.end()}; }

void AppendU16(Bytes& out, std::size_t value) {
  out.push_back(static_cast<uint8_t>(value));
  out.push_back(static_cast<uint8_t>(value >> 8));
}
void AppendU32(Bytes& out, std::size_t value) {
  test::AppendU32Le(&out, static_cast<uint32_t>(value));
}
void AppendAll(Bytes& out, const Bytes& bytes) {
  out.insert(out.end(), bytes.begin(), bytes.end());
}

// Builds a complete file with decoys in all places where SolidWorks adds them.
Bytes MakeFile(const Streams& streams) {
  constexpr uint32_t kTime = 0x35004100;
  Bytes file = {1, 2, 3, 4, 0, 0, 0, 4};
  Bytes directory;
  for (const auto& [name, contents] : streams) {
    const Bytes compressed = test::DeflateRaw(contents);
    Bytes encoded;
    for (const char c : name)
      encoded.push_back(static_cast<uint8_t>((c << 4) | ((c >> 4) & 15)));
    Bytes fields;
    test::AppendModernMarker(&fields);
    AppendU32(fields, kTime);
    AppendU32(fields, crc32(0, contents.data(),
                            static_cast<uInt>(contents.size())));
    AppendU32(fields, compressed.size());
    AppendU32(fields, contents.size());
    AppendU16(fields, name.size());
    AppendU16(fields, 0);

    // Decoy record: a header without payload, surrounded by noise.
    AppendAll(file, {0xD1, 0xD2, 0xD3, 0xD4});
    test::AppendModernMarker(&file);
    for (const std::size_t value : {std::size_t{7}, std::size_t{200},
                                    std::size_t{50}, std::size_t{100},
                                    name.size()})
      AppendU32(file, value);
    AppendAll(file, encoded);
    AppendAll(file, {0xEE, 0xEF});

    const std::size_t offset = file.size() - 8;
    AppendAll(file, {0xA1, 0xA2, 0xA3, 0xA4});
    AppendAll(file, fields);
    AppendAll(file, encoded);
    AppendAll(file, compressed);

    AppendAll(directory, {0xB1, 0xB2, 0xB3, 0xB4, 0, 0});
    AppendAll(directory, fields);
    directory.insert(directory.end(), 10, 0);
    AppendU32(directory, offset);
    AppendAll(directory, encoded);
  }
  AppendAll(directory, {9, 8, 7, 6, 5});  // noise behind the real entries
  const std::size_t offset = file.size() - 8;
  AppendAll(file, directory);
  const auto append_end = [&](uint8_t signature, std::size_t size,
                              std::size_t start) {
    file.insert(file.end(), 4, signature);
    AppendU32(file, 0);
    AppendU16(file, streams.size());
    AppendU16(file, streams.size());
    AppendU32(file, size);
    AppendU32(file, start);
    AppendU16(file, 0);
  };
  append_end(0xC1, directory.size(), offset);
  AppendAll(file, {0x55, 0x56});
  append_end(0xC2, 65, 215);  // decoy
  return file;
}

Bytes DefaultFile() {
  return MakeFile({{"First", ToBytes("one")},
                   {"Dir/Second", ToBytes(std::string(500, 'x'))},
                   {"Empty", {}}});
}

ContainerEditor MustParse(Bytes data) {
  auto editor = ContainerEditor::Parse(std::move(data));
  if (!editor.ok()) throw std::runtime_error(editor.error());
  return std::move(editor).value();
}

Bytes MustSerialize(const ContainerEditor& editor) {
  auto data = editor.Serialize();
  if (!data.ok()) throw std::runtime_error(data.error());
  return std::move(data).value();
}

// Reads a file with the independent, marker-based reader.
Streams Inspect(const Bytes& data) {
  const auto inspection = InspectContainer(std::span<const uint8_t>(data));
  if (!inspection.ok()) throw std::runtime_error(inspection.error());
  Streams streams;
  for (const auto& stream : inspection.value().streams)
    streams.emplace_back(stream.name, stream.decoded_data);
  return streams;
}

TEST(ContainerEditorTest, KeepsUneditedFilesIdentical) {
  const Bytes file = DefaultFile();
  auto editor = MustParse(file);
  EXPECT_EQ(MustSerialize(editor), file);
  EXPECT_EQ(editor.stream_names(),
            (std::vector<std::string>{"First", "Dir/Second", "Empty"}));

  // Writing back the same contents reproduces the same bytes.
  for (const auto& name : editor.stream_names()) {
    const auto contents = editor.ReadStream(name);
    ASSERT_TRUE(contents.ok()) << contents.error();
    const auto replaced = editor.SetStream(name, contents.value());
    ASSERT_TRUE(replaced.ok());
    EXPECT_TRUE(replaced.value());
  }
  EXPECT_EQ(MustSerialize(editor), file);
}

TEST(ContainerEditorTest, ReplacesAddsAndRemovesStreams) {
  auto editor = MustParse(DefaultFile());
  const Bytes longer = ToBytes(std::string(3000, 'a') + "end");
  ASSERT_TRUE(editor.SetStream("First", longer).ok());
  const auto added = editor.SetStream("New/Stream", ToBytes("new"));
  ASSERT_TRUE(added.ok());
  EXPECT_FALSE(added.value());
  EXPECT_TRUE(editor.RemoveStream("Dir/Second"));
  EXPECT_FALSE(editor.RemoveStream("Dir/Second"));
  EXPECT_FALSE(editor.Contains("Dir/Second"));
  EXPECT_FALSE(editor.ReadStream("Dir/Second").ok());

  const Streams expected = {
      {"First", longer}, {"Empty", {}}, {"New/Stream", ToBytes("new")}};
  const Bytes file = MustSerialize(editor);
  EXPECT_EQ(Inspect(file), expected);

  // The directory leads to the same result, also after further edits.
  auto reopened = MustParse(file);
  EXPECT_EQ(MustSerialize(reopened), file);
  for (const auto& [name, contents] : expected) {
    const auto stream = reopened.ReadStream(name);
    ASSERT_TRUE(stream.ok()) << stream.error();
    EXPECT_EQ(stream.value(), contents);
  }
  ASSERT_TRUE(reopened.SetStream("First", ToBytes("one")).ok());
  ASSERT_TRUE(reopened.RemoveStream("New/Stream"));
  EXPECT_EQ(Inspect(MustSerialize(reopened)),
            (Streams{{"First", ToBytes("one")}, {"Empty", {}}}));
}

TEST(ContainerEditorTest, RestoresRemovedStreams) {
  auto editor = MustParse(DefaultFile());
  ASSERT_TRUE(editor.RemoveStream("Empty"));
  const auto result = editor.SetStream("Empty", ToBytes("again"));
  ASSERT_TRUE(result.ok());
  EXPECT_FALSE(result.value());
  EXPECT_EQ(Inspect(MustSerialize(editor)).back(),
            (std::pair<std::string, Bytes>{"Empty", ToBytes("again")}));
}

TEST(ContainerEditorTest, KeepsDecoysAndTrailer) {
  const Bytes file = DefaultFile();
  auto editor = MustParse(file);
  ASSERT_TRUE(editor.SetStream("First", ToBytes("changed")).ok());
  const Bytes edited = MustSerialize(editor);
  // Noise behind the end record, and the decoy in front of the first stream.
  EXPECT_TRUE(std::equal(file.end() - 24, file.end(), edited.end() - 24));
  EXPECT_TRUE(std::equal(file.begin(), file.begin() + 45, edited.begin()));
}

TEST(ContainerEditorTest, RejectsInvalidInput) {
  EXPECT_FALSE(ContainerEditor::Parse({}).ok());
  EXPECT_FALSE(ContainerEditor::Parse({0x50, 0x4B, 3, 4}).ok());
  EXPECT_FALSE(
      ContainerEditor::Parse({0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1})
          .ok());
  // Streams without a directory.
  EXPECT_FALSE(
      ContainerEditor::Parse(test::MakeModernChunkFile("A", ToBytes("a"))).ok());
  const Bytes file = DefaultFile();
  for (std::size_t size = 0; size + 24 < file.size(); ++size)
    EXPECT_FALSE(
        ContainerEditor::Parse(Bytes(file.begin(), file.begin() + size)).ok())
        << size;
  EXPECT_FALSE(
      ContainerEditor::Parse(MakeFile({{"A", {}}, {"A", {}}})).ok());

  auto editor = MustParse(file);
  EXPECT_FALSE(editor.SetStream("", {}).ok());
  EXPECT_FALSE(editor.SetStream("a\nb", {}).ok());
  EXPECT_FALSE(editor.SetStream(std::string(500, 'n'), {}).ok());
  EXPECT_EQ(MustSerialize(editor), file);
  for (const auto& name : editor.stream_names())
    EXPECT_TRUE(editor.RemoveStream(name));
  EXPECT_FALSE(editor.Serialize().ok());
}

TEST(ContainerEditorTest, ReportsDamagedStreams) {
  Bytes file = DefaultFile();
  const Bytes compressed = test::DeflateRaw(ToBytes("one"));
  const auto at = std::search(file.begin(), file.end(), compressed.begin(),
                              compressed.end());
  ASSERT_NE(at, file.end());
  at[1] ^= 0x10;
  const auto editor = MustParse(file);
  EXPECT_FALSE(editor.ReadStream("First").ok());
  EXPECT_TRUE(editor.ReadStream("Dir/Second").ok());
  EXPECT_EQ(MustSerialize(editor), file);
}

class ContainerEditorFileTest : public testing::Test {
 protected:
  void SetUp() override {
    root_ = fs::path(testing::TempDir()) /
            ("openswx-editor-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root_);
  }
  void TearDown() override {
    std::error_code error;
    fs::remove_all(root_, error);
  }
  static void Write(const fs::path& path, const Bytes& data) {
    std::ofstream(path, std::ios::binary)
        .write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
  }
  static Bytes Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
  }
  [[nodiscard]] std::size_t FileCount() const {
    return static_cast<std::size_t>(
        std::distance(fs::directory_iterator(root_), {}));
  }
  fs::path root_;
};

TEST_F(ContainerEditorFileTest, ReplacesFiles) {
  const fs::path path = root_ / "part.SLDPRT";
  Write(path, DefaultFile());
  fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write);
  auto editor = ContainerEditor::Open(path);
  ASSERT_TRUE(editor.ok()) << editor.error();
  auto edited = std::move(editor).value();
  ASSERT_TRUE(edited.SetStream("First", ToBytes("two")).ok());
  const auto saved = edited.Save(path);
  ASSERT_TRUE(saved.ok()) << saved.error();
  EXPECT_EQ(Read(path), MustSerialize(edited));
  EXPECT_EQ(saved.value(), fs::file_size(path));
  EXPECT_EQ(FileCount(), 1u);

  const fs::path copy = root_ / "copy.SLDPRT";
  const auto created = edited.Save(copy);
  ASSERT_TRUE(created.ok()) << created.error();
  EXPECT_EQ(Read(copy), Read(path));
#ifndef _WIN32
  EXPECT_EQ(fs::status(path).permissions(),
            fs::perms::owner_read | fs::perms::owner_write);
  const fs::path link = root_ / "link.SLDPRT";
  fs::create_symlink(path, link);
  ASSERT_TRUE(edited.SetStream("First", ToBytes("three")).ok());
  ASSERT_TRUE(edited.Save(link).ok());
  EXPECT_TRUE(fs::is_symlink(link));
  EXPECT_EQ(Read(path), MustSerialize(edited));
#endif
}

TEST_F(ContainerEditorFileTest, LeavesTargetUntouchedOnFailure) {
  auto editor = MustParse(DefaultFile());
  EXPECT_FALSE(editor.Save(root_ / "missing" / "part.SLDPRT").ok());
  EXPECT_FALSE(editor.Save(root_).ok());

  const fs::path path = root_ / "part.SLDPRT";
  Write(path, ToBytes("original"));
  for (const auto& name : editor.stream_names()) editor.RemoveStream(name);
  EXPECT_FALSE(editor.Save(path).ok());
  EXPECT_EQ(Read(path), ToBytes("original"));
  EXPECT_EQ(FileCount(), 1u);
}

}  // namespace
}  // namespace openswx
