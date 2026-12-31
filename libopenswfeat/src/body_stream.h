// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_BODY_STREAM_H_
#define OPENSWFEAT_SRC_BODY_STREAM_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "openswfeat/feature_bodies.h"

namespace openswfeat::internal {

/// Follows the bodies through the features of a stream.
class BodyReader {
 public:
  /// The lists of a feature. The numbers are those of the stream.
  struct StoredBodies {
    std::size_t position = 0;
    std::vector<uint32_t> results;
    std::vector<uint32_t> changed;
    std::vector<uint32_t> ids;
  };

  explicit BodyReader(std::span<const uint8_t> data) : data_(data) {}

  /// @return The lists between two positions, or nothing unless there is
  /// exactly one place that can be them.
  [[nodiscard]] std::optional<StoredBodies> Find(std::size_t begin,
                                                 std::size_t end) const;

  /// Finds the features of the bodies. Has to be called in the order of the
  /// stream.
  ///
  /// @param feature The feature that has the lists, without
  /// BodyReference::position.
  [[nodiscard]] FeatureBodies Resolve(const StoredBodies& stored,
                                      const BodyReference& feature);

  /// Finds the body with an id. Features that select bodies have these ids
  /// instead of the numbers.
  [[nodiscard]] std::optional<BodyReference> FindId(uint32_t id) const;

 private:
  /// The key is a number or an id. The body is absent if several features claim
  /// it.
  using Bodies = std::map<uint32_t, std::optional<BodyReference>>;

  static void Add(uint32_t key, const BodyReference& body, Bodies& bodies);

  std::span<const uint8_t> data_;
  Bodies bodies_;
  Bodies by_id_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_BODY_STREAM_H_
