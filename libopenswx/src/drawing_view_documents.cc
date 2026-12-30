// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_view_documents.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>

#include "internal/utf16.h"

// The list of documents:
//
//   moExtObjectList_c, u16 number of entries, entries
//
// An entry is a moExtObject_c. There are three forms:
//
//   path, name, ...
//   moObjFileDef_c, name, u32 time, path, ...
//   the same, but the texts are not objects of their own
//
// Otherwise, each text is a moCStringHandle_c or the number of an earlier one.
//
// MFC numbers all objects in the order in which they begin, and a class that is
// declared takes a number, too. An object after the declaration of class c is
// therefore c + 1. The number of the class is in front of the second entry.
//
// A named object is its name, u32 zero, u32, u32 ID. For the component of a
// view, up to 500 bytes with a description, the box and the place follow, then:
//
//   number of the document, u32 type of the document, u32, configuration
//
// Its ID is that of the view less 2. A section view has the component of the
// cut model instead, less 7 or 9, and that of the whole model is less 2 again.

namespace openswx::internal {
namespace {

constexpr std::size_t kTextHeaderBytes = 4u;
constexpr std::size_t kIdOffset = 8u;  // behind the name

// Views and sections have components with these smaller IDs.
constexpr uint32_t kComponentDistance = 2u;
constexpr std::array<uint32_t, 2> kSectionDistances{7u, 9u};
constexpr std::array<std::string_view, 2> kSectionMarks{"-SectionAssembly-",
                                                        "-SectionPart-"};

bool HasBytes(std::span<const uint8_t> data, std::size_t at,
              std::size_t count) {
  return at <= data.size() && data.size() - at >= count;
}

/// The bytes have to exist.
uint32_t U16At(std::span<const uint8_t> data, std::size_t at) {
  return static_cast<uint32_t>(data[at]) | static_cast<uint32_t>(data[at + 1u])
                                               << 8u;
}
uint32_t U32At(std::span<const uint8_t> data, std::size_t at) {
  return U16At(data, at) | U16At(data, at + 2u) << 16u;
}

struct Text {
  std::string value;
  std::size_t end = 0;
};

bool HasTextMark(std::span<const uint8_t> data, std::size_t at) {
  return HasBytes(data, at, kTextHeaderBytes) && data[at] == 0xFFu &&
         data[at + 1u] == 0xFEu && data[at + 2u] == 0xFFu;
}

std::optional<std::size_t> FindTextEnd(std::span<const uint8_t> data,
                                       std::size_t at) {
  constexpr std::size_t kLongText = 0xFFu;
  if (!HasTextMark(data, at)) return std::nullopt;
  const std::size_t units = data[at + 3u];
  const std::size_t begin = at + kTextHeaderBytes;
  // Longer texts have another header. No path or name in the list is so long.
  if (units == kLongText || !HasBytes(data, begin, 2u * units))
    return std::nullopt;
  return begin + 2u * units;
}

std::optional<Text> ReadText(std::span<const uint8_t> data, std::size_t at) {
  const auto end = FindTextEnd(data, at);
  if (!end) return std::nullopt;
  std::u16string units;
  for (std::size_t unit = at + kTextHeaderBytes; unit < *end; unit += 2u)
    units.push_back(static_cast<char16_t>(U16At(data, unit)));
  return Text{ToUtf8(units), *end};
}

/// What is in front of an object.
struct ObjectTag {
  bool is_class = false;
  /// Of the class, or of an object that is stored already.
  uint32_t number = 0;
  std::size_t end = 0;
};

std::optional<ObjectTag> ReadTag(std::span<const uint8_t> data,
                                 std::size_t at) {
  constexpr uint32_t kBigTag = 0x7FFFu, kNewClass = 0xFFFFu;
  if (!HasBytes(data, at, 2u)) return std::nullopt;
  const uint32_t tag = U16At(data, at);
  if (tag == kNewClass) return std::nullopt;
  if (tag != kBigTag)
    return ObjectTag{(tag & 0x8000u) != 0u, tag & 0x7FFFu, at + 2u};
  if (!HasBytes(data, at, 6u)) return std::nullopt;
  const uint32_t big = U32At(data, at + 2u);
  return ObjectTag{(big & 0x80000000u) != 0u, big & 0x7FFFFFFFu, at + 6u};
}

/// @return The position behind the declaration of the class.
std::optional<std::size_t> SkipDeclaration(std::span<const uint8_t> data,
                                           std::size_t at,
                                           std::string_view name) {
  constexpr std::size_t kHeaderBytes = 6u;
  if (!HasBytes(data, at, kHeaderBytes + name.size()) ||
      U16At(data, at) != 0xFFFFu || U16At(data, at + 4u) != name.size() ||
      !std::equal(name.begin(), name.end(),
                  data.begin() + static_cast<std::ptrdiff_t>(at) + 6,
                  [](char left, uint8_t right) {
                    return static_cast<uint8_t>(left) == right;
                  }))
    return std::nullopt;
  return at + kHeaderBytes + name.size();
}

std::string FileName(std::string_view path) {
  const auto separator = path.find_last_of("/\\");
  return std::string(
      separator == std::string_view::npos ? path : path.substr(separator + 1u));
}

/// Reads the entries of the list one after another.
class DocumentListReader {
 public:
  explicit DocumentListReader(std::span<const uint8_t> data) : data_(data) {}

