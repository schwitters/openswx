// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#ifndef OPENSWX_SRC_DRAWING_HIDDEN_LINE_GEOMETRY_H_
#define OPENSWX_SRC_DRAWING_HIDDEN_LINE_GEOMETRY_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <utility>
#include <vector>

#include "openswx/drawing_geometry.h"

namespace openswx {

/// Finds the parts of lines that the faces of a view hide. Projects the faces
/// once and sorts them into a grid, so that many lines can be tested.
class FaceOccluder {
public:
  FaceOccluder(std::span<const FaceTessellation> faces,
               const std::array<double, 9> &model_to_view);

  // `curve` contains the lines of the edge that `line` belongs to. Curved faces
  // that end at the edge do not hide it where their coarser mesh is before it.
  // The faces must still exist then.
  std::vector<LineVisibilitySpan> Split(const Line3D &line,
                                        std::span<const Line3D> curve = {});

private:
  struct Point {
    double x = 0.0;
    double y = 0.0;
    double depth = 0.0;
  };
  // The first and the last cell that a range covers.
  struct CellRange {
    std::size_t first = 0u;
    std::size_t last = 0u;
  };

  static Point Project(const std::array<double, 9> &matrix, Vec3 point);
  CellRange Cells(double low, double high, double origin, double size) const;
  bool EndsAt(std::size_t face, std::span<const Line3D> curve);

  struct Box {
    Vec3 low;
    Vec3 high;
  };
  // The lines of a curve with the distances at which a corner is on them. The
  // boxes are a binary tree over the lines in their order: box i contains the
  // boxes 2i + 1 and 2i + 2.
  struct CurveIndex {
    std::vector<double> tolerances;
    std::vector<Box> boxes;
  };
  static CurveIndex IndexCurve(std::span<const Line3D> curve);

  std::array<double, 9> model_to_view_;
  std::vector<std::array<Point, 3>> triangles_;
  // How far behind each triangle a line is still on its face.
  std::vector<double> depth_tolerances_;
  std::span<const FaceTessellation> faces_;
  // The index of the face of each triangle.
  std::vector<std::size_t> triangle_faces_;
  std::map<const Line3D *, CurveIndex> curves_;
  // The results of EndsAt by face and curve.
  std::map<std::pair<std::size_t, const Line3D *>, bool> ends_at_;
  std::size_t side_ = 1u;
  Vec2 origin_;
  Vec2 cell_;
  // The triangles of cell i are cell_triangles_[cell_begin_[i]] and following.
  std::vector<std::size_t> cell_begin_;
  std::vector<uint32_t> cell_triangles_;
  // The last line that each triangle was tested against.
  std::vector<uint64_t> tested_;
  uint64_t line_ = 0u;
};

} // namespace openswx

#endif // OPENSWX_SRC_DRAWING_HIDDEN_LINE_GEOMETRY_H_
