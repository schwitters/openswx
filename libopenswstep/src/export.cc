// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "openswstep/export.h"

#include <algorithm>
#include <cmath>

#include "part_colour.h"
#include "step_writer.h"
#include "tolerant_circle.h"

namespace openswstep {
namespace internal {
Result<bool> ValidateOptions(const ExportOptions& options) {
  if ((options.length_unit != LengthUnit::kMetre &&
       options.length_unit != LengthUnit::kMillimetre) ||
      (options.schema != StepSchema::kAp214 &&
       options.schema != StepSchema::kAp242) ||
      !std::isfinite(options.tolerance) || options.tolerance <= 0 ||
      !std::isfinite(options.max_edge_tolerance) ||
      options.max_edge_tolerance < 0 || options.max_entities == 0 ||
      options.max_output_bytes == 0 || options.max_polygon_checks == 0 ||
      options.product_name.size() > 1024 ||
      !std::all_of(options.product_name.begin(), options.product_name.end(),
                   [](unsigned char ch) { return ch >= 32 && ch <= 126; }))
    return Result<bool>::Err(
        {ErrorCode::kInvalidOptions, 0,
         "STEP export requires explicit length units, a known schema, "
         "positive finite tolerance and budgets, and an "
         "ASCII product name (maximum 1024 bytes)"});
  return Result<bool>::Ok(true);
}
Result<BodyShape> ExportShape(const openparasolid::Model& model,
                              openparasolid::NodeId body,
                              const ExportOptions& options,
                              double fine_tolerance) {
  const auto build = [&](const openparasolid::BodyGeometryBinding& bound_body,
                         const ExportOptions& writer_options) {
    auto shape = BuildBody(model, bound_body, writer_options, fine_tolerance);
    if (!shape.ok()) return shape;
    auto value = std::move(shape).value();
    if (const auto* node = model.FindNode(body)) value.colour = node->colour;
    for (const auto& vertex : bound_body.vertices)
      value.vertices.push_back(vertex.position);
    return Result<BodyShape>::Ok(std::move(value));
  };
  auto binding_options = options.binding;
  binding_options.face.use_source_edge_tolerances =
      options.use_source_edge_tolerances;
  binding_options.face.max_vertex_tolerance =
      options.use_source_edge_tolerances ? options.max_edge_tolerance : 0;
  auto bound = openparasolid::BindBodyGeometryWithOverrides(
      model, body, options.fin_intervals, options.wire_intervals,
      options.tolerance, binding_options);
  if (!bound.ok() &&
      bound.error().code == openparasolid::ErrorCode::kUnsupportedFormat) {
    uint64_t remaining = options.max_polygon_checks;
    const auto recovered = ResolveClosedTolerantRingIntervals(
        model, body, options.fin_intervals, options.tolerance,
        options.use_source_edge_tolerances, binding_options, remaining);
    if (!recovered.ok()) return Result<BodyShape>::Err(recovered.error());
    if (!recovered.value().empty()) {
      auto intervals = options.fin_intervals;
      intervals.insert(intervals.end(), recovered.value().begin(),
                       recovered.value().end());
      bound = openparasolid::BindBodyGeometryWithOverrides(
          model, body, intervals, options.wire_intervals, options.tolerance,
          binding_options);
      if (!bound.ok()) return Result<BodyShape>::Err(bound.error());
      auto writer_options = options;
      writer_options.max_polygon_checks = remaining;
      return build(bound.value(), writer_options);
    }
  }
  if (!bound.ok()) return Result<BodyShape>::Err(bound.error());
  return build(bound.value(), options);
}
namespace {
// In multiples of the tolerance of the body.
constexpr double kMaxEdgeTolerance = 10;
// The greatest tolerances that are stored with an edge and with a vertex of the
// body, or zero.
struct StoredTolerances {
  double edge = 0, vertex = 0;
};
StoredTolerances ReadTolerances(const openparasolid::Model& model,
                                openparasolid::NodeId body,
                                const ExportOptions& options) {
  const auto topology = openparasolid::ValidateBodyTopology(
      model, body, options.binding.topology);
  StoredTolerances out;
  if (!topology.ok()) return out;
  for (const auto& vertex : topology.value().vertices)
    if (const auto* node = model.FindNode(vertex.vertex);
        node && node->vertex_tolerance)
      out.vertex = std::max(out.vertex, *node->vertex_tolerance);
  for (const auto& region : topology.value().boundary.regions)
    for (const auto& shell : region.shells)
      for (const auto& face : shell.faces)
        for (const auto& loop : face.loops)
          for (const auto& fin : loop.fins)
            if (const auto* edge = model.FindNode(fin.edge);
                edge && edge->edge_tolerance)
              out.edge = std::max(out.edge, *edge->edge_tolerance);
  return out;
}
// Whether the body can be bound only if the ends of two curves may miss their
// common vertex to opposite sides.
bool NeedsJoinsAtVertices(const openparasolid::Model& model,
                          openparasolid::NodeId body,
                          const ExportOptions& options) {
  const auto is_bound = [&](bool join_at_vertices) {
    auto binding = options.binding;
    binding.face.use_source_edge_tolerances =
        options.use_source_edge_tolerances;
    binding.face.join_at_vertices = join_at_vertices;
    return openparasolid::BindBodyGeometryWithOverrides(
               model, body, options.fin_intervals, options.wire_intervals,
               options.tolerance, binding)
        .ok();
  };
  return !is_bound(false) && is_bound(true);
}
}  // namespace
Result<BodyShape> ExportShapeWithRetries(const openparasolid::Model& model,
                                         openparasolid::NodeId body,
                                         const ExportOptions& requested,
                                         double fallback_tolerance) {
  auto options = requested;
  options.max_edge_tolerance = 0;
  // Keeps the first error.
  auto shape = ExportShape(model, body, options);
  if (!shape.ok() && fallback_tolerance > 0 &&
      fallback_tolerance < options.tolerance) {
    // Details close to the tolerance, such as a step of one micrometre, are
    // ambiguous only at the coarser setting.
    auto fine = options;
    fine.tolerance = fallback_tolerance;
    auto second = ExportShape(model, body, fine);
    if (second.ok()) shape = std::move(second);
  }
  if (shape.ok() || !options.use_source_edge_tolerances) return shape;
  // Edges can be less accurate than the setting in the part itself. Each of the
  // two curves of an edge can be off by its tolerance, so that they are up to
  // twice as far from each other, and even more where the faces meet at a small
  // angle.
  const auto stored = ReadTolerances(model, body, options);
  for (const double factor : {1., 2., 4.}) {
    auto coarse = options;
    coarse.tolerance = factor * stored.edge;
    if (coarse.tolerance <= options.tolerance ||
        coarse.tolerance > kMaxEdgeTolerance * options.tolerance)
      continue;
    auto next = ExportShape(model, body, coarse, options.tolerance);
    if (next.ok()) return next;
  }
  // Details of the body can be finer than its worst edges and vertices. These
  // then get their own tolerance. In such bodies, the curves of
  // some other edges are a little farther apart than their tolerance claims.
  if (std::max(2 * stored.edge, stored.vertex) > options.tolerance) {
    for (const double factor : {1., 2.5}) {
      auto own = requested;
      own.binding.face.join_at_vertices = true;
      own.tolerance = factor * options.tolerance;
      // The stored points of such intersections are less accurate, too.
      if (auto& intersection = own.binding.intersection)
        intersection->chart_tolerance =
            std::max(intersection->chart_tolerance, options.tolerance);
      if (own.max_edge_tolerance <= own.tolerance ||
          (factor > 1 && stored.vertex <= options.tolerance))
        break;
      auto next = ExportShape(model, body, own, fallback_tolerance);
      if (next.ok()) return next;
    }
  } else if (NeedsJoinsAtVertices(model, body, options)) {
    auto joined = options;
    joined.binding.face.join_at_vertices = true;
    auto next = ExportShape(model, body, joined, fallback_tolerance);
    if (next.ok()) return next;
  }
  return shape;
}
openparasolid::Result<StepDocument> ExportBody(
    const openparasolid::Model& model, openparasolid::NodeId body,
    const ExportOptions& options, const PartContext& part) {
  using openparasolid::Result;
  const auto valid = ValidateOptions(options);
  if (!valid.ok()) return Result<StepDocument>::Err(valid.error());
  auto exported = part.fallback_tolerance
                      ? ExportShapeWithRetries(model, body, options,
                                               *part.fallback_tolerance)
                      : ExportShape(model, body, options);
  if (!exported.ok()) return Result<StepDocument>::Err(exported.error());
  auto shape = std::move(exported).value();
  if (part.display) DropUnusedColours(*part.display, shape);
  StepWriter writer(options);
  const auto items = writer.Append(shape, part.colour);
  return writer.Finish(shape.representation, items, shape.statistics);
}
openparasolid::Result<StepDocument> ExportParasolid(
    std::span<const uint8_t> data, openparasolid::NodeId body,
    const ExportOptions& options, const openparasolid::SchemaCatalog* catalog,
    const PartContext& part) {
  using namespace openparasolid;
  const auto valid = ValidateOptions(options);
  if (!valid.ok()) return Result<StepDocument>::Err(valid.error());
  const auto decoded = SchemaParser::Parse(data, catalog, options.parsing);
  if (!decoded.ok()) return Result<StepDocument>::Err(decoded.error());
  if (decoded.value().header.kind != StreamKind::kTransmit &&
      decoded.value().header.kind != StreamKind::kPartition)
    return Result<StepDocument>::Err(
        {ErrorCode::kUnsupportedFormat, 0,
         "STEP export requires an ordinary transmit/partition, without "
         "unapplied history"});
  if (!decoded.value().complete) {
    if (!decoded.value().diagnostics.empty())
      return Result<StepDocument>::Err(
          decoded.value().diagnostics.front().error);
    return Result<StepDocument>::Err({ErrorCode::kInvalidRecord,
                                      decoded.value().decoded_end,
                                      "Incomplete Parasolid stream"});
  }
  auto model = ModelBuilder::Build(decoded.value(), options.model);
  if (!model.ok()) return Result<StepDocument>::Err(model.error());
  return ExportBody(model.value(), body, options, part);
}
}  // namespace internal
openparasolid::Result<StepDocument> ExportBody(
    const openparasolid::Model& model, openparasolid::NodeId body,
    const ExportOptions& options) {
  return internal::ExportBody(model, body, options, {});
}
openparasolid::Result<StepDocument> ExportParasolid(
    std::span<const uint8_t> data, openparasolid::NodeId body,
    const ExportOptions& options, const openparasolid::SchemaCatalog* catalog) {
  return internal::ExportParasolid(data, body, options, catalog, {});
}
}  // namespace openswstep
