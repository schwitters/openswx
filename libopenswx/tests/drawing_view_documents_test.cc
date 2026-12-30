// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_view_documents.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace openswx::internal {
namespace {

using Documents = std::map<uint32_t, std::string>;

enum class ListForm { kPathFirst, kFileObject, kPlainTexts };

/// Writes a stream like Contents/Definition.
class DefinitionWriter {
 public:
  explicit DefinitionWriter(uint32_t first_number = 0x3BC)
      : class_(first_number) {}

  void U16(uint32_t value) {
    data.push_back(static_cast<uint8_t>(value));
    data.push_back(static_cast<uint8_t>(value >> 8u));
  }
  void U32(uint32_t value) {
    U16(value & 0xFFFFu);
    U16(value >> 16u);
  }
  void Text(std::string_view text) {
    data.insert(data.end(), {0xFF, 0xFE, 0xFF, uint8_t(text.size())});
    for (const char character : text) U16(static_cast<uint8_t>(character));
  }
  void Declare(std::string_view name) {
    U16(0xFFFFu);
    U16(1u);
    U16(static_cast<uint32_t>(name.size()));
    data.insert(data.end(), name.begin(), name.end());
  }
  void Number(uint32_t number, bool is_class) {
    if (number < 0x7FFFu) {
      U16(number | (is_class ? 0x8000u : 0u));
    } else {
      U16(0x7FFFu);
      U32(number | (is_class ? 0x80000000u : 0u));
    }
  }

  /// Every document has a path and a name.
  void List(const std::vector<std::pair<std::string, std::string>>& entries,
            ListForm form = ListForm::kPathFirst) {
    Declare("moExtObjectList_c");
    U16(static_cast<uint32_t>(entries.size()));
    const bool has_file_object = form != ListForm::kPathFirst;
    const bool has_text_objects = form != ListForm::kPlainTexts;
    const uint32_t text_class = class_ + (has_file_object ? 4u : 2u);
    bool is_first = true;
    for (const auto& [path, name] : entries) {
      const auto begin = [&](std::string_view class_name, uint32_t number) {
        if (is_first)
          Declare(class_name);
        else
          Number(number, true);
      };
      begin("moExtObject_c", class_);
      if (has_file_object) begin("moObjFileDef_c", class_ + 2u);
      if (has_text_objects) begin("moCStringHandle_c", text_class);
      Text(has_file_object ? name : path);
      if (has_file_object) U32(0x37A2F257u);
      if (has_text_objects) Number(text_class, true);
      Text(has_file_object ? path : name);
      U32(2u);
      Text("");
      data.insert(data.end(), 20u, uint8_t{0});
      is_first = false;
    }
  }

  /// @return Where the name begins.
  std::size_t Named(std::string_view name, uint32_t id) {
    const std::size_t begin = data.size();
    Text(name);
    U32(0u);
    U32(0x40000000u);
    U32(id);
    return begin;
  }
  void Component(std::string_view name, uint32_t id, uint32_t document,
                 uint32_t type = 2u) {
    Named(name, id);
    data.insert(data.end(), 100u, uint8_t{0});
    Text("Description");
    data.insert(data.end(), 100u, uint8_t{0});
    Number(document, false);
    U32(type);
    U32(5u);
    Text("Default");
    data.insert(data.end(), 500u, uint8_t{0});
  }
  std::size_t View(std::string_view name, uint32_t id) {
    const std::size_t begin = Named(name, id);
    data.insert(data.end(), 500u, uint8_t{0});
    return begin;
  }

  std::vector<uint8_t> data;

