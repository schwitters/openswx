// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_BODY_OPERATION_H_
#define OPENSWFEAT_BODY_OPERATION_H_

/// @file
/// @brief Features that combine, move, copy and delete whole bodies. Lengths
/// are in metres.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "openswfeat/feature_bodies.h"
#include "openswfeat/reference_geometry.h"

namespace openswfeat {

/// The bodies that a user has selected, in the order of the stream.
struct SelectedBodies {
  std::vector<BodyReference> bodies;
  /// The number of bodies of which the feature is not known.
  std::size_t unreadable = 0;
  bool operator==(const SelectedBodies&) const = default;
};

enum class CombineOperation {
  /// Not certain.
  kUnknown,
  kAdd,
  kSubtract,
  /// Only what all bodies have in common is left.
  kCommon,
};

struct CombineBodies {
  CombineOperation operation = CombineOperation::kUnknown;
  /// Only for kSubtract: The body that the others are removed from. Absent if
  /// it is not certain.
  std::optional<BodyReference> target;
  /// All bodies, without the target.
  SelectedBodies tools;
  bool operator==(const CombineBodies&) const = default;
};

/// A point p is moved to rotation * p + translation.
struct BodyTransform {
  /// Row by row.
  std::array<std::array<double, 3>, 3> rotation{};
  Point translation;
  bool operator==(const BodyTransform&) const = default;
};

struct MoveCopyBodies {
  /// Where a body is moved to. Each further copy is moved once more in the same
  /// way. Also there if mates give the place. Absent if it is not certain, such
  /// as for mates that move selected bodies nowhere: This is the same in the
  /// stream as mates without a result.
  std::optional<BodyTransform> transform;
  /// The number of copies of each body, without the original. Absent if the
  /// bodies are moved, and without `transform`.
  std::optional<uint32_t> copies;
  /// Empty if the bodies of an inserted part are moved.
  SelectedBodies bodies;
  /// The feature that has inserted another part, which this one puts in its
  /// place. Absent for selected bodies.
  std::optional<FeatureId> inserted_part;
  bool operator==(const MoveCopyBodies&) const = default;
};

enum class DeleteMode {
  /// Not certain.
  kUnknown,
  /// The selected bodies are deleted.
  kDelete,
  /// All other bodies are deleted.
  kKeep,
};

struct DeleteBodies {
  DeleteMode mode = DeleteMode::kUnknown;
  SelectedBodies bodies;
  bool operator==(const DeleteBodies&) const = default;
};

/// @return Whether everything about the feature is known.
[[nodiscard]] bool IsComplete(const SelectedBodies& selected);
[[nodiscard]] bool IsComplete(const CombineBodies& combine);
[[nodiscard]] bool IsComplete(const MoveCopyBodies& move);
[[nodiscard]] bool IsComplete(const DeleteBodies& deletion);

[[nodiscard]] const char* ToString(CombineOperation operation) noexcept;
[[nodiscard]] const char* ToString(DeleteMode mode) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_BODY_OPERATION_H_
