// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_SRC_THREADS_H_
#define OPENSWSTEP_SRC_THREADS_H_

#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "openswfeat/thread.h"
#include "openswx/container.h"
#include "step_writer.h"

namespace openswstep::internal {
// The cosmetic threads of one configuration of a part.
struct PartThreads {
  std::vector<openswfeat::Thread> threads;
  // Whether there can be others that cannot be read.
  bool is_incomplete = false;
};
// Reads the threads that are neither suppressed nor rolled back.
[[nodiscard]] PartThreads ReadThreads(const openswx::ContainerInspection& part,
                                      const std::string& configuration);

// A cylindrical face that a thread lies on.
struct ThreadFace {
  std::size_t thread = 0;     // index in PartThreads::threads
  std::size_t placement = 0;  // index in Thread::placements
  Id face = 0;                // number of the entity in the body
};
// Finds the faces of a solid by their axis, their diameter, the side of the
// material and their position along the axis.
[[nodiscard]] std::vector<ThreadFace> FindThreadFaces(
    std::span<const openswfeat::Thread> threads, const BodyShape& body);

// A name such as "THREAD:M8;D=8;CORE=6.8;DEPTH=16;SIDE=INTERNAL". The lengths
// are in millimetres.
[[nodiscard]] std::string ThreadFaceName(const openswfeat::Thread& thread);

// Names the faces that all their threads would give the same name.
void NameThreadFaces(std::span<const openswfeat::Thread> threads,
                     std::span<const ThreadFace> faces, BodyShape& body);

// The entities that the threads of a part refer to.
struct ThreadTargets {
  Id product_shape = 0;   // PRODUCT_DEFINITION_SHAPE
  Id representation = 0;  // representation with the body of the faces
  Id context = 0;         // context of the representation
};
// Adds each face of a thread as a shape aspect with the properties of the
// thread. AP242 allows only one face for each aspect. The faces are those of
// the complete document.
void WriteThreads(std::span<const openswfeat::Thread> threads,
                  std::span<const ThreadFace> faces,
                  const ThreadTargets& targets, StepWriter& writer);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_SRC_THREADS_H_
