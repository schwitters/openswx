// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// internal/cmgrhdr_reader.h — Parser for the Contents/CMgrHdr2 binary stream.
//
// This stream uses MFC CArchive serialisation and stores one
// dmConfigMgrHeader_c object that owns a collection of dmConfigHeader_c
// records — one per SolidWorks configuration.
//
// MFC CArchive WriteObject wire format (WORD class tag):
//   0x0000         → null pointer (no object)
//   0x0001..0x7FFF → back-reference to a previously stored object
//   0xFFFF         → new class: schema(u16) + name_len(u16) + name(ASCII)
//                    followed immediately by the object's Serialize data
//   0x8001..0x8FFE → back-reference to a known class (index = tag & 0x7FFF);
//                    followed immediately by the object's Serialize data
//
// WriteCount (variable-length count):
//   WORD < 0xFFFF → value is the count
//   WORD == 0xFFFF → followed by DWORD = actual count
//
// CString (Unicode, as used by SolidWorks):
//   0x00               → empty string
//   0xFF 0xFE <len_b>  → Unicode: len_b chars follow as UTF-16LE
//     where <len_b> is itself variable:
//       0xFF 0xFE WORD  → length = WORD
//       0xFF DWORD      → length = DWORD
//       other byte      → length = that byte
//   0xFF 0xFF 0x00      → empty string
//   0xFF 0xFF <n>       → n chars UTF-16LE
//   <n>                 → n chars ASCII (n > 0, n != 0xFF)
//
// Fields of one dmConfigHeader_c record, in file order:
//    1. DWORD    not interpreted
//    2. CString  configuration name
//    3. DWORD    configId (the N of the Config-N streams)
//    4. DWORD    not interpreted
//    5. CString  not interpreted; often repeats the name, never the parent's
//    6. DWORD    configId of the parent, 0xFFFFFFFF if independent
//    7. DWORD    not interpreted
//    8. CString  not interpreted
//    9. CString  not interpreted
//   10. DWORD    not interpreted
//   11. DWORD    not interpreted
//   12. DWORD    not interpreted
//   13. DWORD    not interpreted
//
// Fields 4-13 depend on the document version, see kCfgVer* below. All records
// of a file have the same fields. CONFIGURATION_HEADER.md describes how the
// layout was derived from saved files.

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>

#include "byte_reader.h"

