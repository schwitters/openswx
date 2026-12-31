// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// internal/record_database.h — Reads the records of an UnQLite database.
//
// SolidWorks stores some data as a small key/value database inside a stream.
// The layout is that of the storage engine "hash" of UnQLite, which is open
// source. All numbers are big-endian. The file consists of pages:
//
//   page 0:  "unqlite", u32 mark, u32 time, u32 sector size, u32 page size,
//            u16 4, "hash"
//   page 1:  u32 magic, u32 check, u64 free list, u64, u64, then the map of
//            the buckets: u64 next page of the map, u32 count, and for each
//            bucket u64 number and u64 page
//   bucket:  u16 first cell, u16 free space, u64 next page of the bucket,
//            then cells: u32 hash, u32 size of the key, u64 size of the data,
//            u16 next cell, u64 overflow page, and without one the key and data
//   overflow: u64 next page, only in the first one u64 page and u16 offset of
//            the data, then the key and data
//
// Deleted records can remain in the free space of a page. They are only
// recognised by following the cells.

#include <cstdint>
#include <span>
#include <vector>

#include "openswx/document.h"

namespace openswx::internal {

// Returns the data of all records, without the keys and in no certain order.
// Fails if any part of the structure is damaged.
[[nodiscard]] Result<std::vector<std::vector<uint8_t>>> ReadRecordDatabase(
    std::span<const uint8_t> data);

}  // namespace openswx::internal
