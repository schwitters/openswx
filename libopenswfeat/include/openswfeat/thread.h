// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_THREAD_H_
#define OPENSWFEAT_THREAD_H_

/// @file
/// @brief Cosmetic threads of holes and shafts.
#include <optional>
#include <string>
#include <vector>

#include "openswfeat/extrusion.h"
#include "openswfeat/feature_id.h"
#include "openswfeat/sketch.h"

namespace openswfeat {

enum class ThreadSide {
  kExternal,
  kInternal,
};

/// How SolidWorks determines the length of a thread.
enum class ThreadEnd {
  kBlind,
  kUpToNext,
  kThrough,
  kTwoDiameters,
};

/// Where a thread begins, in the coordinates of the part.
struct ThreadPlacement {
  /// Centre of the edge that the thread starts from.
  Point start;
  /// From the start along the axis. Has the length one.
  Direction direction;
  bool operator==(const ThreadPlacement&) const = default;
};

/// The thread that another one is a copy of.
struct ThreadOriginal {
  FeatureId id;
  /// Position in ConfigurationFeatures::features.
  std::size_t index = 0;
  /// Its ThreadDesignation, which is never empty.
  std::string designation;
  std::optional<double> pitch;
  bool operator==(const ThreadOriginal&) const = default;
};

/// A cosmetic thread. All lengths are in metres. The cylinder that it lies on
/// has the major diameter if the thread is external, and otherwise the minor
/// one, which is the diameter of the drilled hole.
struct Thread {
  ThreadSide side = ThreadSide::kExternal;
  ThreadEnd end = ThreadEnd::kBlind;
  double major_diameter = 0.0;
  double minor_diameter = 0.0;
  double length = 0.0;
  /// Only known if the user has selected a size, and not for all sizes.
  std::optional<double> pitch;
  /// The first one is that of the thread itself. The others are those of the
  /// copies in the same feature or in patterns and mirrors.
  std::vector<ThreadPlacement> placements;
  /// The standard, the type and the size that the user has selected, such as
  /// "DIN" and "M12x1.5". They are empty if none was selected, and in files of
  /// older versions. The type depends on the language of SolidWorks.
  std::string standard;
  std::string type;
  std::string size;
  /// The text for drawings. Can be empty. It is any text of the user or the
  /// hole wizard, such as "M6 Tapped Hole".
  std::string callout;
  /// Holes and patterns store copies as threads of their own without any text.
  /// This is the first thread with a designation in the hole that the copy
  /// comes from. Absent if the thread has a text, and if it is not certain.
  std::optional<ThreadOriginal> original;
  bool operator==(const Thread&) const = default;
};

/// Returns a designation such as "M12x1.5".
///
/// @return Thread::size, or the size of a metric thread at the start of the
/// callout, if it is that of the major diameter. For a copy without a text that
/// of the original. Otherwise empty.
[[nodiscard]] std::string ThreadDesignation(const Thread& thread);

/// Returns the pitch in metres, for a copy without a text that of the original.
[[nodiscard]] std::optional<double> ThreadPitch(const Thread& thread) noexcept;

[[nodiscard]] const char* ToString(ThreadSide side) noexcept;
[[nodiscard]] const char* ToString(ThreadEnd end) noexcept;

}  // namespace openswfeat
#endif  // OPENSWFEAT_THREAD_H_
