// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_TESTS_FIXTURES_H_
#define OPENSWSTEP_TESTS_FIXTURES_H_
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <numbers>
#include <numeric>
#include <set>
#include <utility>
#include <vector>

#include "../../libopenparasolid/tests/model_test_helpers.h"
#include "../../libopenparasolid/tests/test_helpers.h"
#include "openparasolid/brep.h"

namespace openswstep::test {
using namespace openparasolid;
using namespace openparasolid::test;
inline Vector3 Sub(Vector3 a, Vector3 b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline Vector3 Unit(Vector3 a) {
  const auto n = std::hypot(a.x, a.y, a.z);
  return {a.x / n, a.y / n, a.z / n};
}
inline Vector3 Cross(Vector3 a, Vector3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
struct FixtureFin {
  uint32_t id;
  uint32_t edge;
  uint32_t vertex;
  bool forward;
  int face = -1;
  uint32_t next = 0;
  uint32_t previous = 0;
  uint32_t other = 0;
  uint32_t at_vertex = 0;
};
inline ModelFixture Polyhedron(
    std::vector<Vector3> points,
    const std::vector<std::vector<unsigned>>& polygons, bool solid = false) {
  ModelFixture f;
  struct EdgeData {
    unsigned a, b;
    uint32_t id;
    std::vector<uint32_t> fins;
    bool positive = false, negative = false;
  };
  std::map<std::pair<unsigned, unsigned>, std::size_t> edge_indices;
  std::vector<EdgeData> edges;
  std::map<uint32_t, FixtureFin> fins;
  std::vector<std::vector<uint32_t>> loops;
  for (std::size_t face = 0; face < polygons.size(); ++face) {
    std::vector<uint32_t> loop;
    const auto& polygon = polygons[face];
    for (std::size_t j = 0; j < polygon.size(); ++j) {
      const auto a = polygon[j], b = polygon[(j + 1) % polygon.size()];
      const std::pair<unsigned, unsigned> key{std::min(a, b), std::max(a, b)};
      auto [entry, inserted] = edge_indices.emplace(key, edges.size());
      if (inserted)
        edges.push_back({key.first,
                         key.second,
                         static_cast<uint32_t>(100 + edges.size()),
                         {},
                         false,
                         false});
      auto& edge = edges[entry->second];
      const bool forward = a == edge.a;
      uint32_t id = static_cast<uint32_t>(1000 + entry->second * 4);
      if (forward) {
        if (edge.positive)
          id += 2;
        else
          edge.positive = true;
      } else {
        if (edge.negative)
          id += 2;
        else {
          id += 1;
          edge.negative = true;
        }
      }
      fins.emplace(id, FixtureFin{id, edge.id, 200 + b, forward,
                                  static_cast<int>(face)});
      edge.fins.push_back(id);
      loop.push_back(id);
    }
    for (std::size_t j = 0; j < loop.size(); ++j) {
      fins[loop[j]].next = loop[(j + 1) % loop.size()];
      fins[loop[j]].previous = loop[(j + loop.size() - 1) % loop.size()];
    }
    loops.push_back(std::move(loop));
  }
  if (polygons.empty()) {
    edges.push_back({0, 1, 100, {}, false, false});
  }
  std::vector<std::vector<uint32_t>> vertex_fins(points.size());
  for (std::size_t i = 0; i < edges.size(); ++i) {
    auto& edge = edges[i];
    const auto primary = static_cast<uint32_t>(1000 + i * 4),
               secondary = primary + 1;
    if (!edge.positive)
      fins.emplace(primary, FixtureFin{primary, edge.id, 200 + edge.b, true});
    if (!edge.negative)
      fins.emplace(secondary,
                   FixtureFin{secondary, edge.id, 200 + edge.a, false});
    std::vector<uint32_t> radial{primary, secondary};
    for (const auto id : edge.fins)
      if (id != primary && id != secondary) radial.push_back(id);
    for (std::size_t j = 0; j < radial.size(); ++j)
      fins[radial[j]].other = radial[(j + 1) % radial.size()];
    vertex_fins[edge.b].push_back(primary);
    vertex_fins[edge.a].push_back(secondary);
  }
  for (const auto& list : vertex_fins)
    for (std::size_t i = 0; i < list.size(); ++i)
      fins[list[i]].at_vertex = i + 1 < list.size() ? list[i + 1] : 0;
  const auto count = static_cast<uint32_t>(polygons.size());
  f.Add(
      12, 1,
      {Pointer("owner", 0, 1040), Pointer("region", 2, 19),
       Pointer("child", 0, 12), Pointer("edge", polygons.empty() ? 0 : 100, 16),
       Pointer("vertex", 200, 18),
       ByteValue("body_type", solid              ? 1
                              : polygons.empty() ? 2
                                                 : 3)});
  f.Add(19, 2,
        {Pointer("body", 1, 12), Pointer("previous", 0, 19),
         Pointer("next", solid ? 3 : 0, 19), Pointer("shell", 4, 13),
         ByteValue("type", 'V', FieldType::kCharacter)});
  f.Add(13, 4,
        {Pointer("region", 2, 19), Pointer("next", 0, 13),
         Pointer("face",
                 solid   ? 0
                 : count ? 300
                         : 0,
                 14),
         Pointer("front_face", count ? 300 : 0, 14),
         Pointer("edge", polygons.empty() ? 100 : 0, 16),
         Pointer("vertex", 0, 18)});
  if (solid) {
    f.Add(19, 3,
          {Pointer("body", 1, 12), Pointer("previous", 2, 19),
           Pointer("next", 0, 19), Pointer("shell", 5, 13),
           ByteValue("type", 'S', FieldType::kCharacter)});
    f.Add(13, 5,
          {Pointer("region", 3, 19), Pointer("next", 0, 13),
           Pointer("face", 300, 14), Pointer("front_face", 0, 14),
           Pointer("edge", 0, 16), Pointer("vertex", 0, 18)});
  }
  for (std::size_t i = 0; i < points.size(); ++i) {
    f.Add(18, static_cast<uint32_t>(200 + i),
          {Pointer("owner", 1, 1029),
           Pointer("halfedge", vertex_fins[i].empty() ? 0 : vertex_fins[i][0],
                   17),
           Pointer("previous", i ? static_cast<uint32_t>(199 + i) : 0, 18),
           Pointer("next",
                   i + 1 < points.size() ? static_cast<uint32_t>(201 + i) : 0,
                   18),
           Pointer("point", static_cast<uint32_t>(500 + i), 29)});
    f.Add(29, static_cast<uint32_t>(500 + i),
          {Numbers("position", {points[i].x, points[i].y, points[i].z},
                   FieldType::kVector)});
  }
  for (std::size_t i = 0; i < edges.size(); ++i) {
    const auto& edge = edges[i];
    f.Add(16, edge.id,
          {Pointer("owner", polygons.empty() ? 4 : 1, 1029),
           Pointer("previous", i ? edges[i - 1].id : 0, 16),
           Pointer("next", i + 1 < edges.size() ? edges[i + 1].id : 0, 16),
           Pointer("halfedge", static_cast<uint32_t>(1000 + i * 4), 17),
           Pointer("curve", static_cast<uint32_t>(4000 + i), 1008)});
    const auto p = points[edge.a], d = Unit(Sub(points[edge.b], p));
    f.Add(30, static_cast<uint32_t>(4000 + i),
          {Numbers("origin", {p.x, p.y, p.z}, FieldType::kVector),
           Numbers("direction", {d.x, d.y, d.z}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
  }
  for (const auto& [id, fin] : fins) {
    f.Add(
        17, id,
        {Pointer("edge", fin.edge, 16), Pointer("vertex", fin.vertex, 18),
         Pointer("other", fin.other, 17),
         Pointer("loop",
                 fin.face >= 0 ? static_cast<uint32_t>(600 + fin.face) : 0, 15),
         Pointer("forward", fin.next, 17),
         Pointer("backward", fin.previous, 17), Pointer("curve", 0, 1008),
         Pointer("next_at_vx", fin.at_vertex, 17),
         ByteValue("sense", fin.forward ? '+' : '-', FieldType::kCharacter)});
  }
  for (uint32_t i = 0; i < count; ++i) {
    const auto& polygon = polygons[i];
    const auto p = points[polygon[0]], x = Unit(Sub(points[polygon[1]], p)),
               n = Unit(Cross(x, Sub(points[polygon[2]], p)));
    f.Add(15, 600 + i,
          {Pointer("face", 300 + i, 14), Pointer("halfedge", loops[i][0], 17),
           Pointer("next", 0, 15)});
    f.Add(14, 300 + i,
          {Pointer("loop", 600 + i, 15), Pointer("surface", 700 + i, 1006),
           Pointer("shell", solid ? 5 : 4, 13), Pointer("front_shell", 4, 13),
           Pointer("previous", i ? 299 + i : 0, 14),
           Pointer("next", i + 1 < count ? 301 + i : 0, 14),
           Pointer("previous_front", i ? 299 + i : 0, 14),
           Pointer("next_front", i + 1 < count ? 301 + i : 0, 14),
           ByteValue("sense", '+', FieldType::kCharacter)});
    f.Add(50, 700 + i,
          {Numbers("origin", {p.x, p.y, p.z}, FieldType::kVector),
           Numbers("normal", {n.x, n.y, n.z}, FieldType::kVector),
           Numbers("x_axis", {x.x, x.y, x.z}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
  }
  return f;
}
inline ModelFixture Square() {
  return Polyhedron({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}},
                    {{0, 1, 2, 3}});
}
inline ModelFixture Tetrahedron() {
  return Polyhedron({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
                    {{0, 2, 1}, {0, 1, 3}, {0, 3, 2}, {1, 2, 3}}, true);
}
inline void Set(ModelFixture& f, uint32_t id, const char* name,
                uint64_t value) {
  for (auto& node : f.report.nodes)
    if (node.index == id) {
      const auto& fields =
          f.report.schemas[node.schema_index].definition.fields;
      for (std::size_t i = 0; i < fields.size(); ++i)
        if (fields[i].name == name) {
          node.fields[i].values[0] = value;
          return;
        }
    }
}
inline void RemoveNode(ModelFixture& f, uint32_t id) {
  std::erase_if(f.report.nodes,
                [id](const auto& node) { return node.index == id; });
}
// Polynomial parabola or exact rational quarter circle. The multi-span variant
// exercises nonuniform knots, nonplanar controls and unequal positive weights.
inline ModelFixture SplineWire(bool rational = false, bool multi = false,
                               bool reverse = false, bool wrapped = false,
                               bool translated = false) {
  std::vector<Vector3> points =
      rational && !multi
          ? std::vector<Vector3>{{1, 0, 0}, {1, 1, 0}, {0, 1, 0}}
          : std::vector<Vector3>{{0, 0, 0}, {1, 1, 0}, {2, 0, 0}};
  if (multi) points = {{0, 0, 0}, {1, 1, 0}, {2, -1, 1}, {3, 1, 1}, {4, 0, 0}};
  if (translated)
    for (auto& p : points) p = {p.y + 10, p.z - 20, p.x + 30};
  const auto a = reverse ? points.back() : points.front();
  const auto b = reverse ? points.front() : points.back();
  auto f = Polyhedron({a, b}, {});
  RemoveNode(f, 4000);
  f.Add(134, 4000,
        {Pointer("nurbs", 8000, 136),
         ByteValue("sense", reverse ? '-' : '+', FieldType::kCharacter)});
  f.Add(136, 8000,
        {Integer("degree", 2, FieldType::kShort),
         Integer("n_vertices", static_cast<int64_t>(points.size())),
         Integer("vertex_dim", rational ? 4 : 3, FieldType::kShort),
         Integer("n_knots", multi ? 4 : 2), ByteValue("knot_type", 0),
         Logical("periodic", false), Logical("closed", false),
         Logical("rational", rational), ByteValue("curve_form", 0),
         Pointer("bspline_vertices", 8001, 45), Pointer("knots", 8002, 128),
         Pointer("knot_mult", 8003, 127)});
  std::vector<ScalarValue> controls;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const double weight = !rational ? 1
                          : multi   ? (i % 2 ? 2 : 1)
                                    : (i == 1 ? std::sqrt(.5) : 1);
    for (double value : {points[i].x, points[i].y, points[i].z})
      controls.emplace_back(value * weight);
    if (rational) controls.emplace_back(weight);
  }
  f.Add(45, 8001, {Array("vertices", FieldType::kDouble, std::move(controls))});
  f.Add(128, 8002,
        {Array("knots", FieldType::kDouble,
               multi ? std::vector<ScalarValue>{2., 3., 5., 7.}
                     : std::vector<ScalarValue>{2., 7.})});
  f.Add(127, 8003,
        {Array("multiplicities", FieldType::kShort,
               multi ? std::vector<ScalarValue>{int64_t{3}, int64_t{1},
                                                int64_t{1}, int64_t{3}}
                     : std::vector<ScalarValue>{int64_t{3}, int64_t{3}})});
  if (wrapped) {
    f.Add(133, 8004,
          {Pointer("basis_curve", 4000, 1008),
           Numbers("point_1", {a.x, a.y, a.z}, FieldType::kVector),
           Numbers("point_2", {b.x, b.y, b.z}, FieldType::kVector),
           Numbers("parm_1", {reverse ? 7. : 2.}),
           Numbers("parm_2", {reverse ? 2. : 7.}),
           ByteValue("sense", '+', FieldType::kCharacter)});
    Set(f, 100, "curve", 8004);
  }
  return f;
}
inline ModelFixture TrimmedSplineWire(bool rational = false, bool multi = false,
                                      bool reverse = false, bool nested = false,
                                      double low = 2.5, double high = 6.) {
  auto f = SplineWire(rational, multi, reverse, nested);
  const auto model = ModelBuilder::Build(f.report).value();
  const auto first = reverse ? high : low, last = reverse ? low : high;
  const auto a = EvaluateCurve(model, NodeId{4000}, first).value().position;
  const auto b = EvaluateCurve(model, NodeId{4000}, last).value().position;
  for (auto& node : f.report.nodes) {
    if (node.index == 500) node.fields[0].values = {a.x, a.y, a.z};
    if (node.index == 501) node.fields[0].values = {b.x, b.y, b.z};
  }
  f.Add(133, 8005,
        {Pointer("basis_curve", nested ? 8004 : 4000, 1008),
         Numbers("point_1", {a.x, a.y, a.z}, FieldType::kVector),
         Numbers("point_2", {b.x, b.y, b.z}, FieldType::kVector),
         Numbers("parm_1", {first}), Numbers("parm_2", {last}),
         ByteValue("sense", '+', FieldType::kCharacter)});
  Set(f, 100, "curve", 8005);
  return f;
}
inline ModelFixture TwoSplineSections(bool rational = false) {
  auto f = TrimmedSplineWire(rational, true, false, false, 2.25, 3.5);
  const auto model = ModelBuilder::Build(f.report).value();
  const auto a = EvaluateCurve(model, NodeId{4000}, 4.5).value().position;
  const auto b = EvaluateCurve(model, NodeId{4000}, 6.75).value().position;
  Set(f, 100, "next", 101);
  Set(f, 201, "next", 202);
  f.Add(16, 101,
        {Pointer("owner", 4, 1029), Pointer("previous", 100, 16),
         Pointer("next", 0, 16), Pointer("halfedge", 1002, 17),
         Pointer("curve", 8006, 1008)});
  for (uint32_t id : {1002, 1003})
    f.Add(
        17, id,
        {Pointer("edge", 101, 16),
         Pointer("vertex", id == 1002 ? 203 : 202, 18),
         Pointer("other", id == 1002 ? 1003 : 1002, 17), Pointer("loop", 0, 15),
         Pointer("forward", 0, 17), Pointer("backward", 0, 17),
         Pointer("curve", 0, 1008), Pointer("next_at_vx", 0, 17),
         ByteValue("sense", id == 1002 ? '+' : '-', FieldType::kCharacter)});
  for (uint32_t id : {202, 203}) {
    f.Add(18, id,
          {Pointer("owner", 1, 1029),
           Pointer("halfedge", id == 202 ? 1003 : 1002, 17),
           Pointer("previous", id - 1, 18),
           Pointer("next", id == 202 ? 203 : 0, 18),
           Pointer("point", id + 300, 29)});
    const auto p = id == 202 ? a : b;
    f.Add(29, id + 300,
          {Numbers("position", {p.x, p.y, p.z}, FieldType::kVector)});
  }
  f.Add(133, 8006,
        {Pointer("basis_curve", 4000, 1008),
         Numbers("point_1", {a.x, a.y, a.z}, FieldType::kVector),
         Numbers("point_2", {b.x, b.y, b.z}, FieldType::kVector),
         Numbers("parm_1", {4.5}), Numbers("parm_2", {6.75}),
         ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
inline ModelFixture UnclampedSplineWire(bool rational = false,
                                        bool reverse = false,
                                        bool partial = false,
                                        bool inactive_knots = false) {
  auto f = SplineWire(rational, false, reverse);
  std::vector<ScalarValue> knots, multiplicities;
  if (inactive_knots) {
    knots = {-1., 2., 7., 10.};
    multiplicities = {int64_t{1}, int64_t{2}, int64_t{2}, int64_t{1}};
  } else {
    knots = {-2., 0., 2., 3., 7., 9., 11.};
    multiplicities.assign(7, int64_t{1});
    std::vector<ScalarValue> controls;
    const std::array<Vector3, 4> poles{
        {{0, 0, 0}, {1, .1, 0}, {2, -.1, .1}, {3, 0, 0}}};
    for (std::size_t i = 0; i < poles.size(); ++i) {
      const double weight = rational ? double(1 + i % 3) : 1.;
      for (double value : {poles[i].x, poles[i].y, poles[i].z})
        controls.emplace_back(value * weight);
      if (rational) controls.emplace_back(weight);
    }
    RemoveNode(f, 8001);
    f.Add(45, 8001,
          {Array("vertices", FieldType::kDouble, std::move(controls))});
  }
  for (auto& node : f.report.nodes)
    if (node.index == 8000) {
      const auto& fields =
          f.report.schemas[node.schema_index].definition.fields;
      for (std::size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].name == "n_vertices")
          node.fields[i].values = {int64_t{inactive_knots ? 3 : 4}};
        if (fields[i].name == "n_knots")
          node.fields[i].values = {static_cast<int64_t>(knots.size())};
      }
    }
  RemoveNode(f, 8002);
  RemoveNode(f, 8003);
  f.Add(128, 8002, {Array("knots", FieldType::kDouble, std::move(knots))});
  f.Add(
      127, 8003,
      {Array("multiplicities", FieldType::kShort, std::move(multiplicities))});
  const auto model = ModelBuilder::Build(f.report).value();
  const double low = partial ? 2.5 : 2, high = partial ? 6.5 : 7;
  const auto first = reverse ? high : low, last = reverse ? low : high;
  const auto a = EvaluateCurve(model, NodeId{4000}, first).value().position;
  const auto b = EvaluateCurve(model, NodeId{4000}, last).value().position;
  for (auto& node : f.report.nodes) {
    if (node.index == 500) node.fields[0].values = {a.x, a.y, a.z};
    if (node.index == 501) node.fields[0].values = {b.x, b.y, b.z};
  }
  if (partial) {
    f.Add(133, 8004,
          {Pointer("basis_curve", 4000, 1008),
           Numbers("point_1", {a.x, a.y, a.z}, FieldType::kVector),
           Numbers("point_2", {b.x, b.y, b.z}, FieldType::kVector),
           Numbers("parm_1", {first}), Numbers("parm_2", {last}),
           ByteValue("sense", '+', FieldType::kCharacter)});
    Set(f, 100, "curve", 8004);
  }
  return f;
}
// Groups source faces into one face's ordered loop list, retaining fin/edge
// identities. The first face in each group supplies the surface and sense.
inline void MergeFaceLoops(ModelFixture& f,
                           const std::vector<std::vector<uint32_t>>& groups) {
  for (const auto& group : groups) {
    for (std::size_t i = 0; i < group.size(); ++i) {
      Set(f, 600 + group[i], "face", 300 + group.front());
      Set(f, 600 + group[i], "next",
          i + 1 < group.size() ? 600 + group[i + 1] : 0);
      if (i != 0) {
        RemoveNode(f, 300 + group[i]);
        RemoveNode(f, 700 + group[i]);
      }
    }
  }
  std::vector<uint32_t> faces;
  for (const auto& node : f.report.nodes)
    if (node.node_type == 14) faces.push_back(node.index);
  std::sort(faces.begin(), faces.end());
  for (std::size_t i = 0; i < faces.size(); ++i) {
    for (const char* field : {"previous", "previous_front"})
      Set(f, faces[i], field, i ? faces[i - 1] : 0);
    for (const char* field : {"next", "next_front"})
      Set(f, faces[i], field, i + 1 < faces.size() ? faces[i + 1] : 0);
  }
}
inline ModelFixture PlanarFace(const std::vector<Vector3>& points,
                               const std::vector<std::vector<unsigned>>& loops,
                               bool hole_first = false) {
  auto f = Polyhedron(points, loops);
  std::vector<uint32_t> group;
  for (std::size_t i = 0; i < loops.size(); ++i)
    group.push_back(static_cast<uint32_t>(i));
  MergeFaceLoops(f, {group});
  for (auto& node : f.report.nodes)
    if (node.index == 700) {
      node.fields[0].values = {0., 0., 0.};
      node.fields[1].values = {0., 0., 1.};
      node.fields[2].values = {1., 0., 0.};
    }
  if (hole_first && loops.size() > 1) {
    Set(f, 300, "loop", 601);
    Set(f, 600, "next", loops.size() > 2 ? 602 : 0);
    Set(f, 601, "next", 600);
  }
  return f;
}
inline ModelFixture PerforatedSheet(bool hole_first = false) {
  return PlanarFace({{0, 0, 0},
                     {4, 0, 0},
                     {4, 4, 0},
                     {0, 4, 0},
                     {1, 1, 0},
                     {1, 3, 0},
                     {3, 3, 0},
                     {3, 1, 0}},
                    {{0, 1, 2, 3}, {4, 5, 6, 7}}, hole_first);
}
inline ModelFixture TwoHoleSheet() {
  return PlanarFace({{0, 0, 0},
                     {6, 0, 0},
                     {6, 4, 0},
                     {0, 4, 0},
                     {1, 1, 0},
                     {1, 2, 0},
                     {2, 2, 0},
                     {2, 1, 0},
                     {3, 1, 0},
                     {3, 2, 0},
                     {5, 2, 0},
                     {5, 1, 0}},
                    {{0, 1, 2, 3}, {4, 5, 6, 7}, {8, 9, 10, 11}}, true);
}
inline ModelFixture PerforatedPrism() {
  auto f = Polyhedron({{0, 0, 0},
                       {4, 0, 0},
                       {4, 4, 0},
                       {0, 4, 0},
                       {1, 1, 0},
                       {3, 1, 0},
                       {3, 3, 0},
                       {1, 3, 0},
                       {0, 0, 1},
                       {4, 0, 1},
                       {4, 4, 1},
                       {0, 4, 1},
                       {1, 1, 1},
                       {3, 1, 1},
                       {3, 3, 1},
                       {1, 3, 1}},
                      {{0, 3, 2, 1},
                       {4, 5, 6, 7},
                       {8, 9, 10, 11},
                       {12, 15, 14, 13},
                       {0, 1, 9, 8},
                       {1, 2, 10, 9},
                       {2, 3, 11, 10},
                       {3, 0, 8, 11},
                       {4, 12, 13, 5},
                       {5, 13, 14, 6},
                       {6, 14, 15, 7},
                       {7, 15, 12, 4}},
                      true);
  MergeFaceLoops(f, {{0, 1}, {2, 3}});
  return f;
}
inline ModelFixture NegativePerforatedSheet() {
  auto f = PerforatedSheet(true);
  Set(f, 300, "sense", '-');
  for (auto& node : f.report.nodes)
    if (node.index == 700) node.fields[1].values = {0., 0., -1.};
  return f;
}
inline ModelFixture RotateAndTranslate(ModelFixture f) {
  for (auto& node : f.report.nodes) {
    if (node.node_type != 29 && node.node_type != 30 && node.node_type != 31 &&
        node.node_type != 32 && node.node_type != 50 && node.node_type != 51 &&
        node.node_type != 52 && node.node_type != 53 && node.node_type != 54 &&
        node.node_type != 68 && node.node_type != 133)
      continue;
    const auto& definitions =
        f.report.schemas[node.schema_index].definition.fields;
    for (std::size_t i = 0; i < definitions.size(); ++i) {
      if (definitions[i].type != FieldType::kVector) continue;
      const auto old = node.fields[i].values;
      if (!std::holds_alternative<double>(old[0])) continue;
      const bool point =
          definitions[i].name == "position" ||
          definitions[i].name == "origin" || definitions[i].name == "center" ||
          definitions[i].name == "base" || definitions[i].name == "start" ||
          definitions[i].name == "end" || definitions[i].name == "point_1" ||
          definitions[i].name == "point_2";
      node.fields[i].values = {std::get<double>(old[1]) + (point ? 1e6 : 0),
                               std::get<double>(old[2]) + (point ? -2e6 : 0),
                               std::get<double>(old[0]) + (point ? 3e6 : 0)};
    }
  }
  return f;
}
inline ModelFixture ObliquePerforatedSheet() {
  return RotateAndTranslate(PerforatedSheet(true));
}
inline ModelFixture Conic(bool ellipse = false, bool ring = false,
                          bool reverse = false) {
  auto f = Polyhedron({{ellipse ? 2. : 1., 0, 0}, {0, 1, 0}}, {});
  RemoveNode(f, 4000);
  if (ellipse)
    f.Add(32, 4000,
          {Numbers("center", {0, 0, 0}, FieldType::kVector),
           Numbers("normal", {0, 0, 1}, FieldType::kVector),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           Numbers("major_radius", {2}), Numbers("minor_radius", {1}),
           ByteValue("sense", reverse ? '-' : '+', FieldType::kCharacter)});
  else
    f.Add(31, 4000,
          {Numbers("center", {0, 0, 0}, FieldType::kVector),
           Numbers("normal", {0, 0, 1}, FieldType::kVector),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           Numbers("radius", {1}),
           ByteValue("sense", reverse ? '-' : '+', FieldType::kCharacter)});
  if (ring) {
    Set(f, 1, "vertex", 0);
    Set(f, 1000, "vertex", 0);
    Set(f, 1001, "vertex", 0);
    RemoveNode(f, 200);
    RemoveNode(f, 201);
  }
  return f;
}
struct ConicLoopSpec {
  Vector3 center{0, 0, 0};
  double major = 1;
  double minor = 1;
  bool ellipse = false;
  bool reverse_curve = false;
  bool reverse_fin = false;
  bool reverse_normal = false;
};
inline ModelFixture ConicSheet(
    const std::vector<ConicLoopSpec>& loops = {ConicLoopSpec{}},
    bool named_seams = false) {
  ModelFixture f;
  f.Add(12, 1,
        {Pointer("owner", 0, 1040), Pointer("region", 2, 19),
         Pointer("child", 0, 12), Pointer("edge", 100, 16),
         Pointer("vertex", named_seams ? 200 : 0, 18),
         ByteValue("body_type", 3)});
  f.Add(19, 2,
        {Pointer("body", 1, 12), Pointer("previous", 0, 19),
         Pointer("next", 0, 19), Pointer("shell", 4, 13),
         ByteValue("type", 'V', FieldType::kCharacter)});
  f.Add(13, 4,
        {Pointer("region", 2, 19), Pointer("next", 0, 13),
         Pointer("face", 300, 14), Pointer("front_face", 300, 14),
         Pointer("edge", 0, 16), Pointer("vertex", 0, 18)});
  f.Add(14, 300,
        {Pointer("loop", 600, 15), Pointer("surface", 700, 1006),
         Pointer("shell", 4, 13), Pointer("front_shell", 4, 13),
         Pointer("previous", 0, 14), Pointer("next", 0, 14),
         Pointer("previous_front", 0, 14), Pointer("next_front", 0, 14),
         ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(50, 700,
        {Numbers("origin", {0, 0, 0}, FieldType::kVector),
         Numbers("normal", {0, 0, 1}, FieldType::kVector),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  for (uint32_t i = 0; i < loops.size(); ++i) {
    const auto& spec = loops[i];
    const uint32_t positive = 1000 + 2 * i, negative = positive + 1;
    const uint32_t used = spec.reverse_fin ? negative : positive;
    f.Add(15, 600 + i,
          {Pointer("face", 300, 14), Pointer("halfedge", used, 17),
           Pointer("next", i + 1 < loops.size() ? 601 + i : 0, 15)});
    f.Add(
        16, 100 + i,
        {Pointer("owner", 1, 1029), Pointer("previous", i ? 99 + i : 0, 16),
         Pointer("next", i + 1 < loops.size() ? 101 + i : 0, 16),
         Pointer("halfedge", positive, 17), Pointer("curve", 4000 + i, 1008)});
    for (const uint32_t id : {positive, negative}) {
      const bool in_loop = id == used;
      f.Add(
          17, id,
          {Pointer("edge", 100 + i, 16),
           Pointer("vertex", named_seams ? 200 + i : 0, 18),
           Pointer("other", id == positive ? negative : positive, 17),
           Pointer("loop", in_loop ? 600 + i : 0, 15),
           Pointer("forward", in_loop ? id : 0, 17),
           Pointer("backward", in_loop ? id : 0, 17), Pointer("curve", 0, 1008),
           Pointer("next_at_vx", named_seams && id == positive ? negative : 0,
                   17),
           ByteValue("sense", id == positive ? '+' : '-',
                     FieldType::kCharacter)});
    }
    if (named_seams) {
      f.Add(18, 200 + i,
            {Pointer("owner", 1, 1029), Pointer("halfedge", positive, 17),
             Pointer("previous", i ? 199 + i : 0, 18),
             Pointer("next", i + 1 < loops.size() ? 201 + i : 0, 18),
             Pointer("point", 500 + i, 29)});
      f.Add(29, 500 + i,
            {Numbers("position",
                     {spec.center.x + spec.major, spec.center.y, spec.center.z},
                     FieldType::kVector)});
    }
    const auto normal = spec.reverse_normal ? -1. : 1.;
    if (spec.ellipse)
      f.Add(32, 4000 + i,
            {Numbers("center", {spec.center.x, spec.center.y, spec.center.z},
                     FieldType::kVector),
             Numbers("normal", {0, 0, normal}, FieldType::kVector),
             Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
             Numbers("major_radius", {spec.major}),
             Numbers("minor_radius", {spec.minor}),
             ByteValue("sense", spec.reverse_curve ? '-' : '+',
                       FieldType::kCharacter)});
    else
      f.Add(31, 4000 + i,
            {Numbers("center", {spec.center.x, spec.center.y, spec.center.z},
                     FieldType::kVector),
             Numbers("normal", {0, 0, normal}, FieldType::kVector),
             Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
             Numbers("radius", {spec.major}),
             ByteValue("sense", spec.reverse_curve ? '-' : '+',
                       FieldType::kCharacter)});
  }
  return f;
}
inline uint32_t PointerValue(const ModelFixture& f, uint32_t id,
                             const char* field) {
  for (const auto& node : f.report.nodes) {
    if (node.index != id) continue;
    const auto& fields = f.report.schemas[node.schema_index].definition.fields;
    for (std::size_t i = 0; i < fields.size(); ++i)
      if (fields[i].name == field)
        return static_cast<uint32_t>(
            std::get<uint64_t>(node.fields[i].values[0]));
  }
  return 0;
}
// Append donor FACE 300's source loops and exact curve/vertex graph.
// Each call uses a disjoint offset for all imported node identities.
inline void AppendFaceLoops(ModelFixture& f, const ModelFixture& donor,
                            uint32_t face, bool hole_first, uint32_t offset) {
  uint32_t last_edge = 0, last_vertex = 0;
  for (const auto& node : f.report.nodes) {
    if (node.node_type == 16 && !PointerValue(f, node.index, "next"))
      last_edge = node.index;
    if (node.node_type == 18 && !PointerValue(f, node.index, "next"))
      last_vertex = node.index;
  }
  const auto first_loop = PointerValue(f, face, "loop");
  auto last_loop = first_loop;
  while (const auto next = PointerValue(f, last_loop, "next")) last_loop = next;
  const auto imported_loop = PointerValue(donor, 300, "loop") + offset;
  auto imported_last = imported_loop - offset;
  while (const auto next = PointerValue(donor, imported_last, "next"))
    imported_last = next;
  for (const auto& node : donor.report.nodes) {
    if (node.node_type != 15 && node.node_type != 16 && node.node_type != 17 &&
        node.node_type != 18 && node.node_type != 29 && node.node_type != 30 &&
        node.node_type != 31 && node.node_type != 32 && node.node_type != 45 &&
        node.node_type != 127 && node.node_type != 128 &&
        node.node_type != 133 && node.node_type != 134 && node.node_type != 136)
      continue;
    const auto& definitions =
        donor.report.schemas[node.schema_index].definition.fields;
    std::vector<ModelField> fields;
    for (std::size_t i = 0; i < definitions.size(); ++i) {
      auto values = node.fields[i].values;
      if (definitions[i].type == FieldType::kPointer) {
        auto& value = std::get<uint64_t>(values[0]);
        if (value == 300)
          value = face;
        else if (value >= 100)
          value += offset;
      }
      fields.push_back({definitions[i], std::move(values)});
    }
    f.Add(node.node_type, node.index + offset, std::move(fields));
  }
  const auto edge = PointerValue(donor, 1, "edge") + offset;
  Set(f, last_edge, "next", edge);
  Set(f, edge, "previous", last_edge);
  if (const auto vertex = PointerValue(donor, 1, "vertex")) {
    if (last_vertex)
      Set(f, last_vertex, "next", vertex + offset);
    else
      Set(f, 1, "vertex", vertex + offset);
    Set(f, vertex + offset, "previous", last_vertex);
  }
  if (hole_first) {
    Set(f, face, "loop", imported_loop);
    Set(f, imported_last + offset, "next", first_loop);
  } else
    Set(f, last_loop, "next", imported_loop);
}
inline void AddConicFaceLoops(ModelFixture& f, uint32_t face,
                              const std::vector<ConicLoopSpec>& specs,
                              bool named_seams = false, bool hole_first = false,
                              uint32_t offset = 10000) {
  AppendFaceLoops(f, ConicSheet(specs, named_seams), face, hole_first, offset);
}
inline ModelFixture PolygonCircularHoles(bool polygon_hole = false,
                                         bool hole_first = false,
                                         bool named_seams = false,
                                         bool concave = false) {
  std::vector<Vector3> points{{0, 0, 0}, {12, 0, 0}, {12, 8, 0}, {0, 8, 0}};
  std::vector<std::vector<unsigned>> loops{{0, 1, 2, 3}};
  if (concave) {
    points = {{0, 0, 0}, {12, 0, 0}, {12, 8, 0}, {8, 8, 0},
              {8, 6, 0}, {4, 6, 0},  {4, 8, 0},  {0, 8, 0}};
    loops = {{0, 1, 2, 3, 4, 5, 6, 7}};
  }
  if (polygon_hole) {
    const auto first = static_cast<unsigned>(points.size());
    points.insert(points.end(), {{5, 3, 0}, {5, 5, 0}, {7, 5, 0}, {7, 3, 0}});
    loops.push_back({first, first + 1, first + 2, first + 3});
  }
  auto f = PlanarFace(points, loops, polygon_hole);
  ConicLoopSpec hole;
  hole.center = {3, 4, 0};
  hole.reverse_curve = true;
  auto second = hole;
  second.center = {9, 4, 0};
  AddConicFaceLoops(f, 300, {hole, second}, named_seams, hole_first);
  return f;
}
inline ModelFixture CircularPolygonHoles(bool two_polygons = false,
                                         bool circular_hole = false,
                                         bool outer_first = false,
                                         bool named_seams = false,
                                         bool concave_hole = false) {
  std::vector<Vector3> points{{-1, -1, 0}, {-1, 1, 0}, {1, 1, 0}, {1, -1, 0}};
  std::vector<std::vector<unsigned>> loops{{0, 1, 2, 3}};
  if (two_polygons) {
    points = {{-3, -1, 0}, {-3, 1, 0}, {-1, 1, 0}, {-1, -1, 0},
              {1, -1, 0},  {1, 1, 0},  {3, 1, 0},  {3, -1, 0}};
    loops = {{0, 1, 2, 3}, {4, 5, 6, 7}};
  } else if (concave_hole) {
    points = {{-1, -1, 0}, {-1, 1, 0}, {0, 1, 0},
              {0, 0, 0},   {1, 0, 0},  {1, -1, 0}};
    loops = {{0, 1, 2, 3, 4, 5}};
  }
  auto f = PlanarFace(points, loops);
  ConicLoopSpec outer;
  outer.major = 6;
  std::vector<ConicLoopSpec> circles{outer};
  if (circular_hole) {
    ConicLoopSpec inner;
    inner.center = {0, 3, 0};
    inner.reverse_curve = true;
    circles.push_back(inner);
  }
  AddConicFaceLoops(f, 300, circles, named_seams, outer_first);
  return f;
}
inline ModelFixture ReorderedCircularPolygonHoles() {
  auto f = CircularPolygonHoles(false, true);
  Set(f, 600, "next", 10601);
  Set(f, 10601, "next", 10600);
  Set(f, 10600, "next", 0);
  return f;
}
inline ModelFixture CircularAnnulus(bool hole_first = false,
                                    bool named_seams = false) {
  ConicLoopSpec outer;
  outer.major = 3;
  ConicLoopSpec inner;
  inner.reverse_curve = true;
  return ConicSheet(
      hole_first ? std::vector{inner, outer} : std::vector{outer, inner},
      named_seams);
}
inline ModelFixture CircularHoles() {
  ConicLoopSpec outer;
  outer.major = 4;
  ConicLoopSpec inner;
  inner.center = {-2, 0, 0};
  inner.reverse_curve = true;
  auto second = inner;
  second.center = {2, 0, 0};
  return ConicSheet({inner, second, outer});
}
// Builds circular caps and one or two complete cylindrical bands. Every
// boundary edge is shared by its cap and mantle using opposite source fins.
inline ModelFixture Cylinder(bool tube = false, bool named_seams = false,
                             bool solid = true, bool mantle_only = false) {
  ConicLoopSpec bottom;
  bottom.major = 3;
  bottom.reverse_fin = true;
  auto top = bottom;
  top.center.z = 2;
  top.reverse_fin = false;
  std::vector<ConicLoopSpec> circles{bottom, top};
  if (tube) {
    auto inner_bottom = bottom;
    inner_bottom.major = 1;
    inner_bottom.reverse_fin = false;
    auto inner_top = inner_bottom;
    inner_top.center.z = 2;
    inner_top.reverse_fin = true;
    circles.insert(circles.end(), {inner_bottom, inner_top});
  }
  auto f = ConicSheet(circles, named_seams);
  Set(f, 1, "body_type", solid ? 1 : 3);
  if (solid) {
    Set(f, 2, "next", 3);
    Set(f, 4, "face", 0);
    f.Add(19, 3,
          {Pointer("body", 1, 12), Pointer("previous", 2, 19),
           Pointer("next", 0, 19), Pointer("shell", 5, 13),
           ByteValue("type", 'S', FieldType::kCharacter)});
    f.Add(13, 5,
          {Pointer("region", 3, 19), Pointer("next", 0, 13),
           Pointer("face", 300, 14), Pointer("front_face", 0, 14),
           Pointer("edge", 0, 16), Pointer("vertex", 0, 18)});
  }
  const uint32_t count = tube ? 4 : 3;
  for (uint32_t i = 0; i < count; ++i) {
    if (i == 0) RemoveNode(f, 300);
    f.Add(14, 300 + i,
          {Pointer("loop",
                   i < 2    ? 600 + i
                   : i == 2 ? 604
                            : 606,
                   15),
           Pointer("surface", 700 + i, 1006),
           Pointer("shell", solid ? 5 : 4, 13), Pointer("front_shell", 4, 13),
           Pointer("previous", i ? 299 + i : 0, 14),
           Pointer("next", i + 1 < count ? 301 + i : 0, 14),
           Pointer("previous_front", i ? 299 + i : 0, 14),
           Pointer("next_front", i + 1 < count ? 301 + i : 0, 14),
           ByteValue("sense", i == 0 || i == 3 ? '-' : '+',
                     FieldType::kCharacter)});
  }
  Set(f, 600, "next", tube ? 602 : 0);
  Set(f, 601, "face", 301);
  Set(f, 601, "next", tube ? 603 : 0);
  if (tube) {
    Set(f, 602, "next", 0);
    Set(f, 603, "next", 0);
    Set(f, 603, "face", 301);
  }
  f.Add(50, 701,
        {Numbers("origin", {0, 0, 2}, FieldType::kVector),
         Numbers("normal", {0, 0, 1}, FieldType::kVector),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  for (uint32_t mantle = 0; mantle < (tube ? 2u : 1u); ++mantle) {
    f.Add(51, 702 + mantle,
          {Numbers("origin", {0, 0, 0}, FieldType::kVector),
           Numbers("axis", {0, 0, 1}, FieldType::kVector),
           Numbers("radius", {mantle ? 1. : 3.}),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
    const uint32_t first_loop = 604 + mantle * 2;
    const uint32_t first_fin = mantle ? 1005 : 1000;
    const uint32_t second_fin = mantle ? 1006 : 1003;
    for (uint32_t j = 0; j < 2; ++j) {
      const uint32_t fin = j ? second_fin : first_fin;
      f.Add(15, first_loop + j,
            {Pointer("face", 302 + mantle, 14), Pointer("halfedge", fin, 17),
             Pointer("next", j ? 0 : first_loop + 1, 15)});
      Set(f, fin, "loop", first_loop + j);
      Set(f, fin, "forward", fin);
      Set(f, fin, "backward", fin);
    }
  }
  if (mantle_only) {
    for (const auto id : {300u, 301u, 600u, 601u, 700u, 701u})
      RemoveNode(f, id);
    Set(f, 4, "face", 302);
    Set(f, 4, "front_face", 302);
    Set(f, 302, "previous", 0);
    Set(f, 302, "previous_front", 0);
    for (const uint32_t fin : {1001u, 1002u}) {
      Set(f, fin, "loop", 0);
      Set(f, fin, "forward", 0);
      Set(f, fin, "backward", 0);
    }
  }
  return f;
}
inline ModelFixture SphericalBand(double lower = 0, double upper = 3,
                                  bool tube = false, bool named_seams = false,
                                  bool solid = true, bool mantle_only = false) {
  auto f = Cylinder(tube, named_seams, solid, mantle_only);
  const double radii[]{std::sqrt(25 - lower * lower),
                       std::sqrt(25 - upper * upper)};
  for (auto& node : f.report.nodes) {
    if (node.index >= 4000 && node.index <= 4003) {
      const auto i = node.index - 4000;
      node.fields[0].values = {0., 0., i % 2 ? upper : lower};
      if (i < 2) node.fields[3].values = {radii[i]};
    }
    if (node.index == 700 || node.index == 701)
      node.fields[0].values = {0., 0., node.index == 700 ? lower : upper};
    if (node.index >= 500 && node.index <= 503) {
      const auto i = node.index - 500;
      node.fields[0].values = {i < 2 ? radii[i] : 1., 0.,
                               i % 2 ? upper : lower};
    }
  }
  RemoveNode(f, 702);
  f.Add(
      53, 702,
      {Numbers("center", {0, 0, 0}, FieldType::kVector),
       Numbers("axis", {0, 0, 1}, FieldType::kVector),
       Numbers("x_axis", {1, 0, 0}, FieldType::kVector), Numbers("radius", {5}),
       ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
inline ModelFixture SphericalCap(double level = 3, bool north = true,
                                 bool named_seams = false, bool solid = true) {
  ConicLoopSpec circle;
  circle.center.z = level;
  circle.major = std::sqrt(25 - level * level);
  circle.reverse_fin = solid ? north : !north;
  auto f = ConicSheet({circle}, named_seams);
  if (!solid) RemoveNode(f, 700);
  f.Add(
      53, solid ? 701 : 700,
      {Numbers("center", {0, 0, 0}, FieldType::kVector),
       Numbers("axis", {0, 0, 1}, FieldType::kVector),
       Numbers("x_axis", {1, 0, 0}, FieldType::kVector), Numbers("radius", {5}),
       ByteValue("sense", '+', FieldType::kCharacter)});
  if (!solid) return f;
  Set(f, 1, "body_type", 1);
  Set(f, 2, "next", 3);
  Set(f, 4, "face", 0);
  Set(f, 300, "shell", 5);
  Set(f, 300, "next", 301);
  Set(f, 300, "next_front", 301);
  Set(f, 300, "sense", north ? '-' : '+');
  for (auto& node : f.report.nodes)
    if (node.index == 700) node.fields[0].values = {0., 0., level};
  f.Add(19, 3,
        {Pointer("body", 1, 12), Pointer("previous", 2, 19),
         Pointer("next", 0, 19), Pointer("shell", 5, 13),
         ByteValue("type", 'S', FieldType::kCharacter)});
  f.Add(13, 5,
        {Pointer("region", 3, 19), Pointer("next", 0, 13),
         Pointer("face", 300, 14), Pointer("front_face", 0, 14),
         Pointer("edge", 0, 16), Pointer("vertex", 0, 18)});
  f.Add(14, 301,
        {Pointer("loop", 601, 15), Pointer("surface", 701, 1006),
         Pointer("shell", 5, 13), Pointer("front_shell", 4, 13),
         Pointer("previous", 300, 14), Pointer("next", 0, 14),
         Pointer("previous_front", 300, 14), Pointer("next_front", 0, 14),
         ByteValue("sense", '+', FieldType::kCharacter)});
  const uint32_t fin = north ? 1000 : 1001;
  f.Add(15, 601,
        {Pointer("face", 301, 14), Pointer("halfedge", fin, 17),
         Pointer("next", 0, 15)});
  Set(f, fin, "loop", 601);
  Set(f, fin, "forward", fin);
  Set(f, fin, "backward", fin);
  return f;
}
// Original analytic cone: radius 3, height 2, with a true isolated apex.
inline ModelFixture ApexCone(bool narrowing = false, bool named_seams = false,
                             bool apex_first = false) {
  auto f = SphericalCap(0, narrowing, named_seams);
  RemoveNode(f, 701);
  const double q = std::sqrt(13.);
  f.Add(52, 701,
        {Numbers("origin", {0, 0, 2}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), Numbers("radius", {3}),
         Numbers("sin_half_angle", {(narrowing ? -3. : 3.) / q}),
         Numbers("cos_half_angle", {2 / q}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  for (auto& node : f.report.nodes) {
    if (node.index == 700 || node.index == 4000)
      node.fields[0].values = {0., 0., 2.};
    if (node.index == 4000) node.fields[3].values = {3.};
    if (node.index == 500) node.fields[0].values = {3., 0., 2.};
  }
  if (named_seams)
    Set(f, 200, "next", 8001);
  else
    Set(f, 1, "vertex", 8001);
  f.Add(29, 8000,
        {Numbers("position", {0, 0, narrowing ? 4. : 0.}, FieldType::kVector)});
  f.Add(18, 8001,
        {Pointer("owner", 1, 1029), Pointer("halfedge", 8002, 17),
         Pointer("previous", named_seams ? 200 : 0, 18), Pointer("next", 0, 18),
         Pointer("point", 8000, 29)});
  f.Add(17, 8002,
        {Pointer("edge", 0, 16), Pointer("vertex", 8001, 18),
         Pointer("other", 0, 17), Pointer("loop", 8003, 15),
         Pointer("forward", 8002, 17), Pointer("backward", 8002, 17),
         Pointer("curve", 0, 1008), Pointer("next_at_vx", 0, 17),
         ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(15, 8003,
        {Pointer("face", 301, 14), Pointer("halfedge", 8002, 17),
         Pointer("next", apex_first ? 601 : 0, 15)});
  Set(f, 301, "loop", apex_first ? 8003 : 601);
  Set(f, 601, "next", apex_first ? 0 : 8003);
  return f;
}
inline ModelFixture SpunSphericalCap(bool reverse = false, bool major = false) {
  auto f = SphericalCap(major ? -3 : 3);
  RemoveNode(f, 701);
  const auto null_vector = [](const char* name) -> ModelField {
    return {{name, FieldType::kVector},
            {std::monostate{}, std::monostate{}, std::monostate{}}};
  };
  f.Add(68, 701,
        {Pointer("profile", 9000, 1008),
         Numbers("base", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 1, 0}, FieldType::kVector), null_vector("start"),
         null_vector("end"), null_vector("x_axis"),
         Numbers("start_param", {reverse ? std::numbers::pi : 0.}),
         Numbers("end_param",
                 {reverse ? 2 * std::numbers::pi : std::numbers::pi}),
         Numbers("scale", {0}),
         ByteValue("sense", reverse ? '-' : '+', FieldType::kCharacter)});
  f.Add(
      31, 9000,
      {Numbers("center", {0, 0, 0}, FieldType::kVector),
       Numbers("normal", {1, 0, 0}, FieldType::kVector),
       Numbers("x_axis", {0, 1, 0}, FieldType::kVector), Numbers("radius", {5}),
       ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
inline ModelFixture PartitionedSphere(double level = 0,
                                      bool named_seams = false) {
  auto f = SphericalCap(level, true, named_seams);
  // The former closing disk becomes the complementary outward sphere cap.
  Set(f, 300, "surface", 701);
  Set(f, 300, "sense", '+');
  RemoveNode(f, 700);
  return f;
}
inline ModelFixture ReversedSphericalCap() {
  auto f = SphericalCap();
  for (auto& node : f.report.nodes)
    if (node.index == 701) node.fields[1].values = {0., 0., -1.};
  return f;
}
inline ModelFixture InwardSphericalCap() {
  auto f = SphericalCap(3, true, false, false);
  Set(f, 300, "sense", '-');
  Set(f, 4000, "sense", '-');
  return f;
}
inline ModelFixture ReversedSphericalBand(bool axis = false) {
  auto f = SphericalBand();
  if (axis) {
    for (auto& node : f.report.nodes)
      if (node.index == 702) node.fields[1].values = {0., 0., -1.};
  } else {
    Set(f, 302, "loop", 605);
    Set(f, 605, "next", 604);
    Set(f, 604, "next", 0);
  }
  return f;
}
inline ModelFixture InwardSphericalBand() {
  auto f = SphericalBand(0, 3, false, false, false, true);
  Set(f, 302, "sense", '-');
  Set(f, 4000, "sense", '-');
  Set(f, 4001, "sense", '-');
  return f;
}
inline ModelFixture ReversedCylinder(bool axis = false) {
  auto f = Cylinder();
  if (axis) {
    for (auto& node : f.report.nodes)
      if (node.index == 702) node.fields[1].values = {0., 0., -1.};
  } else {
    Set(f, 302, "loop", 605);
    Set(f, 605, "next", 604);
    Set(f, 604, "next", 0);
  }
  return f;
}
inline ModelFixture ShiftedCylinderSeams(bool named_seams = true) {
  auto f = Cylinder(false, named_seams);
  for (auto& node : f.report.nodes) {
    if (named_seams && (node.index == 500 || node.index == 501)) {
      const auto phase = node.index == 500 ? 0.3 : 1.1;
      node.fields[0].values = {3 * std::cos(phase), 3 * std::sin(phase),
                               node.index == 500 ? 0. : 2.};
    }
    if (!named_seams && (node.index == 4000 || node.index == 4001)) {
      const auto phase = node.index == 4000 ? 0.3 : 1.1;
      node.fields[2].values = {std::cos(phase), std::sin(phase), 0.};
    }
  }
  return f;
}
inline ModelFixture Frustum(bool narrowing = false, bool tube = false,
                            bool named_seams = false, bool solid = true,
                            bool mantle_only = false) {
  auto f = Cylinder(tube, named_seams, solid, mantle_only);
  const double slope = narrowing ? -1. : 1.;
  for (uint32_t mantle = 0; mantle < (tube ? 2u : 1u); ++mantle) {
    const double base = mantle ? 1. : 3.;
    RemoveNode(f, 702 + mantle);
    f.Add(52, 702 + mantle,
          {Numbers("origin", {0, 0, 0}, FieldType::kVector),
           Numbers("axis", {0, 0, 1}, FieldType::kVector),
           Numbers("radius", {base}),
           Numbers("sin_half_angle", {slope / std::sqrt(2.)}),
           Numbers("cos_half_angle", {1 / std::sqrt(2.)}),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
    for (auto& node : f.report.nodes) {
      if (node.index == 4001 + 2 * mantle)
        node.fields[3].values = {base + 2 * slope};
      if (named_seams && node.index == 501 + 2 * mantle)
        node.fields[0].values = {base + 2 * slope, 0., 2.};
    }
  }
  return f;
}
inline ModelFixture ReversedFrustum(bool axis = false) {
  auto f = Frustum();
  if (axis) {
    for (auto& node : f.report.nodes)
      if (node.index == 702) {
        node.fields[1].values = {0., 0., -1.};
        node.fields[3].values = {-1 / std::sqrt(2.)};
      }
  } else {
    Set(f, 302, "loop", 605);
    Set(f, 605, "next", 604);
    Set(f, 604, "next", 0);
  }
  return f;
}
inline ModelFixture FrustumAtApexOrigin() {
  auto f = Frustum();
  for (auto& node : f.report.nodes)
    if (node.index == 702) {
      node.fields[0].values = {0., 0., -3.};
      node.fields[2].values = {0.};
    }
  return f;
}
inline ModelFixture ToroidalBand(bool solid = true, bool named_seams = false,
                                 bool complement = false, bool tube = false) {
  auto f = Cylinder(tube, named_seams, solid, !solid);
  for (auto& node : f.report.nodes) {
    if (node.index == 4000) node.fields[3].values = {4.};
    if (node.index == 4001 || (tube && node.index == 4003))
      node.fields[0].values = {0., 0., 1.};
    if (node.index == 701) node.fields[0].values = {0., 0., 1.};
    if (named_seams && node.index == 500) node.fields[0].values = {4., 0., 0.};
    if (named_seams && node.index == 501) node.fields[0].values = {3., 0., 1.};
    if (named_seams && tube && node.index == 503)
      node.fields[0].values = {1., 0., 1.};
  }
  RemoveNode(f, 702);
  f.Add(54, 702,
        {Numbers("center", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector),
         Numbers("major_radius", {3}), Numbers("minor_radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  if (complement) {
    Set(f, 4000, "sense", '-');
    Set(f, 4001, "sense", '-');
  }
  return f;
}
// Original closed torus with no source seams, vertices or trimming loops.
inline ModelFixture CompleteTorus(bool solid = true, bool inward = false) {
  auto f = ToroidalBand(solid);
  auto& nodes = f.report.nodes;
  std::erase_if(nodes, [](const auto& node) {
    return node.index != 1 && node.index != 2 && node.index != 3 &&
           node.index != 4 && node.index != 5 && node.index != 302 &&
           node.index != 702;
  });
  Set(f, 1, "edge", 0);
  Set(f, 1, "vertex", 0);
  Set(f, solid ? 5 : 4, "face", 302);
  Set(f, 4, "front_face", 302);
  Set(f, 302, "loop", 0);
  for (const auto* field : {"previous", "next", "previous_front", "next_front"})
    Set(f, 302, field, 0);
  if (inward) Set(f, 302, "sense", '-');
  return f;
}
inline ModelFixture MeridianToroidalBand(bool solid = true,
                                         bool named_seams = false,
                                         bool major_sector = false,
                                         double major = 3, double minor = 1) {
  auto f = ToroidalBand(solid, named_seams);
  const double sign = major_sector ? -1 : 1;
  for (auto& node : f.report.nodes) {
    if (node.index == 4000) {
      node.fields[0].values = {major, 0., 0.};
      node.fields[1].values = {0., 1., 0.};
      node.fields[2].values = {1., 0., 0.};
      node.fields[3].values = {minor};
    }
    if (node.index == 4001) {
      node.fields[0].values = {0., sign * major, 0.};
      node.fields[1].values = {-sign, 0., 0.};
      node.fields[2].values = {0., sign, 0.};
      node.fields[3].values = {minor};
    }
    if (node.index == 700) {
      node.fields[0].values = {major, 0., 0.};
      node.fields[1].values = {0., 1., 0.};
      node.fields[2].values = {1., 0., 0.};
    }
    if (node.index == 701) {
      node.fields[0].values = {0., sign * major, 0.};
      node.fields[1].values = {-sign, 0., 0.};
      node.fields[2].values = {0., sign, 0.};
    }
    if (node.index == 702) {
      node.fields[2].values = {major};
      node.fields[3].values = {minor};
    }
    if (node.index == 500) node.fields[0].values = {major + minor, 0., 0.};
    if (node.index == 501)
      node.fields[0].values = {0., sign * (major + minor), 0.};
  }
  return f;
}
// A quarter (or three quarters) of a ring around Z, generated by an ellipse with
// radial semi-axis one. Its plane may pass the axis at a distance.
inline ModelFixture EllipticRingSector(double axial, double plane_offset = 0,
                                       bool reverse_profile = false,
                                       bool major_sector = false,
                                       bool solid = true) {
  auto f = MeridianToroidalBand(solid, false, major_sector);
  const double sign = major_sector ? -1 : 1, d = plane_offset;
  const auto vector = [](const char* name, Vector3 v) {
    return Numbers(name, {v.x, v.y, v.z}, FieldType::kVector);
  };
  const auto ellipse = [&](uint32_t id, Vector3 center, Vector3 normal,
                           Vector3 radial) {
    RemoveNode(f, id);
    f.Add(32, id,
          {vector("center", center), vector("normal", normal),
           vector("x_axis", axial > 1 ? Vector3{0, 0, 1} : radial),
           Numbers("major_radius", {std::max(axial, 1.)}),
           Numbers("minor_radius", {std::min(axial, 1.)}),
           ByteValue("sense", '+', FieldType::kCharacter)});
  };
  const Vector3 start{3, d, 0}, end{-sign * d, sign * 3, 0};
  ellipse(4000, start, {0, 1, 0}, {1, 0, 0});
  ellipse(4001, end, {-sign, 0, 0}, {0, sign, 0});
  ellipse(9000, start, {0, reverse_profile ? -1. : 1., 0}, {1, 0, 0});
  for (auto& node : f.report.nodes) {
    if (node.index == 700) node.fields[0].values = {start.x, start.y, start.z};
    if (node.index == 701) node.fields[0].values = {end.x, end.y, end.z};
  }
  RemoveNode(f, 702);
  const auto null_vector = [](const char* name) -> ModelField {
    return {{name, FieldType::kVector},
            {std::monostate{}, std::monostate{}, std::monostate{}}};
  };
  const auto null_number = [](const char* name) -> ModelField {
    return {{name, FieldType::kDouble}, {std::monostate{}}};
  };
  f.Add(68, 702,
        {Pointer("profile", 9000, 1008), vector("base", {0, 0, 0}),
         vector("axis", {0, 0, 1}), null_vector("start"), null_vector("end"),
         null_vector("x_axis"), null_number("start_param"),
         null_number("end_param"), null_number("scale"),
         ByteValue("sense", reverse_profile ? '-' : '+',
                   FieldType::kCharacter)});
  return f;
}
// A quarter of a cone frustum of height .03 around Z. Its curved side is a
// rational B-surface; without a top radius it ends in an apex.
inline ModelFixture SplineConeQuarter(double top, bool transposed = false) {
  const double base = .02, height = .03;
  const bool apex = top == 0;
  auto f =
      apex ? Polyhedron({{0, 0, 0}, {base, 0, 0}, {0, base, 0}, {0, 0, height}},
                        {{0, 2, 1}, {0, 1, 3}, {2, 0, 3}, {1, 2, 3}}, true)
           : Polyhedron({{0, 0, 0},
                         {base, 0, 0},
                         {0, base, 0},
                         {0, 0, height},
                         {top, 0, height},
                         {0, top, height}},
                        {{0, 2, 1},
                         {3, 4, 5},
                         {0, 1, 4, 3},
                         {2, 0, 3, 5},
                         {1, 2, 5, 4}},
                        true);
  // Each arc connects two consecutive points.
  std::vector<std::pair<uint32_t, bool>> arcs;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto last = PointerValue(f, fin, "vertex") - 200,
               first =
                   PointerValue(f, PointerValue(f, fin, "other"), "vertex") -
                   200;
    if ((first == 1 && last == 2) || (!apex && first == 4 && last == 5))
      arcs.push_back({PointerValue(f, node.index, "curve"), first == 4});
  }
  for (const auto& [id, upper] : arcs) {
    RemoveNode(f, id);
    f.Add(31, id,
          {Numbers("center", {0, 0, upper ? height : 0.}, FieldType::kVector),
           Numbers("normal", {0, 0, 1}, FieldType::kVector),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           Numbers("radius", {upper ? top : base}),
           ByteValue("sense", '+', FieldType::kCharacter)});
  }
  const uint32_t surface = apex ? 703 : 704;
  RemoveNode(f, surface);
  f.Add(124, surface,
        {Pointer("nurbs", 8001, 126),
         ByteValue("sense", transposed ? '-' : '+', FieldType::kCharacter)});
  const int64_t du = transposed ? 1 : 2, dv = transposed ? 2 : 1;
  f.Add(126, 8001,
        {Integer("u_degree", du, FieldType::kShort),
         Integer("v_degree", dv, FieldType::kShort),
         Integer("n_u_vertices", du + 1), Integer("n_v_vertices", dv + 1),
         Integer("n_u_knots", 2), Integer("n_v_knots", 2),
         Logical("u_periodic", false), Logical("v_periodic", false),
         Logical("u_closed", false), Logical("v_closed", false),
         ByteValue("u_knot_type", 0), ByteValue("v_knot_type", 0),
         ByteValue("surface_form", 0), Logical("rational", true),
         Integer("vertex_dim", 4, FieldType::kShort),
         Pointer("bspline_vertices", 8002, 45), Pointer("u_knots", 8003, 128),
         Pointer("v_knots", 8003, 128), Pointer("u_knot_mult", 8004, 127),
         Pointer("v_knot_mult", 8005, 127)});
  std::vector<ScalarValue> controls;
  for (int64_t i = 0; i <= du; ++i)
    for (int64_t j = 0; j <= dv; ++j) {
      const auto around = transposed ? j : i, up = transposed ? i : j;
      const double w = around == 1 ? std::sqrt(.5) : 1, r = up ? top : base;
      for (const double v : {around < 2 ? r * w : 0, around > 0 ? r * w : 0,
                             up ? height * w : 0, w})
        controls.emplace_back(v);
    }
  f.Add(45, 8002, {Array("vertices", FieldType::kDouble, std::move(controls))});
  f.Add(128, 8003, {Array("knots", FieldType::kDouble, {0., 1.})});
  f.Add(127, 8004,
        {Array("multiplicities", FieldType::kShort, {du + 1, du + 1})});
  f.Add(127, 8005,
        {Array("multiplicities", FieldType::kShort, {dv + 1, dv + 1})});
  return f;
}
// A loft between two squares that are twisted against each other. The sides are
// bilinear B-surfaces. As in native lofts, each edge of the squares is tolerant
// and has one curve in the parameter space of either face. `aside` moves the
// curves on the planes, `skew` tilts those on the B-surfaces. `backward` stores
// all of them against the direction of their trims. `bow` bends the curves on
// the planes, so that their middle is this far from the straight edge.
inline constexpr std::array<double, 4> kTwistedPrism{.02, .015, .03, .35};
inline ModelFixture TwistedPrism(double aside = 0, bool edge_curves = true,
                                 double skew = 0, bool backward = false,
                                 double bow = 0) {
  const auto [bottom, top, height, twist] = kTwistedPrism;
  std::vector<Vector3> points;
  for (unsigned i = 0; i < 8; ++i) {
    const double angle =
                     (i % 4) * std::numbers::pi / 2 + (i < 4 ? 0 : twist),
                 radius = i < 4 ? bottom : top;
    points.push_back({radius * std::cos(angle), radius * std::sin(angle),
                      i < 4 ? 0 : height});
  }
  const std::vector<std::vector<unsigned>> polygons{
      {0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4},
      {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
  auto f = Polyhedron(points, polygons, true);
  f.Add(128, 8003, {Array("knots", FieldType::kDouble, {0., 1.})});
  f.Add(127, 8004,
        {Array("multiplicities", FieldType::kShort, {int64_t{2}, int64_t{2}})});
  f.Add(127, 8005,
        {Array("multiplicities", FieldType::kShort, {int64_t{3}, int64_t{3}})});
  for (uint32_t face = 2; face < 6; ++face) {
    RemoveNode(f, 700 + face);
    const auto id = 8100 + 10 * face;
    f.Add(124, 700 + face,
          {Pointer("nurbs", id, 126),
           ByteValue("sense", '+', FieldType::kCharacter)});
    f.Add(126, id,
          {Integer("u_degree", 1, FieldType::kShort),
           Integer("v_degree", 1, FieldType::kShort),
           Integer("n_u_vertices", 2), Integer("n_v_vertices", 2),
           Integer("n_u_knots", 2), Integer("n_v_knots", 2),
           Logical("u_periodic", false), Logical("v_periodic", false),
           Logical("u_closed", false), Logical("v_closed", false),
           ByteValue("u_knot_type", 0), ByteValue("v_knot_type", 0),
           ByteValue("surface_form", 0), Logical("rational", false),
           Integer("vertex_dim", 3, FieldType::kShort),
           Pointer("bspline_vertices", id + 1, 45),
           Pointer("u_knots", 8003, 128), Pointer("v_knots", 8003, 128),
           Pointer("u_knot_mult", 8004, 127),
           Pointer("v_knot_mult", 8004, 127)});
    std::vector<ScalarValue> controls;
    for (const auto corner : {0, 3, 1, 2}) {
      const auto& p = points[polygons[face][corner]];
      for (const double v : {p.x, p.y, p.z}) controls.emplace_back(v);
    }
    f.Add(45, id + 1,
          {Array("vertices", FieldType::kDouble, std::move(controls))});
  }
  uint32_t id = 9000;
  for (uint32_t face = 0; face < 6; ++face)
    for (unsigned i = 0; i < 4; ++i) {
      const auto a = polygons[face][i], b = polygons[face][(i + 1) % 4];
      if ((a < 4) != (b < 4)) continue;
      uint32_t fin = PointerValue(f, 600 + face, "halfedge");
      for (unsigned k = 0; k < i; ++k) fin = PointerValue(f, fin, "forward");
      std::array<double, 4> uv{};
      if (face < 2) {
        const auto o = points[polygons[face][0]],
                   x = Unit(Sub(points[polygons[face][1]], o)),
                   y = Cross(Vector3{0, 0, face ? 1. : -1.}, x);
        for (unsigned k = 0; k < 2; ++k) {
          const auto d = Sub(points[k ? b : a], o);
          uv[2 * k] = d.x * x.x + d.y * x.y + aside;
          uv[2 * k + 1] = d.x * y.x + d.y * y.y;
        }
      } else {
        uv = i == 0 ? std::array{0., 0., 1., skew}
                    : std::array{1., 1. - skew, 0., 1.};
      }
      f.Add(133, id,
            {Pointer("basis_curve", id + 1, 1008),
             Numbers("point_1", {points[a].x, points[a].y, points[a].z},
                     FieldType::kVector),
             Numbers("point_2", {points[b].x, points[b].y, points[b].z},
                     FieldType::kVector),
             Numbers("parm_1", {backward ? 1. : 0.}),
             Numbers("parm_2", {backward ? 0. : 1.}),
             ByteValue("sense", '+', FieldType::kCharacter)});
      if (backward) uv = {uv[2], uv[3], uv[0], uv[1]};
      f.Add(137, id + 1,
            {Pointer("surface", 700 + face, 1006),
             Pointer("b_curve", id + 2, 134),
             ByteValue("sense", backward ? '-' : '+', FieldType::kCharacter)});
      f.Add(134, id + 2,
            {Pointer("nurbs", id + 3, 136),
             ByteValue("sense", '+', FieldType::kCharacter)});
      std::vector<ScalarValue> controls{uv[0], uv[1], uv[2], uv[3]};
      const bool bent = bow != 0 && face < 2;
      if (bent) {
        const double du = uv[2] - uv[0], dv = uv[3] - uv[1],
                     length = std::hypot(du, dv);
        controls.insert(controls.begin() + 2,
                        {std::midpoint(uv[0], uv[2]) - 2 * bow * dv / length,
                         std::midpoint(uv[1], uv[3]) + 2 * bow * du / length});
      }
      f.Add(
          136, id + 3,
          {Integer("degree", bent ? 2 : 1, FieldType::kShort),
           Integer("n_vertices", bent ? 3 : 2),
           Integer("vertex_dim", 2, FieldType::kShort), Integer("n_knots", 2),
           ByteValue("knot_type", 0), Logical("periodic", false),
           Logical("closed", false), Logical("rational", false),
           ByteValue("curve_form", 0), Pointer("bspline_vertices", id + 4, 45),
           Pointer("knots", 8003, 128),
           Pointer("knot_mult", bent ? 8005 : 8004, 127)});
      f.Add(45, id + 4,
            {Array("vertices", FieldType::kDouble, std::move(controls))});
      Set(f, fin, "curve", id);
      if (!edge_curves) Set(f, PointerValue(f, fin, "edge"), "curve", 0);
      id += 10;
    }
  return f;
}
// A complete sphere of radius two without any loop.
inline ModelFixture CompleteSphere(bool solid = true, bool inward = false) {
  auto f = CompleteTorus(solid, inward);
  RemoveNode(f, 702);
  f.Add(53, 702,
        {Numbers("center", {1, 2, 3}, FieldType::kVector),
         Numbers("radius", {2}), Numbers("axis", {0, 0, 1}, FieldType::kVector),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
inline ModelFixture ObliqueSphereCut(bool solid = true, bool band = false) {
  auto f = band ? SphericalBand(0, 3, false, false, solid, !solid)
                : SphericalCap(3, true, false, solid);
  // Rotate the actual trim geometry, then keep an independent source pole.
  // The sphere support is unchanged by this polar-frame choice.
  for (auto& node : f.report.nodes) {
    const auto& fields = f.report.schemas[node.schema_index].definition.fields;
    for (std::size_t i = 0; i < fields.size(); ++i) {
      if (fields[i].type != FieldType::kVector) continue;
      auto& values = node.fields[i].values;
      const double x = std::get<double>(values[0]),
                   y = std::get<double>(values[1]),
                   z = std::get<double>(values[2]);
      const bool point = fields[i].name == "position" ||
                         fields[i].name == "origin" ||
                         fields[i].name == "center";
      values = {x + (point ? 10 : 0), .8 * y + .6 * z + (point ? 20 : 0),
                -.6 * y + .8 * z + (point ? 30 : 0)};
    }
    if (node.node_type == 53) {
      node.fields[1].values = {0., 0., 1.};
      node.fields[2].values = {1., 0., 0.};
    }
  }
  return f;
}
// Radius-one meridian, full azimuth, with a certified outer-sheet interval.
inline ModelFixture NonringToroidalBand(double major, bool solid = true,
                                        bool named_seams = false,
                                        bool complement = false,
                                        double end = std::numbers::pi / 2) {
  auto f = ToroidalBand(solid, named_seams, complement);
  const double height = std::sin(end), radius = major + std::cos(end);
  for (auto& node : f.report.nodes) {
    if (node.index == 702) node.fields[2].values = {major};
    if (node.index == 4000) node.fields[3].values = {major + 1};
    if (node.index == 4001) {
      node.fields[0].values = {0., 0., height};
      node.fields[3].values = {radius};
    }
    if (node.index == 701) node.fields[0].values = {0., 0., height};
    if (named_seams && node.index == 500)
      node.fields[0].values = {major + 1, 0., 0.};
    if (named_seams && node.index == 501)
      node.fields[0].values = {radius, 0., height};
  }
  return f;
}
inline ModelFixture ReversedToroidalBand(bool axis = false) {
  auto f = ToroidalBand();
  if (axis) {
    for (auto& node : f.report.nodes)
      if (node.index == 702) node.fields[1].values = {0., 0., -1.};
  } else {
    Set(f, 302, "loop", 605);
    Set(f, 605, "next", 604);
    Set(f, 604, "next", 0);
  }
  return f;
}
inline ModelFixture ToroidalTube() {
  return ToroidalBand(true, true, false, true);
}
inline ModelFixture InwardToroidalBand() {
  auto f = ToroidalBand(false, false, true);
  Set(f, 302, "sense", '-');
  return f;
}
inline ModelFixture ToroidalProfileBand(bool across_seam) {
  auto f = ToroidalBand(false);
  const auto q = std::sqrt(0.5);
  for (auto& node : f.report.nodes) {
    if (node.index == 4000 && across_seam) {
      node.fields[0].values = {0., 0., q};
      node.fields[3].values = {3 - q};
    }
    if (node.index == 4001) {
      node.fields[0].values = {0., 0., across_seam ? -q : 0.};
      node.fields[3].values = {across_seam ? 3 - q : 2.};
    }
  }
  return f;
}
inline void CircleBasis(ModelFixture& f, uint32_t id, Vector3 center,
                        double radius = 1, char sense = '+') {
  RemoveNode(f, id);
  f.Add(31, id,
        {Numbers("center", {center.x, center.y, center.z}, FieldType::kVector),
         Numbers("normal", {0, 0, 1}, FieldType::kVector),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         Numbers("radius", {radius}),
         ByteValue("sense", sense, FieldType::kCharacter)});
}
inline ModelFixture RuledPatchFixture(double span, bool inward,
                                      double top_phase, double slope) {
  const double height = 2;
  const double top_radius = 1 + height * slope;
  auto f = Polyhedron({{1, 0, 0},
                       {std::cos(span), std::sin(span), 0},
                       {top_radius * std::cos(span + top_phase),
                        top_radius * std::sin(span + top_phase), height},
                       {top_radius * std::cos(top_phase),
                        top_radius * std::sin(top_phase), height}},
                      {inward ? std::vector<unsigned>{3, 2, 1, 0}
                              : std::vector<unsigned>{0, 1, 2, 3}});
  RemoveNode(f, 700);
  f.Add(51, 700,
        {Numbers("origin", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), Numbers("radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  Set(f, 300, "sense", inward ? '-' : '+');
  // Recover each source edge's natural endpoint order from its paired fins.
  struct Arc {
    uint32_t curve;
    Vector3 center;
    char sense;
  };
  std::vector<Arc> arcs;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto other = PointerValue(f, fin, "other");
    const auto a = PointerValue(f, other, "vertex"),
               b = PointerValue(f, fin, "vertex");
    if ((a == 200 && b == 201) || (a == 202 && b == 203))
      arcs.push_back({PointerValue(f, node.index, "curve"),
                      {0, 0, a == 200 ? 0. : height},
                      a == 200 ? '+' : '-'});
  }
  for (const auto& arc : arcs)
    CircleBasis(f, arc.curve, arc.center, arc.center.z == 0 ? 1 : top_radius,
                arc.sense);
  return f;
}
// Synthetic cylinder cut by z = 2 + x/4; the upper bound is an ellipse.
inline ModelFixture ObliqueCutCylinderPatch() {
  constexpr double turn = 1.2;
  const double x = std::cos(turn), y = std::sin(turn);
  auto f = Polyhedron({{1, 0, 0}, {x, y, 0}, {x, y, 2 + x / 4}, {1, 0, 2.25}},
                      {{0, 1, 2, 3}});
  RemoveNode(f, 700);
  f.Add(51, 700,
        {Numbers("origin", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), Numbers("radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  Set(f, 300, "sense", '+');
  CircleBasis(f, 4000, {0, 0, 0});
  RemoveNode(f, 4002);
  const double length = std::hypot(1., .25);
  f.Add(32, 4002,
        {Numbers("center", {0, 0, 2}, FieldType::kVector),
         Numbers("normal", {-.25 / length, 0, 1 / length}, FieldType::kVector),
         Numbers("x_axis", {1 / length, 0, .25 / length}, FieldType::kVector),
         Numbers("major_radius", {length}), Numbers("minor_radius", {1}),
         ByteValue("sense", '-', FieldType::kCharacter)});
  return f;
}
inline ModelFixture CylinderPatchFixture(double span = std::acos(-1.) / 2,
                                         bool inward = false,
                                         double top_phase = 0) {
  return RuledPatchFixture(span, inward, top_phase, 0);
}
inline void ConeBasis(ModelFixture& f, uint32_t id, double slope) {
  RemoveNode(f, id);
  const auto scale = std::hypot(1., slope);
  f.Add(52, id,
        {Numbers("origin", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), Numbers("radius", {1}),
         Numbers("sin_half_angle", {slope / scale}),
         Numbers("cos_half_angle", {1 / scale}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
}
inline ModelFixture ConePatchFixture(double span = std::acos(-1.) / 2,
                                     bool inward = false, double slope = 1,
                                     double top_phase = 0) {
  auto f = RuledPatchFixture(span, inward, top_phase, slope);
  ConeBasis(f, 700, slope);
  return f;
}
inline ModelFixture RotateLineProfile(ModelFixture f, double angle) {
  const auto c = std::cos(angle), s = std::sin(angle);
  for (auto& node : f.report.nodes) {
    if (node.node_type != 29 && node.node_type != 30) continue;
    for (auto& field : node.fields) {
      if (field.values.size() != 3) continue;
      const auto x = std::get<double>(field.values[0]),
                 y = std::get<double>(field.values[1]);
      field.values[0] = c * x - s * y;
      field.values[1] = s * x + c * y;
    }
  }
  return f;
}
inline ModelFixture PhaseShiftedCylinderPatch() {
  return RotateLineProfile(CylinderPatchFixture(), 7 * std::acos(-1.) / 4);
}
inline ModelFixture CylinderSector() {
  auto f = Polyhedron(
      {{1, 0, 0}, {0, 1, 0}, {0, 0, 0}, {1, 0, 2}, {0, 1, 2}, {0, 0, 2}},
      {{0, 2, 1}, {3, 4, 5}, {0, 3, 5, 2}, {1, 2, 5, 4}, {0, 1, 4, 3}}, true);
  struct Arc {
    uint32_t curve;
    double height;
  };
  std::vector<Arc> arcs;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto other = PointerValue(f, fin, "other");
    const auto a = PointerValue(f, other, "vertex"),
               b = PointerValue(f, fin, "vertex");
    if ((a == 200 && b == 201) || (a == 203 && b == 204))
      arcs.push_back(
          {PointerValue(f, node.index, "curve"), a == 200 ? 0. : 2.});
  }
  for (const auto& arc : arcs) CircleBasis(f, arc.curve, {0, 0, arc.height});
  RemoveNode(f, 704);
  f.Add(51, 704,
        {Numbers("origin", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), Numbers("radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
inline ModelFixture ConeSector(double slope = 1) {
  const double upper = 1 + 2 * slope;
  auto f = Polyhedron(
      {{1, 0, 0},
       {0, 1, 0},
       {0, 0, 0},
       {upper, 0, 2},
       {0, upper, 2},
       {0, 0, 2}},
      {{0, 2, 1}, {3, 4, 5}, {0, 3, 5, 2}, {1, 2, 5, 4}, {0, 1, 4, 3}}, true);
  std::vector<std::pair<uint32_t, bool>> arcs;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto other = PointerValue(f, fin, "other");
    const auto a = PointerValue(f, other, "vertex"),
               b = PointerValue(f, fin, "vertex");
    if ((a == 200 && b == 201) || (a == 203 && b == 204))
      arcs.emplace_back(PointerValue(f, node.index, "curve"), a == 200);
  }
  for (const auto& [curve, lower] : arcs)
    CircleBasis(f, curve, {0, 0, lower ? 0. : 2.}, lower ? 1 : upper);
  ConeBasis(f, 704, slope);
  return f;
}
inline ModelFixture Stadium() {
  auto f = Polyhedron({{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}},
                      {{0, 1, 2, 3}});
  CircleBasis(f, 4001, {1, 0, 0});
  CircleBasis(f, 4003, {-1, 0, 0}, 1, '-');
  return f;
}
inline ModelFixture AnnularSector(double span = std::acos(-1.) / 2,
                                  bool inward = false, double inner_phase = 0,
                                  double inner_offset = 0,
                                  double inner_radius = 1) {
  auto f =
      Polyhedron({{3, 0, 0},
                  {3 * std::cos(span), 3 * std::sin(span), 0},
                  {inner_offset + inner_radius * std::cos(span + inner_phase),
                   inner_radius * std::sin(span + inner_phase), 0},
                  {inner_offset + inner_radius * std::cos(inner_phase),
                   inner_radius * std::sin(inner_phase), 0}},
                 {inward ? std::vector<unsigned>{3, 2, 1, 0}
                         : std::vector<unsigned>{0, 1, 2, 3}});
  Set(f, 300, "sense", inward ? '-' : '+');
  for (auto& node : f.report.nodes)
    if (node.index == 700) {
      node.fields[0].values = {0., 0., 0.};
      node.fields[1].values = {0., 0., 1.};
      node.fields[2].values = {1., 0., 0.};
    }
  struct Arc {
    uint32_t curve;
    bool outer;
  };
  std::vector<Arc> arcs;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto other = PointerValue(f, fin, "other");
    const auto a = PointerValue(f, other, "vertex"),
               b = PointerValue(f, fin, "vertex");
    if ((a == 200 && b == 201) || (a == 202 && b == 203))
      arcs.push_back({PointerValue(f, node.index, "curve"), a == 200});
  }
  for (const auto& arc : arcs)
    CircleBasis(f, arc.curve, {arc.outer ? 0 : inner_offset, 0, 0},
                arc.outer ? 3 : inner_radius, arc.outer ? '+' : '-');
  return f;
}
inline ModelFixture PhaseShiftedAnnularSector() {
  return RotateLineProfile(AnnularSector(), 7 * std::acos(-1.) / 4);
}
inline ModelFixture AnnularSectorSolid(double span = std::acos(-1.) / 2) {
  const auto c = std::cos(span), s = std::sin(span);
  auto f = Polyhedron({{3, 0, 0},
                       {3 * c, 3 * s, 0},
                       {c, s, 0},
                       {1, 0, 0},
                       {3, 0, 2},
                       {3 * c, 3 * s, 2},
                       {c, s, 2},
                       {1, 0, 2}},
                      {{0, 3, 2, 1},
                       {4, 5, 6, 7},
                       {0, 1, 5, 4},
                       {2, 3, 7, 6},
                       {0, 4, 7, 3},
                       {1, 2, 6, 5}},
                      true);
  struct Arc {
    uint32_t curve;
    double radius, height;
    char sense;
  };
  std::vector<Arc> arcs;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto other = PointerValue(f, fin, "other");
    const auto a = PointerValue(f, other, "vertex"),
               b = PointerValue(f, fin, "vertex");
    if (b == a + 1 && (a == 200 || a == 202 || a == 204 || a == 206))
      arcs.push_back({PointerValue(f, node.index, "curve"),
                      a % 4 == 0 ? 3. : 1., a < 204 ? 0. : 2.,
                      a % 4 == 0 ? '+' : '-'});
  }
  for (const auto& arc : arcs)
    CircleBasis(f, arc.curve, {0, 0, arc.height}, arc.radius, arc.sense);
  for (auto& node : f.report.nodes)
    if (node.index == 700 || node.index == 701) {
      node.fields[0].values = {0., 0., node.index == 700 ? 0. : 2.};
      node.fields[1].values = {0., 0., node.index == 700 ? -1. : 1.};
      node.fields[2].values = {1., 0., 0.};
    }
  for (uint32_t i = 0; i < 2; ++i) {
    RemoveNode(f, 702 + i);
    f.Add(51, 702 + i,
          {Numbers("origin", {0, 0, 0}, FieldType::kVector),
           Numbers("axis", {0, 0, 1}, FieldType::kVector),
           Numbers("radius", {i ? 1. : 3.}),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
  }
  Set(f, 303, "sense", '-');
  return f;
}
inline ModelFixture QuarterDisk() {
  auto f = Polyhedron({{1, 0, 0}, {0, 1, 0}, {0, 0, 0}}, {{0, 1, 2}});
  CircleBasis(f, 4000, {0, 0, 0});
  return f;
}
inline void RoundRectangleEdges(ModelFixture& f,
                                const std::vector<unsigned>& polygon) {
  struct Arc {
    unsigned first, last;
    Vector3 center;
  };
  for (const auto arc : {Arc{1, 2, {3, 1, 0}}, Arc{3, 4, {3, 2, 0}},
                         Arc{5, 6, {1, 2, 0}}, Arc{7, 0, {1, 1, 0}}}) {
    for (std::size_t i = 0; i < polygon.size(); ++i) {
      const auto a = polygon[i], b = polygon[(i + 1) % polygon.size()];
      if (std::min(a, b) == std::min(arc.first, arc.last) &&
          std::max(a, b) == std::max(arc.first, arc.last))
        CircleBasis(f, static_cast<uint32_t>(4000 + i), arc.center, 1,
                    arc.first < arc.last ? '+' : '-');
    }
  }
}
inline ModelFixture RoundedRectangle(bool reverse = false) {
  std::vector<unsigned> polygon{0, 1, 2, 3, 4, 5, 6, 7};
  if (reverse) std::reverse(polygon.begin(), polygon.end());
  auto f = Polyhedron({{1, 0, 0},
                       {3, 0, 0},
                       {4, 1, 0},
                       {4, 2, 0},
                       {3, 3, 0},
                       {1, 3, 0},
                       {0, 2, 0},
                       {0, 1, 0}},
                      {polygon});
  RoundRectangleEdges(f, polygon);
  return f;
}
inline ModelFixture RoundedPolygonFace(
    const std::vector<std::vector<Vector3>>& holes, bool inward = false,
    bool hole_first = false) {
  std::vector<Vector3> points{{1, 0, 0}, {3, 0, 0}, {4, 1, 0}, {4, 2, 0},
                              {3, 3, 0}, {1, 3, 0}, {0, 2, 0}, {0, 1, 0}};
  std::vector<std::vector<unsigned>> loops{{0, 1, 2, 3, 4, 5, 6, 7}};
  if (inward) std::reverse(loops.front().begin(), loops.front().end());
  for (const auto& hole : holes) {
    std::vector<unsigned> loop;
    for (const auto point : hole) {
      loop.push_back(static_cast<unsigned>(points.size()));
      points.push_back(point);
    }
    if (inward) std::reverse(loop.begin(), loop.end());
    loops.push_back(std::move(loop));
  }
  auto f = PlanarFace(points, loops, hole_first);
  Set(f, 300, "sense", inward ? '-' : '+');
  RoundRectangleEdges(f, loops.front());
  return f;
}
inline ModelFixture RoundedPolygonHoles(bool mixed = false,
                                        bool concave_hole = false,
                                        bool hole_first = false,
                                        bool inward = false,
                                        bool named_seams = false) {
  const std::vector<std::vector<Vector3>> holes =
      concave_hole
          ? std::vector<std::vector<Vector3>>{{{1, 1, 0},
                                               {1, 2, 0},
                                               {2, 2, 0},
                                               {2, 1.5, 0},
                                               {3, 1.5, 0},
                                               {3, 1, 0}}}
          : std::vector<std::vector<Vector3>>{
                {{.75, 1, 0}, {.75, 2, 0}, {1.25, 2, 0}, {1.25, 1, 0}},
                {{2.75, 1, 0}, {2.75, 2, 0}, {3.25, 2, 0}, {3.25, 1, 0}}};
  auto f = RoundedPolygonFace(holes, inward, hole_first);
  if (mixed) {
    ConicLoopSpec circle;
    circle.center = concave_hole ? Vector3{2, 2.4, 0} : Vector3{2, 1.5, 0};
    circle.major = concave_hole ? .1 : .25;
    circle.reverse_fin = !inward;
    AddConicFaceLoops(f, 300, {circle}, named_seams, hole_first);
  }
  return f;
}
inline ModelFixture CylinderSectorWithPolygonBore() {
  auto f = Polyhedron({{1, 0, 0},
                       {0, 1, 0},
                       {0, 0, 0},
                       {.2, .2, 0},
                       {.4, .2, 0},
                       {.4, .4, 0},
                       {.2, .4, 0},
                       {1, 0, 2},
                       {0, 1, 2},
                       {0, 0, 2},
                       {.2, .2, 2},
                       {.4, .2, 2},
                       {.4, .4, 2},
                       {.2, .4, 2}},
                      {{0, 2, 1},
                       {3, 4, 5, 6},
                       {7, 8, 9},
                       {10, 13, 12, 11},
                       {0, 1, 8, 7},
                       {0, 7, 9, 2},
                       {1, 2, 9, 8},
                       {3, 10, 11, 4},
                       {4, 11, 12, 5},
                       {5, 12, 13, 6},
                       {6, 13, 10, 3}},
                      true);
  MergeFaceLoops(f, {{0, 1}, {2, 3}});
  std::vector<std::pair<uint32_t, double>> arcs;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto other = PointerValue(f, fin, "other");
    const auto a = PointerValue(f, other, "vertex"),
               b = PointerValue(f, fin, "vertex");
    if ((a == 200 && b == 201) || (a == 207 && b == 208))
      arcs.emplace_back(PointerValue(f, node.index, "curve"),
                        a == 200 ? 0. : 2.);
  }
  for (const auto& [curve, level] : arcs) CircleBasis(f, curve, {0, 0, level});
  RemoveNode(f, 704);
  f.Add(51, 704,
        {Numbers("origin", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), Numbers("radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
inline ModelFixture RoundedRectangleWithCircularHoles(
    bool inward = false, bool hole_first = false, bool named_seams = false) {
  auto f = RoundedRectangle(inward);
  ConicLoopSpec a;
  a.center = {1, 1.5, 0};
  a.major = .25;
  a.reverse_fin = !inward;
  auto b = a;
  b.center.x = 3;
  AddConicFaceLoops(f, 300, {a, b}, named_seams, hole_first);
  return f;
}
inline ModelFixture WithCircularHole(ModelFixture f, Vector3 center,
                                     double radius = .25,
                                     bool named_seam = false) {
  ConicLoopSpec hole;
  hole.center = center;
  hole.major = radius;
  hole.reverse_fin = true;
  AddConicFaceLoops(f, 300, {hole}, named_seam);
  return f;
}
inline ModelFixture HalfDisk() {
  auto f = Polyhedron({{-1, 0, 0}, {1, 0, 0}, {0, 1, 0}}, {{0, 1, 2}});
  // Keep the chord and one upper semicircle; reconnect the two source vertices
  // and their anchor fin lists after removing the triangle's third edge.
  for (const auto id : {102u, 1008u, 1009u, 4002u, 202u, 502u})
    RemoveNode(f, id);
  Set(f, 101, "next", 0);
  Set(f, 201, "next", 0);
  Set(f, 1000, "forward", 1004);
  Set(f, 1000, "backward", 1004);
  Set(f, 1004, "forward", 1000);
  Set(f, 1004, "backward", 1000);
  Set(f, 1004, "vertex", 200);
  Set(f, 1001, "next_at_vx", 1004);
  Set(f, 1004, "next_at_vx", 0);
  CircleBasis(f, 4001, {0, 0, 0});
  return f;
}
inline ModelFixture HalfEllipse() {
  auto f = HalfDisk();
  for (auto& node : f.report.nodes) {
    if (node.index == 500 || node.index == 4000)
      node.fields[0].values = {-2., 0., 0.};
    if (node.index == 501) node.fields[0].values = {2., 0., 0.};
  }
  RemoveNode(f, 4001);
  f.Add(32, 4001,
        {Numbers("center", {0, 0, 0}, FieldType::kVector),
         Numbers("normal", {0, 0, 1}, FieldType::kVector),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         Numbers("major_radius", {2}), Numbers("minor_radius", {1}),
         ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
inline ModelFixture CircularLens() {
  auto f = HalfDisk();
  CircleBasis(f, 4000, {0, 1, 0}, std::sqrt(2.));
  CircleBasis(f, 4001, {0, -1, 0}, std::sqrt(2.));
  return f;
}
inline ModelFixture MajorCircularSegment() {
  auto f = HalfDisk();
  const auto q = std::sqrt(0.5);
  for (auto& node : f.report.nodes) {
    if (node.index == 500) node.fields[0].values = {1., 0., 0.};
    if (node.index == 501) node.fields[0].values = {0., 1., 0.};
    if (node.index == 4000) {
      node.fields[0].values = {1., 0., 0.};
      node.fields[1].values = {-q, q, 0.};
    }
  }
  return f;
}
inline ModelFixture SplitCircle(bool double_turn = false) {
  std::vector<Vector3> points;
  const unsigned count = double_turn ? 5 : 4;
  const auto turn = 2 * std::acos(-1.);
  for (unsigned i = 0; i < count; ++i)
    points.push_back(
        {std::cos(turn * i / count), std::sin(turn * i / count), 0});
  const std::vector<unsigned> polygon =
      double_turn ? std::vector<unsigned>{0, 2, 4, 1, 3}
                  : std::vector<unsigned>{0, 1, 2, 3};
  auto f = Polyhedron(points, {polygon});
  for (unsigned i = 0; i < count; ++i)
    CircleBasis(f, 4000 + i, {0, 0, 0}, 1,
                polygon[i] < polygon[(i + 1) % count] ? '+' : '-');
  return f;
}
inline ModelFixture ConcaveArcFace() {
  auto f = Polyhedron({{0, 0, 0},
                       {4, 0, 0},
                       {4, 4, 0},
                       {3, 4, 0},
                       {3, 2, 0},
                       {1, 2, 0},
                       {1, 4, 0},
                       {0, 4, 0}},
                      {{0, 1, 2, 3, 4, 5, 6, 7}});
  CircleBasis(f, 4004, {2, 2, 0}, 1, '-');
  return f;
}
// Affinely stretch XY-plane LINE/CIRCLE fixtures into exact ellipse profiles.
// Source circle frames in these fixtures have normal +Z and reference X +X.
inline ModelFixture EllipticProfile(ModelFixture f, double stretch = 2) {
  struct Replacement {
    uint32_t id;
    Vector3 center;
    double radius;
    uint64_t sense;
  };
  std::vector<Replacement> replacements;
  for (auto& node : f.report.nodes) {
    if (node.node_type == 31) {
      replacements.push_back(
          {node.index,
           {stretch * std::get<double>(node.fields[0].values[0]),
            std::get<double>(node.fields[0].values[1]),
            std::get<double>(node.fields[0].values[2])},
           std::get<double>(node.fields[3].values[0]),
           std::get<uint64_t>(node.fields[4].values[0])});
    } else if (node.node_type == 29 || node.node_type == 30) {
      node.fields[0].values[0] =
          stretch * std::get<double>(node.fields[0].values[0]);
      if (node.node_type == 30) {
        auto& direction = node.fields[1].values;
        const auto unit = Unit({stretch * std::get<double>(direction[0]),
                                std::get<double>(direction[1]),
                                std::get<double>(direction[2])});
        direction = {unit.x, unit.y, unit.z};
      }
    }
  }
  for (const auto& replacement : replacements) {
    RemoveNode(f, replacement.id);
    f.Add(32, replacement.id,
          {Numbers("center",
                   {replacement.center.x, replacement.center.y,
                    replacement.center.z},
                   FieldType::kVector),
           Numbers("normal", {0, 0, 1}, FieldType::kVector),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           Numbers("major_radius", {stretch * replacement.radius}),
           Numbers("minor_radius", {replacement.radius}),
           ByteValue("sense", replacement.sense, FieldType::kCharacter)});
  }
  return f;
}
inline ModelFixture MixedConicLens() {
  auto f = CircularLens();
  RemoveNode(f, 4001);
  f.Add(32, 4001,
        {Numbers("center", {0, -1, 0}, FieldType::kVector),
         Numbers("normal", {0, 0, 1}, FieldType::kVector),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         Numbers("major_radius", {2}),
         Numbers("minor_radius", {2 / std::sqrt(3.)}),
         ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
inline ModelFixture Acorn() {
  auto f = Polyhedron({{0, 0, 0}, {1, 0, 0}}, {});
  Set(f, 4, "edge", 0);
  Set(f, 4, "vertex", 200);
  Set(f, 200, "owner", 4);
  Set(f, 200, "halfedge", 0);
  Set(f, 200, "next", 0);
  for (const auto id : {100u, 1000u, 1001u, 201u, 4000u}) RemoveNode(f, id);
  return f;
}
inline ModelFixture Cube() {
  return Polyhedron({{0, 0, 0},
                     {1, 0, 0},
                     {1, 1, 0},
                     {0, 1, 0},
                     {0, 0, 1},
                     {1, 0, 1},
                     {1, 1, 1},
                     {0, 1, 1}},
                    {{0, 3, 2, 1},
                     {4, 5, 6, 7},
                     {0, 1, 5, 4},
                     {1, 2, 6, 5},
                     {2, 3, 7, 6},
                     {3, 0, 4, 7}},
                    true);
}
// A plain B-curve with the simple knots `knots` and full ends. Uses the ids
// `id` to `id` + 4.
inline void AddBCurve(ModelFixture& f, uint32_t id, int degree, int dimension,
                      std::vector<ScalarValue> vertices,
                      std::vector<ScalarValue> knots, bool rational = false) {
  const auto count = static_cast<int64_t>(knots.size());
  std::vector<ScalarValue> multiplicities(knots.size(), int64_t{1});
  multiplicities.front() = multiplicities.back() = int64_t{degree + 1};
  f.Add(134, id,
        {Pointer("nurbs", id + 1, 136),
         ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(
      136, id + 1,
      {Integer("degree", degree, FieldType::kShort),
       Integer("n_vertices", static_cast<int64_t>(vertices.size()) / dimension),
       Integer("vertex_dim", dimension, FieldType::kShort),
       Integer("n_knots", count), ByteValue("knot_type", 0),
       Logical("periodic", false), Logical("closed", false),
       Logical("rational", rational), ByteValue("curve_form", 0),
       Pointer("bspline_vertices", id + 2, 45), Pointer("knots", id + 3, 128),
       Pointer("knot_mult", id + 4, 127)});
  f.Add(45, id + 2,
        {Array("vertices", FieldType::kDouble, std::move(vertices))});
  f.Add(128, id + 3, {Array("knots", FieldType::kDouble, std::move(knots))});
  f.Add(
      127, id + 4,
      {Array("multiplicities", FieldType::kShort, std::move(multiplicities))});
}
// Replaces the curve `curve` of an edge from `a` to `b` by a quadratic one in
// the parameter space of a surface. Uses the ids `id` to `id` + 5.
inline void StoreOnSurface(ModelFixture& f, uint32_t curve, uint32_t id,
                           uint32_t surface, std::array<double, 6> uv,
                           Vector3 a, Vector3 b) {
  RemoveNode(f, curve);
  f.Add(133, curve,
        {Pointer("basis_curve", id + 5, 1008),
         Numbers("point_1", {a.x, a.y, a.z}, FieldType::kVector),
         Numbers("point_2", {b.x, b.y, b.z}, FieldType::kVector),
         Numbers("parm_1", {0}), Numbers("parm_2", {1}),
         ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(137, id + 5,
        {Pointer("surface", surface, 1006), Pointer("b_curve", id, 134),
         ByteValue("sense", '+', FieldType::kCharacter)});
  AddBCurve(f, id, 2, 2, {uv[0], uv[1], uv[2], uv[3], uv[4], uv[5]}, {0., 1.});
}
// The arcs of a cylinder sector are stored on its cylinder. `lift` moves their
// middle along the axis, out of the planes.
inline ModelFixture SurfaceCurveSector(double lift = 0) {
  auto f = CylinderSector();
  std::vector<std::pair<uint32_t, double>> arcs;
  for (const auto& node : f.report.nodes)
    if (node.node_type == 31)
      arcs.emplace_back(node.index, std::get<double>(node.fields[0].values[2]));
  uint32_t id = 9000;
  const double end = std::numbers::pi / 2;
  for (const auto& [curve, z] : arcs) {
    StoreOnSurface(f, curve, id, 704, {0, z, .7, z + lift, end, z}, {1, 0, z},
                   {0, 1, z});
    id += 10;
  }
  return f;
}
// One face of a cube is stored as the sweep of a polyline, whose middle point
// is moved by `bend` along the normal. One edge is stored on a sweep that
// belongs to no face.
inline ModelFixture SweptCube(double bend = 0) {
  auto f = Cube();
  const auto sweep = [&](uint32_t id, uint32_t section, Vector3 direction) {
    f.Add(67, id,
          {Pointer("section", section, 1008), Numbers("scale", {1}),
           Numbers("sweep", {direction.x, direction.y, direction.z},
                   FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
  };
  // The face with z = 1.
  RemoveNode(f, 701);
  AddBCurve(f, 9000, 1, 3, {0., 0., 1., 2., 0., 1. + bend, 2.5, 0., 1.},
            {0., 1., 1.01});
  sweep(701, 9000, {0, 1, 0});
  // The edge between the points 0 and 1, or its reverse.
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto a = PointerValue(f, PointerValue(f, fin, "other"), "vertex"),
               b = PointerValue(f, fin, "vertex");
    if (a != 200 || b != 201) continue;
    AddBCurve(f, 9010, 1, 3, {0., 0., 0., 1., 0., 0.}, {0., 1.});
    sweep(9020, 9010, {0, 1, 0});
    StoreOnSurface(f, PointerValue(f, node.index, "curve"), 9030, 9020,
                   {0, 0, .4, 0, 1, 0}, {0, 0, 0}, {1, 0, 0});
    break;
  }
  return f;
}
// An axis-parallel box. The material of an inward box is around it.
inline ModelFixture Box(Vector3 low, Vector3 high, bool inward = false) {
  std::vector<std::vector<unsigned>> polygons{{0, 3, 2, 1}, {4, 5, 6, 7},
                                              {0, 1, 5, 4}, {1, 2, 6, 5},
                                              {2, 3, 7, 6}, {3, 0, 4, 7}};
  if (inward)
    for (auto& polygon : polygons) std::reverse(polygon.begin(), polygon.end());
  return Polyhedron({{low.x, low.y, low.z},
                     {high.x, low.y, low.z},
                     {high.x, high.y, low.z},
                     {low.x, high.y, low.z},
                     {low.x, low.y, high.z},
                     {high.x, low.y, high.z},
                     {high.x, high.y, high.z},
                     {low.x, high.y, high.z}},
                    polygons, true);
}
// Adds the boundary of an inward solid as another shell of the material and
// its outside as another void region.
inline ModelFixture WithVoid(ModelFixture f, const ModelFixture& donor,
                             uint32_t offset = 20000) {
  const auto last = [&f](uint32_t id) {
    while (const auto next = PointerValue(f, id, "next")) id = next;
    return id;
  };
  const auto append = [&](const char* field, uint32_t id) {
    if (const auto first = PointerValue(f, 1, field)) {
      const auto end = last(first);
      Set(f, end, "next", id);
      Set(f, id, "previous", end);
    } else {
      Set(f, 1, field, id);
    }
  };
  // The body 1 and its material region 3 are shared.
  for (const auto& node : donor.report.nodes) {
    if (node.index == 1 || node.index == 3) continue;
    const auto& definitions =
        donor.report.schemas[node.schema_index].definition.fields;
    std::vector<ModelField> fields;
    for (std::size_t i = 0; i < definitions.size(); ++i) {
      auto values = node.fields[i].values;
      if (definitions[i].type == FieldType::kPointer)
        for (auto& value : values)
          if (auto* id = std::get_if<uint64_t>(&value);
              id && *id > 1 && *id != 3)
            *id += offset;
      fields.push_back({definitions[i], std::move(values)});
    }
    f.Add(node.node_type, node.index + offset, std::move(fields));
  }
  Set(f, 2 + offset, "next", 0);
  append("region", 2 + offset);
  for (const char* field : {"edge", "vertex"})
    if (const auto id = PointerValue(donor, 1, field))
      append(field, id + offset);
  Set(f, last(5), "next", 5 + offset);
  return f;
}
// Caps are FACE 300/301, at z=0/height, with outward normals -Z/+Z.
inline ModelFixture WithAxialBore(ModelFixture f, Vector3 center, double radius,
                                  double height, uint32_t last_face,
                                  bool named_seams) {
  const auto face = last_face + 1;
  const auto surface = face + 400;
  const auto loop = face + 300;
  ConicLoopSpec bottom;
  bottom.center = center;
  bottom.major = radius;
  auto top = bottom;
  top.center.z = height;
  top.reverse_curve = true;
  AddConicFaceLoops(f, 300, {bottom}, named_seams, false, 10000);
  AddConicFaceLoops(f, 301, {top}, named_seams, true, 20000);
  Set(f, last_face, "next", face);
  Set(f, last_face, "next_front", face);
  f.Add(14, face,
        {Pointer("loop", loop, 15), Pointer("surface", surface, 1006),
         Pointer("shell", 5, 13), Pointer("front_shell", 4, 13),
         Pointer("previous", last_face, 14), Pointer("next", 0, 14),
         Pointer("previous_front", last_face, 14), Pointer("next_front", 0, 14),
         ByteValue("sense", '-', FieldType::kCharacter)});
  f.Add(51, surface,
        {Numbers("origin", {center.x, center.y, center.z}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector),
         Numbers("radius", {radius}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  for (uint32_t i = 0; i < 2; ++i) {
    const auto fin = 1001 + (i ? 20000u : 10000u);
    f.Add(15, loop + i,
          {Pointer("face", face, 14), Pointer("halfedge", fin, 17),
           Pointer("next", i ? 0 : loop + 1, 15)});
    Set(f, fin, "loop", loop + i);
    Set(f, fin, "forward", fin);
    Set(f, fin, "backward", fin);
  }
  return f;
}
inline ModelFixture CubeWithCircularBore(bool named_seams = false) {
  return WithAxialBore(Cube(), {.5, .5, 0}, .25, 1, 305, named_seams);
}
inline ModelFixture CylinderSectorWithBore(bool named_seams = false) {
  return WithAxialBore(CylinderSector(), {.4, .4, 0}, .1, 2, 304, named_seams);
}
inline ModelFixture TranslateProfile(ModelFixture f, Vector3 offset) {
  for (auto& node : f.report.nodes) {
    const auto& definitions =
        f.report.schemas[node.schema_index].definition.fields;
    for (std::size_t i = 0; i < definitions.size(); ++i) {
      const auto& field = definitions[i];
      if (field.type != FieldType::kVector ||
          (field.name != "position" && field.name != "origin" &&
           field.name != "center"))
        continue;
      node.fields[i].values = {
          std::get<double>(node.fields[i].values[0]) + offset.x,
          std::get<double>(node.fields[i].values[1]) + offset.y,
          std::get<double>(node.fields[i].values[2]) + offset.z};
    }
  }
  return f;
}
inline ModelFixture ClockwiseHole(ModelFixture f) {
  const auto loop = PointerValue(f, 300, "loop");
  const auto first = PointerValue(f, loop, "halfedge");
  std::vector<uint32_t> fins;
  auto fin = first;
  do {
    fins.push_back(fin);
    fin = PointerValue(f, fin, "forward");
  } while (fin != first);
  std::vector<uint32_t> reversed;
  for (const auto old : fins) {
    reversed.push_back(PointerValue(f, old, "other"));
    for (const char* field : {"loop", "forward", "backward"})
      Set(f, old, field, 0);
  }
  std::reverse(reversed.begin(), reversed.end());
  Set(f, loop, "halfedge", reversed.front());
  Set(f, 300, "sense", '-');
  for (std::size_t i = 0; i < reversed.size(); ++i) {
    Set(f, reversed[i], "loop", loop);
    Set(f, reversed[i], "forward", reversed[(i + 1) % reversed.size()]);
    Set(f, reversed[i], "backward",
        reversed[(i + reversed.size() - 1) % reversed.size()]);
  }
  return f;
}
inline ModelFixture ConvexCurvedHoles(bool two_holes = false,
                                      bool mixed = false,
                                      bool hole_first = false,
                                      bool concave = false) {
  std::vector<Vector3> points{{-2, -2, 0}, {12, -2, 0}, {12, 6, 0}, {-2, 6, 0}};
  std::vector<unsigned> outer{0, 1, 2, 3};
  if (concave) {
    points = {{-2, -2, 0}, {12, -2, 0}, {12, 6, 0}, {8, 6, 0},
              {8, 5.5, 0}, {6, 5.5, 0}, {6, 6, 0},  {-2, 6, 0}};
    outer = {0, 1, 2, 3, 4, 5, 6, 7};
  }
  std::vector<std::vector<unsigned>> loops{outer};
  if (mixed) {
    const auto n = static_cast<unsigned>(points.size());
    points.insert(points.end(),
                  {{4.5, 4, 0}, {4.5, 5, 0}, {5.5, 5, 0}, {5.5, 4, 0}});
    loops.push_back({n, n + 1, n + 2, n + 3});
  }
  auto f = PlanarFace(points, loops, hole_first);
  AppendFaceLoops(f, RoundedRectangle(true), 300, hole_first, 10000);
  if (two_holes)
    AppendFaceLoops(f, TranslateProfile(RoundedRectangle(true), {6, 0, 0}), 300,
                    hole_first, 20000);
  if (mixed) {
    ConicLoopSpec circle;
    circle.center = {5, 1.5, 0};
    circle.major = .25;
    circle.reverse_fin = true;
    AddConicFaceLoops(f, 300, {circle}, true, hole_first, 30000);
  }
  return f;
}
inline ModelFixture CircularOuterCurvedHole() {
  ConicLoopSpec outer;
  outer.center = {4, 1.5, 0};
  outer.major = 10;
  auto f = ConicSheet({outer});
  AppendFaceLoops(f, RoundedRectangle(true), 300, true, 10000);
  return f;
}
inline ModelFixture CircularSegmentHole(bool major = false,
                                        bool phase = false) {
  auto f = PlanarFace({{-2, -2, 0}, {2, -2, 0}, {2, 2, 0}, {-2, 2, 0}},
                      {{0, 1, 2, 3}});
  auto hole = major ? MajorCircularSegment() : HalfDisk();
  if (phase) hole = RotateLineProfile(std::move(hole), 7 * std::acos(-1.) / 4);
  AppendFaceLoops(f, ClockwiseHole(std::move(hole)), 300, true, 10000);
  return f;
}
inline ModelFixture RoundedBorePrism() {
  const std::vector<Vector3> bottom{
      {-2, -2, 0}, {6, -2, 0}, {6, 5, 0}, {-2, 5, 0}, {1, 0, 0}, {3, 0, 0},
      {4, 1, 0},   {4, 2, 0},  {3, 3, 0}, {1, 3, 0},  {0, 2, 0}, {0, 1, 0}};
  auto points = bottom;
  for (auto point : bottom) {
    point.z = 2;
    points.push_back(point);
  }
  std::vector<std::vector<unsigned>> polygons{{0, 3, 2, 1},
                                              {4, 5, 6, 7, 8, 9, 10, 11},
                                              {12, 13, 14, 15},
                                              {23, 22, 21, 20, 19, 18, 17, 16}};
  for (unsigned i = 0; i < 4; ++i) {
    const auto j = (i + 1) % 4;
    polygons.push_back({i, j, j + 12, i + 12});
  }
  for (unsigned i = 0; i < 8; ++i) {
    const auto j = (i + 1) % 8;
    polygons.push_back({i + 4, i + 16, j + 16, j + 4});
  }
  auto f = Polyhedron(points, polygons, true);
  MergeFaceLoops(f, {{0, 1}, {2, 3}});
  struct Arc {
    unsigned i;
    Vector3 center;
  };
  for (const auto arc : {Arc{1, {3, 1, 0}}, Arc{3, {3, 2, 0}},
                         Arc{5, {1, 2, 0}}, Arc{7, {1, 1, 0}}}) {
    for (const unsigned base : {4u, 16u}) {
      const auto a = base + arc.i, b = base + (arc.i + 1) % 8;
      std::vector<uint32_t> curves;
      for (const auto& node : f.report.nodes) {
        if (node.node_type != 16) continue;
        const auto fin = PointerValue(f, node.index, "halfedge");
        const auto other = PointerValue(f, fin, "other");
        if (PointerValue(f, other, "vertex") == 200 + std::min(a, b) &&
            PointerValue(f, fin, "vertex") == 200 + std::max(a, b))
          curves.push_back(PointerValue(f, node.index, "curve"));
      }
      auto center = arc.center;
      center.z = base == 4 ? 0 : 2;
      for (const auto curve : curves)
        CircleBasis(f, curve, center, 1, a < b ? '+' : '-');
    }
    const auto surface = 708 + arc.i;
    RemoveNode(f, surface);
    f.Add(
        51, surface,
        {Numbers("origin", {arc.center.x, arc.center.y, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), Numbers("radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
    Set(f, 308 + arc.i, "sense", '-');
  }
  return f;
}
inline ModelFixture RotatePlanarProfile(ModelFixture f, double angle) {
  const auto c = std::cos(angle), s = std::sin(angle);
  for (auto& node : f.report.nodes) {
    const auto& fields = f.report.schemas[node.schema_index].definition.fields;
    for (std::size_t i = 0; i < fields.size(); ++i) {
      if (fields[i].type != FieldType::kVector) continue;
      auto& values = node.fields[i].values;
      const auto x = std::get<double>(values[0]),
                 y = std::get<double>(values[1]);
      values[0] = c * x - s * y;
      values[1] = s * x + c * y;
    }
  }
  return f;
}
inline ModelFixture ShiftEllipseFrames(ModelFixture f) {
  for (auto& node : f.report.nodes)
    if (node.node_type == 32)
      for (auto& value : node.fields[2].values)
        value = -std::get<double>(value);
  return f;
}
inline ModelFixture EllipticRoundedHole(bool mixed = false,
                                        bool circular_outer = false,
                                        bool rotated = false) {
  ModelFixture f;
  if (circular_outer) {
    ConicLoopSpec outer;
    outer.major = 8;
    f = ConicSheet({outer});
  } else {
    const std::vector<Vector3> points{
        {-8, -5, 0}, {8, -5, 0}, {8, 5, 0}, {-8, 5, 0}};
    f = PlanarFace(points, {{0, 1, 2, 3}});
  }
  auto hole =
      TranslateProfile(EllipticProfile(RoundedRectangle(true)), {-4, -1.5, 0});
  if (rotated) hole = RotatePlanarProfile(std::move(hole), .4);
  AppendFaceLoops(f, ShiftEllipseFrames(std::move(hole)), 300, true, 10000);
  if (mixed) {
    auto square = PlanarFace({{5, 2, 0}, {5, 3, 0}, {6, 3, 0}, {6, 2, 0}},
                             {{0, 1, 2, 3}});
    AppendFaceLoops(f, square, 300, true, 20000);
    ConicLoopSpec circle;
    circle.center = {6, 0, 0};
    circle.major = .25;
    circle.reverse_fin = true;
    AddConicFaceLoops(f, 300, {circle}, true, true, 30000);
  }
  return f;
}
inline ModelFixture EllipticSegmentHole(bool major = false,
                                        bool rotated = false,
                                        double stretch = 2) {
  const auto side = 2 * stretch;
  auto f = PlanarFace(
      {{-side, -side, 0}, {side, -side, 0}, {side, side, 0}, {-side, side, 0}},
      {{0, 1, 2, 3}});
  auto hole =
      EllipticProfile(major ? MajorCircularSegment() : HalfDisk(), stretch);
  if (rotated) hole = RotatePlanarProfile(std::move(hole), .7);
  AppendFaceLoops(f, ClockwiseHole(ShiftEllipseFrames(std::move(hole))), 300,
                  true, 10000);
  return f;
}
inline ModelFixture EllipticDiskHole() {
  auto f = PlanarFace(
      {{-2.5, -1.5, 0}, {2.5, -1.5, 0}, {2.5, 1.5, 0}, {-2.5, 1.5, 0}},
      {{0, 1, 2, 3}});
  AppendFaceLoops(
      f, ClockwiseHole(ShiftEllipseFrames(EllipticProfile(SplitCircle()))), 300,
      true, 10000);
  return f;
}
// The exact inner conic fits, while its axis-aligned rectangle escapes.
inline ModelFixture TightConicHole(bool elliptic = false,
                                   double outer_radius = 0) {
  ConicLoopSpec outer;
  outer.major = outer_radius > 0 ? outer_radius : elliptic ? 2.125 : 1.25;
  auto f = ConicSheet({outer});
  auto hole = elliptic ? EllipticProfile(SplitCircle()) : SplitCircle();
  AppendFaceLoops(f, ClockwiseHole(std::move(hole)), 300, false, 10000);
  return f;
}
inline ModelFixture ObliqueCylinder(double lower_slope = .2,
                                    double upper_slope = 0,
                                    bool named_seams = false,
                                    bool mantle_only = false) {
  auto f = Cylinder(false, named_seams, !mantle_only, mantle_only);
  for (uint32_t i = 0; i < 2; ++i) {
    const auto slope = i ? upper_slope : lower_slope;
    const double height = i ? 2 : 0;
    if (slope == 0) continue;
    const auto scale = std::hypot(1., slope);
    RemoveNode(f, 4000 + i);
    f.Add(
        32, 4000 + i,
        {Numbers("center", {0, 0, height}, FieldType::kVector),
         Numbers("normal", {-slope / scale, 0, 1 / scale}, FieldType::kVector),
         Numbers("x_axis", {1 / scale, 0, slope / scale}, FieldType::kVector),
         Numbers("major_radius", {3 * scale}), Numbers("minor_radius", {3}),
         ByteValue("sense", '+', FieldType::kCharacter)});
    for (auto& node : f.report.nodes) {
      if (node.index == 700 + i) {
        node.fields[1].values = {-slope / scale, 0., 1 / scale};
        node.fields[2].values = {1 / scale, 0., slope / scale};
      }
      if (node.index == 500 + i)
        node.fields[0].values = {3., 0., height + 3 * slope};
    }
  }
  return f;
}
inline ModelFixture SteppedCylinderBand() {
  constexpr double kSlope = .2, kStep = .5, kHeight = 3;
  auto f = Polyhedron({{1, 0, kSlope},
                       {0, 1, 0},
                       {-1, 0, -kSlope},
                       {-1, 0, kStep - kSlope},
                       {0, -1, kStep},
                       {1, 0, kStep + kSlope},
                       {1, 0, kHeight},
                       {0, 1, kHeight},
                       {-1, 0, kHeight},
                       {0, -1, kHeight}},
                      {{0, 2, 1},
                       {3, 5, 4},
                       {0, 5, 3, 2},
                       {6, 7, 8, 9},
                       {0, 1, 2, 3, 4, 5},
                       {6, 9, 8, 7}},
                      true);
  MergeFaceLoops(f, {{4, 5}});
  struct Arc {
    unsigned first, last;
    double height;
    bool ellipse;
  };
  const std::vector<Arc> arcs{{0, 1, 0, true},        {1, 2, 0, true},
                              {3, 4, kStep, true},    {4, 5, kStep, true},
                              {6, 7, kHeight, false}, {7, 8, kHeight, false},
                              {8, 9, kHeight, false}, {9, 6, kHeight, false}};
  struct Replacement {
    uint32_t id;
    Arc arc;
  };
  std::vector<Replacement> replacements;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto other = PointerValue(f, fin, "other");
    const auto a = PointerValue(f, other, "vertex"),
               b = PointerValue(f, fin, "vertex");
    for (const auto& arc : arcs)
      if (a == 200 + std::min(arc.first, arc.last) &&
          b == 200 + std::max(arc.first, arc.last))
        replacements.push_back({PointerValue(f, node.index, "curve"), arc});
  }
  const auto scale = std::hypot(1., kSlope);
  for (const auto& replacement : replacements) {
    const auto& arc = replacement.arc;
    const char sense = arc.first < arc.last ? '+' : '-';
    if (!arc.ellipse) {
      CircleBasis(f, replacement.id, {0, 0, arc.height}, 1, sense);
      continue;
    }
    RemoveNode(f, replacement.id);
    f.Add(
        32, replacement.id,
        {Numbers("center", {0, 0, arc.height}, FieldType::kVector),
         Numbers("normal", {-kSlope / scale, 0, 1 / scale}, FieldType::kVector),
         Numbers("x_axis", {1 / scale, 0, kSlope / scale}, FieldType::kVector),
         Numbers("major_radius", {scale}), Numbers("minor_radius", {1}),
         ByteValue("sense", sense, FieldType::kCharacter)});
  }
  RemoveNode(f, 704);
  f.Add(51, 704,
        {Numbers("origin", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), Numbers("radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
inline ModelFixture SpunToroidalBand(ModelFixture f = ToroidalBand(),
                                     bool reverse_profile = false,
                                     bool reverse_axis = false) {
  RemoveNode(f, 702);
  const auto null_vector = [](const char* name) -> ModelField {
    return {{name, FieldType::kVector},
            {std::monostate{}, std::monostate{}, std::monostate{}}};
  };
  const auto null_number = [](const char* name) -> ModelField {
    return {{name, FieldType::kDouble}, {std::monostate{}}};
  };
  f.Add(68, 702,
        {Pointer("profile", 9000, 1008),
         Numbers("base", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, reverse_axis ? -1. : 1.}, FieldType::kVector),
         null_vector("start"), null_vector("end"), null_vector("x_axis"),
         null_number("start_param"), null_number("end_param"),
         null_number("scale"),
         ByteValue("sense", reverse_profile != reverse_axis ? '-' : '+',
                   FieldType::kCharacter)});
  f.Add(
      31, 9000,
      {Numbers("center", {3, 0, 0}, FieldType::kVector),
       Numbers("normal", {0, reverse_profile ? -1. : 1., 0},
               FieldType::kVector),
       Numbers("x_axis", {1, 0, 0}, FieldType::kVector), Numbers("radius", {1}),
       ByteValue("sense", '-', FieldType::kCharacter)});
  return f;
}
inline ModelFixture SplitToroidalBand() {
  auto f = Polyhedron({{4, 0, 0},
                       {0, 4, 0},
                       {-4, 0, 0},
                       {0, -4, 0},
                       {3, 0, 1},
                       {0, 3, 1},
                       {-3, 0, 1},
                       {0, -3, 1}},
                      {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 2, 3}, {4, 7, 6, 5}},
                      true);
  MergeFaceLoops(f, {{2, 3}});
  struct Replacement {
    uint32_t curve;
    unsigned first, last;
  };
  std::vector<Replacement> replacements;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto other = PointerValue(f, fin, "other");
    replacements.push_back({PointerValue(f, node.index, "curve"),
                            PointerValue(f, other, "vertex") - 200,
                            PointerValue(f, fin, "vertex") - 200});
  }
  for (const auto& edge : replacements) {
    const bool upper = edge.first >= 4;
    CircleBasis(f, edge.curve, {0, 0, upper ? 1. : 0.}, upper ? 3 : 4,
                edge.last - edge.first == 3 ? '-' : '+');
  }
  RemoveNode(f, 702);
  f.Add(54, 702,
        {Numbers("center", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector),
         Numbers("major_radius", {3}), Numbers("minor_radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
// Adds a loop without edges to a face, after its last loop. The vertex follows
// the last one of the body.
inline void AddIsolatedVertex(ModelFixture& f, Vector3 position, uint32_t face,
                              uint32_t last_vertex, uint32_t last_loop) {
  f.Add(29, 8000,
        {Numbers("position", {position.x, position.y, position.z},
                 FieldType::kVector)});
  f.Add(18, 8001,
        {Pointer("owner", 1, 1029), Pointer("halfedge", 8002, 17),
         Pointer("previous", last_vertex, 18), Pointer("next", 0, 18),
         Pointer("point", 8000, 29)});
  f.Add(17, 8002,
        {Pointer("edge", 0, 16), Pointer("vertex", 8001, 18),
         Pointer("other", 0, 17), Pointer("loop", 8003, 15),
         Pointer("forward", 8002, 17), Pointer("backward", 8002, 17),
         Pointer("curve", 0, 1008), Pointer("next_at_vx", 0, 17),
         ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(15, 8003,
        {Pointer("face", face, 14), Pointer("halfedge", 8002, 17),
         Pointer("next", 0, 15)});
  Set(f, last_vertex, "next", 8001);
  Set(f, last_loop, "next", 8003);
}
// A disk of three arcs under a cone with its apex or under a sphere. The apex
// is the origin of the cone. A pole of the sphere is a vertex of the disk. The
// apex or the top of the sphere is an isolated vertex, which `lift` moves.
inline ModelFixture PointedDisk(bool sphere, double lift = 0) {
  const double radius = sphere ? 4 : 1, z = sphere ? -3 : 0,
               top = sphere ? 5 : 1, half = std::sqrt(3.) / 2 * radius;
  auto f = Polyhedron(
      {{radius, 0, z}, {-radius / 2, half, z}, {-radius / 2, -half, z}},
      {{0, 2, 1}, {0, 1, 2}}, true);
  struct Arc {
    uint32_t curve;
    char sense;
  };
  std::vector<Arc> arcs;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto first = PointerValue(f, PointerValue(f, fin, "other"), "vertex"),
               last = PointerValue(f, fin, "vertex");
    arcs.push_back(
        {PointerValue(f, node.index, "curve"), last - first == 1 ? '+' : '-'});
  }
  for (const auto& arc : arcs)
    CircleBasis(f, arc.curve, {0, 0, z}, radius, arc.sense);
  RemoveNode(f, 701);
  if (sphere) {
    f.Add(53, 701,
          {Numbers("center", {0, 0, 0}, FieldType::kVector),
           Numbers("radius", {5}),
           Numbers("axis", {.8, 0, -.6}, FieldType::kVector),
           Numbers("x_axis", {.6, 0, .8}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
  } else {
    f.Add(52, 701,
          {Numbers("origin", {0, 0, 1}, FieldType::kVector),
           Numbers("axis", {0, 0, -1}, FieldType::kVector),
           Numbers("radius", {0}), Numbers("sin_half_angle", {std::sqrt(.5)}),
           Numbers("cos_half_angle", {std::sqrt(.5)}),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           ByteValue("sense", '+', FieldType::kCharacter)});
  }
  AddIsolatedVertex(f, {0, 0, top + lift}, 301, 202, 601);
  return f;
}
// Independent synthetic polynomial circle approximation. The 3D master is
// supplied by the exact constant-profile rotational use, not fitted to
// controls.
struct TolerantEdgeOptions {
  double edge_tolerance = .001;
  bool reverse_profile = false, reverse_axis = false, rings = false;
  bool exterior_knots = false;
  double seam_phase = 0;
  // Curves on planes or on the other faces that run against their fin.
  bool against_planes = false, against_others = false;
  // Stores the trims of these curves one period lower, from 0 to -1.
  bool shifted = false;
};
// Replaces the circular edges by one curve for each adjacent face.
inline ModelFixture TolerantEdges(ModelFixture f,
                                  const TolerantEdgeOptions& options) {
  const auto [edge_tolerance, reverse_profile, reverse_axis, rings,
              exterior_knots, seam_phase, against_planes, against_others,
              shifted] = options;
  const auto model = ModelBuilder::Build(f.report);
  const auto bound = BindBodyGeometry(model.value(), NodeId{1}, 1e-7);
  for (const auto& face : bound.value().faces) {
    const auto* node = model.value().FindNode(face.surface);
    const auto& payload = model.value().geometry()[*node->geometry].payload;
    const auto* plane = std::get_if<PlaneGeometry>(&payload);
    for (const auto& loop : face.loops)
      for (const auto& fin : loop.fins) {
        const auto id = 10000 + 10 * fin.use.fin.value;
        const bool against = plane ? against_planes : against_others;
        const double first = against ? fin.end : fin.start;
        const double last = against ? fin.start : fin.end;
        std::vector<ScalarValue> controls, knots, multiplicities;
        unsigned degree = 1, count = 2;
        if (plane) {
          degree = 2;
          const unsigned kPieces = rings ? 16 : 4;
          count = 2 * kPieces + 1;
          const auto y = Cross(plane->normal, plane->x_axis);
          const auto* circle = std::get_if<CircleGeometry>(
              &model.value()
                   .geometry()[*model.value().FindNode(fin.curve)->geometry]
                   .payload);
          const auto add = [&](double angle, double factor) {
            const Vector3 p{
                factor * circle->radius * std::cos(angle) - plane->origin.x,
                factor * circle->radius * std::sin(angle) - plane->origin.y,
                circle->center.z - plane->origin.z};
            controls.emplace_back(p.x * plane->x_axis.x +
                                  p.y * plane->x_axis.y +
                                  p.z * plane->x_axis.z);
            controls.emplace_back(p.x * y.x + p.y * y.y + p.z * y.z);
          };
          const auto delta = (last - first) / kPieces;
          add(first + seam_phase, 1);
          for (unsigned i = 0; i < kPieces; ++i) {
            add(first + seam_phase + (i + .5) * delta, 1 / std::cos(delta / 2));
            add(first + seam_phase + (i + 1) * delta, 1);
          }
          if (rings && exterior_knots) {
            knots.emplace_back(-1. / kPieces);
            multiplicities.emplace_back(int64_t{1});
          }
          for (unsigned i = 0; i <= kPieces; ++i) {
            knots.emplace_back(double(i) / kPieces);
            multiplicities.emplace_back(int64_t{
                i == 0 || i == kPieces ? (rings && exterior_knots ? 2 : 3)
                                       : 2});
          }
          if (rings && exterior_knots) {
            knots.emplace_back(1 + 1. / kPieces);
            multiplicities.emplace_back(int64_t{1});
          }
        } else {
          const auto* circle = std::get_if<CircleGeometry>(
              &model.value()
                   .geometry()[*model.value().FindNode(fin.curve)->geometry]
                   .payload);
          const double u = circle->center.z == 0 ? 0
                                                 : (reverse_profile ? 1 : -1) *
                                                       std::numbers::pi / 2;
          const double orientation = reverse_axis ? -1 : 1;
          if (std::holds_alternative<CylinderGeometry>(payload))
            controls = {first + seam_phase, circle->center.z, last + seam_phase,
                        circle->center.z};
          else
            controls = {u, orientation * (first + seam_phase), u,
                        orientation * (last + seam_phase)};
          knots = {0., 1.};
          multiplicities = {int64_t{2}, int64_t{2}};
        }
        f.Add(134, id + 1,
              {Pointer("nurbs", id + 2, 136),
               ByteValue("sense", '+', FieldType::kCharacter)});
        f.Add(
            136, id + 2,
            {Integer("degree", degree, FieldType::kShort),
             Integer("n_vertices", count),
             Integer("vertex_dim", 2, FieldType::kShort),
             Integer("n_knots", static_cast<int64_t>(knots.size())),
             ByteValue("knot_type", 2),
             Logical("periodic", plane && rings && exterior_knots),
             Logical("closed", plane && rings), Logical("rational", false),
             ByteValue("curve_form", 1),
             Pointer("bspline_vertices", id + 3, 45),
             Pointer("knots", id + 4, 128), Pointer("knot_mult", id + 5, 127)});
        f.Add(45, id + 3,
              {Array("vertices", FieldType::kDouble, std::move(controls))});
        f.Add(128, id + 4,
              {Array("knots", FieldType::kDouble, std::move(knots))});
        f.Add(127, id + 5,
              {Array("multiplicities", FieldType::kShort,
                     std::move(multiplicities))});
        f.Add(137, id + 6,
              {Pointer("surface", face.surface.value, 1006),
               Pointer("b_curve", id + 1, 134),
               ByteValue("sense", against ? '-' : '+', FieldType::kCharacter)});
        const auto a =
            EvaluateCurve(model.value(), fin.curve, fin.start + seam_phase)
                .value()
                .position;
        const auto b =
            EvaluateCurve(model.value(), fin.curve, fin.end + seam_phase)
                .value()
                .position;
        f.Add(133, id + 7,
              {Pointer("basis_curve", id + 6, 1008),
               Numbers("point_1", {a.x, a.y, a.z}, FieldType::kVector),
               Numbers("point_2", {b.x, b.y, b.z}, FieldType::kVector),
               Numbers("parm_1", {against && !shifted ? 1. : 0.}),
               Numbers("parm_2", {!against  ? 1.
                                  : shifted ? -1.
                                            : 0.}),
               ByteValue("sense", '+', FieldType::kCharacter)});
        Set(f, fin.use.fin.value, "curve", id + 7);
      }
  }
  std::vector<std::pair<uint32_t, std::vector<ModelField>>> edges;
  for (const auto& node : f.report.nodes)
    if (node.node_type == 16) {
      std::vector<ModelField> fields;
      const auto& definitions =
          f.report.schemas[node.schema_index].definition.fields;
      for (std::size_t i = 0; i < node.fields.size(); ++i) {
        auto values = node.fields[i].values;
        if (definitions[i].name == "curve") values = {uint64_t{0}};
        fields.push_back({definitions[i], std::move(values)});
      }
      fields.push_back(Numbers("tolerance", {edge_tolerance}));
      edges.push_back({node.index, std::move(fields)});
    }
  for (auto& [id, fields] : edges) {
    RemoveNode(f, id);
    f.Add(16, id, std::move(fields));
  }
  if (seam_phase != 0)
    for (auto& node : f.report.nodes)
      if (node.node_type == 29) {
        const double x = std::get<double>(node.fields[0].values[0]),
                     y = std::get<double>(node.fields[0].values[1]);
        node.fields[0].values[0] =
            x * std::cos(seam_phase) - y * std::sin(seam_phase);
        node.fields[0].values[1] =
            x * std::sin(seam_phase) + y * std::cos(seam_phase);
      }
  return f;
}
// A cylinder whose mantle is a B-surface: straight upwards and a uniform
// periodic cubic with knots beyond its domain around the axis. Each closed edge
// is tolerant and has one curve in the parameter space of either face. `lift`
// moves the upper row of the surface.
inline ModelFixture SplineMantleCylinder(double lift = 0) {
  TolerantEdgeOptions edges;
  edges.rings = edges.exterior_knots = true;
  auto f = TolerantEdges(Cylinder(), edges);
  // The curve of the upper edge on the mantle must stay in its domain.
  for (auto& node : f.report.nodes)
    if (node.index == 20033)
      for (const std::size_t u : {0u, 2u})
        node.fields[0].values[u] =
            std::get<double>(node.fields[0].values[u]) + 2 * std::numbers::pi;
  RemoveNode(f, 702);
  constexpr int kSpans = 32, kDegree = 3;
  constexpr double kStep = 2 * std::numbers::pi / kSpans, kRadius = 3;
  f.Add(124, 702,
        {Pointer("nurbs", 8001, 126),
         ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(126, 8001,
        {Integer("u_degree", kDegree, FieldType::kShort),
         Integer("v_degree", 1, FieldType::kShort),
         Integer("n_u_vertices", kSpans + kDegree),
         Integer("n_v_vertices", 2),
         Integer("n_u_knots", kSpans + 2 * kDegree + 1),
         Integer("n_v_knots", 2),
         Logical("u_periodic", true),
         Logical("v_periodic", false),
         Logical("u_closed", true),
         Logical("v_closed", false),
         ByteValue("u_knot_type", 0),
         ByteValue("v_knot_type", 0),
         ByteValue("surface_form", 0),
         Logical("rational", false),
         Integer("vertex_dim", 3, FieldType::kShort),
         Pointer("bspline_vertices", 8002, 45),
         Pointer("u_knots", 8003, 128),
         Pointer("v_knots", 8004, 128),
         Pointer("u_knot_mult", 8005, 127),
         Pointer("v_knot_mult", 8006, 127)});
  std::vector<ScalarValue> controls, knots, multiplicities;
  // The spline passes through the circle at its knots.
  const double radius = kRadius * 3 / (2 + std::cos(kStep));
  for (int i = 0; i < kSpans + kDegree; ++i)
    for (const double z : {0., 2 + lift}) {
      const double angle = (i % kSpans - 1) * kStep;
      controls.emplace_back(radius * std::cos(angle));
      controls.emplace_back(radius * std::sin(angle));
      controls.emplace_back(z);
    }
  for (int i = -kDegree; i <= kSpans + kDegree; ++i) {
    knots.emplace_back(i * kStep);
    multiplicities.emplace_back(int64_t{1});
  }
  // The curves on the planes are the same splines.
  for (const uint32_t id : {20010u, 20020u}) {
    std::vector<ScalarValue> flat, steps;
    double turn = 1;
    for (const auto& node : f.report.nodes)
      if (node.index == id + 3)
        turn = std::get<double>(node.fields[0].values[3]) < 0 ? -1 : 1;
    for (int i = 0; i < kSpans + kDegree; ++i) {
      const double angle = turn * (i % kSpans - 1) * kStep;
      flat.emplace_back(radius * std::cos(angle));
      flat.emplace_back(radius * std::sin(angle));
    }
    for (int i = -kDegree; i <= kSpans + kDegree; ++i)
      steps.emplace_back(static_cast<double>(i) / kSpans);
    for (const auto node : {id + 2, id + 3, id + 4, id + 5})
      RemoveNode(f, node);
    f.Add(136, id + 2,
          {Integer("degree", kDegree, FieldType::kShort),
           Integer("n_vertices", kSpans + kDegree),
           Integer("vertex_dim", 2, FieldType::kShort),
           Integer("n_knots", kSpans + 2 * kDegree + 1),
           ByteValue("knot_type", 2), Logical("periodic", true),
           Logical("closed", true), Logical("rational", false),
           ByteValue("curve_form", 1), Pointer("bspline_vertices", id + 3, 45),
           Pointer("knots", id + 4, 128), Pointer("knot_mult", id + 5, 127)});
    f.Add(45, id + 3, {Array("vertices", FieldType::kDouble, std::move(flat))});
    f.Add(128, id + 4, {Array("knots", FieldType::kDouble, std::move(steps))});
    f.Add(127, id + 5,
          {Array("multiplicities", FieldType::kShort, multiplicities)});
  }
  f.Add(45, 8002, {Array("vertices", FieldType::kDouble, std::move(controls))});
  f.Add(128, 8003, {Array("knots", FieldType::kDouble, std::move(knots))});
  f.Add(128, 8004, {Array("knots", FieldType::kDouble, {0., 2.})});
  f.Add(
      127, 8005,
      {Array("multiplicities", FieldType::kShort, std::move(multiplicities))});
  f.Add(127, 8006,
        {Array("multiplicities", FieldType::kShort, {int64_t{2}, int64_t{2}})});
  return f;
}
// A spindle torus band whose generating arc ends at the axis. `shorter` moves
// its end away from the axis.
inline ModelFixture SpunSpindleBand(bool solid = true, double shorter = 0) {
  constexpr double kMajor = .5;
  auto f = SpunToroidalBand(NonringToroidalBand(kMajor, solid));
  const double end = std::acos(-kMajor);
  for (auto& node : f.report.nodes) {
    if (node.index == 9000) node.fields[0].values = {kMajor, 0., 0.};
    if (node.index != 702) continue;
    const auto& fields = f.report.schemas[node.schema_index].definition.fields;
    for (std::size_t i = 0; i < fields.size(); ++i) {
      if (fields[i].name == "start_param") node.fields[i].values = {-end};
      if (fields[i].name == "end_param")
        node.fields[i].values = {end - shorter};
    }
  }
  return f;
}
// A band of a horn torus, spun from a complete circle that touches the axis.
inline ModelFixture SpunHornBand() {
  auto f = SpunToroidalBand(NonringToroidalBand(1));
  for (auto& node : f.report.nodes)
    if (node.index == 9000) node.fields[0].values = {1., 0., 0.};
  return f;
}
// A barrel whose mantle is a spun arc of the inner sheet of a spindle torus,
// from pole to pole. The arc ends `shorter` before the second one.
inline ModelFixture SpunBarrelBand(bool solid = true, double shorter = 0) {
  constexpr double kMajor = -.5;
  auto f =
      SpunToroidalBand(NonringToroidalBand(kMajor, solid, false, false, .8));
  const double half = std::acos(-kMajor);
  for (auto& node : f.report.nodes) {
    // The centre is on the other side of the axis than the arc.
    if (node.index == 9000) node.fields[0].values = {kMajor, 0., 0.};
    if (node.index != 702) continue;
    const auto& fields = f.report.schemas[node.schema_index].definition.fields;
    for (std::size_t i = 0; i < fields.size(); ++i) {
      if (fields[i].name == "start_param") node.fields[i].values = {-half};
      if (fields[i].name == "end_param")
        node.fields[i].values = {half - shorter};
    }
  }
  return f;
}
// A plate with an open tube on it. The circle between them touches the middle
// of an edge of the plate, and one loop runs along both. `turn` moves the
// centre around the common vertex, `depth` is the length of the plate.
inline ModelFixture TouchingTube(double turn = 0, double depth = 3) {
  const double x = 2 + std::sin(turn), y = std::cos(turn);
  auto f = Polyhedron({{0, 0, 0},
                       {2, 0, 0},
                       {4, 0, 0},
                       {4, depth, 0},
                       {0, depth, 0},
                       {2, 0, 1}},
                      {{0, 1, 2, 3, 4}});
  for (auto& node : f.report.nodes)
    if (node.index == 700) node.fields[1].values = {0., 0., 1.};
  for (const uint32_t top : {0u, 1u}) {
    const uint32_t edge = 105 + top, forward = 1020 + 4 * top,
                   vertex = top ? 205 : 201;
    f.Add(16, edge,
          {Pointer("owner", 1, 1029), Pointer("previous", edge - 1, 16),
           Pointer("next", top ? 0 : 106, 16), Pointer("halfedge", forward, 17),
           Pointer("curve", 4005 + top, 1008)});
    f.Add(31, 4005 + top,
          {Numbers("center", {x, y, double(top)}, FieldType::kVector),
           Numbers("normal", {0, 0, 1}, FieldType::kVector),
           Numbers("x_axis", {2 - x, -y, 0}, FieldType::kVector),
           Numbers("radius", {1}),
           ByteValue("sense", '+', FieldType::kCharacter)});
    for (const uint32_t back : {0u, 1u}) {
      const uint32_t fin = forward + back;
      // The plate has the lower backward fin; the upper forward one is free.
      const uint32_t loop = top ? (back ? 602 : 0) : (back ? 600 : 601);
      const bool ring = loop > 600;
      f.Add(
          17, fin,
          {Pointer("edge", edge, 16), Pointer("vertex", vertex, 18),
           Pointer("other", forward + 1 - back, 17), Pointer("loop", loop, 15),
           Pointer("forward",
                   ring   ? fin
                   : loop ? 1004
                          : 0,
                   17),
           Pointer("backward",
                   ring   ? fin
                   : loop ? 1000
                          : 0,
                   17),
           Pointer("curve", 0, 1008),
           Pointer("next_at_vx", back ? 0 : fin + 1, 17),
           ByteValue("sense", back ? '-' : '+', FieldType::kCharacter)});
    }
    f.Add(15, 601 + top,
          {Pointer("face", 301, 14), Pointer("halfedge", top ? 1025 : 1020, 17),
           Pointer("next", top ? 0 : 602, 15)});
  }
  Set(f, 104, "next", 105);
  Set(f, 1000, "forward", 1021);
  Set(f, 1004, "backward", 1021);
  Set(f, 201, "halfedge", 1000);
  Set(f, 1000, "next_at_vx", 1005);
  Set(f, 1005, "next_at_vx", 1020);
  Set(f, 205, "halfedge", 1024);
  Set(f, 300, "next", 301);
  Set(f, 300, "next_front", 301);
  f.Add(14, 301,
        {Pointer("loop", 601, 15), Pointer("surface", 701, 1006),
         Pointer("shell", 4, 13), Pointer("front_shell", 4, 13),
         Pointer("previous", 300, 14), Pointer("next", 0, 14),
         Pointer("previous_front", 300, 14), Pointer("next_front", 0, 14),
         ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(51, 701,
        {Numbers("origin", {x, y, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), Numbers("radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  return f;
}
// An L-shaped face of a cylinder. A window in it touches the inner corner, and
// one loop runs along both. `shift` moves the window up, across the edge.
// Another face fills the window.
inline ModelFixture PinchedMantle(double shift = 0) {
  constexpr double kRadius = 2;
  const auto at = [](double u, double z) {
    return Vector3{kRadius * std::cos(u), kRadius * std::sin(u), z};
  };
  const double low = .3 + shift, window = 1 + shift;
  auto f = Polyhedron({at(0, 0), at(1.2, 0), at(1.2, 1), at(.6, 1), at(.6, 2),
                       at(0, 2), at(.6, low), at(.2, low), at(.2, window)},
                      {{0, 1, 2, 3, 6, 7, 8, 3, 4, 5}, {3, 8, 7, 6}});
  for (const uint32_t id : {700u, 701u}) {
    RemoveNode(f, id);
    f.Add(51, id,
          {Numbers("origin", {0, 0, 0}, FieldType::kVector),
           Numbers("axis", {0, 0, 1}, FieldType::kVector),
           Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
           Numbers("radius", {kRadius}),
           ByteValue("sense", '+', FieldType::kCharacter)});
  }
  // Edges are numbered in the order of the loop and run to the greater vertex.
  CircleBasis(f, 4000, {0, 0, 0}, kRadius);
  CircleBasis(f, 4002, {0, 0, 1}, kRadius, '-');
  CircleBasis(f, 4004, {0, 0, low}, kRadius, '-');
  CircleBasis(f, 4006, {0, 0, window}, kRadius, '-');
  CircleBasis(f, 4008, {0, 0, 2}, kRadius, '-');
  return f;
}
// The mantle of a cylinder between a circle and a ring of two rising ellipses
// and an arc. Both rings meet in the first vertex, and one loop runs along
// both. The circle is one `closed` edge at the end of the loop or three arcs.
inline ModelFixture TouchingRings(bool closed = false) {
  constexpr double kRadius = 2, kSlope = .5, kTop = kRadius * kSlope;
  const double b = -kRadius / 2, side = std::sqrt(3.) / 2 * kRadius,
               scale = std::hypot(1, kSlope);
  auto f = closed
               ? Polyhedron(
                     {{kRadius, 0, 0}, {0, -kRadius, kTop}, {0, kRadius, kTop}},
                     {{0, 1, 2, 0}})
               : Polyhedron({{kRadius, 0, 0},
                             {b, side, 0},
                             {b, -side, 0},
                             {0, -kRadius, kTop},
                             {0, kRadius, kTop}},
                            {{0, 1, 2, 0, 3, 4}});
  RemoveNode(f, 700);
  f.Add(51, 700,
        {Numbers("origin", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         Numbers("radius", {kRadius}),
         ByteValue("sense", '+', FieldType::kCharacter)});
  // Edges run to the greater vertex, those from the first one turn either way.
  const uint32_t rising = closed ? 4000 : 4003;
  if (closed) {
    CircleBasis(f, 4003, {0, 0, 0}, kRadius);
  } else {
    CircleBasis(f, 4000, {0, 0, 0}, kRadius);
    CircleBasis(f, 4001, {0, 0, 0}, kRadius);
    CircleBasis(f, 4002, {0, 0, 0}, kRadius, '-');
  }
  CircleBasis(f, rising + 1, {0, 0, kTop}, kRadius, '-');
  for (const double y : {-1., 1.}) {
    const uint32_t id = y < 0 ? rising : rising + 2;
    RemoveNode(f, id);
    f.Add(
        32, id,
        {Numbers("center", {0, 0, 0}, FieldType::kVector),
         Numbers("normal", {0, -y * kSlope / scale, 1 / scale},
                 FieldType::kVector),
         Numbers("x_axis", {0, y / scale, kSlope / scale}, FieldType::kVector),
         Numbers("major_radius", {kRadius * scale}),
         Numbers("minor_radius", {kRadius}),
         ByteValue("sense", y < 0 ? '-' : '+', FieldType::kCharacter)});
  }
  return f;
}
// The same mantle with a single point as another border, `lift` off it.
inline ModelFixture MantleWithPoint(double lift = 0) {
  auto f = TouchingRings();
  AddIsolatedVertex(f, {-2 - lift, 0, .1}, 300, 204, 600);
  return f;
}
// A complete ring apart from a window between two circles around the axis and
// two around the tube, or the window alone.
inline ModelFixture RingWithWindow(bool window = false) {
  constexpr double kMajor = 3, kFrom = .2, kTo = .7, kLow = -.3, kHigh = .4;
  const auto at = [](double u, double v) {
    const double radius = kMajor + std::cos(v);
    return Vector3{radius * std::cos(u), radius * std::sin(u), std::sin(v)};
  };
  const std::vector<unsigned> around =
      window ? std::vector<unsigned>{0, 1, 2, 3} : std::vector{0u, 3u, 2u, 1u};
  auto f = Polyhedron(
      {at(kFrom, kLow), at(kTo, kLow), at(kTo, kHigh), at(kFrom, kHigh)},
      {around});
  RemoveNode(f, 700);
  f.Add(54, 700,
        {Numbers("center", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector),
         Numbers("major_radius", {kMajor}), Numbers("minor_radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  // Edges are numbered in the order of the loop and run to the greater vertex.
  const auto meridian = [&](uint32_t id, double u) {
    RemoveNode(f, id);
    f.Add(
        31, id,
        {Numbers("center", {kMajor * std::cos(u), kMajor * std::sin(u), 0},
                 FieldType::kVector),
         Numbers("normal", {std::sin(u), -std::cos(u), 0}, FieldType::kVector),
         Numbers("x_axis", {std::cos(u), std::sin(u), 0}, FieldType::kVector),
         Numbers("radius", {1}),
         ByteValue("sense", '+', FieldType::kCharacter)});
  };
  meridian(window ? 4003 : 4000, kFrom);
  meridian(window ? 4001 : 4002, kTo);
  CircleBasis(f, window ? 4002 : 4001, {0, 0, std::sin(kHigh)},
              kMajor + std::cos(kHigh), '-');
  CircleBasis(f, window ? 4000 : 4003, {0, 0, std::sin(kLow)},
              kMajor + std::cos(kLow));
  return f;
}
// A disk under a sphere with a single point as another border of the disk.
// `lift` moves the point off the disk.
inline ModelFixture DiskWithPoint(double lift = 0) {
  constexpr double kTopToDisk = -8;
  auto f = PointedDisk(true, kTopToDisk + lift);
  Set(f, 8003, "face", 300);
  Set(f, 600, "next", 8003);
  Set(f, 601, "next", 0);
  return f;
}
// A U-shaped sliver whose arms are 0.5 um wide. The two long lines of each arm
// end at one vertex between them.
inline ModelFixture Sliver(double width = 5e-7) {
  constexpr double kHeight = .01, kWidth = .02, kBottom = 5e-6;
  auto f = PlanarFace({{0, kHeight, 0},
                       {-width / 2, 0, 0},
                       {kWidth + width / 2, 0, 0},
                       {kWidth, kHeight, 0},
                       {kWidth - width / 2, kBottom, 0},
                       {width / 2, kBottom, 0}},
                      {{0, 1, 2, 3, 4, 5}});
  // The lines of the arms are parallel.
  const std::array<std::pair<uint32_t, double>, 4> arms{
      {{4000, -width / 2},
       {4002, kWidth + width / 2},
       {4003, kWidth - width / 2},
       {4005, width / 2}}};
  for (auto& node : f.report.nodes)
    for (const auto& [id, x] : arms)
      if (node.index == id) {
        const bool up = std::get<double>(node.fields[1].values[1]) > 0;
        node.fields[0].values[0] = x;
        node.fields[1].values = {0., up ? 1. : -1., 0.};
      }
  return f;
}
inline ModelFixture TolerantToroidalBand(
    double edge_tolerance = .001, bool reverse_profile = false,
    bool reverse_axis = false, bool rings = false, bool named_seams = false,
    bool exterior_knots = false, double seam_phase = 0) {
  return TolerantEdges(SpunToroidalBand(rings ? ToroidalBand(true, named_seams)
                                              : SplitToroidalBand(),
                                        reverse_profile, reverse_axis),
                       {edge_tolerance, reverse_profile, reverse_axis, rings,
                        exterior_knots, seam_phase});
}
inline ModelFixture ClosedTolerantToroidalBand(bool exterior_knots = true,
                                               bool named_seams = false,
                                               bool reverse_profile = false,
                                               bool reverse_axis = false,
                                               double seam_phase = 0) {
  return TolerantToroidalBand(.001, reverse_profile, reverse_axis, true,
                              named_seams, exterior_knots, seam_phase);
}
inline ModelFixture ConcaveMinorArcFace(double bottom = 0, double radius = 5) {
  auto f = Polyhedron({{0, bottom, 0},
                       {4, bottom, 0},
                       {4, 4, 0},
                       {3, 4, 0},
                       {3, 2, 0},
                       {1, 2, 0},
                       {1, 4, 0},
                       {0, 4, 0}},
                      {{0, 1, 2, 3, 4, 5, 6, 7}});
  CircleBasis(f, 4004, {2, 2 + std::sqrt(radius * radius - 1), 0}, radius, '-');
  return f;
}
inline ModelFixture TrimSplineFace(ModelFixture f, bool reverse) {
  const auto model = ModelBuilder::Build(f.report).value();
  const double first = reverse ? 6.5 : 2.5, last = reverse ? 2.5 : 6.5;
  const auto a = EvaluateCurve(model, NodeId{4001}, first).value().position;
  const auto b = EvaluateCurve(model, NodeId{4001}, last).value().position;
  for (auto& node : f.report.nodes) {
    if (node.index == 500) node.fields[0].values = {b.x, b.y, b.z};
    if (node.index == 501) node.fields[0].values = {a.x, a.y, a.z};
    if (node.index == 4000) {
      node.fields[0].values = {b.x, b.y, b.z};
      const auto direction = Unit(Sub(a, b));
      node.fields[1].values = {direction.x, direction.y, direction.z};
    }
  }
  f.Add(133, 8004,
        {Pointer("basis_curve", 4001, 1008),
         Numbers("point_1", {a.x, a.y, a.z}, FieldType::kVector),
         Numbers("point_2", {b.x, b.y, b.z}, FieldType::kVector),
         Numbers("parm_1", {first}), Numbers("parm_2", {last}),
         ByteValue("sense", '+', FieldType::kCharacter)});
  Set(f, 101, "curve", 8004);
  return f;
}
inline ModelFixture QuadraticSplineFace(bool partial = false,
                                        bool reverse = false,
                                        bool inward = false,
                                        bool unclamped = false,
                                        bool conic = false) {
  auto f = HalfDisk();
  RemoveNode(f, 4001);
  f.Add(134, 4001,
        {Pointer("nurbs", 8000, 136),
         ByteValue("sense", reverse ? '-' : '+', FieldType::kCharacter)});
  f.Add(136, 8000,
        {Integer("degree", 2, FieldType::kShort), Integer("n_vertices", 3),
         Integer("vertex_dim", 3, FieldType::kShort),
         Integer("n_knots", unclamped ? 4 : 2), ByteValue("knot_type", 0),
         Logical("periodic", false), Logical("closed", false),
         Logical("rational", false), ByteValue("curve_form", 0),
         Pointer("bspline_vertices", 8001, 45), Pointer("knots", 8002, 128),
         Pointer("knot_mult", 8003, 127)});
  f.Add(45, 8001,
        {Array("vertices", FieldType::kDouble,
               {reverse ? -1. : 1., 0., 0., 0., 2., 0., reverse ? 1. : -1., 0.,
                0.})});
  f.Add(128, 8002,
        {Array("knots", FieldType::kDouble,
               unclamped ? std::vector<ScalarValue>{-1., 2., 7., 10.}
                         : std::vector<ScalarValue>{2., 7.})});
  f.Add(127, 8003,
        {Array("multiplicities", FieldType::kShort,
               unclamped ? std::vector<ScalarValue>{int64_t{1}, int64_t{2},
                                                    int64_t{2}, int64_t{1}}
                         : std::vector<ScalarValue>{int64_t{3}, int64_t{3}})});
  if (partial) f = TrimSplineFace(std::move(f), reverse);
  if (conic) CircleBasis(f, 4000, {0, 0, 0});
  return inward ? ClockwiseHole(std::move(f)) : f;
}
inline ModelFixture RationalSplineFace(bool inward = false) {
  auto f = QuadraticSplineFace();
  for (auto& node : f.report.nodes)
    if (node.index == 8000) {
      const auto& fields =
          f.report.schemas[node.schema_index].definition.fields;
      for (auto& field : node.fields) {
        if (fields[field.definition_index].name == "rational")
          field.values = {true};
        if (fields[field.definition_index].name == "vertex_dim")
          field.values = {int64_t{4}};
      }
    }
  RemoveNode(f, 8001);
  f.Add(45, 8001,
        {Array(
            "vertices", FieldType::kDouble,
            {1., 0., 0., 1., 0., std::sqrt(3.) / 2, 0., .5, -1., 0., 0., 1.})});
  return inward ? ClockwiseHole(std::move(f)) : f;
}
inline ModelFixture ObliqueRationalSplineFace() {
  auto f = RotateAndTranslate(RationalSplineFace());
  for (auto& node : f.report.nodes)
    if (node.node_type == 45) {
      auto& values = node.fields[0].values;
      for (std::size_t i = 0; i < values.size(); i += 4) {
        const auto x = std::get<double>(values[i]),
                   y = std::get<double>(values[i + 1]),
                   z = std::get<double>(values[i + 2]),
                   w = std::get<double>(values[i + 3]);
        values[i] = y + 1e6 * w;
        values[i + 1] = z - 2e6 * w;
        values[i + 2] = x + 3e6 * w;
      }
    }
  return f;
}
inline ModelFixture CubicSplineFace(bool partial = false, bool reverse = false,
                                    bool inward = false, bool unclamped = false,
                                    unsigned multiplicity = 0,
                                    bool elevated = false, double split = .5) {
  auto f = QuadraticSplineFace(false, reverse, inward, unclamped);
  std::vector<Vector3> points =
      elevated ? std::vector<Vector3>{{1, 0, 0},
                                      {1. / 3, 4. / 3, 0},
                                      {-1. / 3, 4. / 3, 0},
                                      {-1, 0, 0}}
               : std::vector<Vector3>{
                     {1, 0, 0}, {.5, 2, 0}, {-.5, 1, 0}, {-1, 0, 0}};
  if (reverse) std::reverse(points.begin(), points.end());
  if (multiplicity) {
    const auto blend = [split](Vector3 a, Vector3 b) {
      return Vector3{std::lerp(a.x, b.x, split), std::lerp(a.y, b.y, split),
                     std::lerp(a.z, b.z, split)};
    };
    const auto p = points[0], q = points[1], r = points[2], s = points[3];
    const auto a = blend(p, q), b = blend(q, r), c = blend(r, s);
    points = {p, a, b, c, s};
    if (multiplicity >= 2) {
      const auto d = blend(a, b), e = blend(b, c);
      points = {p, a, d, e, c, s};
      if (multiplicity == 3) points.insert(points.begin() + 3, blend(d, e));
    }
  }
  std::vector<ScalarValue> controls, knots, mults;
  for (const auto p : points)
    for (double value : {p.x, p.y, p.z}) controls.emplace_back(value);
  if (unclamped) {
    knots.emplace_back(-1.);
    mults.emplace_back(int64_t{1});
  }
  knots.emplace_back(2.);
  mults.emplace_back(int64_t{unclamped ? 3 : 4});
  if (multiplicity) {
    knots.emplace_back(2 + 5 * split);
    mults.emplace_back(static_cast<int64_t>(multiplicity));
  }
  knots.emplace_back(7.);
  mults.emplace_back(int64_t{unclamped ? 3 : 4});
  if (unclamped) {
    knots.emplace_back(10.);
    mults.emplace_back(int64_t{1});
  }
  for (auto& node : f.report.nodes)
    if (node.index == 8000) {
      const auto& fields =
          f.report.schemas[node.schema_index].definition.fields;
      for (std::size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].name == "degree") node.fields[i].values = {int64_t{3}};
        if (fields[i].name == "n_vertices")
          node.fields[i].values = {static_cast<int64_t>(points.size())};
        if (fields[i].name == "n_knots")
          node.fields[i].values = {static_cast<int64_t>(knots.size())};
      }
    }
  RemoveNode(f, 8001);
  RemoveNode(f, 8002);
  RemoveNode(f, 8003);
  f.Add(45, 8001, {Array("vertices", FieldType::kDouble, std::move(controls))});
  f.Add(128, 8002, {Array("knots", FieldType::kDouble, std::move(knots))});
  f.Add(127, 8003,
        {Array("multiplicities", FieldType::kShort, std::move(mults))});
  return partial ? TrimSplineFace(std::move(f), reverse) : f;
}
inline ModelFixture CubicZeroMiddleFace() {
  auto f = CubicSplineFace();
  for (auto& node : f.report.nodes)
    if (node.index == 8001) {
      auto& v = node.fields[0].values;
      v[3] = v[5] = v[6] = v[8] = 0.;
      v[4] = v[7] = 1.;
    }
  return f;
}
inline ModelFixture CubicThreeSpanFace(bool partial = false,
                                       bool reverse = false) {
  auto f = CubicSplineFace(partial, reverse);
  // Evaluate the cubic polynomial's blossom at successive knot triples.
  // This gives a source spline with two distinct C1 joins without reusing the
  // exporter's restriction algorithm to construct the fixture.
  const std::array<double, 12> knots{0,   0,   0, 0, .25, .25,
                                     .75, .75, 1, 1, 1,   1};
  std::vector<Vector3> points;
  for (std::size_t i = 0; i < 8; ++i) {
    const auto a = knots[i + 1], b = knots[i + 2], c = knots[i + 3];
    const auto sum = a + b + c, pairs = a * b + a * c + b * c,
               product = a * b * c;
    points.push_back({1 - .5 * sum - .5 * pairs + product,
                      2 * sum - 3 * pairs + 3 * product, 0});
  }
  if (reverse) std::reverse(points.begin(), points.end());
  std::vector<ScalarValue> values;
  for (auto p : points)
    for (double v : {p.x, p.y, p.z}) values.emplace_back(v);
  for (auto& node : f.report.nodes)
    if (node.index == 8000) {
      const auto& fields =
          f.report.schemas[node.schema_index].definition.fields;
      for (std::size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].name == "n_vertices")
          node.fields[i].values = {int64_t{8}};
        if (fields[i].name == "n_knots") node.fields[i].values = {int64_t{4}};
      }
    }
  RemoveNode(f, 8001);
  RemoveNode(f, 8002);
  RemoveNode(f, 8003);
  f.Add(45, 8001, {Array("vertices", FieldType::kDouble, std::move(values))});
  f.Add(128, 8002, {Array("knots", FieldType::kDouble, {2., 3.25, 5.75, 7.})});
  f.Add(127, 8003,
        {Array("multiplicities", FieldType::kShort,
               {int64_t{4}, int64_t{2}, int64_t{2}, int64_t{4}})});
  return f;
}
inline ModelFixture MultiSpanQuadraticSplineFace(bool repeated = true,
                                                 bool partial = false,
                                                 bool reverse = false,
                                                 bool inward = false,
                                                 double split = .5) {
  auto f = QuadraticSplineFace(partial, reverse, inward);
  for (auto& node : f.report.nodes)
    if (node.index == 8000) {
      const auto& fields =
          f.report.schemas[node.schema_index].definition.fields;
      for (std::size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].name == "n_vertices")
          node.fields[i].values = {int64_t{repeated ? 5 : 4}};
        if (fields[i].name == "n_knots") node.fields[i].values = {int64_t{3}};
      }
    }
  std::vector<Vector3> points{{1, 0, 0},
                              {1 - split, 2 * split, 0},
                              {-split, 2 * (1 - split), 0},
                              {-1, 0, 0}};
  if (repeated)
    points.insert(points.begin() + 2,
                  {1 - 2 * split, 4 * split * (1 - split), 0});
  if (reverse) std::reverse(points.begin(), points.end());
  std::vector<ScalarValue> controls;
  for (const auto p : points)
    for (double value : {p.x, p.y, p.z}) controls.emplace_back(value);
  RemoveNode(f, 8001);
  RemoveNode(f, 8002);
  RemoveNode(f, 8003);
  f.Add(45, 8001, {Array("vertices", FieldType::kDouble, std::move(controls))});
  const double knot = 2 + 5 * (reverse ? 1 - split : split);
  f.Add(128, 8002, {Array("knots", FieldType::kDouble, {2., knot, 7.})});
  f.Add(127, 8003,
        {Array("multiplicities", FieldType::kShort,
               {int64_t{3}, int64_t{repeated ? 2 : 1}, int64_t{3}})});
  return f;
}
// Rotate spline controls with the same rigid frame as the other source data.
inline ModelFixture ObliqueSplineFace(ModelFixture f) {
  f = RotateAndTranslate(std::move(f));
  for (auto& node : f.report.nodes)
    if (node.node_type == 45) {
      auto& values = node.fields[0].values;
      for (std::size_t i = 0; i < values.size(); i += 3) {
        const auto x = std::get<double>(values[i]);
        const auto y = std::get<double>(values[i + 1]);
        const auto z = std::get<double>(values[i + 2]);
        values[i] = y + 1e6;
        values[i + 1] = z - 2e6;
        values[i + 2] = x + 3e6;
      }
    }
  return f;
}
inline ModelFixture ObliqueQuadraticSplineFace(bool partial = false) {
  return ObliqueSplineFace(QuadraticSplineFace(partial));
}
inline ModelFixture TranslateSplineFace(ModelFixture f, Vector3 offset) {
  f = TranslateProfile(std::move(f), offset);
  for (auto& node : f.report.nodes) {
    if (node.node_type == 45) {
      auto& values = node.fields[0].values;
      for (std::size_t i = 0; i < values.size(); i += 3) {
        values[i] = std::get<double>(values[i]) + offset.x;
        values[i + 1] = std::get<double>(values[i + 1]) + offset.y;
        values[i + 2] = std::get<double>(values[i + 2]) + offset.z;
      }
    }
    if (node.node_type == 133) {
      const auto& fields =
          f.report.schemas[node.schema_index].definition.fields;
      for (std::size_t i = 0; i < fields.size(); ++i)
        if (fields[i].name == "point_1" || fields[i].name == "point_2") {
          auto& v = node.fields[i].values;
          v = {std::get<double>(v[0]) + offset.x,
               std::get<double>(v[1]) + offset.y,
               std::get<double>(v[2]) + offset.z};
        }
    }
  }
  return f;
}
struct SplineHoleOptions {
  bool circular_outer = false;
  bool hole_first = false;
  bool inward = false;
  bool second = false;
  bool mixed = false;
  double top = 4;
  double separation = 6;
};
// The donor is a counterclockwise spline-bounded planar face at Z=0.
inline ModelFixture WithSplineHole(ModelFixture donor,
                                   SplineHoleOptions options = {}) {
  ModelFixture f;
  if (options.circular_outer) {
    ConicLoopSpec outer;
    outer.center = {3, 1, 0};
    outer.major = 10;
    f = ConicSheet({outer});
  } else {
    f = PlanarFace(
        {{-3, -2, 0}, {9, -2, 0}, {9, options.top, 0}, {-3, options.top, 0}},
        {{0, 1, 2, 3}});
  }
  if (options.inward) f = ClockwiseHole(std::move(f));
  auto hole = options.inward ? donor : ClockwiseHole(donor);
  AppendFaceLoops(f, hole, 300, options.hole_first, 10000);
  if (options.second)
    AppendFaceLoops(f, TranslateSplineFace(hole, {options.separation, 0, 0}),
                    300, options.hole_first, 30000);
  if (options.mixed) {
    auto polygon =
        PlanarFace({{2.5, 2.5, 0}, {2.5, 3, 0}, {3.5, 3, 0}, {3.5, 2.5, 0}},
                   {{0, 1, 2, 3}});
    if (options.inward) polygon = ClockwiseHole(std::move(polygon));
    AppendFaceLoops(f, polygon, 300, options.hole_first, 50000);
    ConicLoopSpec circle;
    circle.center = {3, 0, 0};
    circle.major = .25;
    circle.reverse_fin = !options.inward;
    AddConicFaceLoops(f, 300, {circle}, true, options.hole_first, 70000);
  }
  return f;
}
// Original nonconvex regression profiles; no private CAD data is used.
inline ModelFixture SimpleNotchSplineFace(bool cusp = false) {
  auto f = cusp ? PlanarFace({{0, 0, 0}, {1, 0, 0}, {1, 1, 0}}, {{0, 1, 2}})
                : PlanarFace({{0, 0, 0},
                              {4, 0, 0},
                              {4, 4, 0},
                              {3, 4, 0},
                              {3, 1, 0},
                              {1, 1, 0},
                              {1, 4, 0},
                              {0, 4, 0}},
                             {{0, 1, 2, 3, 4, 5, 6, 7}});
  const uint32_t curve_id = cusp ? 4002 : 4004;
  RemoveNode(f, curve_id);
  f.Add(134, curve_id,
        {Pointer("nurbs", 8000, 136),
         ByteValue("sense", '+', FieldType::kCharacter)});
  f.Add(136, 8000,
        {Integer("degree", cusp ? 2 : 3, FieldType::kShort),
         Integer("n_vertices", cusp ? 3 : 4),
         Integer("vertex_dim", 3, FieldType::kShort), Integer("n_knots", 2),
         ByteValue("knot_type", 0), Logical("periodic", false),
         Logical("closed", false), Logical("rational", false),
         ByteValue("curve_form", 0), Pointer("bspline_vertices", 8001, 45),
         Pointer("knots", 8002, 128), Pointer("knot_mult", 8003, 127)});
  f.Add(
      45, 8001,
      {Array("vertices", FieldType::kDouble,
             cusp ? std::vector<ScalarValue>{0., 0., 0., .5, 0., 0., 1., 1., 0.}
                  : std::vector<ScalarValue>{3., 1., 0., 2.5, .5, 0., 1.5, 1.5,
                                             0., 1., 1., 0.})});
  f.Add(128, 8002, {Array("knots", FieldType::kDouble, {2., 5.})});
  const int64_t multiplicity = cusp ? 3 : 4;
  f.Add(127, 8003,
        {Array("multiplicities", FieldType::kShort,
               {multiplicity, multiplicity})});
  return f;
}
inline ModelFixture InflectedCubicFace() {
  auto f = CubicSplineFace();
  for (auto& node : f.report.nodes)
    if (node.index == 8001) {
      node.fields[0].values[3] = -.8;
      node.fields[0].values[4] = 2.;
      node.fields[0].values[6] = .8;
      node.fields[0].values[7] = 1.;
    }
  return f;
}
inline ModelFixture KinkedQuadraticFace(double height) {
  auto f = MultiSpanQuadraticSplineFace();
  for (auto& node : f.report.nodes)
    if (node.index == 8001) node.fields[0].values[4] = height;
  return f;
}
inline ModelFixture CurvedSplineRegion() {
  auto f = CubicSplineFace();
  auto hole = QuadraticSplineFace();
  for (auto& node : hole.report.nodes) {
    if (node.node_type == 29 || node.node_type == 30)
      for (auto& v : node.fields[0].values) std::get<double>(v) *= .1;
    if (node.node_type == 45)
      for (auto& v : node.fields[0].values) std::get<double>(v) *= .1;
  }
  hole = ClockwiseHole(TranslateSplineFace(std::move(hole), {0, .4, 0}));
  AppendFaceLoops(f, hole, 300, true, 10000);
  return f;
}
inline ModelFixture StadiumEllipticHole() {
  auto f = Stadium();
  ConicLoopSpec hole;
  hole.ellipse = true;
  hole.major = .25;
  hole.minor = .2;
  hole.reverse_fin = true;
  AddConicFaceLoops(f, 300, {hole});
  return f;
}
struct Serialized {
  std::vector<uint8_t> bytes;
  SchemaCatalog catalog;
};
inline Serialized Serialize(const ModelFixture& f) {
  Serialized out{Header(),
                 {"SCH_1234567_12345_13006", "synthetic fixture", {}, {}}};
  std::set<uint16_t> defined;
  for (const auto& node : f.report.nodes) {
    U16(out.bytes, node.node_type);
    if (defined.insert(node.node_type).second) {
      out.catalog.base_types.push_back(
          f.report.schemas[node.schema_index].definition);
      out.bytes.push_back(255);
    }
    if (node.variable_length) U32(out.bytes, *node.variable_length);
    CompactIndex(out.bytes, node.index);
    const auto& definitions =
        f.report.schemas[node.schema_index].definition.fields;
    for (std::size_t i = 0; i < node.fields.size(); ++i) {
      const auto type = definitions[i].type;
      for (const auto& value : node.fields[i].values) {
        if (type == FieldType::kPointer)
          CompactIndex(out.bytes,
                       static_cast<uint32_t>(std::get<uint64_t>(value)));
        else if (type == FieldType::kByte || type == FieldType::kCharacter)
          out.bytes.push_back(static_cast<uint8_t>(std::get<uint64_t>(value)));
        else if (type == FieldType::kShort)
          U16(out.bytes, static_cast<uint16_t>(std::get<int64_t>(value)));
        else if (type == FieldType::kInteger)
          U32(out.bytes, static_cast<uint32_t>(std::get<int64_t>(value)));
        else if (type == FieldType::kLogical)
          out.bytes.push_back(std::get<bool>(value) ? 1 : 0);
        else
          F64(out.bytes, std::holds_alternative<std::monostate>(value)
                             ? std::bit_cast<double>(0xc2bc928f996e0000ULL)
                             : std::get<double>(value));
      }
    }
  }
  U16(out.bytes, 1);
  CompactIndex(out.bytes, 0);
  return out;
}
// A disc and a torus whose tube crosses the axis, up to its pole, where the
// torus has an isolated vertex. The minor radius is one, and the disc is at the
// angle pi / 6 of the tube.
inline ModelFixture SpindleCap(double major) {
  auto f = ApexCone(true);
  const double level = .5, radius = major + std::sqrt(.75),
               pole = std::sqrt(1 - major * major);
  RemoveNode(f, 701);
  f.Add(54, 701,
        {Numbers("center", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector),
         Numbers("major_radius", {major}), Numbers("minor_radius", {1}),
         Numbers("x_axis", {1, 0, 0}, FieldType::kVector),
         ByteValue("sense", '+', FieldType::kCharacter)});
  for (auto& node : f.report.nodes) {
    if (node.index == 700 || node.index == 4000)
      node.fields[0].values = {0., 0., level};
    if (node.index == 4000) node.fields[3].values = {radius};
    if (node.index == 500) node.fields[0].values = {radius, 0., level};
    if (node.index == 8000) node.fields[0].values = {0., 0., pole};
  }
  return f;
}
enum class SpunProfile { kQuadratic, kQuartic, kRational };
// A quarter of a turned solid of height .03 around Z, with the radii .02 and
// .01 at its ends and .03 for the control between them. The profile is the same
// parabola as a quadratic, a quartic or a rational spline.
inline ModelFixture SpunSplineQuarter(SpunProfile kind) {
  const double base = .02, middle = .03, top = .01, height = .03;
  auto f = SplineConeQuarter(top);
  // Radius and height of the controls.
  std::vector<std::array<double, 2>> controls{
      {base, 0}, {middle, height / 2}, {top, height}};
  for (int degree = 2; kind == SpunProfile::kQuartic && degree < 4; ++degree) {
    std::vector<std::array<double, 2>> raised{controls.front()};
    for (int i = 1; i <= degree; ++i) {
      const double part = static_cast<double>(i) / (degree + 1);
      raised.push_back(
          {part * controls[i - 1][0] + (1 - part) * controls[i][0],
           part * controls[i - 1][1] + (1 - part) * controls[i][1]});
    }
    raised.push_back(controls.back());
    controls = std::move(raised);
  }
  const bool rational = kind == SpunProfile::kRational;
  const auto add = [&](uint32_t id, uint32_t free, bool along_x, bool up) {
    std::vector<ScalarValue> values;
    for (std::size_t i = 0; i < controls.size(); ++i) {
      const auto& [r, z] = controls[up ? i : controls.size() - 1 - i];
      // Powers of a number as weights only change the speed.
      const double w = rational ? std::pow(1.5, i) : 1;
      for (const double v : {along_x ? r : 0, along_x ? 0 : r, z})
        values.emplace_back(w * v);
      if (rational) values.emplace_back(w);
    }
    AddBCurve(f, free, static_cast<int>(controls.size()) - 1, rational ? 4 : 3,
              std::move(values), {0., 1.}, rational);
    if (id == free) return;
    RemoveNode(f, id);
    RemoveNode(f, free);
    f.Add(134, id,
          {Pointer("nurbs", free + 1, 136),
           ByteValue("sense", '+', FieldType::kCharacter)});
  };
  struct Side {
    uint32_t curve;
    bool along_x, up;
  };
  std::vector<Side> sides;
  for (const auto& node : f.report.nodes) {
    if (node.node_type != 16) continue;
    const auto fin = PointerValue(f, node.index, "halfedge");
    const auto last = PointerValue(f, fin, "vertex") - 200,
               first =
                   PointerValue(f, PointerValue(f, fin, "other"), "vertex") -
                   200;
    for (const uint32_t bottom : {1u, 2u})
      if (std::min(first, last) == bottom &&
          std::max(first, last) == bottom + 3)
        sides.push_back({PointerValue(f, node.index, "curve"), bottom == 1,
                         first == bottom});
  }
  uint32_t free = 9100;
  for (const auto& side : sides) {
    add(side.curve, free, side.along_x, side.up);
    free += 10;
  }
  add(9000, 9000, true, true);
  RemoveNode(f, 704);
  const auto null_vector = [](const char* name) -> ModelField {
    return {{name, FieldType::kVector},
            {std::monostate{}, std::monostate{}, std::monostate{}}};
  };
  const auto null_number = [](const char* name) -> ModelField {
    return {{name, FieldType::kDouble}, {std::monostate{}}};
  };
  f.Add(68, 704,
        {Pointer("profile", 9000, 1008),
         Numbers("base", {0, 0, 0}, FieldType::kVector),
         Numbers("axis", {0, 0, 1}, FieldType::kVector), null_vector("start"),
         null_vector("end"), null_vector("x_axis"), null_number("start_param"),
         null_number("end_param"), null_number("scale"),
         ByteValue("sense", '-', FieldType::kCharacter)});
  return f;
}
}  // namespace openswstep::test
#endif  // OPENSWSTEP_TESTS_FIXTURES_H_
