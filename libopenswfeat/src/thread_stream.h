// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_THREAD_STREAM_H_
#define OPENSWFEAT_SRC_THREAD_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "openswfeat/thread.h"

namespace openswfeat::internal {

/// Whether features of this class are cosmetic threads.
[[nodiscard]] bool IsThreadClass(std::string_view class_name);

/// Reads one cosmetic thread.
///
/// @param begin Where the feature begins.
/// @param end Where the next one begins.
/// @return Nothing if it is not certain.
[[nodiscard]] std::optional<Thread> ReadThread(std::span<const uint8_t> data,
                                               std::size_t begin,
                                               std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_THREAD_STREAM_H_
