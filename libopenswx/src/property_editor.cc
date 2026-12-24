// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "openswx/property_editor.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <span>
#include <type_traits>
#include <utility>

#include <pugixml.hpp>

#include "internal/typed_property.h"
#include "internal/xml_readers.h"

namespace openswx {

// SolidWorks stores the properties of the file and of each configuration in one
// XML stream each:
//
//   <propertySection name="UserDefinedProperties">
//     <property name="Mass" pid="4"><vt:lpstr>0.10</vt:lpstr>
//       <FPVals>..</FPVals></property>
//     <property name="" pid="16777220"><vt:lpstr>formula</vt:lpstr></property>
//     <propertyNameDictionaryElement name="Mass" pid="4">
//       </propertyNameDictionaryElement>
//
// <FPVals> repeats the value for display. Document Manager ignores properties
// without a dictionary element. Edits replace, insert or remove whole elements
// in the text, so that everything else keeps its exact form.

namespace {

constexpr std::string_view kProperty = "property";
constexpr std::string_view kDictionary = "propertyNameDictionaryElement";
constexpr uint32_t kFirstId = 3;  // as assigned by SolidWorks

struct Element {
  std::size_t begin{};
  std::size_t end{};
  bool dictionary{};
  std::string name;
  uint32_t id{};
};

// Returns the elements of the user-defined section, or std::nullopt if the
// stream is not structured as expected.
std::optional<std::vector<Element>> FindElements(std::string_view xml) {
  // Without comments and CDATA, an end tag in the text is always a real one.
  if (xml.find("<!") != std::string_view::npos) return std::nullopt;
  pugi::xml_document document;
  if (!document.load_buffer(xml.data(), xml.size(), pugi::parse_default,
                            pugi::encoding_utf8))
    return std::nullopt;

  pugi::xml_node section;
  for (const pugi::xml_node node :
       document.document_element().children("propertySection")) {
    if (std::string_view(node.attribute("name").as_string()) !=
        "UserDefinedProperties")
      continue;
    if (section) return std::nullopt;
    section = node;
  }
  std::vector<Element> elements;
  for (const pugi::xml_node node : section.children()) {
    const std::string_view tag = node.name();
    const auto offset = node.offset_debug();  // of the tag name
    if ((tag != kProperty && tag != kDictionary) || offset < 1)
      return std::nullopt;
    Element element;
    element.begin = static_cast<std::size_t>(offset) - 1;
    if (!elements.empty() && element.begin < elements.back().end)
      return std::nullopt;
    const std::string end_tag = "</" + std::string(tag) + ">";
    element.end = xml.find(end_tag, element.begin);
    if (element.end == std::string_view::npos) return std::nullopt;
    element.end += end_tag.size();
    element.dictionary = tag == kDictionary;
    element.name = node.attribute("name").as_string();
    element.id = node.attribute("pid").as_uint();
    if (!element.name.empty() &&
        (element.id == 0 || element.id >= internal::kExpressionIdOffset))
      return std::nullopt;
    elements.push_back(std::move(element));
  }
  if (elements.empty()) return std::nullopt;
  return elements;
}

// Converts ASCII and Latin-1 letters to lower case.
std::string FoldCase(std::string_view text) {
  std::string folded(text);
  for (std::size_t i = 0; i < folded.size(); ++i) {
    const auto byte = static_cast<uint8_t>(folded[i]);
    const bool latin1 = i > 0 && static_cast<uint8_t>(folded[i - 1]) == 0xC3 &&
                        byte >= 0x80 && byte <= 0x9E && byte != 0x97;
    if ((byte >= 'A' && byte <= 'Z') || latin1)
      folded[i] = static_cast<char>(byte + 0x20);
  }
  return folded;
}

// Returns the property with this name, preferring the exact spelling.
const Element* FindProperty(const std::vector<Element>& elements,
                            std::string_view name) {
  if (name.empty()) return nullptr;
  const Element* match = nullptr;
  const std::string folded = FoldCase(name);
  for (const Element& element : elements) {
    if (element.dictionary) continue;
    if (element.name == name) return &element;
    if (!match && FoldCase(element.name) == folded) match = &element;
  }
  return match;
}

// Returns true for valid UTF-8 without characters that XML 1.0 excludes.
bool IsXmlText(std::string_view text) {
  for (std::size_t i = 0; i < text.size();) {
    const auto lead = static_cast<uint8_t>(text[i++]);
    if (lead < 0x80) {
      if (lead < 0x20 && lead != '\t' && lead != '\n' && lead != '\r')
        return false;
      continue;
    }
    const int extra = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : 1;
    if (lead < 0xC2 || lead > 0xF4) return false;
    uint32_t code = lead & (0x3Fu >> extra);
    for (int k = 0; k < extra; ++k, ++i) {
      if (i == text.size()) return false;
      const auto next = static_cast<uint8_t>(text[i]);
      if ((next & 0xC0) != 0x80) return false;
      code = code << 6 | (next & 0x3Fu);
    }
    if (extra == 2 && code < 0x800) return false;
    if (extra == 3 && (code < 0x10000 || code > 0x10FFFF)) return false;
    if (code >= 0xD800 && code <= 0xDFFF) return false;
    if (code == 0xFFFE || code == 0xFFFF) return false;
  }
  return true;
}

std::string Escape(std::string_view text, bool attribute) {
  std::string escaped;
  for (const char c : text) {
    if (c == '&') escaped += "&amp;";
    else if (c == '<') escaped += "&lt;";
    else if (c == '>') escaped += "&gt;";
    else if (c == '"' && attribute) escaped += "&quot;";
    else escaped += c;
  }
  return escaped;
}

struct Encoded {
  std::string_view type;  // variant type without the "vt:" prefix
  int type_id{};          // swCustomInfoType_e, as SolidWorks 2025 writes it
  std::string text;
};

// Returns std::nullopt if the value cannot be stored.
std::optional<Encoded> Encode(const NewPropertyValue& value) {
  return std::visit(
      [](const auto& v) -> std::optional<Encoded> {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, std::string>) {
          if (!IsXmlText(v)) return std::nullopt;
          return Encoded{"lpstr", 30, v};
        } else if constexpr (std::is_same_v<T, bool>) {
          return Encoded{"bool", 11, v ? "Yes" : "No"};
        } else if constexpr (std::is_same_v<T, int32_t>) {
          return Encoded{"i4", 3, std::to_string(v)};
        } else if constexpr (std::is_same_v<T, double>) {
          if (!std::isfinite(v)) return std::nullopt;
          std::array<char, 32> buffer{};
          const auto result =
              std::to_chars(buffer.data(), buffer.data() + buffer.size(), v);
          return Encoded{"r8", 3, std::string(buffer.data(), result.ptr)};
        } else {
          const int year = static_cast<int>(v.year());
          if (!v.ok() || year < 1601 || year > 9999) return std::nullopt;
          // Around noon, so that the day is the same in nearly all time zones.
          std::array<char, 32> buffer{};
          std::snprintf(buffer.data(), buffer.size(),
                        "%04d-%02u-%02uT11:00:00Z", year,
                        static_cast<unsigned>(v.month()),
                        static_cast<unsigned>(v.day()));
          return Encoded{"filetime", 64, buffer.data()};
        }
      },
      value);
}

// Newer SolidWorks versions write more attributes and <FPVals>. New elements
// follow the other elements in the stream.
std::string FormatProperty(std::string_view xml,
                           const std::vector<Element>& elements,
                           std::string_view name, uint32_t id,
                           const Encoded& value) {
  const auto contains = [&](std::string_view text) {
    return xml.find(text) != std::string_view::npos;
  };
  const bool is_text = value.type == "lpstr";
  std::string out = "<property name=\"" + Escape(name, true) + "\" pid=\"" +
                    std::to_string(id) + "\"";
  if (is_text && contains(" IsEquation=\"")) out += " IsEquation=\"False\"";
  if (contains(" TypeID=\""))
    out += " TypeID=\"" + std::to_string(value.type_id) + "\"";
  out += ">";

  const std::string tag = "vt:" + std::string(value.type);
  std::string element = "<" + tag;
  if (is_text && !value.text.empty() && internal::Trim(value.text).empty())
    element += " xml:space=\"preserve\"";
  element += ">" + Escape(value.text, false) + "</" + tag + ">";
  out += element;

  // Dates have a different, language-dependent format there.
  const bool has_properties =
      std::any_of(elements.begin(), elements.end(),
                  [](const Element& e) { return !e.name.empty(); });
  if (!value.text.empty() && value.type != "filetime" &&
      (contains("<FPVals>") || contains(" TypeID=\"") || !has_properties))
    out += "<FPVals>" + element + "</FPVals>";
  return out + "</property>";
}

struct Edit {
  std::size_t begin{};
  std::size_t end{};
  std::string text;
};

// Applies edits that are sorted by position and do not overlap.
std::string Apply(std::string_view xml, const std::vector<Edit>& edits) {
  std::string out;
  std::size_t position = 0;
  for (const Edit& edit : edits) {
    out += xml.substr(position, edit.begin - position);
    out += edit.text;
    position = edit.end;
  }
  out += xml.substr(position);
  return out;
}

std::string StreamName(std::optional<int> configuration) {
  return configuration ? "docProps/Config-" + std::to_string(*configuration) +
                             "-Properties.xml"
                       : "docProps/custom.xml";
}

struct Stream {
  std::string xml;
  std::vector<Element> elements;
};

Result<Stream> Load(const ContainerEditor& editor,
                    std::optional<int> configuration) {
  const std::string name = StreamName(configuration);
  if (!editor.Contains(name))
    return Result<Stream>::Err(
        configuration ? "No properties stored for configuration index " +
                            std::to_string(*configuration)
                      : "File has no custom properties");
  const auto bytes = editor.ReadStream(name);
  if (!bytes.ok()) return Result<Stream>::Err(bytes.error());
  Stream stream;
  stream.xml.assign(bytes.value().begin(), bytes.value().end());
  auto elements = FindElements(stream.xml);
  if (!elements)
    return Result<Stream>::Err("Unexpected structure in stream: " + name);
  stream.elements = std::move(*elements);
  return Result<Stream>::Ok(std::move(stream));
}

std::span<const uint8_t> AsBytes(std::string_view text) {
  return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
}

// Stores the edited stream. In a damaged stream, an edit may change how other
// parts are read, so the property has to be found again with the given text, or
// not at all if it was removed.
std::optional<std::string> Store(ContainerEditor& editor,
                                 std::optional<int> configuration,
                                 std::string_view name, std::string_view xml,
                                 std::string_view expected) {
  const std::string stream = StreamName(configuration);
  const auto elements = FindElements(xml);
  const Element* found = elements ? FindProperty(*elements, name) : nullptr;
  const std::string_view text =
      found ? xml.substr(found->begin, found->end - found->begin)
            : std::string_view();
  if (!elements || text != expected)
    return "Unexpected structure in stream: " + stream;
  const auto stored = editor.SetStream(stream, AsBytes(xml));
  if (!stored.ok()) return stored.error();
  return std::nullopt;
}

// Returns true if the element belongs to the property with this identifier.
bool BelongsTo(const Element& element, uint32_t id) {
  return element.id == id ||
         (!element.dictionary && element.name.empty() &&
          element.id == id + internal::kExpressionIdOffset);
}

}  // namespace

