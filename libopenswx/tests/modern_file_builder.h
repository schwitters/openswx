// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

#include <zlib.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "test_helpers.h"

namespace openswx::test {

using Bytes = std::vector<uint8_t>;
using Streams = std::vector<std::pair<std::string, Bytes>>;

inline void AppendU16(Bytes& out, std::size_t value) {
  out.push_back(static_cast<uint8_t>(value));
  out.push_back(static_cast<uint8_t>(value >> 8));
}
inline void AppendU32(Bytes& out, std::size_t value) {
  AppendU32Le(&out, static_cast<uint32_t>(value));
}
inline void AppendAll(Bytes& out, const Bytes& bytes) {
  out.insert(out.end(), bytes.begin(), bytes.end());
}

// Builds a complete modern file with decoys in all places where SolidWorks adds
// them.
inline Bytes MakeModernFile(const Streams& streams) {
  constexpr uint32_t kTime = 0x35004100;
  Bytes file = {1, 2, 3, 4, 0, 0, 0, 4};
  Bytes directory;
  for (const auto& [name, contents] : streams) {
    const Bytes compressed = DeflateRaw(contents);
    Bytes encoded;
    for (const char c : name)
      encoded.push_back(static_cast<uint8_t>((c << 4) | ((c >> 4) & 15)));
    Bytes fields;
    AppendModernMarker(&fields);
    AppendU32(fields, kTime);
    AppendU32(fields, crc32(0, contents.data(),
                            static_cast<uInt>(contents.size())));
    AppendU32(fields, compressed.size());
    AppendU32(fields, contents.size());
    AppendU16(fields, name.size());
    AppendU16(fields, 0);

    // Decoy record: a header without payload, surrounded by noise.
    AppendAll(file, {0xD1, 0xD2, 0xD3, 0xD4});
    AppendModernMarker(&file);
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

}  // namespace openswx::test
