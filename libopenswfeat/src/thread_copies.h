// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_THREAD_COPIES_H_
#define OPENSWFEAT_SRC_THREAD_COPIES_H_

#include <cstddef>
#include <map>
#include <vector>

#include "openswfeat/edge.h"
#include "openswfeat/feature_tree.h"

namespace openswfeat::internal {

/// Sets Thread::original of the copies.
///
/// @param edges The edge that each thread starts from, by the position of the
/// thread in the features. Threads without a known edge can be missing.
void FindThreadOriginals(const std::map<std::size_t, Edge>& edges,
                         std::vector<Feature>& features);

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_THREAD_COPIES_H_