  std::map<uint32_t, std::string> Read() {
    std::map<uint32_t, std::string> result;
    auto at = ReadStart();
    if (!at || !FindClass(*at)) return result;
    uint32_t object = class_ + 1u;
    for (uint32_t entry = 0u; at && entry < count_; ++entry) {
      if (entry > 0u) at = FindEntry(*at);
      if (at) at = ReadEntry(*at, entry == 0u, object, result);
    }
    return result;
  }

 private:
  /// @return The position of the first text.
  std::optional<std::size_t> ReadStart() {
    constexpr std::string_view kList = "moExtObjectList_c";
    const auto list = std::search(data_.begin(), data_.end(), kList.begin(),
                                  kList.end(), [](uint8_t left, char right) {
                                    return left == static_cast<uint8_t>(right);
                                  });
    if (list == data_.end()) return std::nullopt;
    const std::size_t count_at =
        static_cast<std::size_t>(list - data_.begin()) + kList.size();
    if (!HasBytes(data_, count_at, 2u)) return std::nullopt;
    count_ = U16At(data_, count_at);
    auto at = SkipDeclaration(data_, count_at + 2u, "moExtObject_c");
    if (!at) return std::nullopt;
    if (const auto next = SkipDeclaration(data_, *at, "moObjFileDef_c")) {
      has_file_object_ = true;
      at = next;
    }
    if (const auto next = SkipDeclaration(data_, *at, "moCStringHandle_c")) {
      has_text_objects_ = declares_text_ = true;
      return next;
    }
    if (HasTextMark(data_, *at)) return at;
    const auto tag = ReadTag(data_, *at);
    if (!tag || !tag->is_class) return std::nullopt;
    has_text_objects_ = true;
    text_class_ = tag->number;
    return tag->end;
  }

  /// Whether the tags of an entry with this class are at `at`.
  /// @return The position of its first text.
  std::optional<std::size_t> SkipTags(std::size_t at, uint32_t number) const {
    const auto skip = [&](uint32_t expected) {
      const auto tag = ReadTag(data_, at);
      if (!tag || !tag->is_class || tag->number != expected) return false;
      at = tag->end;
      return true;
    };
    const uint32_t file_class = number + 2u;
    const uint32_t declared_text = has_file_object_ ? number + 4u : number + 2u;
    if (!skip(number) || (has_file_object_ && !skip(file_class)) ||
        (has_text_objects_ &&
         !skip(declares_text_ ? declared_text : text_class_)))
      return std::nullopt;
    // Each document has a name.
    if (!HasTextMark(data_, at) || data_[at + 3u] == 0u) return std::nullopt;
    return at;
  }

