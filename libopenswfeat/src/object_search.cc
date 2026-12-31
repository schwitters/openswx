// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "object_search.h"

#include <algorithm>

#include "object_stream.h"

namespace openswfeat::internal {

std::optional<std::size_t> FindDeclaration(
    const std::vector<ClassDeclaration>& declarations, std::string_view name) {
  const auto found = std::find_if(declarations.begin(), declarations.end(),
                                  [name](const ClassDeclaration& candidate) {
                                    return candidate.name == name;
                                  });
  if (found == declarations.end()) return {};
  return static_cast<std::size_t>(found - declarations.begin());
}

std::vector<Tag> FindTags(std::span<const uint8_t> data, std::size_t begin,
                          std::size_t end, const ClassNumberRange& range) {
  std::vector<Tag> result;
  data = data.first(std::min(end, data.size()));
  for (std::size_t at = begin; at + kTagSize <= data.size(); ++at) {
    const uint32_t value = U16At(data, at);
    Tag tag;
    if (value == kLongIndex && at + kLongTagSize <= data.size() &&
        (U32At(data, at + kTagSize) & kLongClassFlag) != 0)
      tag = {U32At(data, at + kTagSize) & ~kLongClassFlag, at,
             at + kLongTagSize};
    else if (value > kClassFlag && value != kNewClass)
      tag = {value & ~kClassFlag, at, at + kTagSize};
    else
      continue;
    if (tag.number >= range.low && tag.number <= range.high)
      result.push_back(tag);
  }
  return result;
}

const ObjectOwner* FindOwner(const std::vector<ObjectOwner>& owners,
                             std::size_t at) {
  auto owner = std::upper_bound(owners.begin(), owners.end(), at,
                                [](std::size_t position, const auto& other) {
                                  return position < other.begin;
                                });
  while (owner != owners.begin()) {
    --owner;
    if (owner->is_inside) continue;
    return owner->can_own ? &*owner : nullptr;
  }
  return nullptr;
}

std::size_t FindNextFeature(std::span<const uint8_t> data,
                            const std::vector<ObjectOwner>& owners,
                            std::size_t at) {
  const auto next = std::ranges::find_if(owners, [&](const ObjectOwner& owner) {
    return owner.begin > at && !owner.is_inside;
  });
  return next == owners.end() ? data.size() : next->begin;
}

}  // namespace openswfeat::internal
