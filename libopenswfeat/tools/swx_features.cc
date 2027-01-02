// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

// Prints the feature tree of SolidWorks parts as tab-separated text or JSON.
#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "feature_json.h"
#include "openswfeat/face_history.h"
#include "openswfeat/feature_tree.h"
#include "openswx/container.h"
#include "openswx/document.h"
#include "options.h"
#include "part_faces.h"

namespace {

using openswfeat::ConfigurationFeatures;
using openswfeat::Feature;
using openswfeat::SketchKind;

constexpr int kError = 1;
constexpr int kUsage = 2;

void PrintUsage(std::ostream& out) {
  out << "Usage: swx_features [--dimensions[=0|1]] [--faces[=0|1]] "
         "[--sketches[=0|1]]\n"
         "                    [--json[=0|1]] FILE...\n"
         "  --dimensions  Print the dimensions, the start and end conditions "
         "and\n"
         "                their references, the replaced edges, the sizes of "
         "fillets\n"
         "                and chamfers, the places of patterns and mirrors, "
         "the\n"
         "                repeated features and components, the bends of sheet "
         "metal and\n"
         "                the sketches of each feature, and the equations, "
         "too.\n"
         "  --faces       Print the features of each face, too.\n"
         "  --sketches    Print the geometry of each sketch, too.\n"
         "  --json        Print everything as indented JSON, also the "
         "metadata and the\n"
         "                properties. The options above have no effect then.\n"
         "The environment variables "
      << swx_features::kDimensionsVariable << ", "
      << swx_features::kFacesVariable << ",\n"
      << swx_features::kSketchesVariable << " and "
      << swx_features::kJsonVariable << " set the defaults.\n";
}

void PrintError(const std::filesystem::path& path, std::string_view message) {
  std::cerr << "Error: " << path.string() << ": " << message << "\n";
}

std::string ClassText(const Feature& feature) {
  if (!feature.class_name.empty()) return feature.class_name;
  std::string text = "?";
  for (const auto& name : feature.possible_classes)
    text += (text.size() > 1 ? "|" : "") + name;
  return text;
}

// Writes a number so that it can be read back without a loss.
std::string NumberText(double value) {
  constexpr std::size_t kMaxSize = 32;
  std::array<char, kMaxSize> text;
  const auto end =
      std::to_chars(text.data(), text.data() + text.size(), value).ptr;
  return {text.data(), end};
}

struct ValueText {
  std::string operator()(const openswfeat::Length& value) const {
    return NumberText(value.metres) + "\tm";
  }
  std::string operator()(const openswfeat::Angle& value) const {
    return NumberText(value.radians) + "\trad";
  }
  std::string operator()(const openswfeat::Count& value) const {
    return std::to_string(value.value) + "\tcount";
  }
  std::string operator()(const openswfeat::Factor& value) const {
    return NumberText(value.value) + "\tfactor";
  }
};

// Prints the fields from the name on.
// @param end What follows in the same line.
void PrintDimension(const openswfeat::Dimension& dimension,
                    const std::string& end = "") {
  std::cout << dimension.name << "\t"
            << std::visit(ValueText{}, dimension.value) << "\t"
            << ToString(dimension.form);
  if (const auto& tolerance = dimension.tolerance)
    std::cout << "\t" << ToString(tolerance->type) << "\t"
              << NumberText(tolerance->upper) << "\t"
              << NumberText(tolerance->lower) << "\t" << tolerance->hole_fit
              << "\t" << tolerance->shaft_fit;
  std::cout << end << "\n";
}

void PrintDimensions(const Feature& feature) {
  for (const auto& dimension : feature.dimensions) {
    std::cout << "dimension\t" << feature.id.value << "\t";
    PrintDimension(dimension);
  }
  for (const auto& name : feature.unreadable_dimensions)
    std::cout << "unreadable dimension\t" << feature.id.value << "\t" << name
              << "\n";
}

const char* StartDirection(const openswfeat::Extrusion& extrusion) {
  if (extrusion.start != openswfeat::StartCondition::kOffset) return "-";
  if (!extrusion.is_start_offset_reversed) return "unknown";
  return *extrusion.is_start_offset_reversed ? "reversed" : "default";
}

// Prints each step as its feature, its kind and its numbers.
void PrintReferencedFace(const Feature& feature, const char* place,
                         const std::vector<openswfeat::FaceStep>& face) {
  if (face.empty()) return;
  std::cout << "reference face\t" << feature.id.value << "\t" << place;
  for (const auto& step : face) {
    std::cout << "\t" << step.feature_id.value << " " << step.kind;
    for (const uint32_t number : step.numbers) std::cout << " " << number;
  }
  std::cout << "\n";
}

void PrintReference(
    const Feature& feature, const char* place,
    const std::optional<openswfeat::LimitReference>& reference) {
  if (!reference) return;
  std::cout << "reference\t" << feature.id.value << "\t" << place << "\t";
  if (reference->feature_id)
    std::cout << reference->feature_id->value;
  else
    std::cout << "-";
  std::cout << "\t";
  if (const auto& point = reference->point)
    std::cout << NumberText(point->x) << " " << NumberText(point->y) << " "
              << NumberText(point->z) << "\n";
  else
    std::cout << "-\n";
  PrintReferencedFace(feature, place, reference->face);
}

std::string OptionalText(const std::optional<double>& value) {
  return value ? NumberText(*value) : "-";
}

void PrintMerge(const Feature& feature, const std::optional<bool>& merges) {
  std::cout << "merges result\t" << feature.id.value << "\t"
            << (!merges   ? "unknown"
                : *merges ? "yes"
                          : "no")
            << "\n";
}

void PrintDraft(const Feature& feature, const char* place,
                const openswfeat::Draft& draft) {
  if (draft.type == openswfeat::DraftType::kNone) return;
  std::cout << "draft\t" << feature.id.value << "\t" << place << "\t"
            << ToString(draft.type) << "\t" << OptionalText(draft.angle)
            << "\n";
}

void PrintWall(const Feature& feature, const openswfeat::ThinWall& wall) {
  if (wall.type == openswfeat::WallType::kNone) return;
  std::cout << "thin wall\t" << feature.id.value << "\t" << ToString(wall.type)
            << "\t" << OptionalText(wall.thickness) << "\t"
            << OptionalText(wall.second_thickness) << "\t"
            << OptionalText(wall.cap_thickness) << "\n";
}

template <typename Vector>
std::string VectorText(const Vector& vector) {
  return NumberText(vector.x) + " " + NumberText(vector.y) + " " +
         NumberText(vector.z);
}

void PrintReferenceGeometry(const Feature& feature) {
  if (const auto& plane = feature.reference_plane)
    std::cout << "reference plane\t" << feature.id.value << "\t"
              << VectorText(plane->origin) << "\t" << VectorText(plane->normal)
              << "\t" << VectorText(plane->x_axis) << "\t"
              << ToString(plane->construction) << "\n";
  if (const auto& axis = feature.reference_axis)
    std::cout << "reference axis\t" << feature.id.value << "\t"
              << VectorText(axis->origin) << "\t" << VectorText(axis->direction)
              << "\t" << ToString(axis->construction) << "\n";
  if (const auto& point = feature.reference_point)
    std::cout << "reference point\t" << feature.id.value << "\t"
              << VectorText(point->position) << "\t"
              << ToString(point->construction) << "\n";
  if (const auto& system = feature.coordinate_system)
    std::cout << "coordinate system\t" << feature.id.value << "\t"
              << VectorText(system->origin) << "\t"
              << VectorText(system->x_axis) << "\t"
              << VectorText(system->y_axis) << "\t"
              << VectorText(system->z_axis) << "\n";
}

void PrintAxis(const Feature& feature, const openswfeat::RevolutionAxis& axis) {
  const auto& [origin, direction, source] = axis;
  std::cout << "axis\t" << feature.id.value << "\t"
            << (source ? std::to_string(source->value) : "-") << "\t"
            << VectorText(origin) << "\t" << VectorText(direction) << "\n";
}

void PrintOffset(const Feature& feature,
                 const std::optional<openswfeat::SurfaceOffset>& offset) {
  if (offset)
    std::cout << "surface offset\t" << feature.id.value << "\t"
              << (offset->is_reversed ? "reversed" : "-") << "\t"
              << (offset->translates_surface ? "translated" : "-") << "\n";
}

void PrintExtrusion(const Feature& feature) {
  if (!feature.extrusion) return;
  const auto& extrusion = *feature.extrusion;
  std::cout << "extrusion\t" << feature.id.value << "\t"
            << ToString(extrusion.end) << "\t"
            << (extrusion.second_end ? ToString(*extrusion.second_end) : "-")
            << "\t" << (extrusion.is_reversed ? "reversed" : "-") << "\t"
            << (extrusion.cuts_outside ? "outside" : "-") << "\t"
            << ToString(extrusion.start) << "\t" << StartDirection(extrusion)
            << "\n";
  PrintReference(feature, "end", extrusion.end_reference);
  PrintOffset(feature, extrusion.end_offset);
  PrintReference(feature, "second end", extrusion.second_end_reference);
  PrintReference(feature, "start", extrusion.start_reference);
  if (extrusion.direction) {
    std::cout << "selected direction\t" << feature.id.value << "\n";
    PrintReference(feature, "direction", extrusion.direction->reference);
  }
  PrintMerge(feature, extrusion.merges_result);
  PrintDraft(feature, "end", extrusion.draft);
  PrintDraft(feature, "second end", extrusion.second_draft);
  PrintWall(feature, extrusion.wall);
}

// Text of the user on one line.
std::string LineText(std::string text) {
  constexpr unsigned char kFirstPrintable = 0x20;
  std::ranges::replace_if(
      text,
      [](char c) { return static_cast<unsigned char>(c) < kFirstPrintable; },
      ' ');
  return text;
}

void PrintThread(const Feature& feature) {
  if (!feature.thread) return;
  const auto& thread = *feature.thread;
  const auto pitch = ThreadPitch(thread);
  std::cout << "thread\t" << feature.id.value << "\t" << ToString(thread.side)
            << "\t" << ToString(thread.end) << "\t"
            << NumberText(thread.major_diameter) << "\t"
            << NumberText(thread.minor_diameter) << "\t"
            << NumberText(thread.length) << "\t"
            << (pitch ? NumberText(*pitch) : "-") << "\t"
            << thread.placements.size() << "\t" << ThreadDesignation(thread)
            << "\t" << thread.standard << "\t" << thread.type << "\t"
            << thread.size << "\t" << LineText(thread.callout) << "\n";
}

void PrintRevolution(const Feature& feature) {
  if (!feature.revolution) return;
  const auto& revolution = *feature.revolution;
  std::cout << "revolution\t" << feature.id.value << "\t"
            << ToString(revolution.end) << "\t"
            << (revolution.second_end ? ToString(*revolution.second_end) : "-")
            << "\t";
  if (revolution.is_reversed)
    std::cout << (*revolution.is_reversed ? "reversed" : "-") << "\n";
  else
    std::cout << "unknown\n";
  PrintReference(feature, "end", revolution.end_reference);
  if (revolution.axis) PrintAxis(feature, *revolution.axis);
  PrintMerge(feature, revolution.merges_result);
  PrintWall(feature, revolution.wall);
}

// Each step as its feature, its kind and its numbers.
std::string FaceText(const std::vector<openswfeat::FaceStep>& face) {
  std::string text;
  for (const auto& step : face) {
    if (!text.empty()) text += ", ";
    text +=
        std::to_string(step.feature_id.value) + " " + std::to_string(step.kind);
    for (const uint32_t number : step.numbers)
      text += " " + std::to_string(number);
  }
  return text;
}

void PrintParent(const Feature& feature, const char* label,
                 const openswfeat::ParentReference& parent) {
  std::cout << label << "\t" << feature.id.value << "\t"
            << ToString(parent.type) << "\t";
  if (parent.feature_id)
    std::cout << parent.feature_id->value;
  else
    std::cout << "-";
  if (!parent.face.empty()) std::cout << "\t" << FaceText(parent.face);
  if (parent.edge)
    std::cout << "\t" << FaceText(parent.edge->first_face) << "\t"
              << FaceText(parent.edge->second_face);
  if (const auto& point = parent.point) std::cout << "\t" << VectorText(*point);
  if (!parent.component.empty()) {
    std::cout << (parent.is_feature_in_component ? "\tin " : "\ton ");
    for (std::size_t i = 0; i < parent.component.size(); ++i)
      std::cout << (i > 0 ? "/" : "") << parent.component[i].name;
  }
  std::cout << "\n";
}

void PrintParents(const Feature& feature) {
  for (const auto& parent : feature.parents)
    PrintParent(feature, "parent", parent);
}

void PrintHoleSize(const Feature& feature, const char* name,
                   const std::optional<double>& value) {
  if (value)
    std::cout << "hole size\t" << feature.id.value << "\t" << name << "\t"
              << NumberText(*value) << "\n";
}

void PrintCountersink(const Feature& feature, const char* name,
                      const std::optional<openswfeat::Countersink>& sink) {
  if (sink)
    std::cout << "hole size\t" << feature.id.value << "\t" << name << "\t"
              << NumberText(sink->diameter) << "\t" << NumberText(sink->angle)
              << "\n";
}

void PrintHoleDimensions(const Feature& feature,
                         const openswfeat::HoleDimensions& hole) {
  PrintHoleSize(feature, "diameter", hole.diameter);
  PrintHoleSize(feature, "depth", hole.depth);
  PrintHoleSize(feature, "drill angle", hole.drill_angle);
  if (const auto& bore = hole.counterbore) {
    PrintHoleSize(feature, "counterbore diameter", bore->diameter);
    PrintHoleSize(feature, "counterbore depth", bore->depth);
  }
  if (const auto& drill = hole.counterdrill) {
    PrintHoleSize(feature, "counterdrill diameter", drill->diameter);
    PrintHoleSize(feature, "counterdrill depth", drill->depth);
    PrintHoleSize(feature, "counterdrill angle", drill->angle);
  }
  PrintCountersink(feature, "near countersink", hole.near_countersink);
  PrintCountersink(feature, "middle countersink", hole.middle_countersink);
  PrintCountersink(feature, "far countersink", hole.far_countersink);
  if (const auto& thread = hole.thread) {
    PrintHoleSize(feature, "thread diameter", thread->diameter);
    PrintHoleSize(feature, "thread depth", thread->depth);
    PrintHoleSize(feature, "thread taper angle", thread->taper_angle);
  }
  if (const auto& clearance = hole.head_clearance)
    PrintHoleSize(feature,
                  clearance->is_included ? "included head clearance"
                                         : "added head clearance",
                  clearance->length);
  PrintHoleSize(feature, "slot length", hole.slot_length);
}

void PrintHole(const Feature& feature) {
  if (!feature.hole) return;
  const auto& hole = *feature.hole;
  std::cout << "hole\t" << feature.id.value << "\t" << ToString(hole.end)
            << "\t" << ToString(hole.type) << "\t" << LineText(hole.standard)
            << "\t" << LineText(hole.fastener) << "\t" << LineText(hole.size)
            << "\n";
  PrintReference(feature, "end", hole.end_reference);
  if (hole.dimensions) PrintHoleDimensions(feature, *hole.dimensions);
  if (hole.start) PrintParent(feature, "hole start", *hole.start);
}

void PrintSimpleHole(const Feature& feature) {
  if (!feature.simple_hole) return;
  const auto& hole = *feature.simple_hole;
  std::cout << "simple hole\t" << feature.id.value << "\t" << ToString(hole.end)
            << "\t" << (hole.is_reversed ? "reversed" : "-") << "\n";
  PrintHoleSize(feature, "diameter", hole.diameter);
  PrintHoleSize(feature, "depth", hole.depth);
  PrintHoleSize(feature, "offset", hole.offset_distance);
  PrintReference(feature, "end", hole.end_reference);
  PrintOffset(feature, hole.offset);
  PrintDraft(feature, "end", hole.draft);
}

void PrintEdges(const Feature& feature,
                const openswfeat::ReplacedEdges& edges) {
  for (const auto& edge : edges.edges)
    std::cout << "edge\t" << feature.id.value << "\t"
              << FaceText(edge.first_face) << "\t" << FaceText(edge.second_face)
              << "\n";
  if (const auto count = edges.unreadable; count > 0)
    std::cout << "unreadable edges\t" << feature.id.value << "\t" << count
              << "\n";
}

void PrintFlag(const Feature& feature, const char* label,
               const std::optional<bool>& flag) {
  if (flag)
    std::cout << label << "\t" << feature.id.value << "\t"
              << (*flag ? "yes" : "no") << "\n";
}

// Prints the first radius, the second one and the value of the conic.
void PrintFilletSize(const Feature& feature, const char* label,
                     const openswfeat::FilletSize& size) {
  std::cout << label << "\t" << feature.id.value << "\t" << size.radius;
  for (const auto& value : {size.second_radius, size.conic})
    if (value)
      std::cout << "\t" << *value;
    else
      std::cout << "\t-";
}

// Prints the index of the edge or the face.
void PrintSelection(const openswfeat::EdgeSelection& selection) {
  if (selection.edge)
    std::cout << "\tedge\t" << *selection.edge;
  else if (selection.face)
    std::cout << "\tface\t" << FaceText(selection.face->face);
  else
    std::cout << "\tunknown";
}

void PrintFillet(const Feature& feature) {
  if (!feature.fillet) return;
  const auto& fillet = *feature.fillet;
  std::cout << "fillet\t" << feature.id.value << "\t" << ToString(fillet.type)
            << "\t" << ToString(fillet.profile) << "\n";
  PrintFlag(feature, "propagates", fillet.propagates);
  for (const auto& radius : fillet.radii) {
    PrintFilletSize(feature, "radius", radius.size);
    if (radius.selection) PrintSelection(*radius.selection);
    std::cout << "\n";
  }
  for (const auto& vertex : fillet.vertices) {
    PrintFilletSize(feature, "radius at vertex", vertex.size);
    std::cout << "\t" << VectorText(vertex.point) << "\n";
  }
  for (const auto& point : fillet.control_points) {
    PrintFilletSize(feature, "radius at point", point.size);
    PrintSelection(point.selection);
    std::cout << "\t" << VectorText(point.start) << "\t" << point.position
              << "\n";
  }
  for (std::size_t i = 0; i < fillet.face_sets.size(); ++i)
    for (const auto& face : fillet.face_sets[i])
      std::cout << "face of set\t" << feature.id.value << "\t" << i << "\t"
                << FaceText(face.face) << "\n";
}

void PrintChamfer(const Feature& feature) {
  if (!feature.chamfer) return;
  const auto& chamfer = *feature.chamfer;
  std::cout << "chamfer\t" << feature.id.value << "\t"
            << ToString(chamfer.mode);
  for (const double distance : chamfer.distances) std::cout << "\t" << distance;
  if (chamfer.angle) std::cout << "\t" << *chamfer.angle;
  std::cout << "\n";
  PrintFlag(feature, "propagates", chamfer.propagates);
  for (const auto& selected : chamfer.selections) {
    std::cout << "chamfer selection\t" << feature.id.value;
    PrintSelection(selected.selection);
    std::cout << (selected.is_flipped ? "\tflipped" : "") << "\n";
  }
}

// Prints the path as the number and the name of each component.
void PrintAffectedComponents(const Feature& feature) {
  if (feature.changed_components)
    for (const auto& component : *feature.changed_components) {
      std::cout << "changes bodies\t" << feature.id.value << "\t"
                << component.body_count;
      for (const auto& step : component.path)
        std::cout << "\t" << step.id.value << "\t" << step.name;
      std::cout << "\n";
    }
  if (!feature.affected_components) return;
  PrintFlag(feature, "can change all components",
            feature.affected_components->includes_all);
  PrintFlag(feature, "propagates to parts",
            feature.affected_components->propagates_to_parts);
  for (const auto& component : feature.affected_components->components) {
    std::cout << (component.can_change ? "can change component\t"
                                       : "leaves component\t")
              << feature.id.value;
    for (const auto& step : component.path)
      std::cout << "\t" << step.id.value << "\t" << step.name;
    std::cout << "\n";
  }
}

void PrintBodies(const Feature& feature) {
  if (!feature.bodies) return;
  std::cout << "bodies\t" << feature.id.value << "\t"
            << feature.bodies->result_count << "\n";
  for (const auto& body : feature.bodies->changed)
    std::cout << "changed body\t" << feature.id.value << "\t"
              << body.feature_id.value << "\t" << body.position << "\n";
  if (const auto count = feature.bodies->unreadable; count > 0)
    std::cout << "unreadable changed bodies\t" << feature.id.value << "\t"
              << count << "\n";
}

void PrintRepeatedFeatures(const Feature& feature) {
  if (!feature.repeated_features) return;
  for (const auto& repeated : feature.repeated_features->features)
    std::cout << "repeats\t" << feature.id.value << "\t" << repeated.id.value
              << "\n";
  if (const auto count = feature.repeated_features->bodies; count > 0)
    std::cout << "repeats bodies\t" << feature.id.value << "\t" << count
              << "\n";
  if (const auto count = feature.repeated_features->unreadable; count > 0)
    std::cout << "unreadable repeats\t" << feature.id.value << "\t" << count
              << "\n";
}

template <typename T>
void PrintValue(const std::optional<T>& value) {
  if (value)
    std::cout << "\t" << *value;
  else
    std::cout << "\t-";
}

void PrintPatternOptions(const Feature& feature,
                         const openswfeat::PatternOptions& options) {
  PrintFlag(feature, "copies geometry", options.copies_geometry);
  if (!options.skipped) return;
  for (const auto& instance : *options.skipped) {
    std::cout << "skipped instance\t" << feature.id.value << "\t"
              << instance.first;
    if (instance.second) std::cout << "\t" << *instance.second;
    std::cout << "\n";
  }
}

void PrintLinearDirection(const Feature& feature,
                          const openswfeat::LinearDirection& direction) {
  std::cout << "linear direction\t" << feature.id.value << "\t"
            << (direction.direction ? VectorText(*direction.direction) : "-")
            << (direction.is_reversed ? "\treversed" : "\t-");
  PrintValue(direction.count);
  PrintValue(direction.spacing);
  std::cout << "\t" << ToString(direction.extent) << "\n";
  PrintParent(feature, "direction from", direction.reference);
  if (direction.end_reference)
    PrintParent(feature, "up to", *direction.end_reference);
  if (direction.end_offset)
    std::cout << "end offset\t" << feature.id.value << "\t"
              << *direction.end_offset << "\n";
}

void PrintLinearPattern(const Feature& feature) {
  if (!feature.linear_pattern) return;
  const auto& pattern = *feature.linear_pattern;
  PrintLinearDirection(feature, pattern.first);
  if (pattern.second) {
    PrintLinearDirection(feature, *pattern.second);
    PrintFlag(feature, "second repeats only seed",
              pattern.second_repeats_only_seed);
  }
  PrintPatternOptions(feature, pattern.options);
}

void PrintCircularDirection(const Feature& feature,
                            const openswfeat::CircularDirection& direction) {
  std::cout << "circular direction\t" << feature.id.value << "\t"
            << ToString(direction.spacing);
  PrintValue(direction.count);
  PrintValue(direction.angle);
  std::cout << "\n";
}

void PrintCircularPattern(const Feature& feature) {
  if (!feature.circular_pattern) return;
  const auto& pattern = *feature.circular_pattern;
  std::cout << "circular pattern\t" << feature.id.value << "\t"
            << VectorText(pattern.origin) << "\t" << VectorText(pattern.axis)
            << (pattern.is_reversed ? "\treversed" : "\t-") << "\n";
  PrintParent(feature, "axis from", pattern.reference);
  PrintCircularDirection(feature, pattern.first);
  if (pattern.second) {
    PrintCircularDirection(feature, *pattern.second);
    PrintFlag(feature, "symmetric", pattern.is_symmetric);
  }
  PrintPatternOptions(feature, pattern.options);
}

void PrintSketchPattern(const Feature& feature) {
  if (!feature.sketch_pattern) return;
  const auto& pattern = *feature.sketch_pattern;
  std::cout << "sketch pattern\t" << feature.id.value << "\t"
            << ToString(pattern.base) << "\t" << VectorText(pattern.base_point)
            << "\n";
  PrintPatternOptions(feature, pattern.options);
}

void PrintFillPattern(const Feature& feature) {
  if (!feature.fill_pattern) return;
  const auto& pattern = *feature.fill_pattern;
  std::cout << "fill pattern\t" << feature.id.value << "\t"
            << ToString(pattern.layout);
  PrintValue(pattern.spacing);
  PrintValue(pattern.layout == openswfeat::FillLayout::kPerforation
                 ? pattern.stagger_angle
                 : pattern.loop_spacing);
  PrintValue(pattern.margin);
  std::cout << "\n";
  PrintParent(feature, "fill direction", pattern.direction);
  for (const auto& boundary : pattern.boundaries)
    PrintParent(feature, "fill boundary", boundary);
  PrintFlag(feature, "copies geometry", pattern.copies_geometry);
  if (!pattern.instances) return;
  for (const auto& instance : *pattern.instances)
    std::cout << "instance\t" << feature.id.value << "\t"
              << VectorText(instance) << "\n";
}

void PrintMirror(const Feature& feature) {
  if (!feature.mirror) return;
  const auto& mirror = *feature.mirror;
  std::cout << "mirror\t" << feature.id.value << "\t" << ToString(mirror.kind)
            << "\t" << VectorText(mirror.origin) << "\t"
            << VectorText(mirror.normal) << "\n";
  PrintParent(feature, "mirror plane", mirror.plane);
  PrintFlag(feature, "merges bodies", mirror.merges_bodies);
  PrintFlag(feature, "copies geometry", mirror.copies_geometry);
}

void PrintAllowance(const Feature& feature,
                    const openswfeat::BendAllowance& allowance) {
  std::cout << "bend allowance\t" << feature.id.value << "\t"
            << ToString(allowance.type);
  PrintValue(allowance.value);
  std::cout << "\n";
}

// Prints the ratio, or the width and the depth.
void PrintRelief(const Feature& feature, const openswfeat::BendRelief& relief) {
  std::cout << "bend relief\t" << feature.id.value << "\t"
            << ToString(relief.type);
  PrintValue(relief.ratio);
  PrintValue(relief.width);
  PrintValue(relief.depth);
  if (relief.extends_sheet)
    std::cout << (*relief.extends_sheet ? "\textended" : "\tripped");
  std::cout << "\n";
}

void PrintOverrides(const Feature& feature,
                    const openswfeat::BendOverrides& overrides) {
  if (overrides.radius)
    std::cout << "own bend radius\t" << feature.id.value << "\t"
              << *overrides.radius << "\n";
  if (overrides.allowance) PrintAllowance(feature, *overrides.allowance);
  if (overrides.relief) PrintRelief(feature, *overrides.relief);
}

void PrintSheetMetalParameters(const Feature& feature,
                               const openswfeat::SheetMetalParameters& sheet) {
  std::cout << "sheet metal\t" << feature.id.value;
  PrintValue(sheet.bend_radius);
  PrintValue(sheet.thickness);
  std::cout << "\n";
  if (sheet.allowance) PrintAllowance(feature, *sheet.allowance);
  if (sheet.relief) PrintRelief(feature, *sheet.relief);
}

void PrintEdgeFlange(const Feature& feature,
                     const openswfeat::EdgeFlange& flange) {
  std::cout << "edge flange\t" << feature.id.value << "\t" << flange.angle;
  PrintValue(flange.length);
  std::cout << "\t" << ToString(flange.length_start) << "\t"
            << (flange.is_length_reversed ? "reversed" : "-") << "\t"
            << ToString(flange.position);
  PrintValue(flange.position_offset);
  PrintValue(flange.gap);
  std::cout << "\n";
  PrintReference(feature, "end", flange.end_reference);
  PrintFlag(feature, "trims side bends", flange.trims_side_bends);
  PrintEdges(feature, flange.edges);
  PrintOverrides(feature, flange.overrides);
}

void PrintMiteredFlange(const Feature& feature,
                        const openswfeat::MiteredFlange& flange) {
  std::cout << "mitered flange\t" << feature.id.value << "\t"
            << ToString(flange.position) << "\t" << flange.gap << "\t"
            << flange.start_offset << "\t" << flange.end_offset << "\n";
  PrintFlag(feature, "trims side bends", flange.trims_side_bends);
  PrintEdges(feature, flange.edges);
  PrintOverrides(feature, flange.overrides);
}

void PrintHem(const Feature& feature, const openswfeat::Hem& hem) {
  std::cout << "hem\t" << feature.id.value << "\t" << ToString(hem.type) << "\t"
            << ToString(hem.position) << "\t"
            << (hem.is_reversed ? "reversed" : "-");
  for (const auto& size :
       {hem.length, hem.gap, hem.angle, hem.radius, hem.miter_gap})
    PrintValue(size);
  std::cout << "\n";
  PrintEdges(feature, hem.edges);
  PrintOverrides(feature, hem.overrides);
}

void PrintSketchedBend(const Feature& feature,
                       const openswfeat::SketchedBend& bend) {
  std::cout << "sketched bend\t" << feature.id.value << "\t" << bend.angle
            << "\t" << ToString(bend.position) << "\t"
            << (bend.is_reversed ? "reversed" : "-") << "\t"
            << VectorText(bend.fixed_point) << "\n";
  PrintParent(feature, "fixed face", bend.fixed_face);
  PrintOverrides(feature, bend.overrides);
}

void PrintBendStates(const Feature& feature,
                     const openswfeat::BendStates& states) {
  PrintParent(feature, "fixed face", states.fixed_face);
  for (const auto& bend : states.bends)
    std::cout << "bend\t" << feature.id.value << "\t" << bend.id.value << "\n";
  if (states.unreadable > 0)
    std::cout << "unreadable bends\t" << feature.id.value << "\t"
              << states.unreadable << "\n";
}

void PrintClosedCorner(const Feature& feature,
                       const openswfeat::ClosedCorner& corner) {
  const auto& opens = corner.opens_bend_region;
  std::cout << "closed corner\t" << feature.id.value << "\t"
            << ToString(corner.type) << "\t" << corner.gap << "\t"
            << corner.ratio << "\t"
            << (!opens   ? "unknown bend region"
                : *opens ? "open bend region"
                         : "closed bend region")
            << "\n";
  for (const auto& face : corner.extended_faces)
    PrintParent(feature, "extended face", face);
  for (const auto& face : corner.matched_faces)
    PrintParent(feature, "matched face", face);
}

void PrintRip(const Feature& feature, const openswfeat::Rip& rip) {
  std::cout << "rip\t" << feature.id.value << "\t" << rip.gap << "\n";
  for (const auto& [edge, direction] : rip.edges)
    std::cout << "ripped edge\t" << feature.id.value << "\t"
              << ToString(direction) << "\t" << FaceText(edge.first_face)
              << "\t" << FaceText(edge.second_face) << "\n";
  if (rip.unreadable > 0)
    std::cout << "unreadable edges\t" << feature.id.value << "\t"
              << rip.unreadable << "\n";
}

void PrintCornerBreak(const Feature& feature,
                      const openswfeat::CornerBreak& corners) {
  std::cout << "corner break\t" << feature.id.value << "\t"
            << (corners.type ? ToString(*corners.type) : "unknown") << "\t"
            << corners.size << "\n";
  for (const auto& entity : corners.entities)
    PrintParent(feature, "broken corner", entity);
  if (!corners.trim) return;
  const auto& trim = *corners.trim;
  std::cout << "corner trim\t" << feature.id.value << "\t"
            << (trim.only_internal ? "internal corners" : "all corners") << "\t"
            << ToString(trim.relief) << "\t" << trim.relief_size << "\n";
  for (const auto& corner : trim.corners)
    PrintParent(feature, "trimmed corner", corner);
}

void PrintCrossBreak(const Feature& feature,
                     const openswfeat::CrossBreak& cross) {
  std::cout << "cross break\t" << feature.id.value << "\t" << cross.angle
            << "\t" << cross.radius << "\t"
            << (cross.is_reversed ? "reversed" : "normal") << "\n";
  PrintParent(feature, "broken face", cross.face);
}

void PrintFormTool(const Feature& feature) {
  if (!feature.form_tool) return;
  const auto& tool = *feature.form_tool;
  std::cout << "form tool\t" << feature.id.value << "\t" << tool.file_name;
  if (const auto& settings = tool.settings) {
    std::cout << "\t" << settings->configuration << "\tangle "
              << settings->angle << "\t"
              << (!settings->is_linked   ? "unknown link"
                  : *settings->is_linked ? "linked"
                                         : "not linked");
    if (const auto& display = settings->display)
      std::cout << "\tshows" << (display->punch ? " punch" : "")
                << (display->profile ? " profile" : "")
                << (display->center ? " center" : "");
  } else {
    std::cout << "\tunknown settings";
  }
  std::cout << "\n";
}

void PrintWrap(const Feature& feature) {
  if (!feature.wrap) return;
  const auto& wrap = *feature.wrap;
  std::cout << "wrap\t" << feature.id.value << "\t" << ToString(wrap.type)
            << "\t" << wrap.thickness << "\t"
            << (!wrap.is_reversed   ? "unknown direction"
                : *wrap.is_reversed ? "reversed"
                                    : "normal")
            << "\t" << (wrap.method ? ToString(*wrap.method) : "unknown method")
            << "\n";
  for (const auto& face : wrap.faces)
    PrintParent(feature, "wrapped face", face);
  if (wrap.pull_direction)
    PrintParent(feature, "pull direction", *wrap.pull_direction);
}

void PrintSheetMetal(const Feature& feature) {
  if (feature.sheet_metal)
    PrintSheetMetalParameters(feature, *feature.sheet_metal);
  if (feature.edge_flange) PrintEdgeFlange(feature, *feature.edge_flange);
  if (feature.mitered_flange)
    PrintMiteredFlange(feature, *feature.mitered_flange);
  if (feature.hem) PrintHem(feature, *feature.hem);
  if (feature.rip) PrintRip(feature, *feature.rip);
  if (feature.corner_break) PrintCornerBreak(feature, *feature.corner_break);
  if (feature.cross_break) PrintCrossBreak(feature, *feature.cross_break);
  if (feature.sketched_bend) PrintSketchedBend(feature, *feature.sketched_bend);
  if (feature.bend_states) PrintBendStates(feature, *feature.bend_states);
  if (feature.flat_pattern)
    PrintParent(feature, "fixed face", feature.flat_pattern->fixed_face);
  if (feature.closed_corner) PrintClosedCorner(feature, *feature.closed_corner);
}

void PrintShell(const Feature& feature) {
  if (!feature.shell) return;
  const auto& shell = *feature.shell;
  std::cout << "shell\t" << feature.id.value << "\t"
            << ToString(shell.direction);
  PrintValue(shell.thickness);
  std::cout << "\n";
  if (shell.removed_faces)
    for (const auto& face : *shell.removed_faces)
      PrintParent(feature, "removed face", face);
  else
    std::cout << "unreadable removed faces\t" << feature.id.value << "\n";
  if (!shell.walls) {
    std::cout << "unreadable walls\t" << feature.id.value << "\n";
    return;
  }
  for (const auto& wall : *shell.walls) {
    std::cout << "wall\t" << feature.id.value << "\t" << wall.thickness << "\n";
    PrintParent(feature, "wall of face", wall.face);
  }
}

void PrintHelix(const Feature& feature) {
  if (!feature.helix) return;
  const auto& helix = *feature.helix;
  std::cout << "helix\t" << feature.id.value << "\t"
            << ToString(helix.definition);
  PrintValue(helix.height);
  std::cout << "\t" << helix.pitch << "\t" << helix.revolutions << "\t"
            << helix.start_angle << "\t"
            << (helix.is_reversed ? "reversed" : "-") << "\t"
            << (helix.is_clockwise ? "clockwise" : "counterclockwise");
  PrintValue(helix.taper_angle);
  std::cout << "\t" << helix.radius << "\t"
            << (helix.has_variable_pitch ? "variable pitch" : "-") << "\n";
}

void PrintPointCurve(const Feature& feature) {
  if (!feature.point_curve) return;
  const auto& [points, coordinate_system] = *feature.point_curve;
  std::cout << "curve through points\t" << feature.id.value << "\t"
            << points.size() << "\t";
  if (coordinate_system)
    std::cout << coordinate_system->value << "\n";
  else
    std::cout << "-\n";
  for (const auto& point : points)
    std::cout << "point of curve\t" << feature.id.value << "\t" << point.x
              << "\t" << point.y << "\t" << point.z << "\n";
}

void PrintScale(const Feature& feature) {
  if (!feature.scale) return;
  std::cout << "scale\t" << feature.id.value << "\t"
            << ToString(feature.scale->center);
  PrintValue(feature.scale->factor);
  std::cout << "\n";
}

// Names of the options that are set.
std::string OptionsText(
    std::initializer_list<std::pair<bool, const char*>> options) {
  std::string text;
  for (const auto& [is_set, name] : options) {
    if (!is_set) continue;
    if (!text.empty()) text += ", ";
    text += name;
  }
  return text.empty() ? "-" : text;
}

void PrintSweep(const Feature& feature) {
  if (!feature.sweep) return;
  const auto& sweep = *feature.sweep;
  std::cout << "sweep\t" << feature.id.value << "\t"
            << ToString(sweep.orientation) << "\t"
            << OptionalText(sweep.twist_angle) << "\t"
            << ToString(sweep.path_alignment) << "\t"
            << ToString(sweep.direction) << "\t"
            << ToString(sweep.start_tangency) << "\t"
            << ToString(sweep.end_tangency) << "\t"
            << OptionsText(
                   {{sweep.is_twist_reversed, "twist reversed"},
                    {sweep.propagates_along_tangent_edges, "tangent edges"},
                    {sweep.aligns_with_end_faces, "end faces"},
                    {sweep.keeps_tangency, "keep tangency"},
                    {sweep.uses_advanced_smoothing, "advanced smoothing"},
                    {sweep.merges_smooth_faces, "merge smooth faces"}})
            << "\n";
  if (sweep.has_circular_profile)
    std::cout << "circular profile\t" << feature.id.value << "\t"
              << OptionalText(sweep.circular_profile_diameter) << "\n";
  if (sweep.path_edge)
    std::cout << "path edge\t" << feature.id.value << "\t"
              << FaceText(sweep.path_edge->first_face) << "\t"
              << FaceText(sweep.path_edge->second_face) << "\n";
  PrintMerge(feature, sweep.merges_result);
  PrintWall(feature, sweep.wall);
}

void PrintLoftEnd(const Feature& feature, const char* label,
                  const std::optional<openswfeat::LoftEnd>& end) {
  std::cout << label << "\t" << feature.id.value;
  if (end)
    std::cout << "\t" << ToString(end->tangency) << "\t" << end->length << "\t"
              << (end->is_reversed ? "reversed" : "-") << "\n";
  else
    std::cout << "\tunknown\n";
}

void PrintLoft(const Feature& feature) {
  if (!feature.loft) return;
  const auto& loft = *feature.loft;
  std::cout << "loft\t" << feature.id.value << "\t"
            << ToString(loft.guide_influence) << "\t"
            << OptionsText(
                   {{loft.is_closed, "closed"},
                    {loft.keeps_tangency, "keep tangency"},
                    {loft.uses_advanced_smoothing, "advanced smoothing"}})
            << "\n";
  PrintLoftEnd(feature, "loft start", loft.start);
  PrintLoftEnd(feature, "loft end", loft.end);
  PrintMerge(feature, loft.merges_result);
  PrintWall(feature, loft.wall);
}

void PrintSelectedBodies(const Feature& feature, const char* label,
                         const openswfeat::SelectedBodies& selected) {
  for (const auto& body : selected.bodies)
    std::cout << label << "\t" << feature.id.value << "\t"
              << body.feature_id.value << "\t" << body.position << "\n";
  if (selected.unreadable > 0)
    std::cout << "unreadable bodies\t" << feature.id.value << "\t"
              << selected.unreadable << "\n";
}

void PrintCombineBodies(const Feature& feature) {
  if (!feature.combine_bodies) return;
  const auto& combine = *feature.combine_bodies;
  std::cout << "combine\t" << feature.id.value << "\t"
            << ToString(combine.operation) << "\n";
  if (combine.target)
    std::cout << "target body\t" << feature.id.value << "\t"
              << combine.target->feature_id.value << "\t"
              << combine.target->position << "\n";
  PrintSelectedBodies(feature, "combined body", combine.tools);
}

void PrintTransform(const openswfeat::BodyTransform& transform) {
  for (const auto& row : transform.rotation)
    std::cout << "\t" << VectorText(openswfeat::Point{row[0], row[1], row[2]});
  std::cout << "\t" << VectorText(transform.translation);
}

void PrintComponentMirror(const Feature& feature,
                          const openswfeat::ComponentMirror& mirror) {
  for (const auto& orientation : mirror.orientations)
    std::cout << "mirrored component\t" << feature.id.value << "\t"
              << (orientation ? ToString(*orientation) : "-") << "\n";
  std::cout << "mirrored center\t" << feature.id.value << "\t"
            << (mirror.center ? ToString(*mirror.center) : "-") << "\n";
}

void PrintRepeatedComponents(const Feature& feature) {
  if (!feature.repeated_components) return;
  const auto& repeated = *feature.repeated_components;
  for (const auto& seed : repeated.seeds)
    std::cout << "repeats component\t" << feature.id.value << "\t"
              << seed.id.value << "\t" << seed.name << "\n";
  for (const auto& pattern : repeated.seed_patterns)
    std::cout << "repeats pattern\t" << feature.id.value << "\t"
              << pattern.value << "\n";
  if (repeated.unreadable > 0)
    std::cout << "unreadable components\t" << feature.id.value << "\t"
              << repeated.unreadable << "\n";
  if (repeated.mirror) PrintComponentMirror(feature, *repeated.mirror);
  for (const auto& [component, seed, position, placement] :
       repeated.generated) {
    std::cout << "generated component\t" << feature.id.value << "\t"
              << component.id.value << "\t" << component.name << "\t"
              << (seed ? seed->name : "-") << "\t";
    if (position) std::cout << position->first;
    if (position && position->second) std::cout << "," << *position->second;
    if (!position) std::cout << "-";
    if (placement) PrintTransform(*placement);
    std::cout << "\n";
  }
}

void PrintMoveCopyBodies(const Feature& feature) {
  if (!feature.move_copy_bodies) return;
  const auto& move = *feature.move_copy_bodies;
  if (move.transform) {
    std::cout << (move.copies ? "copy bodies\t" : "move bodies\t")
              << feature.id.value;
    if (move.copies) std::cout << "\t" << *move.copies;
    PrintTransform(*move.transform);
    std::cout << "\n";
  }
  if (move.inserted_part)
    std::cout << "moved part\t" << feature.id.value << "\t"
              << move.inserted_part->value << "\n";
  PrintSelectedBodies(feature, "moved body", move.bodies);
}

void PrintDeleteBodies(const Feature& feature) {
  if (!feature.delete_bodies) return;
  std::cout << "delete bodies\t" << feature.id.value << "\t"
            << ToString(feature.delete_bodies->mode) << "\n";
  PrintSelectedBodies(feature, "selected body", feature.delete_bodies->bodies);
}

void PrintUsedSketches(const Feature& feature) {
  for (const auto& sketch : feature.sketches)
    std::cout << "uses sketch\t" << feature.id.value << "\t" << sketch.id.value
              << "\t" << ToString(sketch.role) << "\n";
}

std::string PointText(const openswfeat::SketchPoint& point, SketchKind kind) {
  std::string text = NumberText(point.x) + " " + NumberText(point.y);
  if (kind == SketchKind::kSpatial) text += " " + NumberText(point.z);
  return text;
}

// Empty for plane sketches, where all curves have the same normal.
std::string NormalText(const openswfeat::Direction& normal, SketchKind kind) {
  if (kind == SketchKind::kPlane) return {};
  return "\t" + NumberText(normal.x) + " " + NumberText(normal.y) + " " +
         NumberText(normal.z);
}

std::string ArcText(const openswfeat::SketchArc& arc, SketchKind kind) {
  return PointText(arc.start, kind) + "\t" + PointText(arc.end, kind) + "\t" +
         (arc.is_clockwise ? "clockwise" : "counterclockwise") +
         NormalText(arc.normal, kind);
}

// Writes characters that would end the field or the line as escapes.
std::string SingleLine(const std::string& text) {
  std::string result;
  for (const char c : text) {
    if (c == '\t')
      result += "\\t";
    else if (c == '\n')
      result += "\\n";
    else if (c == '\r')
      result += "\\r";
    else if (c == '\\')
      result += "\\\\";
    else
      result += c;
  }
  return result;
}

struct CurveText {
  SketchKind kind;

