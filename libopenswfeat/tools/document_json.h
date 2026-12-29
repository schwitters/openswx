// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_TOOLS_DOCUMENT_JSON_H_
#define OPENSWFEAT_TOOLS_DOCUMENT_JSON_H_

#include <nlohmann/json.hpp>

#include "openswx/types.h"

namespace swx_features {

/// Keeps the order of the members, so that a reader finds the name first.
using Json = nlohmann::ordered_json;

/// Metadata and properties of a part, without those of its configurations. The
/// members have the names that swx_dump uses. Without the previews.
[[nodiscard]] Json DocumentMembers(const openswx::Document& document);

/// The same for a configuration, without its name and index.
/// @param configuration Null if the document does not have it. All members are
/// null then.
[[nodiscard]] Json ConfigurationMembers(
    const openswx::Configuration* configuration);

}  // namespace swx_features
#endif  // OPENSWFEAT_TOOLS_DOCUMENT_JSON_H_