namespace openswx::internal {

// Earliest document version in which each field was found in saved files. The
// version is the number in the _MO_VERSION_NNNNN stream names. The fields may
// be older; CONFIGURATION_HEADER.md lists the versions examined and the gaps.

/// Field 4. No older file was available.
inline constexpr uint32_t kCfgVerField4 = 1950;

/// Fields 5-6, including the parent. Absent in 1950.
inline constexpr uint32_t kCfgVerParent = 2200;

/// Field 7. Absent in 1950.
inline constexpr uint32_t kCfgVerField7 = 2200;

/// Fields 8-9. Absent in 2500.
inline constexpr uint32_t kCfgVerFields8To9 = 2800;

/// Field 10. Absent in 3800.
inline constexpr uint32_t kCfgVerField10 = 4100;

/// Field 11. Absent in 10000.
inline constexpr uint32_t kCfgVerField11 = 12000;

/// Fields 12-13. Absent in 12000.
inline constexpr uint32_t kCfgVerFields12To13 = 13000;

namespace cmgrhdr_detail {

// Read an MFC CString from r.
// On success, advances r and returns the string.
// On any read failure, restores r to its position before the call and returns
// nullopt — so it is always safe to call without an explicit save/restore.
inline std::optional<std::string> ReadCString(ByteReader& r) noexcept {
  const std::size_t start = r.pos();

  auto b0 = r.ReadU8();
  if (!b0) { r.SeekTo(start); return std::nullopt; }

  if (*b0 == 0x00) return std::string{};

  if (*b0 == 0xFF) {
    auto b1 = r.ReadU8();
    if (!b1) { r.SeekTo(start); return std::nullopt; }

    if (*b1 == 0xFE) {
      // Unicode string: FF FE <len> <UTF-16LE>
      auto b2 = r.ReadU8();
      if (!b2) { r.SeekTo(start); return std::nullopt; }

      uint32_t length = 0;
      if (*b2 == 0xFF) {
        auto b3 = r.ReadU8();
        if (!b3) { r.SeekTo(start); return std::nullopt; }
        if (*b3 == 0xFE) {
          auto w = r.ReadU16Le();
          if (!w) { r.SeekTo(start); return std::nullopt; }
          length = *w;
        } else if (*b3 == 0xFF) {
          auto d = r.ReadU32Le();
          if (!d) { r.SeekTo(start); return std::nullopt; }
          length = *d;
        } else {
          length = *b3;
        }
      } else {
        length = *b2;
      }

      auto s = r.ReadUtf16Le(length);
      if (!s) { r.SeekTo(start); return std::nullopt; }
      return s;
    }

    if (*b1 == 0xFF) {
      // FF FF 00 = empty  OR  FF FF <n> <UTF-16LE>
      auto b2 = r.ReadU8();
      if (!b2) { r.SeekTo(start); return std::nullopt; }
      if (*b2 == 0x00) return std::string{};
      auto s = r.ReadUtf16Le(*b2);
      if (!s) { r.SeekTo(start); return std::nullopt; }
      return s;
    }

    // FF <n> <ASCII> — unusual but handled
    const uint8_t n = *b1;
    auto span = r.ReadSpan(n);
    if (span.size() != n) { r.SeekTo(start); return std::nullopt; }
    return std::string(reinterpret_cast<const char*>(span.data()), span.size());
  }

  // ASCII: b0 = length
  const uint8_t n = *b0;
  auto span = r.ReadSpan(n);
  if (span.size() != n) { r.SeekTo(start); return std::nullopt; }
  return std::string(reinterpret_cast<const char*>(span.data()), span.size());
}

// Read an MFC WriteObject class tag.
// Updates class_map with newly encountered class names.
// Returns false only on a hard read error (EOF on the tag WORD itself).
// out_class_name is set to the class name (or an empty string for null/back-ref
// objects, which produce no Serialize data to follow).
inline bool ReadClassTag(ByteReader& r,
                         std::map<int, std::string>& class_map,
                         std::string& out_class_name) noexcept {
  const std::size_t start = r.pos();

  auto tag = r.ReadU16Le();
  if (!tag) return false;

  // Null object — no Serialize data follows.
  if (*tag == 0x0000) { out_class_name.clear(); return true; }

  // Back-reference to a previously stored object — no new Serialize data.
  if (*tag <= 0x7FFF) { out_class_name = "<obj_ref>"; return true; }

  if (*tag == 0xFFFF) {
    // New class: schema(u16) + name_len(u16) + name(ASCII).
    auto schema   = r.ReadU16Le();
    auto name_len = r.ReadU16Le();
    if (!schema || !name_len) { r.SeekTo(start); return false; }

    auto span = r.ReadSpan(*name_len);
    if (span.size() != *name_len) { r.SeekTo(start); return false; }

    out_class_name.assign(reinterpret_cast<const char*>(span.data()),
                          span.size());
    // Class indices on the reading side are pre-seeded with 2 CRuntimeClass
    // entries, so the first user class gets index 3 in a freshly opened
    // CArchive.  Our map starts empty and assigns sequential 1-based indices;
    // the absolute number only matters for back-references.
    const int idx = static_cast<int>(class_map.size()) + 1;
    class_map.emplace(idx, out_class_name);
    return true;
  }

  // 0x8001..0x8FFE: back-reference to a known class.
  const int idx = static_cast<int>(*tag & 0x7FFFu);
  auto it = class_map.find(idx);
  out_class_name = (it != class_map.end()) ? it->second : "<class>";
  return true;
}

}  // namespace cmgrhdr_detail

// One dmConfigHeader_c record, as resolved by ParseCMgrHdr2.
struct CMgrHdr2Entry {
  /// Configuration name (field 2).
  std::string name;

  /// Index of the configuration this one was derived from (field 6), or
  /// `std::nullopt` when the configuration is independent or the field could
  /// not be read (stream too old for this document version, or truncated).
  std::optional<int> parent_index;