  /// Finds the class in front of the second entry. Every drawing has one,
  /// because the list contains the drawing itself.
  bool FindClass(std::size_t at) {
    const std::size_t end = std::min(data_.size(), at + kMaxEntryBytes);
    for (; at < end; ++at) {
      const auto tag = ReadTag(data_, at);
      if (!tag || !tag->is_class || !SkipTags(at, tag->number)) continue;
      class_ = tag->number;
      if (declares_text_) text_class_ = class_ + (has_file_object_ ? 4u : 2u);
      return true;
    }
    return false;
  }

  std::optional<std::size_t> FindEntry(std::size_t at) const {
    const std::size_t end = std::min(data_.size(), at + kMaxEntryBytes);
    for (; at < end; ++at)
      if (const auto text = SkipTags(at, class_)) return text;
    return std::nullopt;
  }

  /// Reads the texts and adds the document.
  ///
  /// @param object The number of the entry. Is set to that of the next one.
  /// @return The position behind the texts.
  std::optional<std::size_t> ReadEntry(
      std::size_t at, bool is_first, uint32_t& object,
      std::map<uint32_t, std::string>& result) const {
    constexpr std::size_t kTimeBytes = 4u;
    // The first entry declares the classes.
    uint32_t objects = 1u;
    if (has_file_object_) objects += is_first ? 2u : 1u;
    if (has_text_objects_) objects += is_first && declares_text_ ? 2u : 1u;
    const auto first = ReadText(data_, at);
    if (!first) return std::nullopt;
    at = first->end + (has_file_object_ ? kTimeBytes : 0u);
    if (has_text_objects_) {
      const auto tag = ReadTag(data_, at);
      if (!tag || (tag->is_class && tag->number != text_class_))
        return std::nullopt;
      at = tag->end;
      if (tag->is_class) {
        ++objects;
      } else {
        // The second text is stored already.
        if (!has_file_object_) result.emplace(object, FileName(first->value));
        object += objects;
        return at;
      }
    }
    const auto second = ReadText(data_, at);
    if (!second) return std::nullopt;
    result.emplace(object,
                   FileName(has_file_object_ ? second->value : first->value));
    object += objects;
    return second->end;
  }

  static constexpr std::size_t kMaxEntryBytes = 1500u;

