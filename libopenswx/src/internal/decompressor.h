// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// internal/decompressor.h — zlib raw-deflate decompression wrapper.

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace openswx::internal {

// Decompresses raw deflate data (no zlib header, wbits = -15).
// Returns nullopt if decompression fails (corrupt data or wrong format).
[[nodiscard]] std::optional<std::vector<uint8_t>> InflateRaw(
    std::span<const uint8_t> compressed);

// Decompresses a standard zlib-wrapped deflate stream.  The size hint is used
// only for the initial allocation; output is still bounded by the global cap.
// Optionally reports how many compressed bytes the zlib stream consumed.
[[nodiscard]] std::optional<std::vector<uint8_t>>
InflateZlib(std::span<const uint8_t> compressed,
            std::size_t hint_uncompressed = 0,
            std::size_t *consumed_size = nullptr);

// Decompresses a ZLB block:
//   Offset  0  : 16-byte marker (ignored)
//   Offset 16  : one or more frames, concatenated in the output:
//                  uint32 LE uncompressed size
//                  uint32 LE compressed size
//                  zlib data (raw deflate is accepted as well)
//   End        : optional terminator, a frame header with both sizes 0
// Returns nullopt if any frame is truncated, fails to decompress or does not
// match its declared size.
[[nodiscard]] std::optional<std::vector<uint8_t>> InflateZlb(
    std::span<const uint8_t> zlb_block);

}  // namespace openswx::internal
