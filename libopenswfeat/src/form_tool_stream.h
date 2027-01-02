// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_FORM_TOOL_STREAM_H_
#define OPENSWFEAT_SRC_FORM_TOOL_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "openswfeat/form_tool.h"

namespace openswfeat::internal {

struct ByteRange {
  std::size_t begin = 0;
  std::size_t end = 0;
};

struct StoredFormTool {
  FormTool tool;
  /// Where the name of its file is. The sketches of the feature are in front.
  std::size_t at = 0;
  /// The copy of its document behind this name, which has features of its own.
  /// Absent if its end is not certain.
  std::optional<ByteRange> document;
};

/// @param begin Where the text with the name of the feature is.
/// @param end Where the next feature begins that is not a sketch of this one.
/// @return Nothing if the name of the file is not there exactly once.
[[nodiscard]] std::optional<StoredFormTool> ReadFormTool(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_FORM_TOOL_STREAM_H_