  std::string operator()(openswfeat::UnreadCurve curve) const {
    return std::string("unread\t") + ToString(curve);
  }
  std::string operator()(const openswfeat::SketchLine& line) const {
    return "line\t" + PointText(line.start, kind) + "\t" +
           PointText(line.end, kind);
  }
  std::string operator()(const openswfeat::SketchCircle& circle) const {
    return "circle\t" + PointText(circle.center, kind) + "\t" +
           NumberText(circle.radius) + NormalText(circle.normal, kind);
  }
  std::string operator()(const openswfeat::SketchArc& arc) const {
    return "arc\t" + PointText(arc.center, kind) + "\t" + ArcText(arc, kind);
  }
  std::string operator()(const openswfeat::SketchEllipse& ellipse) const {
    return "ellipse\t" + PointText(ellipse.center, kind) + "\t" +
           PointText(ellipse.first_axis_end, kind) + "\t" +
           PointText(ellipse.second_axis_end, kind) +
           (ellipse.arc ? "\t" + ArcText(*ellipse.arc, kind) : "");
  }
  std::string operator()(const openswfeat::SketchParabola& parabola) const {
    return "parabola\t" + PointText(parabola.focus, kind) + "\t" +
           PointText(parabola.apex, kind) + "\t" +
           PointText(parabola.start, kind) + "\t" +
           PointText(parabola.end, kind);
  }
  std::string operator()(const openswfeat::SketchConic& conic) const {
    return "conic\t" + PointText(conic.start, kind) + "\t" +
           PointText(conic.end, kind) + "\t" + PointText(conic.vertex, kind) +
           "\t" + NumberText(conic.rho);
  }
  std::string operator()(const openswfeat::SketchSpline& spline) const {
    std::string text = "spline\t" + std::to_string(spline.degree) + "\t";
    for (const double knot : spline.knots) text += NumberText(knot) + " ";
    text.back() = '\t';
    for (const auto& [position, weight] : spline.poles)
      text += PointText(position, kind) + " " + NumberText(weight) + ", ";
    text.resize(text.size() - 2);
    text += "\t";
    for (const auto& point : spline.points)
      text += PointText(point, kind) + ", ";
    text.resize(text.size() - 2);
    return text;
  }
  std::string operator()(const openswfeat::SketchText& text) const {
    std::string result = "text\t" + PointText(text.position, kind) + "\t" +
                         SingleLine(text.text);
    if (!text.format) return result;
    const auto& format = *text.format;
    const auto* length = std::get_if<openswfeat::Length>(&format.height);
    return result + "\t" + SingleLine(format.font) + "\t" +
           (length != nullptr
                ? NumberText(length->metres) + " m"
                : std::to_string(
                      std::get<openswfeat::FontPoints>(format.height).value) +
                      " pt") +
           "\t" + NumberText(format.width_factor) + "\t" +
           NumberText(format.spacing_factor);
  }
};

struct ReferenceText {
  SketchKind kind;

