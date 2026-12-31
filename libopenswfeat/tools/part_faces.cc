// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "part_faces.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "openparasolid/model.h"
#include "openparasolid/schema.h"
#include "openswx/saved_geometry.h"

namespace swx_features {
namespace {

openswx::Result<openparasolid::Model> ReadModel(
    const openswx::ParasolidPayload& payload) {
  using Return = openswx::Result<openparasolid::Model>;
  constexpr uint64_t kMaxNodes = 2'000'000, kMaxValues = 20'000'000;
  openparasolid::SchemaLimits limits;
  limits.max_nodes = kMaxNodes;
  limits.max_total_fields = limits.max_values = kMaxValues;
  const auto report =
      openparasolid::SchemaParser::Parse(payload.payload.data, nullptr, limits);
  if (!report.ok()) return Return::Err(report.error().message);
  openparasolid::ModelOptions options;
  options.max_nodes = kMaxNodes;
  options.max_fields = options.max_values = options.max_references = kMaxValues;
  auto model = openparasolid::ModelBuilder::Build(report.value(), options);
  if (!model.ok()) return Return::Err(model.error().message);
  return Return::Ok(std::move(model).value());
}

// Node types.
constexpr uint16_t kBody = 12, kShell = 13, kFace = 14, kRegion = 19;

std::optional<openswfeat::Colour> ToColour(
    const std::optional<openparasolid::Colour>& colour) {
  if (!colour) return std::nullopt;
  const auto to_byte = [](double value) {
    constexpr double kMax = 255;
    return static_cast<uint8_t>(
        std::lround(std::clamp(value, 0.0, 1.0) * kMax));
  };
  return openswfeat::Colour{to_byte(colour->red), to_byte(colour->green),
                            to_byte(colour->blue)};
}

// Follows the references from a face over its shell, and the region of the
// shell if there is one, to its body.
std::optional<PartBody> FindBody(const openparasolid::Model& model,
                                 const openparasolid::ModelNode& face) {
  const auto* node = &face;
  while (node->node_type != kBody) {
    const auto rank = [](uint16_t type) {
      switch (type) {
        case kFace:
          return 0;
        case kShell:
          return 1;
        case kRegion:
          return 2;
        case kBody:
          return 3;
        default:
          return -1;
      }
    };
    const openparasolid::ModelNode* next = nullptr;
    for (const auto& reference : node->references) {
      if (!reference.target_node) continue;
      const auto& target = model.nodes()[*reference.target_node];
      if (rank(target.node_type) > rank((next ? next : node)->node_type))
        next = &target;
    }
    if (next == nullptr) return std::nullopt;
    node = next;
  }
  return PartBody{.node = node->id.value, .colour = ToColour(node->colour)};
}

}  // namespace

openswx::Result<std::vector<PartFace>> ReadFaces(
    const openswx::ContainerInspection& inspection,
    const std::string& configuration,
    const std::vector<openswfeat::Feature>& features) {
  using Return = openswx::Result<std::vector<PartFace>>;
  const auto geometry =
      openswx::ResolveSavedGeometry(inspection, configuration);
  if (!geometry.ok()) return Return::Err(geometry.error());
  const auto extraction = openswx::ExtractParasolidStreams(inspection);
  std::vector<PartFace> faces;
  for (const auto& candidate : geometry.value().candidates) {
    if (!candidate.selected_body_source) continue;
    const auto model = ReadModel(extraction.payloads[candidate.payload_index]);
    if (!model.ok()) return Return::Err(model.error());
    for (const auto& node : model.value().nodes()) {
      if (node.node_type != kFace) continue;
      auto& face = faces.emplace_back(PartFace{node.id.value, {}});
      for (const auto& face_id : node.face_ids)
        face.histories.push_back(
            openswfeat::ReadFaceHistory(face_id, features));
      face.colour = ToColour(node.colour);
      face.body = FindBody(model.value(), node);
      if (face.body) face.body->stream = candidate.payload_index;
    }
  }
  return Return::Ok(std::move(faces));
}

}  // namespace swx_features