  std::span<const uint8_t> data_;
  uint32_t count_ = 0;
  uint32_t class_ = 0;
  uint32_t text_class_ = 0;
  bool has_file_object_ = false;
  bool has_text_objects_ = false;
  bool declares_text_ = false;
};

/// The ID of the object with the name that ends at `name_end`.
std::optional<uint32_t> ReadId(std::span<const uint8_t> data,
                               std::size_t name_end) {
  if (!HasBytes(data, name_end, kIdOffset + 4u) || U32At(data, name_end) != 0u)
    return std::nullopt;
  return U32At(data, name_end + kIdOffset);
}

/// The number of the document in the component with the name that ends at
/// `name_end`.
std::optional<uint32_t> FindDocument(
    std::span<const uint8_t> data, std::size_t name_end,
    const std::map<uint32_t, std::string>& documents) {
  constexpr std::size_t kMaxFieldsBytes = 500u;
  constexpr uint32_t kPart = 2u, kAssembly = 3u;
  const std::size_t end = std::min(data.size(), name_end + kMaxFieldsBytes);
  for (std::size_t at = name_end + kIdOffset + 4u; at < end; ++at) {
    const auto tag = ReadTag(data, at);
    if (!tag || tag->is_class || !documents.contains(tag->number) ||
        !HasBytes(data, tag->end, 8u))
      continue;
    const uint32_t type = U32At(data, tag->end);
    if ((type == kPart || type == kAssembly) &&
        HasTextMark(data, tag->end + 8u))
      return tag->number;
  }
  return std::nullopt;
}

/// @return The name of the model in "part-SectionPart-1-1", or nothing.
std::string_view CutModel(std::string_view name) {
  for (const std::string_view mark : kSectionMarks)
    if (const auto at = name.rfind(mark); at != std::string_view::npos)
      return name.substr(0u, at);
  return {};
}

std::string LowerCase(std::string_view text) {
  std::string result(text);
  std::ranges::transform(result, result.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return result;
}

}  // namespace

std::map<uint32_t, std::string> ReadExternalDocuments(
    std::span<const uint8_t> definition) {
  return DocumentListReader(definition).Read();
}

ViewDocuments::ViewDocuments(std::span<const uint8_t> definition)
    : definition_(definition), documents_(ReadExternalDocuments(definition)) {
  if (!documents_.empty()) ReadComponents();
}

void ViewDocuments::ReadComponents() {
  for (std::size_t at = 0u; at < definition_.size(); ++at) {
    if (definition_[at] != 0xFFu) continue;
    const auto end = FindTextEnd(definition_, at);
    if (!end) continue;
    const auto id = ReadId(definition_, *end);
    if (!id) continue;
    // A cut model is not in a file. The fields behind it can be those of the
    // next component.
    if (auto name = ReadText(definition_, at);
        name && name->value.find("Section") != std::string::npos) {
      sections_.push_back({*id, std::move(name->value)});
      continue;
    }
    const auto number = FindDocument(definition_, *end, documents_);
    if (!number) continue;
    const std::string& file = documents_.at(*number);
    const auto [known, is_new] = components_.try_emplace(*id, file);
    if (!is_new && known->second != file) known->second.reset();
  }
}

std::string ViewDocuments::FileOfComponent(uint32_t id) const {
  const auto found = components_.find(id);
  return found == components_.end() ? std::string()
                                    : found->second.value_or(std::string());
}

std::string ViewDocuments::FileOfSection(const Section& section) const {
  if (section.id > kComponentDistance)
    if (auto file = FileOfComponent(section.id - kComponentDistance);
        !file.empty())
      return file;
  const std::string model = LowerCase(CutModel(section.name));
  if (model.empty()) return {};
  // A part and an assembly can have the same name.
  std::set<std::string> files;
  for (const auto& [number, file] : documents_)
    if (LowerCase(file.substr(0u, file.rfind('.'))) == model)
      files.insert(file);
  return files.size() == 1u ? *files.begin() : std::string();
}

std::string ViewDocuments::FindFile(
    const DrawingViewPlacement& placement) const {
  std::set<std::string> files;
  if (!CutModel(placement.name).empty()) {
    // The placement has the name of the cut model, and its component has a
    // number behind it.
    for (const Section& section : sections_)
      if (section.name.starts_with(placement.name + "-"))
        files.insert(FileOfSection(section));
    return files.size() == 1u ? *files.begin() : std::string();
  }
  const auto name = static_cast<std::size_t>(placement.name_offset);
  auto name_end = FindTextEnd(definition_, name);
  // In some versions, a tag precedes the name.
  if (!name_end) name_end = FindTextEnd(definition_, name + 2u);
  const auto id = name_end ? ReadId(definition_, *name_end) : std::nullopt;
  if (!id || *id <= kSectionDistances.back()) return {};
  if (auto file = FileOfComponent(*id - kComponentDistance); !file.empty())
    return file;
  for (const Section& section : sections_)
    if (std::ranges::find(kSectionDistances, *id - section.id) !=
        kSectionDistances.end())
      files.insert(FileOfSection(section));
  return files.size() == 1u ? *files.begin() : std::string();
}

}  // namespace openswx::internal
