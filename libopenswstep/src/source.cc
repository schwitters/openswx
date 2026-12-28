// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include <fstream>
#include <limits>
#include <string_view>

#include "openswstep/assembly.h"
#include "openswstep/export.h"
#include "openswx/document.h"
#include "openswx/saved_geometry.h"
#include "part_colour.h"
#include "step_writer.h"

namespace openswstep {
namespace {
openparasolid::Result<StepDocument> ExportPayload(
    const openswx::ParasolidPayload& payload, openparasolid::NodeId body,
    const ExportOptions& options, const openparasolid::SchemaCatalog* catalog,
    const internal::PartContext& part) {
  using namespace openparasolid;
  const auto valid = internal::ValidateOptions(options);
  if (!valid.ok()) return Result<StepDocument>::Err(valid.error());
  if (!payload.header_valid || payload.ghost_partition ||
      (payload.kind != openswx::ParasolidPayloadKind::kTransmit &&
       payload.kind != openswx::ParasolidPayloadKind::kPartition))
    return Result<StepDocument>::Err(
        {ErrorCode::kUnsupportedFormat, 0,
         "STEP export requires an explicitly selected ordinary, non-ghost "
         "Parasolid payload"});
  return internal::ExportParasolid(payload.payload.data, body, options, catalog,
                                   part);
}
// The configuration with the partition of this index, or null if the metadata
// does not tell it. The index can differ from that of the configuration itself.
const openswx::Configuration* FindConfiguration(
    const openswx::ContainerInspection& container,
    const openswx::Document& document, uint32_t partition) {
  // Only the metadata is needed. Bodies would be decoded each time.
  openswx::ContainerInspection metadata;
  metadata.kind = container.kind;
  for (const auto& stream : container.streams) {
    std::string_view name = stream.name;
    if (name.starts_with("Contents/")) name.remove_prefix(9);
    if (name.starts_with("CMgrHdr") || name.starts_with("_MO_VERSION_") ||
        name.starts_with("swXmlContents/"))
      metadata.streams.push_back(stream);
  }
  const openswx::Configuration* found = nullptr;
  for (const auto& configuration : document.configurations) {
    const auto resolved =
        openswx::ResolveSavedGeometry(metadata, configuration.name);
    if (!resolved.ok()) return nullptr;
    if (resolved.value().partition_index != partition) continue;
    if (configuration.name == document.active_configuration)
      return &configuration;
    if (!found) found = &configuration;
  }
  return found;
}
}  // namespace
openparasolid::Result<StepDocument> ExportPayload(
    const openswx::ParasolidPayload& payload, openparasolid::NodeId body,
    const ExportOptions& options, const openparasolid::SchemaCatalog* catalog) {
  return ExportPayload(payload, body, options, catalog, {});
}
openparasolid::Result<StepDocument> ExportSolidWorksFile(
    const std::filesystem::path& input, std::size_t payload_index,
    openparasolid::NodeId body, const ExportOptions& options,
    const openparasolid::SchemaCatalog* catalog) {
  using namespace openparasolid;
  const auto valid = internal::ValidateOptions(options);
  if (!valid.ok()) return Result<StepDocument>::Err(valid.error());
  std::error_code error;
  const auto size = std::filesystem::file_size(input, error);
  if (error)
    return Result<StepDocument>::Err(
        {ErrorCode::kIo, 0,
         "Cannot determine SolidWorks input size: " + error.message()});
  if (!options.parsing.max_input_bytes)
    return Result<StepDocument>::Err(
        {ErrorCode::kInvalidOptions, 0, "Input byte budget must be positive"});
  if (size > options.parsing.max_input_bytes)
    return Result<StepDocument>::Err(
        {ErrorCode::kResourceLimit, 0, "SolidWorks input byte limit exceeded"});
  const auto container = openswx::InspectContainer(input);
  if (!container.ok())
    return Result<StepDocument>::Err({ErrorCode::kIo, 0, container.error()});
  const auto extraction = openswx::ExtractParasolidStreams(container.value());
  const bool found = payload_index < extraction.payloads.size();
  // Damage elsewhere in the file does not affect the selected payload.
  for (const auto& issue : extraction.issues)
    if (!found ||
        issue.source_stream == extraction.payloads[payload_index].source_stream)
      return Result<StepDocument>::Err(
          {ErrorCode::kInvalidRecord, issue.marker_offset.value_or(0),
           "Parasolid extraction: " + issue.message});
  if (!found)
    return Result<StepDocument>::Err(
        {ErrorCode::kInvalidOptions, 0,
         "Selected Parasolid payload index is out of range"});
  const auto& payload = extraction.payloads[payload_index];
  // Colours are optional: without them, the body is exported all the same.
  internal::PartAppearance appearance;
  internal::PartContext part;
  part.fallback_tolerance = ModelExportOptions().fallback_tolerance;
  const auto document = openswx::SwxDocument::Open(input);
  if (document.ok() && payload.configuration_index &&
      document.value().doc().type == openswx::DocumentType::kPart) {
    const auto& content = document.value().doc();
    if (const auto* configuration = FindConfiguration(
            container.value(), content, *payload.configuration_index)) {
      appearance = internal::ReadPartAppearance(container.value());
      part.colour =
          appearance.ColourOf(static_cast<uint32_t>(configuration->index));
      if (configuration->name == content.active_configuration)
        part.display = &appearance;
    }
  }
  return ExportPayload(payload, body, options, catalog, part);
}
namespace internal {
Result<uint64_t> WriteText(const std::string& text,
                           const std::filesystem::path& output) {
  using namespace openparasolid;
  if (text.size() >
      static_cast<uint64_t>(std::numeric_limits<std::streamsize>::max()))
    return Result<uint64_t>::Err({ErrorCode::kResourceLimit, 0,
                                  "STEP document exceeds file writer range"});
  std::ofstream file(output, std::ios::binary | std::ios::trunc);
  if (!file)
    return Result<uint64_t>::Err(
        {ErrorCode::kIo, 0, "Cannot open STEP output file"});
  file.write(text.data(),
             static_cast<std::streamsize>(text.size()));
  file.close();
  if (!file)
    return Result<uint64_t>::Err(
        {ErrorCode::kIo, 0, "Cannot write or close STEP output file"});
  return Result<uint64_t>::Ok(text.size());
}
}  // namespace internal
openparasolid::Result<uint64_t> WriteStepFile(
    const StepDocument& document, const std::filesystem::path& output) {
  return internal::WriteText(document.text, output);
}
}  // namespace openswstep
