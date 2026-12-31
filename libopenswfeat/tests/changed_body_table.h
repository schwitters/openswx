// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_TESTS_CHANGED_BODY_TABLE_H_
#define OPENSWFEAT_TESTS_CHANGED_BODY_TABLE_H_

/// @file
/// @brief Writes the table of the bodies that an assembly has changed.
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "../../libopenswx/tests/modern_file_builder.h"

namespace openswfeat::test {

using openswx::test::AppendAll;
using openswx::test::AppendU16;
using openswx::test::AppendU32;
using openswx::test::Bytes;

/// Versions of SolidWorks that write different fields.
enum class TableVersion { kOld, kMiddle, kNew };

/// The table of changed bodies as an MFC archive.
class ChangedBodyTable {
 public:
  explicit ChangedBodyTable(std::size_t entries,
                            TableVersion version = TableVersion::kNew)
      : version_(version) {
    Tag("moAttachment_c");
    AppendU32(bytes, 0);
    Tag("suObArray");
    AppendU16(bytes, entries);
  }
  /// @param stream Empty if the body is not changed.
  /// @param changed_by The features that have changed it.
  void Entry(const std::vector<std::string>& component,
             const std::string& stream,
             const std::vector<uint32_t>& changed_by = {40}) {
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
      bytes.insert(bytes.end(), 1, 0);
      AppendU32(bytes, ids_++);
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
    const std::size_t changes = bodies == 0 ? 0 : changed_by.size();
    AppendU32(bytes, has_pairs ? changes + 1 : 0);
    if (has_pairs) {
      AppendU32(bytes, 0xffffffff);
      AppendU32(bytes, 2);
      for (std::size_t i = 0; i < changes; ++i) {
        AppendU32(bytes, changed_by[i]);
        AppendU32(bytes, 10 + i);
      }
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
      bytes.insert(bytes.end(), name.begin(), name.end());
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
  uint32_t ids_ = 24;  // of the next component
  uint32_t next_ = 1;
  std::map<std::string, uint32_t> classes_, features_;
};

}  // namespace openswfeat::test
#endif  // OPENSWFEAT_TESTS_CHANGED_BODY_TABLE_H_
