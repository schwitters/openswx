// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_EDGE_H_
#define OPENSWFEAT_EDGE_H_

/// @file
/// @brief The edges that fillets and chamfers replace.
#include <cstddef>
#include <vector>

#include "openswfeat/face_step.h"

namespace openswfeat {

/// An edge of a body as the two faces that meet there. Both have the same steps
/// as in the FaceHistory of the face. The finished body does not need to have
/// them, because later features can remove or change them. Two faces can have
/// several common edges, which are then equal.
struct Edge {
  std::vector<FaceStep> first_face;
  std::vector<FaceStep> second_face;
  bool operator==(const Edge&) const = default;
};

/// The edges that a fillet or a chamfer replaces with new faces.
struct ReplacedEdges {
  /// In the order of the stream. Also has the edges that SolidWorks has added
  /// because they continue selected ones smoothly, and those of selected faces.
  std::vector<Edge> edges;
  /// Number of further edges that cannot be read for certain.
  std::size_t unreadable = 0;
  bool operator==(const ReplacedEdges&) const = default;
};

}  // namespace openswfeat
#endif  // OPENSWFEAT_EDGE_H_
