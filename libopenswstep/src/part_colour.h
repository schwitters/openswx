// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWSTEP_PART_COLOUR_H_
#define OPENSWSTEP_PART_COLOUR_H_

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "openparasolid/model.h"
#include "hidden_bodies.h"
#include "openswx/container.h"
#include "step_writer.h"

namespace openswstep::internal {
// Reads the colour of a part from its stream "Contents/Config-N". It applies to
// everything without a colour of its own. Returns nothing unless the record is
// at its known place.
std::optional<openparasolid::Colour> ReadPartColour(
    std::span<const uint8_t> data);
// Reads the colours of all appearances from the stream "Contents/DisplayLists"
// of a part, in ascending order. The result can contain other colours, too: a
// colour that is absent is not displayed. It is empty if the stream does not
// have the known structure.
std::vector<openparasolid::Colour> ReadDisplayedColours(
    std::span<const uint8_t> data);
struct PartAppearance {
  std::map<uint32_t, openparasolid::Colour> colours;  // by configuration index
  // Of the active configuration. Faces and colours are in ascending order.
  std::vector<uint32_t> displayed_faces;
  std::vector<DisplayedBody> displayed_bodies;
  std::vector<openparasolid::Colour> displayed_colours;

  std::optional<openparasolid::Colour> ColourOf(uint32_t configuration) const;
};
PartAppearance ReadPartAppearance(const openswx::ContainerInspection& part);
// Faces from another part can keep their colours there, although this part
// shows them with its own colour. Removes such colours from the displayed faces
// of a body, which must come from the active configuration.
void DropUnusedColours(const PartAppearance& appearance, BodyShape& body);
// What the export of a single body takes from its part.
struct PartContext {
  std::optional<openparasolid::Colour> colour;
  const PartAppearance* display = nullptr;  // see DropUnusedColours()
  // See ExportShapeWithRetries(). Without a value, there are no retries.
  std::optional<double> fallback_tolerance;
};
// Like the public functions with these names.
[[nodiscard]] openparasolid::Result<StepDocument> ExportBody(
    const openparasolid::Model& model, openparasolid::NodeId body,
    const ExportOptions& options, const PartContext& part);
[[nodiscard]] openparasolid::Result<StepDocument> ExportParasolid(
    std::span<const uint8_t> data, openparasolid::NodeId body,
    const ExportOptions& options, const openparasolid::SchemaCatalog* catalog,
    const PartContext& part);
}  // namespace openswstep::internal
#endif  // OPENSWSTEP_PART_COLOUR_H_
