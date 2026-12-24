// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "openswx/third_party_editor.h"

#include <gtest/gtest.h>

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "internal/compound_file.h"
#include "modern_file_builder.h"

namespace openswx {
namespace {

using Bytes = std::vector<uint8_t>;
using Names = std::vector<std::string>;

constexpr const char* kStores = "ThirdPtyStore/ThirdPtySTGStore";

ContainerEditor MakeEditor(const test::Streams& streams = {{"Other", {1}}}) {
  auto parsed = ContainerEditor::Parse(test::MakeModernFile(streams));
  if (!parsed.ok()) throw std::runtime_error(parsed.error());
  return std::move(parsed).value();
}

Bytes Pattern(std::size_t size, int seed) {
  Bytes out(size);
  for (std::size_t i = 0; i < size; ++i)
    out[i] =
        static_cast<uint8_t>(i * 7 + i / 256 + static_cast<std::size_t>(seed));
  return out;
}

Names StoreNames(const ContainerEditor& editor) {
  auto names = ReadThirdPartyStoreNames(editor);
  if (!names.ok()) throw std::runtime_error(names.error());
  return std::move(names).value();
}

ThirdPartyStore Store(const ContainerEditor& editor, std::string_view name) {
  auto store = ReadThirdPartyStore(editor, name);
  if (!store.ok()) throw std::runtime_error(store.error());
  return std::move(store).value();
}

// Saves and reopens the file.
ContainerEditor Reopen(const ContainerEditor& editor) {
  return ContainerEditor::Parse(editor.Serialize().value()).value();
}

TEST(ThirdPartyEditorTest, CreatesNestedStores) {
  auto editor = MakeEditor();
  EXPECT_TRUE(StoreNames(editor).empty());
  // Sizes around the limits of mini sectors, sectors and the mini stream.
  const ThirdPartyStore contents = {
      {"empty", {}},
      {"mini", Pattern(64, 1)},
      {"mini+1", Pattern(65, 2)},
      {"\x05Info", Pattern(3, 3)},
      {"Sub/4095", Pattern(4095, 4)},
      {"Sub/4096", Pattern(4096, 5)},
      {"Sub/Gr\u00F6\u00DFe/4097", Pattern(4097, 6)},
      {"Sub/Empty/", {}},
      {std::string(31, 'x'), Pattern(100000, 7)}};
  const auto added = SetThirdPartyStore(editor, "Test", contents);
  ASSERT_TRUE(added.ok()) << added.error();
  EXPECT_FALSE(added.value());
  editor = Reopen(editor);
  EXPECT_EQ(StoreNames(editor), Names{"Test"});
  EXPECT_EQ(Store(editor, "TEST"), contents);
}

TEST(ThirdPartyEditorTest, KeepsOtherStoresInDirectoryOrder) {
  auto editor = MakeEditor();
  for (const char* name : {"bb", "\u00E4", "A", "ccc", "Z"})
    ASSERT_FALSE(
        SetThirdPartyStore(editor, name, {{name, Pattern(9, 1)}}).value());
  ASSERT_TRUE(SetThirdPartyStore(editor, "BB", {{"new", {2}}}).value());
  EXPECT_EQ(StoreNames(editor), (Names{"A", "Z", "\u00E4", "bb", "ccc"}));
  EXPECT_EQ(Store(editor, "bb"), (ThirdPartyStore{{"new", {2}}}));

  EXPECT_TRUE(RemoveThirdPartyStore(editor, "a").value());
  EXPECT_FALSE(RemoveThirdPartyStore(editor, "a").value());
  EXPECT_EQ(StoreNames(editor), (Names{"Z", "\u00E4", "bb", "ccc"}));
  EXPECT_EQ(Store(editor, "\u00C4"),
            (ThirdPartyStore{{"\u00E4", Pattern(9, 1)}}));
  EXPECT_FALSE(ReadThirdPartyStore(editor, "a").ok());
}

TEST(ThirdPartyEditorTest, StoresManyStreamsAndLargeData) {
  auto editor = MakeEditor();
  ThirdPartyStore contents;
  for (int i = 0; i < 300; ++i)
    contents[std::to_string(i)] = Pattern(static_cast<std::size_t>(i), i);
  // Needs more FAT sectors than the header can list.
  contents["large"] = Pattern(8 << 20, 3);
  ASSERT_TRUE(SetThirdPartyStore(editor, "Test", contents).ok());
  EXPECT_EQ(Store(Reopen(editor), "Test"), contents);
}

TEST(ThirdPartyEditorTest, RejectsInvalidNamesWithoutChanges) {
  auto editor = MakeEditor();
  ASSERT_TRUE(SetThirdPartyStore(editor, "Test", {{"a", {1}}}).ok());
  const Bytes before = editor.Serialize().value();
  for (const std::string& name :
       {std::string(), std::string("a/b"), std::string("a\\b"),
        std::string("a:b"), std::string("a!b"), std::string("a\0b", 3),
        std::string("\u00FF"), std::string("\u4E2D"), std::string("\xFF"),
        std::string(32, 'x')}) {
    EXPECT_FALSE(SetThirdPartyStore(editor, name, {}).ok()) << name;
    EXPECT_FALSE(RemoveThirdPartyStore(editor, name).value()) << name;
    if (name != "a/b")
      EXPECT_FALSE(SetThirdPartyStore(editor, "Test", {{name, {}}}).ok())
          << name;
  }
  for (const ThirdPartyStore& contents :
       {ThirdPartyStore{{"a", {}}, {"A", {}}},
        ThirdPartyStore{{"a", {}}, {"a/b", {}}},
        ThirdPartyStore{{"a/b", {}}, {"A/c", {}}}, ThirdPartyStore{{"a/", {1}}},
        ThirdPartyStore{{"/a", {}}}, ThirdPartyStore{{"a//b", {}}}})
    EXPECT_FALSE(SetThirdPartyStore(editor, "Test", contents).ok());
  EXPECT_EQ(editor.Serialize().value(), before);
}

TEST(ThirdPartyEditorTest, RejectsDamagedStoresWithoutChanges) {
  auto editor = MakeEditor();
  ASSERT_TRUE(
      SetThirdPartyStore(editor, "Test", {{"a", Pattern(5000, 1)}}).ok());
  const Bytes valid = editor.ReadStream(kStores).value();
  std::vector<Bytes> variants = {{}, {1, 2}, Bytes(600)};
  variants.push_back(valid);
  variants.back().pop_back();
  // Magic, version, start of the directory, first FAT sector.
  for (const std::size_t offset : {4, 4 + 26, 4 + 48, 4 + 76}) {
    variants.push_back(valid);
    variants.back()[offset] ^= 0x55;
  }
  for (const Bytes& damaged : variants) {
    auto broken = MakeEditor({{kStores, damaged}});
    const Bytes before = broken.Serialize().value();
    EXPECT_FALSE(ReadThirdPartyStoreNames(broken).ok());
    EXPECT_FALSE(SetThirdPartyStore(broken, "New", {}).ok());
    EXPECT_FALSE(RemoveThirdPartyStore(broken, "Test").ok());
    EXPECT_EQ(broken.Serialize().value(), before);
  }
}

TEST(ThirdPartyEditorTest, KeepsAttributesOfStorages) {
  internal::CompoundEntry root;
  root.is_storage = true;
  internal::CompoundEntry store;
  store.is_storage = true;
  store.name = u"\u4E2D";
  store.class_id[3] = 7;
  store.state_bits[0] = 8;
  store.times[9] = 9;
  root.class_id[15] = 6;
  root.children = {store};
  const auto file = internal::WriteCompoundFile(root);
  ASSERT_TRUE(file);
  Bytes stream;
  test::AppendU32(stream, file->size());
  test::AppendAll(stream, *file);
  auto editor = MakeEditor({{kStores, stream}});
  ASSERT_TRUE(SetThirdPartyStore(editor, "New", {}).ok());
  ASSERT_TRUE(SetThirdPartyStore(editor, "\u4E2D", {{"a", {1}}}).value());
  Bytes edited = editor.ReadStream(kStores).value();
  edited.erase(edited.begin(), edited.begin() + 4);
  const auto read = internal::ReadCompoundFile(edited);
  ASSERT_TRUE(read);
  EXPECT_EQ(read->class_id, root.class_id);
  ASSERT_EQ(read->children.size(), 2u);
  EXPECT_EQ(read->children[0].class_id, store.class_id);
  EXPECT_EQ(read->children[0].state_bits, store.state_bits);
  EXPECT_EQ(read->children[0].times, store.times);
}

}  // namespace
}  // namespace openswx