 private:
  uint32_t class_;
};

const std::vector<std::pair<std::string, std::string>> kDocuments{
    {"C:\\parts\\plate.SLDPRT", "plate"},
    {"C:\\parts\\frame.SLDASM", "frame"},
    {"C:\\parts\\frame.SLDDRW", "drawing"}};

DrawingViewPlacement Placement(std::string_view name, std::size_t offset) {
  DrawingViewPlacement placement;
  placement.name = name;
  placement.name_offset = offset;
  return placement;
}

TEST(ExternalDocumentsTest, NumbersTheObjectsOfAllForms) {
  const auto read = [](ListForm form) {
    DefinitionWriter in(100u);
    in.List(kDocuments, form);
    return ReadExternalDocuments(in.data);
  };
  // Class, object, class of the texts and two texts, then object and two texts.
  EXPECT_EQ(read(ListForm::kPathFirst), (Documents{{101u, "plate.SLDPRT"},
                                                   {105u, "frame.SLDASM"},
                                                   {108u, "frame.SLDDRW"}}));
  EXPECT_EQ(read(ListForm::kFileObject), (Documents{{101u, "plate.SLDPRT"},
                                                    {107u, "frame.SLDASM"},
                                                    {111u, "frame.SLDDRW"}}));
  EXPECT_EQ(read(ListForm::kPlainTexts), (Documents{{101u, "plate.SLDPRT"},
                                                    {104u, "frame.SLDASM"},
                                                    {106u, "frame.SLDDRW"}}));
}

TEST(ExternalDocumentsTest, ReadsLargeNumbers) {
  DefinitionWriter in(0x12345u);
  in.List(kDocuments);
  EXPECT_EQ(ReadExternalDocuments(in.data).at(0x12346u), "plate.SLDPRT");
}

TEST(ExternalDocumentsTest, NameCanBeStoredAlready) {
  DefinitionWriter in(100u);
  in.List({kDocuments[0], kDocuments[1]});
  // An entry whose name is the one of the assembly.
  in.Number(100u, true);
  in.Number(102u, true);
  in.Text("C:\\parts\\frame.SLDDRW");
  in.Number(107u, false);
  in.data[23] = 3u;
  EXPECT_EQ(ReadExternalDocuments(in.data),
            (Documents{{101u, "plate.SLDPRT"},
                       {105u, "frame.SLDASM"},
                       {108u, "frame.SLDDRW"}}));
}

TEST(ExternalDocumentsTest, EmptyWithoutAListOrASecondEntry) {
  EXPECT_TRUE(ReadExternalDocuments({}).empty());
  DefinitionWriter in;
  in.List({kDocuments.front()});
  EXPECT_TRUE(ReadExternalDocuments(in.data).empty());
}

TEST(ViewDocumentsTest, FindsTheComponentByItsId) {
  DefinitionWriter in(100u);
  in.List(kDocuments);
  const auto first = in.View("View1", 50u);
  // That of another view can come first.
  in.Component("frame-2", 63u, 105u, 3u);
  in.Component("plate-1", 48u, 101u);
  const auto second = in.View("View2", 65u);
  const auto other = in.View("View3", 80u);
  const ViewDocuments documents(in.data);
  EXPECT_EQ(documents.FindFile(Placement("View1", first)), "plate.SLDPRT");
  EXPECT_EQ(documents.FindFile(Placement("View2", second)), "frame.SLDASM");
  EXPECT_EQ(documents.FindFile(Placement("View3", other)), "");
  // The offset can be that of the tag before the name.
  EXPECT_EQ(documents.FindFile(Placement("View1", first - 2u)), "plate.SLDPRT");
  EXPECT_EQ(documents.FindFile(Placement("View1", in.data.size())), "");
}

TEST(ViewDocumentsTest, NothingIfTheIdHasSeveralFiles) {
  DefinitionWriter in(100u);
  in.List(kDocuments);
  const auto view = in.View("View1", 50u);
  in.Component("plate-1", 48u, 101u);
  in.Component("frame-1", 48u, 105u, 3u);
  EXPECT_EQ(ViewDocuments(in.data).FindFile(Placement("View1", view)), "");
}

TEST(ViewDocumentsTest, SectionsShowTheCutModel) {
  for (const uint32_t distance : {7u, 9u}) {
    DefinitionWriter in(100u);
    in.List(kDocuments);
    const auto view = in.View("View1", 50u);
    const uint32_t section = 50u - distance;
    in.Named("Section-1", section);
    in.Component("plate-1", section - 2u, 101u);
    EXPECT_EQ(ViewDocuments(in.data).FindFile(Placement("View1", view)),
              "plate.SLDPRT");
  }
}

TEST(ViewDocumentsTest, NameOfASectionTellsTheModelIfItIsUnique) {
  auto entries = kDocuments;
  entries[2].first = "C:\\parts\\other.SLDDRW";
  for (const bool is_unique : {true, false}) {
    if (!is_unique) entries[0].first = "C:\\parts\\Frame.SLDPRT";
    DefinitionWriter in(100u);
    in.List(entries);
    const auto view = in.View("View1", 50u);
    in.Named("frame-SectionAssembly-2-1", 41u);
    in.data.insert(in.data.end(), 500u, uint8_t{0});
    const ViewDocuments documents(in.data);
    const std::string expected = is_unique ? "frame.SLDASM" : "";
    EXPECT_EQ(documents.FindFile(Placement("View1", view)), expected);
    // The placement can have the name of the cut model instead.
    EXPECT_EQ(documents.FindFile(Placement("frame-SectionAssembly-2", 0u)),
              expected);
    EXPECT_EQ(documents.FindFile(Placement("frame-SectionAssembly-3", 0u)), "");
  }
}

TEST(ViewDocumentsTest, DamagedStreams) {
  DefinitionWriter in(100u);
  in.List(kDocuments);
  const auto view = Placement("View1", in.View("View1", 50u));
  in.Component("plate-1", 48u, 101u);
  const std::span<const uint8_t> data(in.data);
  for (std::size_t size = 0; size < data.size(); ++size) {
    const auto file = ViewDocuments(data.first(size)).FindFile(view);
    EXPECT_TRUE(file.empty() || file == "plate.SLDPRT") << size;
  }
  for (std::size_t index = 0; index < in.data.size(); ++index) {
    auto damaged = in.data;
    damaged[index] ^= 0xFFu;
    // A damaged length can make the name longer, up to that of a short text.
    EXPECT_LE(ViewDocuments(damaged).FindFile(view).size(), 3u * 254u);
  }
}

}  // namespace
}  // namespace openswx::internal