  /// Position of the record in the stream, starting at zero.
  uint32_t position = 0;
};

// Parses a Contents/CMgrHdr2 (or Contents/CMgrHdr) binary stream and returns
// a map of configId → CMgrHdr2Entry.
//
// configId maps directly to the N in docProps/Config-N-Properties.xml and the
// related per-configuration stream names.
//
// version is the document version from _MO_VERSION_NNNNN stream names.
// It controls which optional fields are read; pass 0 if unknown (only the
// mandatory three fields will be read, which is sufficient for name
// resolution — parent_index requires version >= kCfgVerParent).
// Using the correct version is critical — reading too many optional fields
// desynchronises the parser across successive config records.
//
// Returns an empty map on any parse error or if the stream is absent/malformed.
[[nodiscard]] inline std::map<int, CMgrHdr2Entry> ParseCMgrHdr2(
    std::span<const uint8_t> stream,
    int version = 0) {
  if (stream.empty()) return {};

  ByteReader r(stream);
  std::map<int, std::string> class_map;
  std::map<int, CMgrHdr2Entry> result;

  using namespace cmgrhdr_detail;

  // ── Outer object: dmConfigMgrHeader_c ──────────────────────────────────────
  {
    std::string outer_class;
    if (!ReadClassTag(r, class_map, outer_class)) return {};
    if (outer_class.empty()) return {};  // null object
  }

  // ── Config count (MFC WriteCount) ─────────────────────────────────────────
  auto w = r.ReadU16Le();
  if (!w) return {};
  uint32_t count = *w;
  if (*w == 0xFFFF) {
    auto d = r.ReadU32Le();
    if (!d) return {};
    count = *d;
  }
  if (count == 0 || count > 10'000) return {};

  // ── Per-config records ────────────────────────────────────────────────────
  for (uint32_t i = 0; i < count; ++i) {
    // Class tag for dmConfigHeader_c
    std::string cfg_class;
    if (!ReadClassTag(r, class_map, cfg_class)) break;

    // Field 1: DWORD (always present)
    if (!r.ReadU32Le()) break;

    // Field 2: CString name (always present)
    auto name = ReadCString(r);
    if (!name) break;

    // Field 3: DWORD configId (always present)
    auto config_id = r.ReadU32Le();
    if (!config_id) break;

    // Record the mapping immediately — the mandatory fields are complete.
    CMgrHdr2Entry& entry = result[static_cast<int>(*config_id)];
    entry.name = std::move(*name);
    entry.position = i;

    // Fields 4–13: version-gated.
    // Each field is read only if the document version meets its threshold.
    // Greedy ("read if bytes remain") is NOT used here because unread fields
    // from the current record would be consumed as data of the next record,
    // desynchronising the parser for all subsequent configs.

    // Field 4: DWORD
    if (version < static_cast<int>(kCfgVerField4) || r.remaining() < 4)
      continue;
    r.Skip(4);

    // Fields 5–6: CStr (unlabelled) + DWORD parent_index
    if (version < static_cast<int>(kCfgVerParent)) continue;
    if (!ReadCString(r)) continue;
    auto parent_id = r.ReadU32Le();
    if (!parent_id) continue;
    if (*parent_id != 0xFFFFFFFFu)
      entry.parent_index = static_cast<int>(*parent_id);

    // Field 7: DWORD
    if (version < static_cast<int>(kCfgVerField7) || r.remaining() < 4)
      continue;
    r.Skip(4);

    // Fields 8–9: two CStr
    if (version < static_cast<int>(kCfgVerFields8To9)) continue;
    if (!ReadCString(r)) continue;
    if (!ReadCString(r)) continue;

    // Field 10: DWORD
    if (version < static_cast<int>(kCfgVerField10) || r.remaining() < 4)
      continue;
    r.Skip(4);

    // Field 11: DWORD
    if (version < static_cast<int>(kCfgVerField11) || r.remaining() < 4)
      continue;
    r.Skip(4);

    // Fields 12-13: two DWORDs
    if (version < static_cast<int>(kCfgVerFields12To13) || r.remaining() < 8)
      continue;
    r.Skip(8);
  }

  return result;
}

}  // namespace openswx::internal
