// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENPARASOLID_SRC_BLEND_CACHE_H_
#define OPENPARASOLID_SRC_BLEND_CACHE_H_

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace openparasolid::internal {
struct Blend;
// The prepared blends of one immutable model. Copies of a model share them.
class BlendCache {
 public:
  std::shared_ptr<const Blend> Find(uint32_t id) const {
    const std::lock_guard lock(mutex_);
    const auto found = blends_.find(id);
    return found == blends_.end() ? nullptr : found->second;
  }
  void Insert(uint32_t id, std::shared_ptr<const Blend> blend) {
    const std::lock_guard lock(mutex_);
    blends_.emplace(id, std::move(blend));
  }

 private:
  mutable std::mutex mutex_;
  std::unordered_map<uint32_t, std::shared_ptr<const Blend>> blends_;
};
}  // namespace openparasolid::internal

#endif  // OPENPARASOLID_SRC_BLEND_CACHE_H_
