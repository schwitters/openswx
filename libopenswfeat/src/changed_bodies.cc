// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswfeat/changed_bodies.h"

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

namespace openswfeat {
namespace {
// Far more than the nesting depth of a real assembly. The limit keeps repeated
// references to one long list from exhausting the memory.
constexpr uint32_t kMaxDepth = 64;

constexpr uint32_t kNone = 0xffffffff;

void AppendUtf8(std::string& out, uint32_t code) {
  const auto put = [&](uint32_t byte) { out += static_cast<char>(byte); };
  if (code < 0x80) {
    put(code);
  } else if (code < 0x800) {
    put(0xc0 | code >> 6);
    put(0x80 | (code & 0x3f));
  } else if (code < 0x10000) {
    put(0xe0 | code >> 12);
    put(0x80 | (code >> 6 & 0x3f));
    put(0x80 | (code & 0x3f));
  } else {
    put(0xf0 | code >> 18);
    put(0x80 | (code >> 12 & 0x3f));
    put(0x80 | (code >> 6 & 0x3f));
    put(0x80 | (code & 0x3f));
  }
}

// The sizes of fields that depend on the version of SolidWorks.
struct Layout {
  std::size_t feature_flags;  // in front of the configuration
  std::size_t body_fields;    // in front of the configuration
  std::size_t body_end;       // behind the configuration
};
constexpr std::array<Layout, 3> kLayouts{
    {{1, 18, 16}, {1, 18, 12}, {0, 17, 12}}};

constexpr std::string_view kNoBody = "__NullBody__";

// The stream is an MFC archive. Classes and objects are numbered together in
// the order of their appearance, and an object can be a reference to an earlier
// one. The first error stops the reader; all later reads return empty values.
class Reader {
 public:
  Reader(std::span<const uint8_t> data, const Layout& layout)
      : data_(data), layout_(layout) {}

  std::optional<std::vector<ChangedBody>> Read() {
    Object("moAttachment_c", [&](Entry&) {
      Expect(4, 0);
      Object("suObArray", [&](Entry&) {
        for (auto count = Number(2); ok_ && count > 0; --count)
          Object("moComponentAttachment_c", [&](Entry&) { Component(); });
      });
    });
    if (!ok_ || position_ != data_.size()) return std::nullopt;
    return std::move(result_);
  }

 private:
  // A class (`object` is false) or an object with the part of its content that
  // later references need.
  struct Entry {
    std::string_view class_name;
    bool object = false;
    bool finished = false;
    std::vector<ComponentReference> components;
    std::string text;
  };

