// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "part_faces.h"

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

}  // namespace

openswx::Result<std::vector<PartFace>> ReadFaces(
    const openswx::ContainerInspection& inspection,
    const std::string& configuration,
    const std::vector<openswfeat::Feature>& features) {
  using Return = openswx::Result<std::vector<PartFace>>;
  constexpr int kFace = 14;  // node type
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
    }
  }
  return Return::Ok(std::move(faces));
}

}  // namespace swx_features
