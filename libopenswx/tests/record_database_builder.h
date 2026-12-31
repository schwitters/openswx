// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// Builds artificial databases like "Contents/PMISemanticDataDB".

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "modern_file_builder.h"

namespace openswx::test {

inline constexpr std::size_t kDatabasePage = 4096;

inline void AppendBig(Bytes& out, uint64_t value, int size) {
  for (int i = size - 1; i >= 0; --i)
    out.push_back(static_cast<uint8_t>(value >> (8 * i)));
}
inline void PutBig(Bytes& out, std::size_t at, uint64_t value, int size) {
  Bytes number;
  AppendBig(number, value, size);
  std::copy(number.begin(), number.end(),
            out.begin() + static_cast<std::ptrdiff_t>(at));
}
inline void PutBytes(Bytes& out, std::size_t at, const Bytes& bytes) {
  std::copy(bytes.begin(), bytes.end(),
            out.begin() + static_cast<std::ptrdiff_t>(at));
}

// Values in the format MessagePack.
inline Bytes Text(std::string_view text) {
  Bytes out = {0xd9, static_cast<uint8_t>(text.size())};
  out.insert(out.end(), text.begin(), text.end());
  return out;
}
inline Bytes Real(double value) {
  Bytes out = {0xcb};
  AppendBig(out, std::bit_cast<uint64_t>(value), 8);
  return out;
}
inline Bytes Flag(bool value) {
  return {static_cast<uint8_t>(value ? 0xc3 : 0xc2)};
}
inline Bytes Small(int value) { return {static_cast<uint8_t>(value)}; }
inline Bytes List(const std::vector<Bytes>& values) {
  Bytes out = {0xdc};
  AppendBig(out, values.size(), 2);
  for (const auto& value : values) AppendAll(out, value);
  return out;
}
using Members = std::vector<std::pair<std::string, Bytes>>;
inline Bytes Map(const Members& members) {
  Bytes out = {0xde};
  AppendBig(out, members.size(), 2);
  for (const auto& [name, value] : members) {
    AppendAll(out, Text(name));
    AppendAll(out, value);
  }
  return out;
}

// Puts each record into a bucket of its own. Long ones get overflow pages.
inline Bytes MakeDatabase(const std::vector<Bytes>& records) {
  constexpr std::string_view kKey = "key";
  Bytes out(kDatabasePage * (2 + records.size()));
  const std::string_view mark = "unqlite";
  std::copy(mark.begin(), mark.end(), out.begin());
  PutBig(out, 15, 512, 4);
  PutBig(out, 19, kDatabasePage, 4);
  PutBig(out, kDatabasePage, 0xfa782dcb, 4);
  PutBig(out, kDatabasePage + 40, records.size(), 4);
  for (std::size_t i = 0; i < records.size(); ++i) {
    PutBig(out, kDatabasePage + 44 + 16 * i, i, 8);
    PutBig(out, kDatabasePage + 52 + 16 * i, i + 2, 8);
    const std::size_t page = (i + 2) * kDatabasePage;
    PutBig(out, page, 12, 2);
    PutBig(out, page + 16, kKey.size(), 4);
    PutBig(out, page + 20, records[i].size(), 8);
    Bytes body(kKey.begin(), kKey.end());
    AppendAll(body, records[i]);
    if (body.size() <= kDatabasePage - 38) {
      PutBytes(out, page + 38, body);
      continue;
    }
    PutBig(out, page + 30, out.size() / kDatabasePage, 8);
    for (std::size_t at = 0, head = 18; at < body.size(); head = 8) {
      const std::size_t start = out.size();
      const std::size_t size = std::min(kDatabasePage - head, body.size() - at);
      out.resize(start + kDatabasePage);
      if (at + size < body.size())
        PutBig(out, start, start / kDatabasePage + 1, 8);
      std::copy_n(body.begin() + static_cast<std::ptrdiff_t>(at), size,
                  out.begin() + static_cast<std::ptrdiff_t>(start + head));
      at += size;
    }
  }
  return out;
}

}  // namespace openswx::test