  void Skip(std::size_t size) {
    if (size > data_.size() - position_) ok_ = false;
    if (ok_) position_ += size;
  }
  uint32_t Number(std::size_t size) {
    const auto start = position_;
    Skip(size);
    uint32_t value = 0;
    if (ok_)
      for (std::size_t i = 0; i < size; ++i)
        value |= uint32_t{data_[start + i]} << (8 * i);
    return value;
  }
  void Expect(std::size_t size, uint32_t value) {
    if (Number(size) != value) ok_ = false;
  }
  std::string String() {
    Expect(3, 0xfffeff);
    std::size_t size = Number(1);
    if (size == 255) size = Number(2);
    const auto unit = [&] { return Number(2); };
    std::string text;
    if (size > (data_.size() - position_) / 2) ok_ = false;
    for (std::size_t i = 0; ok_ && i < size; ++i) {
      auto code = unit();
      if (code >= 0xd800 && code < 0xe000) {
        const auto low = ++i < size && code < 0xdc00 ? unit() : 0;
        if (low < 0xdc00 || low >= 0xe000) {
          ok_ = false;
          break;
        }
        code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
      }
      AppendUtf8(text, code);
    }
    return text;
  }
  // Reads an object of the class with `read`, or returns what is known
  // of an earlier one.
  template <typename Function>
  Entry Object(std::string_view class_name, Function read,
               bool optional = false) {
    const auto tag = Number(2);
    if (!ok_ || (tag == 0 && optional)) return {};
    std::string_view found;
    if (tag == 0xffff) {
      Skip(2);  // schema number
      const auto size = Number(2);
      const auto start = position_;
      Skip(size);
      if (!ok_) return {};
      found = {reinterpret_cast<const char*>(data_.data()) + start, size};
      entries_.push_back({found, false, true, {}, {}});
    } else {
      const std::size_t index = tag & 0x7fff;
      const bool is_class = (tag & 0x8000) != 0;
      if (index >= entries_.size() || entries_[index].object == is_class ||
          !entries_[index].finished) {
        ok_ = false;
        return {};
      }
      found = entries_[index].class_name;
      if (!is_class) {
        if (found != class_name) ok_ = false;
        return entries_[index];
      }
    }
    if (found != class_name) {
      ok_ = false;
      return {};
    }
    const auto index = entries_.size();
    entries_.push_back({found, true, false, {}, {}});
    Entry entry;
    read(entry);
    entries_[index].components = entry.components;
    entries_[index].text = entry.text;
    entries_[index].finished = true;
    return entry;
  }
  std::string Handle() {
    return Object("moCStringHandle_c",
                  [&](Entry& entry) { entry.text = String(); })
        .text;
  }
  // Path and name of a document, its type and time.
  void Document() {
    Handle();
    Handle();
    Skip(7);
    for (int i = 0; i < 3; ++i) String();
  }
  void Mark() {
    if (const auto mark = Number(2); mark != 0 && mark != 2) ok_ = false;
  }
  void Feature(Entry& entry) {
    Document();
    Skip(layout_.feature_flags);
    String();  // configuration
    if (const auto mark = Number(4); mark != 0 && mark != kNone) ok_ = false;
    Skip(1);
    ComponentReference component;
    component.id = FeatureId{Number(4)};
    component.name = Handle();
    entry.components.push_back(std::move(component));
    Expect(2, 0);
    Skip(4);
  }
  void Features(Entry& entry) {
    const auto count = Number(4);
    if (count > kMaxDepth) ok_ = false;
    for (uint32_t i = 0; ok_ && i < count; ++i)
      for (auto& component : Object("moExtFeature_c", [&](Entry& feature) {
                               Feature(feature);
                             }).components)
        entry.components.push_back(std::move(component));
  }
  void ReferenceChain(Entry& entry) {
    Mark();
    entry.components = Object("moExtFeatureList_c", [&](Entry& list) {
                         Features(list);
                       }).components;
    Skip(4);
    String();
    Expect(4, kNone);
  }
  void ComponentChain(Entry& entry) {
    Mark();
    entry.components = Object("moReferenceChain_c", [&](Entry& chain) {
                         ReferenceChain(chain);
                       }).components;
    Skip(4);
  }
  void Position() {
    Object("moReplaceBodyPosition_c", [&](Entry&) { Skip(12); }, true);
  }
  void Positions(bool optional) {
    Object(
        "suObArray",
        [&](Entry&) {
          for (auto count = Number(2); ok_ && count > 0; --count) Position();
        },
        optional);
  }
  void Component() {
    ChangedBody body;
    body.component = Object("moChainComponent_c", [&](Entry& chain) {
                       ComponentChain(chain);
                     }).components;
    Object("suObList", [&](Entry&) {
      for (auto count = Number(2); ok_ && count > 0; --count)
        Object("moExtObject_c", [&](Entry&) {
          Document();
          Skip(layout_.body_fields);
          String();  // configuration
          Skip(layout_.body_end);
        });
    });
    const auto state = String();
    Skip(4);
    Position();
    Positions(true);
    Skip(12);
    body.stream = String();
    // The number of the feature and that of the body behind it. The first body
    // is that of the part.
    const auto states = Number(4);
    for (uint32_t i = 0; ok_ && i < states; ++i) {
      const auto feature = Number(4);
      if ((i == 0) != (feature == kNone)) ok_ = false;
      if (i > 0) body.features.push_back(FeatureId{feature});
      Skip(4);
    }
    Skip(4);
    Expect(4, kNone);
    Skip(4);
    for (auto count = Number(4); ok_ && count > 0; --count) Skip(8);
    for (auto count = Number(4); ok_ && count > 0; --count) {
      Skip(4);
      Positions(false);
    }
    for (auto count = Number(4); ok_ && count > 0; --count)
      for (auto size = Number(4); ok_ && size > 0; --size) Skip(8);
    Expect(4, 0);
    if (body.component.empty()) ok_ = false;
    if (!ok_ || state == kNoBody) return;
    if (!state.empty() || body.stream.empty() || body.features.empty())
      ok_ = false;
    result_.push_back(std::move(body));
  }

  std::span<const uint8_t> data_;
  Layout layout_;
  std::size_t position_ = 0;
  bool ok_ = true;
  std::vector<Entry> entries_{Entry{}};  // numbers start at one
  std::vector<ChangedBody> result_;
};
}  // namespace

std::optional<std::vector<ChangedBody>> ReadChangedBodies(
    std::span<const uint8_t> data) {
  // Only the right one leads to the end of the stream.
  for (const auto& layout : kLayouts)
    if (auto bodies = Reader(data, layout).Read()) return bodies;
  return std::nullopt;
}
}  // namespace openswfeat