  std::string operator()(openswfeat::UnknownReference) const {
    return "unknown";
  }
  std::string operator()(openswfeat::ExternalReference) const {
    return "external";
  }
  std::string operator()(const openswfeat::SketchPoint& point) const {
    return "point " + PointText(point, kind);
  }
  std::string operator()(const openswfeat::CurveReference& curve) const {
    return "curve " + std::to_string(curve.index);
  }
};

std::string ReferencesText(
    const std::vector<openswfeat::SketchReference>& references,
    SketchKind kind) {
  std::string text;
  for (const auto& reference : references)
    text +=
        (text.empty() ? "" : ", ") + std::visit(ReferenceText{kind}, reference);
  return text;
}

// The last column. It only exists if the state is not the usual one.
std::string StateText(openswfeat::SketchConstraintState state) {
  if (state == openswfeat::SketchConstraintState::kSolved) return "";
  return std::string("\t") + ToString(state);
}

void PrintConstraints(const Feature& feature) {
  if (!feature.sketch->constraints) return;
  const auto& constraints = *feature.sketch->constraints;
  for (const auto& dimension : constraints.dimensions) {
    std::cout << "sketch dimension\t" << feature.id.value << "\t"
              << ToString(dimension.type) << "\t"
              << (dimension.is_driven ? "driven" : "driving") << "\t"
              << ReferencesText(dimension.references, feature.sketch->kind)
              << "\t";
    PrintDimension(dimension.dimension, StateText(dimension.state));
  }
  for (const auto& name : constraints.unreadable_dimensions)
    std::cout << "unreadable sketch dimension\t" << feature.id.value << "\t"
              << name << "\n";
  for (const auto& relation : constraints.relations)
    std::cout << "relation\t" << feature.id.value << "\t"
              << ToString(relation.type) << "\t"
              << ReferencesText(relation.references, feature.sketch->kind)
              << StateText(relation.state) << "\n";
}

void PrintContourSelection(const Feature& feature) {
  const auto& [type, contours] = feature.sketch->selection;
  if (type == openswfeat::ContourSelectionType::kUnknown)
    std::cout << "contours\t" << feature.id.value << "\tunknown\n";
  for (const auto& contour : contours) {
    std::cout << "contour\t" << feature.id.value << "\t";
    for (std::size_t i = 0; i < contour.curves.size(); ++i)
      std::cout << (i > 0 ? " " : "") << contour.curves[i];
    std::cout << "\n";
  }
}

void PrintSketch(const Feature& feature) {
  if (!feature.sketch) return;
  const auto kind = feature.sketch->kind;
  std::cout << (kind == SketchKind::kSpatial ? "3D sketch\t" : "sketch\t")
            << feature.id.value;
  if (const auto& placement = feature.sketch->placement) {
    const auto& [origin, x, y] = *placement;
    std::cout << "\t" << NumberText(origin.x) << " " << NumberText(origin.y)
              << " " << NumberText(origin.z) << "\t" << NumberText(x.x) << " "
              << NumberText(x.y) << " " << NumberText(x.z) << "\t"
              << NumberText(y.x) << " " << NumberText(y.y) << " "
              << NumberText(y.z) << "\n";
  } else {
    std::cout << "\tunknown\n";
  }
  if (const auto& original = feature.sketch->original)
    std::cout << "original sketch\t" << feature.id.value << "\t"
              << original->value << "\n";
  for (const auto& curve : feature.sketch->curves)
    std::cout << "curve\t" << feature.id.value << "\t"
              << (curve.is_construction ? "construction" : "-") << "\t"
              << std::visit(CurveText{kind}, curve.geometry) << "\n";
  for (const auto& point : feature.sketch->points)
    std::cout << "point\t" << feature.id.value << "\t" << PointText(point, kind)
              << "\n";
  PrintContourSelection(feature);
  PrintConstraints(feature);
}

bool ConcernsDimensions(openswfeat::LimitationCode code) {
  using openswfeat::LimitationCode;
  return code == LimitationCode::kDimensionsWithoutFeature ||
         code == LimitationCode::kUnreadableExtrusions ||
         code == LimitationCode::kUnreadableHoles ||
         code == LimitationCode::kIncompleteHoles ||
         code == LimitationCode::kUnreadableThreads ||
         code == LimitationCode::kUnreadableRevolutions ||
         code == LimitationCode::kUnreadableEdges ||
         code == LimitationCode::kIncompleteFillets ||
         code == LimitationCode::kUnreadablePatterns ||
         code == LimitationCode::kIncompletePatterns ||
         code == LimitationCode::kIncompleteComponentPatterns ||
         code == LimitationCode::kIncompleteSheetMetal ||
         code == LimitationCode::kIncompleteShells ||
         code == LimitationCode::kIncompleteScales ||
         code == LimitationCode::kIncompleteHelices ||
         code == LimitationCode::kUnreadablePointCurves ||
         code == LimitationCode::kIncompleteWraps ||
         code == LimitationCode::kIncompleteFormTools ||
         code == LimitationCode::kIncompleteSweeps ||
         code == LimitationCode::kIncompleteSimpleHoles ||
         code == LimitationCode::kIncompleteBodyOperations ||
         code == LimitationCode::kUnreadableBodies ||
         code == LimitationCode::kUnreadableAffectedComponents ||
         code == LimitationCode::kUnreadableChangedComponents ||
         code == LimitationCode::kUnreadableReferenceGeometry ||
         code == LimitationCode::kUnreadableParents ||
         code == LimitationCode::kUnknownFeatureSketches ||
         code == LimitationCode::kUnreadableEquations ||
         code == LimitationCode::kUnreadableSharedDimensions;
}

bool IsRequested(openswfeat::LimitationCode code,
                 const swx_features::Options& options) {
  if (code == openswfeat::LimitationCode::kUnreadableSketches ||
      code == openswfeat::LimitationCode::kUnreadableSketchConstraints ||
      code == openswfeat::LimitationCode::kSketchesWithoutGeometry)
    return options.sketches;
  return options.dimensions || !ConcernsDimensions(code);
}

void PrintFeatures(const std::vector<Feature>& features,
                   const swx_features::Options& options) {
  for (const auto& feature : features) {
    std::cout << "feature\t" << feature.id.value << "\t" << feature.name << "\t"
              << ClassText(feature) << "\t" << ToString(feature.suppression)
              << "\t" << ToString(feature.suppression_source) << "\t"
              << (feature.rolled_back ? "rolled back" : "-") << "\n";
    if (options.sketches) PrintSketch(feature);
    if (!options.dimensions) continue;
    PrintExtrusion(feature);
    PrintHole(feature);
    PrintSimpleHole(feature);
    PrintThread(feature);
    PrintRevolution(feature);
    if (feature.replaced_edges) PrintEdges(feature, *feature.replaced_edges);
    PrintFillet(feature);
    PrintChamfer(feature);
    PrintBodies(feature);
    PrintAffectedComponents(feature);
    PrintReferenceGeometry(feature);
    PrintParents(feature);
    PrintRepeatedFeatures(feature);
    PrintLinearPattern(feature);
    PrintCircularPattern(feature);
    PrintSketchPattern(feature);
    PrintFillPattern(feature);
    PrintMirror(feature);
    PrintRepeatedComponents(feature);
    PrintSheetMetal(feature);
    PrintShell(feature);
    PrintScale(feature);
    PrintHelix(feature);
    PrintPointCurve(feature);
    PrintWrap(feature);
    PrintFormTool(feature);
    PrintSweep(feature);
    PrintLoft(feature);
    PrintCombineBodies(feature);
    PrintMoveCopyBodies(feature);
    PrintDeleteBodies(feature);
    PrintUsedSketches(feature);
    PrintDimensions(feature);
  }
}

std::string_view StepText(const openswfeat::FaceStep& step,
                          const std::vector<Feature>& features) {
  if (step.in_source_part) return "(source part)";
  return step.feature_index
             ? std::string_view(features[*step.feature_index].name)
             : "?";
}

// Prints a line for each list of a face, with its features from the one that
// SolidWorks shows to the one that made the original face.
void PrintFace(const swx_features::PartFace& face,
               const std::vector<Feature>& features) {
  if (face.histories.empty()) std::cout << "face\t" << face.node << "\n";
  for (const auto& history : face.histories) {
    std::cout << "face\t" << face.node;
    for (const auto& step : history.steps)
      std::cout << "\t" << step.feature_id.value << " "
                << StepText(step, features);
    if (history.status != openswfeat::FaceHistoryStatus::kComplete)
      std::cout << "\t... " << ToString(history.status);
    std::cout << "\n";
  }
}

// Returns the message of an error.
std::optional<std::string> PrintFaces(
    const openswx::ContainerInspection& inspection,
    const std::string& configuration, const std::vector<Feature>& features) {
  const auto faces =
      swx_features::ReadFaces(inspection, configuration, features);
  if (!faces.ok()) return faces.error();
  for (const auto& face : faces.value()) PrintFace(face, features);
  return std::nullopt;
}

void PrintEquations(const openswfeat::Equations& equations) {
  if (!equations.linked_file.empty())
    std::cout << "equation file\t" << equations.linked_file << "\n";
  for (const auto& equation : equations.equations) {
    std::cout << "equation\t" << ToString(equation.state) << "\t"
              << (equation.target ? ToString(equation.target->kind) : "comment")
              << "\t" << equation.text;
    if (equation.value)
      std::cout << "\t" << std::visit(ValueText{}, *equation.value);
    std::cout << "\n";
  }
}

void PrintLimitation(const openswfeat::Limitation& limitation) {
  std::cout << "limitation\t" << ToString(limitation.code) << "\t";
  if (limitation.configuration_index)
    std::cout << *limitation.configuration_index;
  else
    std::cout << "-";
  std::cout << "\n";
}

// Returns the message of an error.
std::optional<std::string> PrintPart(const std::filesystem::path& path,
                                     const swx_features::Options& options) {
  const auto inspection = openswx::InspectContainer(path);
  if (!inspection.ok()) return inspection.error();
  const auto tree = openswfeat::ReadFeatureTree(inspection.value());
  if (!tree.ok()) return tree.error();
  std::cout << "file\t" << path.string() << "\n";
  for (const auto& limitation : tree.value().limitations)
    if (IsRequested(limitation.code, options)) PrintLimitation(limitation);
  for (const auto& configuration : tree.value().configurations) {
    std::cout << "configuration\t" << configuration.index << "\t"
              << configuration.configuration << "\t"
              << (configuration.features ? "features" : "no features") << "\n";
    if (options.dimensions)
      for (const auto& dimension : configuration.shared_dimensions) {
        std::cout << "shared dimension\t";
        PrintDimension(dimension);
      }
    if (options.dimensions && configuration.equations)
      PrintEquations(*configuration.equations);
    if (configuration.features) {
      PrintFeatures(*configuration.features, options);
      if (!options.faces) continue;
      if (auto error =
              PrintFaces(inspection.value(), configuration.configuration,
                         *configuration.features))
        return error;
    } else if (configuration.states) {
      for (const auto& state : *configuration.states)
        std::cout << "object\t" << state.id.value << "\t"
                  << ToString(state.suppression) << "\n";
    }
  }
  return std::nullopt;
}

openswx::Result<openswx::Document> ReadDocument(
    const std::filesystem::path& path) {
  using Return = openswx::Result<openswx::Document>;
  const auto document = openswx::SwxDocument::Open(path);
  return document.ok() ? Return::Ok(document.value().doc())
                       : Return::Err(document.error());
}

// Reads a part and reports its errors, which are in the JSON as well.
swx_features::Json ReadPart(const std::filesystem::path& path,
                            bool& has_error) {
  const auto fail = [&](const std::string& message) {
    PrintError(path, message);
    has_error = true;
    return swx_features::ErrorToJson(path.string(), message);
  };
  const auto inspection = openswx::InspectContainer(path);
  if (!inspection.ok()) return fail(inspection.error());
  const auto tree = openswfeat::ReadFeatureTree(inspection.value());
  if (!tree.ok()) return fail(tree.error());
  std::vector<swx_features::ConfigurationFaces> faces;
  for (const auto& configuration : tree.value().configurations) {
    auto& entry = faces.emplace_back();
    if (!configuration.features) continue;
    entry =
        swx_features::ReadFaces(inspection.value(), configuration.configuration,
                                *configuration.features);
    if (entry->ok()) continue;
    PrintError(path, entry->error());
    has_error = true;
  }
  const auto document = ReadDocument(path);
  if (!document.ok()) {
    PrintError(path, document.error());
    has_error = true;
  }
  return swx_features::PartToJson(path.string(), tree.value(), document, faces);
}

// Returns the exit code.
int PrintJson(const std::vector<std::filesystem::path>& paths) {
  bool has_error = false;
  std::vector<swx_features::Json> files;
  for (const auto& path : paths) files.push_back(ReadPart(path, has_error));
  std::cout << swx_features::PrettyPrint(
      swx_features::DocumentToJson(std::move(files)));
  return has_error ? kError : 0;
}

std::optional<std::string_view> ReadVariable(const char* name) {
  const char* value = std::getenv(name);
  if (value == nullptr) return std::nullopt;
  return value;
}

}  // namespace

int main(int argc, char* argv[]) {
  const std::vector<std::string_view> arguments(argv + 1, argv + argc);
  const auto options = swx_features::ParseOptions(
      arguments, {ReadVariable(swx_features::kFacesVariable),
                  ReadVariable(swx_features::kDimensionsVariable),
                  ReadVariable(swx_features::kSketchesVariable),
                  ReadVariable(swx_features::kJsonVariable)});
  if (!options.ok()) {
    std::cerr << "Error: " << options.error() << "\n";
    PrintUsage(std::cerr);
    return kUsage;
  }
  if (options.value().help) {
    PrintUsage(std::cout);
    return 0;
  }
  if (options.value().json) return PrintJson(options.value().files);
  int result = 0;
  for (const auto& path : options.value().files)
    if (const auto error = PrintPart(path, options.value())) {
      PrintError(path, *error);
      result = kError;
    }
  return result;
}