Result<std::vector<TypedProperty>> ReadProperties(
    const ContainerEditor& editor, std::optional<int> configuration) {
  using Properties = Result<std::vector<TypedProperty>>;
  const auto stream = Load(editor, configuration);
  if (!stream.ok()) return Properties::Err(stream.error());
  return Properties::Ok(
      internal::ParseTypedPropertyXml(AsBytes(stream.value().xml)));
}

Result<bool> SetProperty(ContainerEditor& editor,
                         std::optional<int> configuration,
                         std::string_view name, const NewPropertyValue& value) {
  // Line breaks and tabs in attributes would be read back as spaces.
  if (name.empty() || !IsXmlText(name) ||
      name.find_first_of("\t\r\n") != std::string_view::npos)
    return Result<bool>::Err("Invalid property name");
  const auto encoded = Encode(value);
  if (!encoded)
    return Result<bool>::Err("Value cannot be stored for property: " +
                             std::string(name));
  auto loaded = Load(editor, configuration);
  if (!loaded.ok()) return Result<bool>::Err(loaded.error());
  const auto& [xml, elements] = loaded.value();

  std::vector<Edit> edits;
  std::string property;
  const Element* existing = FindProperty(elements, name);
  if (existing) {
    property =
        FormatProperty(xml, elements, existing->name, existing->id, *encoded);
    for (const Element& element : elements) {
      if (&element == existing)
        edits.push_back({element.begin, element.end, property});
      else if (!element.dictionary && BelongsTo(element, existing->id))
        edits.push_back({element.begin, element.end, {}});
    }
  } else {
    uint32_t id = kFirstId;
    std::size_t property_end = elements.front().begin;
    for (const Element& element : elements) {
      if (!element.dictionary) property_end = element.end;
      if (element.id < internal::kExpressionIdOffset)
        id = std::max(id, element.id + 1);
    }
    if (id >= internal::kExpressionIdOffset)
      return Result<bool>::Err("No free property identifier");
    property = FormatProperty(xml, elements, name, id, *encoded);
    std::string dictionary = "<" + std::string(kDictionary) + " name=\"" +
                             Escape(name, true) + "\" pid=\"" +
                             std::to_string(id) + "\"></" +
                             std::string(kDictionary) + ">";
    // Dictionary elements may precede the last properties.
    const std::size_t end = elements.back().end;
    if (end == property_end) {
      edits.push_back({end, end, property + dictionary});
    } else {
      edits.push_back({property_end, property_end, property});
      edits.push_back({end, end, std::move(dictionary)});
    }
  }
  if (const auto error = Store(editor, configuration, name,
                               Apply(xml, edits), property))
    return Result<bool>::Err(*error);
  return Result<bool>::Ok(existing != nullptr);
}

Result<bool> RemoveProperty(ContainerEditor& editor,
                            std::optional<int> configuration,
                            std::string_view name) {
  auto loaded = Load(editor, configuration);
  if (!loaded.ok()) return Result<bool>::Err(loaded.error());
  const auto& [xml, elements] = loaded.value();
  const Element* existing = FindProperty(elements, name);
  if (!existing) return Result<bool>::Ok(false);

  std::vector<Edit> edits;
  for (const Element& element : elements)
    if (BelongsTo(element, existing->id))
      edits.push_back({element.begin, element.end, {}});
  if (const auto error = Store(editor, configuration, name,
                               Apply(xml, edits), {}))
    return Result<bool>::Err(*error);
  return Result<bool>::Ok(true);
}

}  // namespace openswx
