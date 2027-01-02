// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "feature_json.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string_view>
#include <utility>
#include <variant>

namespace swx_features {
namespace {

using openswfeat::Feature;
using openswfeat::SketchKind;

constexpr int kFormatVersion = 1;

// The templates below need the declarations.
Json ToJson(const openswfeat::Point& p);
Json ToJson(const openswfeat::FormToolDisplay& display);
Json ToJson(const openswfeat::FormToolSettings& settings);
Json ToJson(const openswfeat::Tolerance& tolerance);
Json ToJson(const openswfeat::Dimension& dimension);
Json ToJson(const openswfeat::LimitReference& reference);
Json ToJson(const openswfeat::RevolutionAxis& axis);
Json ToJson(const openswfeat::FaceStep& step);
Json ToJson(const openswfeat::Edge& edge);
Json ToJson(const openswfeat::RippedEdge& ripped);
Json ToJson(const openswfeat::CornerTrim& trim);
Json ToJson(const openswfeat::ParentReference& parent);
Json ToJson(const openswfeat::LoftEnd& end);
Json ToJson(const openswfeat::EdgeSelection& selection);
Json ToJson(const openswfeat::FilletRadius& radius);
Json ToJson(const openswfeat::FilletVertex& vertex);
Json ToJson(const openswfeat::FilletControlPoint& point);
Json ToJson(const openswfeat::ChamferSelection& selected);
Json ToJson(const openswfeat::SkippedInstance& instance);
Json ToJson(const openswfeat::LinearDirection& direction);
Json ToJson(const openswfeat::CircularDirection& direction);
Json ToJson(const openswfeat::Direction& direction);
Json ToJson(const openswfeat::Counterbore& counterbore);
Json ToJson(const openswfeat::Countersink& countersink);
Json ToJson(const openswfeat::Counterdrill& counterdrill);
Json ToJson(const openswfeat::HoleThread& thread);
Json ToJson(const openswfeat::HeadClearance& clearance);
Json ToJson(const openswfeat::HoleDimensions& dimensions);
Json ToJson(double number) { return number; }
Json ToJson(const openswfeat::SketchPlacement& placement);
Json ToJson(const Feature& feature);
Json ToJson(const openswfeat::ObjectState& state);
Json ToJson(const openswfeat::UsedSketch& sketch);
Json ToJson(const openswfeat::SelectedContour& contour);
Json ToJson(const openswfeat::ThreadPlacement& placement);
Json ToJson(const openswfeat::BendAllowance& allowance);
Json ToJson(const openswfeat::BendRelief& relief);
Json ToJson(const openswfeat::UsedBend& bend);
Json ToJson(const openswfeat::ShellWall& wall);
Json ToJson(const openswfeat::BodyReference& body);
Json ToJson(const openswfeat::BodyTransform& transform);
Json ToJson(const openswfeat::ComponentReference& component);
Json ToJson(const openswfeat::AffectedComponent& component);
Json ToJson(const openswfeat::ChangedComponent& component);
Json ToJson(const openswfeat::PatternPosition& position);
Json ToJson(const openswfeat::GeneratedComponent& generated);
Json ToJson(const openswfeat::ComponentMirror& mirror);
Json ToJson(const openswfeat::SurfaceOffset& offset);
Json ToJson(const openswfeat::ExtrusionDirection& direction);
Json ToJson(const openswfeat::EquationSymbol& symbol);
Json ToJson(const openswfeat::Equation& equation);
Json ToJson(const openswfeat::Equations& equations);

template <typename T>
Json ListToJson(const std::vector<T>& values) {
  Json list = Json::array();
  for (const auto& value : values) list.push_back(ToJson(value));
  return list;
}

template <typename T>
Json OptionalToJson(const std::optional<T>& value) {
  return value ? ToJson(*value) : Json(nullptr);
}

template <typename T>
Json NameToJson(const std::optional<T>& value) {
  return value ? Json(ToString(*value)) : Json(nullptr);
}

Json NamesToJson(const std::vector<std::string>& names) {
  Json list = Json::array();
  for (const auto& name : names) list.push_back(name);
  return list;
}

Json FlagToJson(const std::optional<bool>& flag) {
  return flag ? Json(*flag) : Json(nullptr);
}

Json Vector(double x, double y, double z) { return Json::array({x, y, z}); }

Json ToJson(const openswfeat::Point& p) { return Vector(p.x, p.y, p.z); }

Json ToJson(const openswfeat::UsedSketch& sketch) {
  return {{"id", sketch.id.value}, {"role", ToString(sketch.role)}};
}

Json ToJson(const openswfeat::Direction& d) { return Vector(d.x, d.y, d.z); }

struct ValueToJson {
  Json operator()(const openswfeat::Length& value) const {
    return {{"value", value.metres}, {"unit", "m"}};
  }
  Json operator()(const openswfeat::Angle& value) const {
    return {{"value", value.radians}, {"unit", "rad"}};
  }
  Json operator()(const openswfeat::Count& value) const {
    return {{"value", value.value}, {"unit", "count"}};
  }
  Json operator()(const openswfeat::Factor& value) const {
    return {{"value", value.value}, {"unit", "factor"}};
  }
};

// As in ISO 8601, in UTC.
std::string TimeText(std::chrono::sys_seconds time) {
  const auto day = std::chrono::floor<std::chrono::days>(time);
  const std::chrono::year_month_day date(day);
  const std::chrono::hh_mm_ss clock(time - day);
  constexpr std::size_t kMaxSize = 64;
  std::array<char, kMaxSize> text{};
  std::snprintf(text.data(), text.size(), "%04d-%02u-%02uT%02d:%02d:%02dZ",
                static_cast<int>(date.year()),
                static_cast<unsigned>(date.month()),
                static_cast<unsigned>(date.day()),
                static_cast<int>(clock.hours().count()),
                static_cast<int>(clock.minutes().count()),
                static_cast<int>(clock.seconds().count()));
  return text.data();
}

Json ToJson(const openswfeat::FaceStep& step) {
  return {{"feature", step.feature_id.value},
          {"time", TimeText(step.time)},
          {"kind", step.kind},
          {"numbers", step.numbers}};
}

Json ToJson(const openswfeat::Tolerance& tolerance) {
  return {{"type", ToString(tolerance.type)},
          {"upper", tolerance.upper},
          {"lower", tolerance.lower},
          {"hole_fit", tolerance.hole_fit},
          {"shaft_fit", tolerance.shaft_fit}};
}

Json ToJson(const openswfeat::Dimension& dimension) {
  Json json{{"name", dimension.name}};
  json.update(std::visit(ValueToJson{}, dimension.value));
  json["form"] = ToString(dimension.form);
  json["tolerance"] = OptionalToJson(dimension.tolerance);
  return json;
}

Json ToJson(const openswfeat::LimitReference& reference) {
  Json json;
  json["feature"] =
      reference.feature_id ? Json(reference.feature_id->value) : Json(nullptr);
  json["point"] = OptionalToJson(reference.point);
  json["face"] =
      reference.face.empty() ? Json(nullptr) : ListToJson(reference.face);
  return json;
}

template <typename T>
Json NumberToJson(const std::optional<T>& number) {
  return number ? Json(*number) : Json(nullptr);
}

Json ToJson(const openswfeat::Draft& draft) {
  return {{"type", ToString(draft.type)}, {"angle", NumberToJson(draft.angle)}};
}

Json ToJson(const openswfeat::ThinWall& wall) {
  return {{"type", ToString(wall.type)},
          {"thickness", NumberToJson(wall.thickness)},
          {"second_thickness", NumberToJson(wall.second_thickness)},
          {"cap_thickness", NumberToJson(wall.cap_thickness)}};
}

Json ToJson(const openswfeat::RevolutionAxis& axis) {
  return {{"origin", ToJson(axis.origin)},
          {"direction", ToJson(axis.direction)},
          {"feature",
           axis.feature_id ? Json(axis.feature_id->value) : Json(nullptr)}};
}

Json ToJson(const openswfeat::SurfaceOffset& offset) {
  return {{"reversed", offset.is_reversed},
          {"translates_surface", offset.translates_surface}};
}

Json ToJson(const openswfeat::ExtrusionDirection& direction) {
  return {{"reference", OptionalToJson(direction.reference)}};
}

Json ToJson(const openswfeat::Extrusion& extrusion) {
  return {
      {"start", ToString(extrusion.start)},
      {"start_offset_reversed", FlagToJson(extrusion.is_start_offset_reversed)},
      {"start_reference", OptionalToJson(extrusion.start_reference)},
      {"end", ToString(extrusion.end)},
      {"end_reference", OptionalToJson(extrusion.end_reference)},
      {"end_offset", OptionalToJson(extrusion.end_offset)},
      {"second_end", NameToJson(extrusion.second_end)},
      {"second_end_reference", OptionalToJson(extrusion.second_end_reference)},
      {"direction", OptionalToJson(extrusion.direction)},
      {"reversed", extrusion.is_reversed},
      {"cuts_outside", extrusion.cuts_outside},
      {"merges_result", FlagToJson(extrusion.merges_result)},
      {"draft", ToJson(extrusion.draft)},
      {"second_draft", ToJson(extrusion.second_draft)},
      {"thin_wall", ToJson(extrusion.wall)}};
}

Json ToJson(const openswfeat::Counterbore& counterbore) {
  return {{"diameter", counterbore.diameter}, {"depth", counterbore.depth}};
}

Json ToJson(const openswfeat::Countersink& countersink) {
  return {{"diameter", countersink.diameter}, {"angle", countersink.angle}};
}

Json ToJson(const openswfeat::Counterdrill& counterdrill) {
  return {{"diameter", counterdrill.diameter},
          {"depth", counterdrill.depth},
          {"angle", counterdrill.angle}};
}

Json ToJson(const openswfeat::HoleThread& thread) {
  return {{"diameter", thread.diameter},
          {"depth", thread.depth},
          {"taper_angle", OptionalToJson(thread.taper_angle)}};
}

Json ToJson(const openswfeat::HeadClearance& clearance) {
  return {{"length", clearance.length}, {"included", clearance.is_included}};
}

Json ToJson(const openswfeat::HoleDimensions& dimensions) {
  return {{"diameter", dimensions.diameter},
          {"depth", OptionalToJson(dimensions.depth)},
          {"drill_angle", OptionalToJson(dimensions.drill_angle)},
          {"counterbore", OptionalToJson(dimensions.counterbore)},
          {"counterdrill", OptionalToJson(dimensions.counterdrill)},
          {"near_countersink", OptionalToJson(dimensions.near_countersink)},
          {"middle_countersink", OptionalToJson(dimensions.middle_countersink)},
          {"far_countersink", OptionalToJson(dimensions.far_countersink)},
          {"thread", OptionalToJson(dimensions.thread)},
          {"head_clearance", OptionalToJson(dimensions.head_clearance)},
          {"slot_length", OptionalToJson(dimensions.slot_length)}};
}

Json ToJson(const openswfeat::Hole& hole) {
  return {{"type", ToString(hole.type)},
          {"standard", hole.standard},
          {"fastener", hole.fastener},
          {"size", hole.size},
          {"dimensions", OptionalToJson(hole.dimensions)},
          {"start", OptionalToJson(hole.start)},
          {"end", ToString(hole.end)},
          {"end_reference", OptionalToJson(hole.end_reference)}};
}

Json ToJson(const openswfeat::SimpleHole& hole) {
  return {{"diameter", NumberToJson(hole.diameter)},
          {"end", ToString(hole.end)},
          {"depth", NumberToJson(hole.depth)},
          {"end_reference", OptionalToJson(hole.end_reference)},
          {"offset_distance", NumberToJson(hole.offset_distance)},
          {"offset", OptionalToJson(hole.offset)},
          {"reversed", hole.is_reversed},
          {"draft", ToJson(hole.draft)}};
}

Json ToJson(const openswfeat::ThreadPlacement& placement) {
  return {{"start", ToJson(placement.start)},
          {"direction", ToJson(placement.direction)}};
}

Json ToJson(const openswfeat::Thread& thread) {
  const auto pitch = ThreadPitch(thread);
  return {{"side", ToString(thread.side)},
          {"end", ToString(thread.end)},
          {"major_diameter", thread.major_diameter},
          {"minor_diameter", thread.minor_diameter},
          {"length", thread.length},
          {"pitch", pitch ? Json(*pitch) : Json(nullptr)},
          {"designation", ThreadDesignation(thread)},
          {"standard", thread.standard},
          {"type", thread.type},
          {"size", thread.size},
          {"callout", thread.callout},
          {"original",
           thread.original ? Json(thread.original->id.value) : Json(nullptr)},
          {"placements", ListToJson(thread.placements)}};
}

Json ToJson(const openswfeat::Revolution& revolution) {
  return {{"end", ToString(revolution.end)},
          {"end_reference", OptionalToJson(revolution.end_reference)},
          {"second_end", NameToJson(revolution.second_end)},
          {"reversed", FlagToJson(revolution.is_reversed)},
          {"axis", OptionalToJson(revolution.axis)},
          {"merges_result", FlagToJson(revolution.merges_result)},
          {"thin_wall", ToJson(revolution.wall)}};
}

Json ToJson(const openswfeat::Edge& edge) {
  return {{"faces",
           {{{"face", ListToJson(edge.first_face)}},
            {{"face", ListToJson(edge.second_face)}}}}};
}

// Has the same members for all types.
Json ToJson(const openswfeat::ParentReference& parent) {
  Json json{
      {"type", ToString(parent.type)},
      {"feature",
       parent.feature_id ? Json(parent.feature_id->value) : Json(nullptr)},
      {"face", parent.face.empty() ? Json(nullptr) : ListToJson(parent.face)},
      {"edge", OptionalToJson(parent.edge)},
      {"point", OptionalToJson(parent.point)}};
  if (!parent.component.empty()) {
    json["component"] = ListToJson(parent.component);
    json["feature_in_component"] = parent.is_feature_in_component;
  }
  return json;
}

Json ToJson(const openswfeat::ReplacedEdges& replaced) {
  return {{"edges", ListToJson(replaced.edges)},
          {"unreadable", replaced.unreadable}};
}

Json ToJson(const openswfeat::RippedEdge& ripped) {
  Json json = ToJson(ripped.edge);
  json["direction"] = ToString(ripped.direction);
  return json;
}

Json ToJson(const openswfeat::Rip& rip) {
  return {{"gap", rip.gap},
          {"edges", ListToJson(rip.edges)},
          {"unreadable", rip.unreadable}};
}

Json ToJson(const openswfeat::EdgeSelection& selection) {
  return {{"edge", NumberToJson(selection.edge)},
          {"face", OptionalToJson(selection.face)}};
}

Json ToJson(const openswfeat::FilletSize& size) {
  return {{"radius", size.radius},
          {"second_radius", NumberToJson(size.second_radius)},
          {"conic", NumberToJson(size.conic)}};
}

Json ToJson(const openswfeat::FilletRadius& radius) {
  auto json = ToJson(radius.size);
  json["selection"] = OptionalToJson(radius.selection);
  return json;
}

Json ToJson(const openswfeat::FilletVertex& vertex) {
  auto json = ToJson(vertex.size);
  json["point"] = ToJson(vertex.point);
  return json;
}

Json ToJson(const openswfeat::FilletControlPoint& point) {
  auto json = ToJson(point.size);
  json["selection"] = ToJson(point.selection);
  json["start"] = ToJson(point.start);
  json["position"] = point.position;
  return json;
}

Json ToJson(const openswfeat::Fillet& fillet) {
  Json face_sets = Json::array();
  for (const auto& set : fillet.face_sets) face_sets.push_back(ListToJson(set));
  return {{"type", ToString(fillet.type)},
          {"profile", ToString(fillet.profile)},
          {"propagates", FlagToJson(fillet.propagates)},
          {"radii", ListToJson(fillet.radii)},
          {"vertices", ListToJson(fillet.vertices)},
          {"control_points", ListToJson(fillet.control_points)},
          {"face_sets", std::move(face_sets)}};
}

Json ToJson(const openswfeat::SkippedInstance& instance) {
  return {{"first", instance.first}, {"second", NumberToJson(instance.second)}};
}

void AddOptions(const openswfeat::PatternOptions& options, Json& json) {
  json["copies_geometry"] = FlagToJson(options.copies_geometry);
  json["skipped"] =
      options.skipped ? ListToJson(*options.skipped) : Json(nullptr);
}

Json ToJson(const openswfeat::LinearDirection& direction) {
  return {{"direction", OptionalToJson(direction.direction)},
          {"reversed", direction.is_reversed},
          {"reference", ToJson(direction.reference)},
          {"count", NumberToJson(direction.count)},
          {"spacing", NumberToJson(direction.spacing)},
          {"extent", ToString(direction.extent)},
          {"end_reference", OptionalToJson(direction.end_reference)},
          {"end_offset", NumberToJson(direction.end_offset)}};
}

Json ToJson(const openswfeat::LinearPattern& pattern) {
  Json json{{"first", ToJson(pattern.first)},
            {"second", OptionalToJson(pattern.second)},
            {"second_repeats_only_seed", pattern.second_repeats_only_seed}};
  AddOptions(pattern.options, json);
  return json;
}

Json ToJson(const openswfeat::CircularDirection& direction) {
  return {{"spacing", ToString(direction.spacing)},
          {"count", NumberToJson(direction.count)},
          {"angle", NumberToJson(direction.angle)}};
}

Json ToJson(const openswfeat::CircularPattern& pattern) {
  Json json{{"origin", ToJson(pattern.origin)},
            {"axis", ToJson(pattern.axis)},
            {"reversed", pattern.is_reversed},
            {"reference", ToJson(pattern.reference)},
            {"first", ToJson(pattern.first)},
            {"second", OptionalToJson(pattern.second)},
            {"symmetric", pattern.is_symmetric}};
  AddOptions(pattern.options, json);
  return json;
}

Json ToJson(const openswfeat::SketchPattern& pattern) {
  Json json{{"base", ToString(pattern.base)},
            {"base_point", ToJson(pattern.base_point)}};
  AddOptions(pattern.options, json);
  return json;
}

Json ToJson(const openswfeat::FillPattern& pattern) {
  return {{"layout", ToString(pattern.layout)},
          {"direction", ToJson(pattern.direction)},
          {"boundaries", ListToJson(pattern.boundaries)},
          {"margin", OptionalToJson(pattern.margin)},
          {"spacing", OptionalToJson(pattern.spacing)},
          {"stagger_angle", OptionalToJson(pattern.stagger_angle)},
          {"loop_spacing", OptionalToJson(pattern.loop_spacing)},
          {"copies_geometry", OptionalToJson(pattern.copies_geometry)},
          {"instances",
           pattern.instances ? ListToJson(*pattern.instances) : Json(nullptr)}};
}

Json ToJson(const openswfeat::Mirror& mirror) {
  return {{"kind", ToString(mirror.kind)},
          {"origin", ToJson(mirror.origin)},
          {"normal", ToJson(mirror.normal)},
          {"plane", ToJson(mirror.plane)},
          {"merges_bodies", FlagToJson(mirror.merges_bodies)},
          {"copies_geometry", FlagToJson(mirror.copies_geometry)}};
}

Json ToJson(const openswfeat::ComponentReference& component) {
  return {{"id", component.id.value}, {"name", component.name}};
}

Json ToJson(const openswfeat::PatternPosition& position) {
  return {{"first", position.first}, {"second", NumberToJson(position.second)}};
}

Json ToJson(const openswfeat::GeneratedComponent& generated) {
  return {{"component", ToJson(generated.component)},
          {"seed", OptionalToJson(generated.seed)},
          {"position", OptionalToJson(generated.position)},
          {"transform", OptionalToJson(generated.placement)}};
}

Json ToJson(const openswfeat::ComponentMirror& mirror) {
  Json orientations = Json::array();
  for (const auto& orientation : mirror.orientations)
    orientations.push_back(orientation ? Json(ToString(*orientation))
                                       : Json(nullptr));
  return {{"orientations", std::move(orientations)},
          {"center",
           mirror.center ? Json(ToString(*mirror.center)) : Json(nullptr)}};
}

Json ToJson(const openswfeat::RepeatedComponents& repeated) {
  Json patterns = Json::array();
  for (const auto& pattern : repeated.seed_patterns)
    patterns.push_back(pattern.value);
  return {{"seeds", ListToJson(repeated.seeds)},
          {"seed_patterns", std::move(patterns)},
          {"unreadable", repeated.unreadable},
          {"generated", ListToJson(repeated.generated)},
          {"mirror", OptionalToJson(repeated.mirror)}};
}

Json ToJson(const openswfeat::BendAllowance& allowance) {
  return {{"type", ToString(allowance.type)},
          {"value", NumberToJson(allowance.value)}};
}

Json ToJson(const openswfeat::BendRelief& relief) {
  return {{"type", ToString(relief.type)},
          {"ratio", NumberToJson(relief.ratio)},
          {"width", NumberToJson(relief.width)},
          {"depth", NumberToJson(relief.depth)},
          {"extends_sheet", FlagToJson(relief.extends_sheet)}};
}

Json ToJson(const openswfeat::SheetMetalParameters& parameters) {
  return {{"bend_radius", NumberToJson(parameters.bend_radius)},
          {"thickness", NumberToJson(parameters.thickness)},
          {"allowance", OptionalToJson(parameters.allowance)},
          {"relief", OptionalToJson(parameters.relief)},
          {"relief_use", ToString(parameters.relief_use)}};
}

Json ToJson(const openswfeat::BendOverrides& overrides) {
  return {{"radius", NumberToJson(overrides.radius)},
          {"allowance", OptionalToJson(overrides.allowance)},
          {"relief", OptionalToJson(overrides.relief)}};
}

Json ToJson(const openswfeat::EdgeFlange& flange) {
  return {{"edges", ToJson(flange.edges)},
          {"angle", flange.angle},
          {"end", ToString(flange.end)},
          {"end_reference", OptionalToJson(flange.end_reference)},
          {"length", NumberToJson(flange.length)},
          {"length_reversed", flange.is_length_reversed},
          {"length_start", ToString(flange.length_start)},
          {"position", ToString(flange.position)},
          {"position_offset", NumberToJson(flange.position_offset)},
          {"trims_side_bends", flange.trims_side_bends},
          {"gap", NumberToJson(flange.gap)},
          {"overrides", ToJson(flange.overrides)}};
}

Json ToJson(const openswfeat::MiteredFlange& flange) {
  return {{"edges", ToJson(flange.edges)},
          {"position", ToString(flange.position)},
          {"gap", flange.gap},
          {"start_offset", flange.start_offset},
          {"end_offset", flange.end_offset},
          {"trims_side_bends", flange.trims_side_bends},
          {"overrides", ToJson(flange.overrides)}};
}

Json ToJson(const openswfeat::Hem& hem) {
  return {{"type", ToString(hem.type)},
          {"position", ToString(hem.position)},
          {"reversed", hem.is_reversed},
          {"edges", ToJson(hem.edges)},
          {"length", NumberToJson(hem.length)},
          {"gap", NumberToJson(hem.gap)},
          {"angle", NumberToJson(hem.angle)},
          {"radius", NumberToJson(hem.radius)},
          {"miter_gap", NumberToJson(hem.miter_gap)},
          {"overrides", ToJson(hem.overrides)}};
}

Json ToJson(const openswfeat::SketchedBend& bend) {
  return {{"angle", bend.angle},
          {"position", ToString(bend.position)},
          {"reversed", bend.is_reversed},
          {"fixed_face", ToJson(bend.fixed_face)},
          {"fixed_point", ToJson(bend.fixed_point)},
          {"overrides", ToJson(bend.overrides)}};
}

Json ToJson(const openswfeat::UsedBend& bend) { return bend.id.value; }

Json ToJson(const openswfeat::BendStates& states) {
  return {{"fixed_face", ToJson(states.fixed_face)},
          {"bends", ListToJson(states.bends)},
          {"unreadable", states.unreadable}};
}

Json ToJson(const openswfeat::FlatPattern& pattern) {
  return {{"fixed_face", ToJson(pattern.fixed_face)}};
}

Json ToJson(const openswfeat::ClosedCorner& corner) {
  return {{"type", ToString(corner.type)},
          {"gap", corner.gap},
          {"ratio", corner.ratio},
          {"opens_bend_region", corner.opens_bend_region
                                    ? Json(*corner.opens_bend_region)
                                    : Json(nullptr)},
          {"extended_faces", ListToJson(corner.extended_faces)},
          {"matched_faces", ListToJson(corner.matched_faces)}};
}

Json ToJson(const openswfeat::CornerTrim& trim) {
  return {{"only_internal", trim.only_internal},
          {"relief", ToString(trim.relief)},
          {"relief_size", trim.relief_size},
          {"corners", ListToJson(trim.corners)}};
}

Json ToJson(const openswfeat::CornerBreak& corners) {
  return {{"type", corners.type ? Json(ToString(*corners.type)) : Json()},
          {"size", corners.size},
          {"entities", ListToJson(corners.entities)},
          {"trim", OptionalToJson(corners.trim)}};
}

Json ToJson(const openswfeat::CrossBreak& cross) {
  return {{"angle", cross.angle},
          {"radius", cross.radius},
          {"is_reversed", cross.is_reversed},
          {"face", ToJson(cross.face)}};
}

Json ToJson(const openswfeat::FormToolDisplay& display) {
  return {{"punch", display.punch},
          {"profile", display.profile},
          {"center", display.center}};
}

Json ToJson(const openswfeat::FormToolSettings& settings) {
  return {
      {"configuration", settings.configuration},
      {"angle", settings.angle},
      {"pick_point", ToJson(settings.pick_point)},
      {"display", OptionalToJson(settings.display)},
      {"is_linked", settings.is_linked ? Json(*settings.is_linked) : Json()}};
}

Json ToJson(const openswfeat::FormTool& tool) {
  return {{"file_name", tool.file_name},
          {"settings", OptionalToJson(tool.settings)}};
}

Json ToJson(const openswfeat::Wrap& wrap) {
  return {{"type", ToString(wrap.type)},
          {"thickness", wrap.thickness},
          {"is_reversed", wrap.is_reversed ? Json(*wrap.is_reversed) : Json()},
          {"method", wrap.method ? Json(ToString(*wrap.method)) : Json()},
          {"faces", ListToJson(wrap.faces)},
          {"pull_direction", OptionalToJson(wrap.pull_direction)}};
}

Json ToJson(const openswfeat::ShellWall& wall) {
  return {{"face", ToJson(wall.face)}, {"thickness", wall.thickness}};
}

// Null if the value was not read for certain.
template <typename Enum>
Json KnownToJson(Enum value) {
  return value == Enum::kUnknown ? Json(nullptr) : Json(ToString(value));
}

Json ToJson(const openswfeat::Sweep& sweep) {
  return {
      {"orientation", KnownToJson(sweep.orientation)},
      {"twist_angle", NumberToJson(sweep.twist_angle)},
      {"twist_reversed", sweep.is_twist_reversed},
      {"path_alignment", KnownToJson(sweep.path_alignment)},
      {"direction", KnownToJson(sweep.direction)},
      {"circular_profile", sweep.has_circular_profile},
      {"circular_profile_diameter",
       NumberToJson(sweep.circular_profile_diameter)},
      {"path_edge", OptionalToJson(sweep.path_edge)},
      {"propagates_along_tangent_edges", sweep.propagates_along_tangent_edges},
      {"aligns_with_end_faces", sweep.aligns_with_end_faces},
      {"keeps_tangency", sweep.keeps_tangency},
      {"advanced_smoothing", sweep.uses_advanced_smoothing},
      {"merges_smooth_faces", sweep.merges_smooth_faces},
      {"start_tangency", KnownToJson(sweep.start_tangency)},
      {"end_tangency", KnownToJson(sweep.end_tangency)},
      {"merges_result", sweep.merges_result},
      {"thin_wall", ToJson(sweep.wall)}};
}

Json ToJson(const openswfeat::LoftEnd& end) {
  return {{"tangency", KnownToJson(end.tangency)},
          {"length", end.length},
          {"reversed", end.is_reversed}};
}

Json ToJson(const openswfeat::Loft& loft) {
  return {{"start", OptionalToJson(loft.start)},
          {"end", OptionalToJson(loft.end)},
          {"guide_influence", ToString(loft.guide_influence)},
          {"closed", loft.is_closed},
          {"keeps_tangency", loft.keeps_tangency},
          {"advanced_smoothing", loft.uses_advanced_smoothing},
          {"merges_result", loft.merges_result},
          {"thin_wall", ToJson(loft.wall)}};
}

Json ToJson(const openswfeat::PointCurve& curve) {
  return {{"points", ListToJson(curve.points)},
          {"coordinate_system", curve.coordinate_system
                                    ? Json(curve.coordinate_system->value)
                                    : Json(nullptr)}};
}

Json ToJson(const openswfeat::Helix& helix) {
  return {{"definition", ToString(helix.definition)},
          {"height", NumberToJson(helix.height)},
          {"pitch", helix.pitch},
          {"revolutions", helix.revolutions},
          {"start_angle", helix.start_angle},
          {"reversed", helix.is_reversed},
          {"clockwise", helix.is_clockwise},
          {"taper_angle", NumberToJson(helix.taper_angle)},
          {"radius", helix.radius},
          {"variable_pitch", helix.has_variable_pitch}};
}

Json ToJson(const openswfeat::Scale& scale) {
  return {{"factor", NumberToJson(scale.factor)},
          {"center", scale.center == openswfeat::ScaleCenter::kUnknown
                         ? Json(nullptr)
                         : Json(ToString(scale.center))}};
}

Json ToJson(const openswfeat::Shell& shell) {
  return {
      {"thickness", NumberToJson(shell.thickness)},
      {"direction", shell.direction == openswfeat::ShellDirection::kUnknown
                        ? Json(nullptr)
                        : Json(ToString(shell.direction))},
      {"removed_faces",
       shell.removed_faces ? ListToJson(*shell.removed_faces) : Json(nullptr)},
      {"walls", shell.walls ? ListToJson(*shell.walls) : Json(nullptr)}};
}

Json ToJson(const openswfeat::ChamferSelection& selected) {
  auto json = ToJson(selected.selection);
  json["flipped"] = selected.is_flipped;
  return json;
}

Json ToJson(const openswfeat::Chamfer& chamfer) {
  return {{"mode", ToString(chamfer.mode)},
          {"distances", chamfer.distances},
          {"angle", NumberToJson(chamfer.angle)},
          {"propagates", FlagToJson(chamfer.propagates)},
          {"selections", ListToJson(chamfer.selections)}};
}

// Writes the parts of a sketch. The points of a plane sketch have two
// coordinates, and its curves need no normal.
class SketchToJson {
 public:
  explicit SketchToJson(SketchKind kind) : kind_(kind) {}

  Json Point(const openswfeat::SketchPoint& point) const {
    return IsSpatial() ? Vector(point.x, point.y, point.z)
                       : Json::array({point.x, point.y});
  }
  Json Points(const std::vector<openswfeat::SketchPoint>& points) const {
    Json list = Json::array();
    for (const auto& point : points) list.push_back(Point(point));
    return list;
  }
  Json References(
      const std::vector<openswfeat::SketchReference>& references) const {
    Json list = Json::array();
    for (const auto& reference : references)
      list.push_back(std::visit(*this, reference));
    return list;
  }

  Json operator()(openswfeat::UnreadCurve curve) const {
    return {{"type", "unread"}, {"kind", ToString(curve)}};
  }
  Json operator()(const openswfeat::SketchLine& line) const {
    return {{"type", "line"},
            {"start", Point(line.start)},
            {"end", Point(line.end)}};
  }
  Json operator()(const openswfeat::SketchCircle& circle) const {
    Json json{{"type", "circle"},
              {"center", Point(circle.center)},
              {"radius", circle.radius}};
    if (IsSpatial()) json["normal"] = ToJson(circle.normal);
    return json;
  }
  Json operator()(const openswfeat::SketchArc& arc) const {
    Json json{{"type", "arc"},
              {"center", Point(arc.center)},
              {"start", Point(arc.start)},
              {"end", Point(arc.end)},
              {"clockwise", arc.is_clockwise}};
    if (IsSpatial()) json["normal"] = ToJson(arc.normal);
    return json;
  }
  Json operator()(const openswfeat::SketchEllipse& ellipse) const {
    Json json{{"type", "ellipse"},
              {"center", Point(ellipse.center)},
              {"first_axis_end", Point(ellipse.first_axis_end)},
              {"second_axis_end", Point(ellipse.second_axis_end)}};
    json["arc"] = ellipse.arc ? (*this)(*ellipse.arc) : Json(nullptr);
    return json;
  }
  Json operator()(const openswfeat::SketchParabola& parabola) const {
    return {{"type", "parabola"},
            {"focus", Point(parabola.focus)},
            {"apex", Point(parabola.apex)},
            {"start", Point(parabola.start)},
            {"end", Point(parabola.end)}};
  }
  Json operator()(const openswfeat::SketchConic& conic) const {
    return {{"type", "conic"},
            {"start", Point(conic.start)},
            {"end", Point(conic.end)},
            {"vertex", Point(conic.vertex)},
            {"rho", conic.rho}};
  }
  Json operator()(const openswfeat::SketchSpline& spline) const {
    Json poles = Json::array();
    for (const auto& [position, weight] : spline.poles)
      poles.push_back({{"position", Point(position)}, {"weight", weight}});
    return {{"type", "spline"},
            {"degree", spline.degree},
            {"knots", spline.knots},
            {"poles", std::move(poles)},
            {"points", Points(spline.points)}};
  }
  Json operator()(const openswfeat::SketchText& text) const {
    Json json{{"type", "text"},
              {"text", text.text},
              {"position", Point(text.position)}};
    json["format"] = text.format ? Format(*text.format) : Json(nullptr);
    return json;
  }

  Json operator()(openswfeat::UnknownReference) const { return "unknown"; }
  Json operator()(openswfeat::ExternalReference) const { return "external"; }
  Json operator()(const openswfeat::SketchPoint& point) const {
    Json json;
    json["point"] = Point(point);
    return json;
  }
  Json operator()(const openswfeat::CurveReference& curve) const {
    Json json;
    json["curve"] = curve.index;
    return json;
  }

 private:
  bool IsSpatial() const { return kind_ == SketchKind::kSpatial; }

  static Json Format(const openswfeat::SketchTextFormat& format) {
    const auto* length = std::get_if<openswfeat::Length>(&format.height);
    Json height =
        length != nullptr
            ? ValueToJson{}(*length)
            : Json{{"value",
                    std::get<openswfeat::FontPoints>(format.height).value},
                   {"unit", "pt"}};
    return {{"font", format.font},
            {"height", std::move(height)},
            {"width_factor", format.width_factor},
            {"spacing_factor", format.spacing_factor}};
  }

  SketchKind kind_;
};

Json ConstraintsToJson(const openswfeat::SketchConstraints& constraints,
                       const SketchToJson& write) {
  Json dimensions = Json::array();
  for (const auto& dimension : constraints.dimensions) {
    Json json = ToJson(dimension.dimension);
    json["type"] = ToString(dimension.type);
    json["driven"] = dimension.is_driven;
    json["state"] = ToString(dimension.state);
    json["references"] = write.References(dimension.references);
    dimensions.push_back(std::move(json));
  }
  Json relations = Json::array();
  for (const auto& relation : constraints.relations)
    relations.push_back(
        {{"type", ToString(relation.type)},
         {"state", ToString(relation.state)},
         {"references", write.References(relation.references)}});
  return {
      {"dimensions", std::move(dimensions)},
      {"unreadable_dimensions", NamesToJson(constraints.unreadable_dimensions)},
      {"relations", std::move(relations)}};
}

Json ToJson(const openswfeat::SketchPlacement& placement) {
  return {{"origin", ToJson(placement.origin)},
          {"x_axis", ToJson(placement.x_axis)},
          {"y_axis", ToJson(placement.y_axis)}};
}

Json ToJson(const openswfeat::SelectedContour& contour) {
  return {{"curves", contour.curves}};
}

Json ToJson(const openswfeat::ContourSelection& selection) {
  return {{"type", ToString(selection.type)},
          {"contours", ListToJson(selection.contours)}};
}

Json ToJson(const openswfeat::Sketch& sketch) {
  const SketchToJson write(sketch.kind);
  Json curves = Json::array();
  for (std::size_t i = 0; i < sketch.curves.size(); ++i) {
    // The relations refer to this index.
    Json json{{"index", i}};
    json.update(std::visit(write, sketch.curves[i].geometry));
    json["construction"] = sketch.curves[i].is_construction;
    curves.push_back(std::move(json));
  }
  Json json{{"kind", sketch.kind == SketchKind::kSpatial ? "3D" : "plane"},
            {"placement", OptionalToJson(sketch.placement)},
            {"curves", std::move(curves)},
            {"points", write.Points(sketch.points)}};
  json["constraints"] = sketch.constraints
                            ? ConstraintsToJson(*sketch.constraints, write)
                            : Json(nullptr);
  json["contour_selection"] = ToJson(sketch.selection);
  json["original"] =
      sketch.original ? Json(sketch.original->value) : Json(nullptr);
  return json;
}

Json ToJson(const openswfeat::ReferencePlane& plane) {
  return {{"origin", ToJson(plane.origin)},
          {"normal", ToJson(plane.normal)},
          {"x_axis", ToJson(plane.x_axis)},
          {"construction", ToString(plane.construction)}};
}

Json ToJson(const openswfeat::ReferenceAxis& axis) {
  return {{"origin", ToJson(axis.origin)},
          {"direction", ToJson(axis.direction)},
          {"construction", ToString(axis.construction)}};
}

Json ToJson(const openswfeat::ReferencePoint& point) {
  return {{"position", ToJson(point.position)},
          {"construction", ToString(point.construction)}};
}

Json ToJson(const openswfeat::CoordinateSystem& system) {
  return {{"origin", ToJson(system.origin)},
          {"x_axis", ToJson(system.x_axis)},
          {"y_axis", ToJson(system.y_axis)},
          {"z_axis", ToJson(system.z_axis)}};
}

Json ToJson(const openswfeat::BodyReference& body) {
  return {{"feature", body.feature_id.value}, {"position", body.position}};
}

Json ToJson(const openswfeat::FeatureBodies& bodies) {
  return {{"result_count", bodies.result_count},
          {"changed", ListToJson(bodies.changed)},
          {"unreadable", bodies.unreadable}};
}

Json ToJson(const openswfeat::SelectedBodies& selected) {
  return {{"bodies", ListToJson(selected.bodies)},
          {"unreadable", selected.unreadable}};
}

Json ToJson(const openswfeat::CombineBodies& combine) {
  return {{"operation", KnownToJson(combine.operation)},
          {"target", OptionalToJson(combine.target)},
          {"tools", ToJson(combine.tools)}};
}

// As a matrix of 4 rows with 4 numbers, for a point as a column.
Json ToJson(const openswfeat::BodyTransform& transform) {
  const auto& [x, y, z] = transform.translation;
  const std::array<double, 3> translation{x, y, z};
  Json matrix = Json::array();
  for (std::size_t i = 0; i < translation.size(); ++i) {
    const auto& row = transform.rotation[i];
    matrix.push_back({row[0], row[1], row[2], translation[i]});
  }
  matrix.push_back({0, 0, 0, 1});
  return matrix;
}

Json ToJson(const openswfeat::MoveCopyBodies& move) {
  return {
      {"transform", OptionalToJson(move.transform)},
      {"copy", move.transform ? Json(move.copies.has_value()) : Json(nullptr)},
      {"copies", move.copies ? Json(*move.copies) : Json(nullptr)},
      {"inserted_part",
       move.inserted_part ? Json(move.inserted_part->value) : Json(nullptr)},
      {"selected", ToJson(move.bodies)}};
}

Json ToJson(const openswfeat::DeleteBodies& deletion) {
  return {{"mode", KnownToJson(deletion.mode)},
          {"selected", ToJson(deletion.bodies)}};
}

Json ToJson(const openswfeat::RepeatedFeatures& repeated) {
  Json ids = Json::array();
  for (const auto& feature : repeated.features) ids.push_back(feature.id.value);
  return {{"features", std::move(ids)},
          {"bodies", repeated.bodies},
          {"unreadable", repeated.unreadable}};
}

Json ToJson(const openswfeat::AffectedComponent& component) {
  return {{"path", ListToJson(component.path)},
          {"can_change", component.can_change}};
}
Json ToJson(const openswfeat::ChangedComponent& component) {
  return {{"path", ListToJson(component.path)},
          {"body_count", component.body_count}};
}
Json ToJson(const openswfeat::AffectedComponents& affected) {
  return {{"includes_all", affected.includes_all},
          {"propagates_to_parts", affected.propagates_to_parts},
          {"components", ListToJson(affected.components)}};
}

// As in "#ff8000".
Json ColourToJson(const std::optional<openswfeat::Colour>& colour) {
  if (!colour) return nullptr;
  constexpr std::string_view kDigits = "0123456789abcdef";
  std::string text = "#";
  for (const uint8_t value : {colour->red, colour->green, colour->blue}) {
    text += kDigits[value >> 4];
    text += kDigits[value & 0xf];
  }
  return text;
}

Json ToJson(const Feature& feature) {
  Json json{{"id", feature.id.value}, {"name", feature.name}};
  json["class"] =
      feature.class_name.empty() ? Json(nullptr) : Json(feature.class_name);
  if (feature.class_name.empty())
    json["possible_classes"] = NamesToJson(feature.possible_classes);
  json["suppression"] = ToString(feature.suppression);
  json["suppression_source"] = ToString(feature.suppression_source);
  json["rolled_back"] = feature.rolled_back;
  json["folder_end"] = feature.is_folder_end;
  // Only what the feature has, as most features have none of these.
  if (feature.colour) json["colour"] = ColourToJson(feature.colour);
  if (feature.extrusion) json["extrusion"] = ToJson(*feature.extrusion);
  if (feature.hole) json["hole"] = ToJson(*feature.hole);
  if (feature.thread) json["thread"] = ToJson(*feature.thread);
  if (feature.revolution) json["revolution"] = ToJson(*feature.revolution);
  if (feature.replaced_edges)
    json["replaced_edges"] = ToJson(*feature.replaced_edges);
  if (feature.fillet) json["fillet"] = ToJson(*feature.fillet);
  if (feature.chamfer) json["chamfer"] = ToJson(*feature.chamfer);
  if (feature.reference_plane)
    json["reference_plane"] = ToJson(*feature.reference_plane);
  if (feature.reference_axis)
    json["reference_axis"] = ToJson(*feature.reference_axis);
  if (feature.reference_point)
    json["reference_point"] = ToJson(*feature.reference_point);
  if (feature.coordinate_system)
    json["coordinate_system"] = ToJson(*feature.coordinate_system);
  if (!feature.parents.empty()) json["parents"] = ListToJson(feature.parents);
  if (feature.bodies) json["bodies"] = ToJson(*feature.bodies);
  if (feature.affected_components)
    json["affected_components"] = ToJson(*feature.affected_components);
  if (feature.changed_components)
    json["changed_components"] = ListToJson(*feature.changed_components);
  if (feature.repeated_features)
    json["repeated_features"] = ToJson(*feature.repeated_features);
  if (feature.linear_pattern)
    json["linear_pattern"] = ToJson(*feature.linear_pattern);
  if (feature.circular_pattern)
    json["circular_pattern"] = ToJson(*feature.circular_pattern);
  if (feature.sketch_pattern)
    json["sketch_pattern"] = ToJson(*feature.sketch_pattern);
  if (feature.fill_pattern)
    json["fill_pattern"] = ToJson(*feature.fill_pattern);
  if (feature.mirror) json["mirror"] = ToJson(*feature.mirror);
  if (feature.repeated_components)
    json["repeated_components"] = ToJson(*feature.repeated_components);
  if (feature.sheet_metal) json["sheet_metal"] = ToJson(*feature.sheet_metal);
  if (feature.edge_flange) json["edge_flange"] = ToJson(*feature.edge_flange);
  if (feature.mitered_flange)
    json["mitered_flange"] = ToJson(*feature.mitered_flange);
  if (feature.hem) json["hem"] = ToJson(*feature.hem);
  if (feature.sketched_bend)
    json["sketched_bend"] = ToJson(*feature.sketched_bend);
  if (feature.bend_states) json["bend_states"] = ToJson(*feature.bend_states);
  if (feature.flat_pattern)
    json["flat_pattern"] = ToJson(*feature.flat_pattern);
  if (feature.closed_corner)
    json["closed_corner"] = ToJson(*feature.closed_corner);
  if (feature.rip) json["rip"] = ToJson(*feature.rip);
  if (feature.corner_break)
    json["corner_break"] = ToJson(*feature.corner_break);
  if (feature.cross_break) json["cross_break"] = ToJson(*feature.cross_break);
  if (feature.shell) json["shell"] = ToJson(*feature.shell);
  if (feature.scale) json["scale"] = ToJson(*feature.scale);
  if (feature.helix) json["helix"] = ToJson(*feature.helix);
  if (feature.point_curve) json["point_curve"] = ToJson(*feature.point_curve);
  if (feature.wrap) json["wrap"] = ToJson(*feature.wrap);
  if (feature.form_tool) json["form_tool"] = ToJson(*feature.form_tool);
  if (feature.sweep) json["sweep"] = ToJson(*feature.sweep);
  if (feature.loft) json["loft"] = ToJson(*feature.loft);
  if (feature.simple_hole) json["simple_hole"] = ToJson(*feature.simple_hole);
  if (feature.combine_bodies)
    json["combine_bodies"] = ToJson(*feature.combine_bodies);
  if (feature.move_copy_bodies)
    json["move_copy_bodies"] = ToJson(*feature.move_copy_bodies);
  if (feature.delete_bodies)
    json["delete_bodies"] = ToJson(*feature.delete_bodies);
  if (!feature.sketches.empty())
    json["sketches"] = ListToJson(feature.sketches);
  if (!feature.dimensions.empty())
    json["dimensions"] = ListToJson(feature.dimensions);
  if (!feature.unreadable_dimensions.empty())
    json["unreadable_dimensions"] = NamesToJson(feature.unreadable_dimensions);
  if (feature.sketch) json["sketch"] = ToJson(*feature.sketch);
  return json;
}

Json ToJson(const openswfeat::ObjectState& state) {
  return {{"id", state.id.value}, {"suppression", ToString(state.suppression)}};
}

Json StepToJson(const openswfeat::FaceStep& step,
                const std::vector<Feature>& features) {
  return {{"feature", step.feature_id.value},
          {"name", step.feature_index ? Json(features[*step.feature_index].name)
                                      : Json(nullptr)},
          {"in_source_part", step.in_source_part},
          {"time", TimeText(step.time)},
          {"kind", step.kind},
          {"numbers", step.numbers}};
}

// Index of each body in the list of the bodies.
using BodyIndices = std::map<std::pair<std::size_t, uint32_t>, std::size_t>;

// Adds the bodies of the faces to `indices`.
Json BodiesToJson(const std::vector<PartFace>& faces, BodyIndices& indices) {
  Json json = Json::array();
  for (const auto& face : faces) {
    if (!face.body) continue;
    const std::pair key{face.body->stream, face.body->node};
    if (indices.emplace(key, indices.size()).second)
      json.push_back({{"node", face.body->node},
                      {"colour", ColourToJson(face.body->colour)}});
  }
  return json;
}

Json FaceToJson(const PartFace& face, const std::vector<Feature>& features,
                const BodyIndices& bodies) {
  Json histories = Json::array();
  for (const auto& history : face.histories) {
    Json steps = Json::array();
    for (const auto& step : history.steps)
      steps.push_back(StepToJson(step, features));
    histories.push_back(
        {{"status", ToString(history.status)}, {"steps", std::move(steps)}});
  }
  return {
      {"node", face.node},
      {"body", face.body ? Json(bodies.at({face.body->stream, face.body->node}))
                         : Json(nullptr)},
      {"colour", ColourToJson(face.colour)},
      {"histories", std::move(histories)}};
}

// Adds the faces of the saved bodies that have these steps.
void AddNodes(const std::vector<openswfeat::FaceStep>& steps,
              const std::vector<PartFace>& faces, Json& json) {
  Json nodes = Json::array();
  for (const auto& face : faces)
    if (std::ranges::any_of(face.histories, [&](const auto& history) {
          return openswfeat::IsSameFace(history.steps, steps);
        }))
      nodes.push_back(face.node);
  json["nodes"] = std::move(nodes);
}

void AddNodes(const std::optional<openswfeat::LimitReference>& reference,
              const std::vector<PartFace>& faces, Json& json) {
  if (reference && !reference->face.empty())
    AddNodes(reference->face, faces, json);
}

void AddNodes(const openswfeat::Edge& edge, const std::vector<PartFace>& faces,
              Json& json) {
  AddNodes(edge.first_face, faces, json["faces"][0]);
  AddNodes(edge.second_face, faces, json["faces"][1]);
}

void AddNodes(const openswfeat::ReplacedEdges& replaced,
              const std::vector<PartFace>& faces, Json& json) {
  for (std::size_t i = 0; i < replaced.edges.size(); ++i)
    AddNodes(replaced.edges[i], faces, json["edges"][i]);
}

void AddNodes(const openswfeat::ParentReference& parent,
              const std::vector<PartFace>& faces, Json& json) {
  // The faces are those of this document.
  if (!parent.component.empty()) return;
  if (!parent.face.empty()) AddNodes(parent.face, faces, json);
  if (parent.edge) AddNodes(*parent.edge, faces, json["edge"]);
}

void AddNodes(const std::vector<openswfeat::ParentReference>& parents,
              const std::vector<PartFace>& faces, Json& json) {
  for (std::size_t i = 0; i < parents.size(); ++i)
    AddNodes(parents[i], faces, json[i]);
}

void AddNodes(const openswfeat::LinearDirection& direction,
              const std::vector<PartFace>& faces, Json& json) {
  AddNodes(direction.reference, faces, json["reference"]);
  if (direction.end_reference)
    AddNodes(*direction.end_reference, faces, json["end_reference"]);
}

void AddNodes(const openswfeat::LinearPattern& pattern,
              const std::vector<PartFace>& faces, Json& json) {
  AddNodes(pattern.first, faces, json["first"]);
  if (pattern.second) AddNodes(*pattern.second, faces, json["second"]);
}

void AddNodes(const openswfeat::Fillet& fillet,
              const std::vector<PartFace>& faces, Json& json) {
  for (std::size_t i = 0; i < fillet.radii.size(); ++i)
    if (const auto& selection = fillet.radii[i].selection;
        selection && selection->face)
      AddNodes(*selection->face, faces, json["radii"][i]["selection"]["face"]);
  for (std::size_t i = 0; i < fillet.face_sets.size(); ++i)
    AddNodes(fillet.face_sets[i], faces, json["face_sets"][i]);
}

void AddNodes(const openswfeat::Chamfer& chamfer,
              const std::vector<PartFace>& faces, Json& json) {
  for (std::size_t i = 0; i < chamfer.selections.size(); ++i)
    if (const auto& face = chamfer.selections[i].selection.face)
      AddNodes(*face, faces, json["selections"][i]["face"]);
}

void AddSheetMetalNodes(const Feature& feature,
                        const std::vector<PartFace>& faces, Json& json) {
  if (feature.edge_flange)
    AddNodes(feature.edge_flange->edges, faces, json["edge_flange"]["edges"]);
  if (feature.mitered_flange)
    AddNodes(feature.mitered_flange->edges, faces,
             json["mitered_flange"]["edges"]);
  if (feature.hem) AddNodes(feature.hem->edges, faces, json["hem"]["edges"]);
  if (feature.sketched_bend)
    AddNodes(feature.sketched_bend->fixed_face, faces,
             json["sketched_bend"]["fixed_face"]);
  if (feature.bend_states)
    AddNodes(feature.bend_states->fixed_face, faces,
             json["bend_states"]["fixed_face"]);
  if (feature.flat_pattern)
    AddNodes(feature.flat_pattern->fixed_face, faces,
             json["flat_pattern"]["fixed_face"]);
  if (feature.rip)
    for (std::size_t i = 0; i < feature.rip->edges.size(); ++i)
      AddNodes(feature.rip->edges[i].edge, faces, json["rip"]["edges"][i]);
  if (const auto& corner = feature.closed_corner) {
    auto& target = json["closed_corner"];
    AddNodes(corner->extended_faces, faces, target["extended_faces"]);
    AddNodes(corner->matched_faces, faces, target["matched_faces"]);
  }
  if (const auto& corners = feature.corner_break) {
    auto& target = json["corner_break"];
    AddNodes(corners->entities, faces, target["entities"]);
    if (corners->trim)
      AddNodes(corners->trim->corners, faces, target["trim"]["corners"]);
  }
  if (feature.cross_break)
    AddNodes(feature.cross_break->face, faces, json["cross_break"]["face"]);
}

void AddNodes(const openswfeat::Shell& shell,
              const std::vector<PartFace>& faces, Json& json) {
  if (shell.removed_faces)
    AddNodes(*shell.removed_faces, faces, json["removed_faces"]);
  if (!shell.walls) return;
  for (std::size_t i = 0; i < shell.walls->size(); ++i)
    AddNodes((*shell.walls)[i].face, faces, json["walls"][i]["face"]);
}

void AddNodes(const std::vector<Feature>& features,
              const std::vector<PartFace>& faces, Json& json) {
  for (std::size_t i = 0; i < features.size(); ++i) {
    if (const auto& replaced = features[i].replaced_edges)
      AddNodes(*replaced, faces, json[i]["replaced_edges"]);
    if (features[i].fillet)
      AddNodes(*features[i].fillet, faces, json[i]["fillet"]);
    if (features[i].chamfer)
      AddNodes(*features[i].chamfer, faces, json[i]["chamfer"]);
    if (features[i].linear_pattern)
      AddNodes(*features[i].linear_pattern, faces, json[i]["linear_pattern"]);
    if (const auto& fill = features[i].fill_pattern) {
      AddNodes(fill->direction, faces, json[i]["fill_pattern"]["direction"]);
      AddNodes(fill->boundaries, faces, json[i]["fill_pattern"]["boundaries"]);
    }
    if (features[i].circular_pattern)
      AddNodes(features[i].circular_pattern->reference, faces,
               json[i]["circular_pattern"]["reference"]);
    if (features[i].mirror)
      AddNodes(features[i].mirror->plane, faces, json[i]["mirror"]["plane"]);
    AddSheetMetalNodes(features[i], faces, json[i]);
    if (const auto& wrap = features[i].wrap) {
      AddNodes(wrap->faces, faces, json[i]["wrap"]["faces"]);
      if (wrap->pull_direction)
        AddNodes(*wrap->pull_direction, faces,
                 json[i]["wrap"]["pull_direction"]);
    }
    if (features[i].sweep && features[i].sweep->path_edge)
      AddNodes(*features[i].sweep->path_edge, faces,
               json[i]["sweep"]["path_edge"]);
    if (features[i].shell)
      AddNodes(*features[i].shell, faces, json[i]["shell"]);
    if (!features[i].parents.empty())
      AddNodes(features[i].parents, faces, json[i]["parents"]);
    if (const auto& hole = features[i].simple_hole)
      AddNodes(hole->end_reference, faces,
               json[i]["simple_hole"]["end_reference"]);
    if (const auto& hole = features[i].hole) {
      AddNodes(hole->end_reference, faces, json[i]["hole"]["end_reference"]);
      if (hole->start) AddNodes(*hole->start, faces, json[i]["hole"]["start"]);
    }
    if (const auto& revolution = features[i].revolution)
      AddNodes(revolution->end_reference, faces,
               json[i]["revolution"]["end_reference"]);
    const auto& extrusion = features[i].extrusion;
    if (!extrusion) continue;
    Json& written = json[i]["extrusion"];
    AddNodes(extrusion->start_reference, faces, written["start_reference"]);
    AddNodes(extrusion->end_reference, faces, written["end_reference"]);
    AddNodes(extrusion->second_end_reference, faces,
             written["second_end_reference"]);
    if (extrusion->direction)
      AddNodes(extrusion->direction->reference, faces,
               written["direction"]["reference"]);
  }
}

Json ToJson(const openswfeat::EquationSymbol& symbol) {
  return {{"kind", ToString(symbol.kind)},
          {"name", symbol.name},
          {"feature",
           symbol.feature_id ? Json(symbol.feature_id->value) : Json(nullptr)}};
}

Json ToJson(const openswfeat::Equation& equation) {
  Json json{{"text", equation.text},
            {"state", ToString(equation.state)},
            {"target", OptionalToJson(equation.target)},
            {"expression", equation.expression},
            {"comment", equation.comment},
            {"value", nullptr},
            {"unit", nullptr}};
  if (equation.value) json.update(std::visit(ValueToJson{}, *equation.value));
  json["linked"] = equation.is_linked;
  json["references"] = ListToJson(equation.references);
  return json;
}

Json ToJson(const openswfeat::Equations& equations) {
  return {{"linked_file", equations.linked_file.empty()
                              ? Json(nullptr)
                              : Json(equations.linked_file)},
          {"equations", ListToJson(equations.equations)}};
}

Json ConfigurationToJson(const openswfeat::ConfigurationFeatures& configuration,
                         const openswx::Configuration* properties,
                         const ConfigurationFaces& faces) {
  Json json{{"name", configuration.configuration},
            {"index", configuration.index}};
  json.update(ConfigurationMembers(properties));
  json["colour"] = ColourToJson(configuration.colour);
  json["shared_dimensions"] = ListToJson(configuration.shared_dimensions);
  json["equations"] = OptionalToJson(configuration.equations);
  json["features"] = configuration.features
                         ? ListToJson(*configuration.features)
                         : Json(nullptr);
  json["bodies"] = nullptr;
  json["faces"] = nullptr;
  if (configuration.features && faces) {
    if (faces->ok()) {
      BodyIndices bodies;
      json["bodies"] = BodiesToJson(faces->value(), bodies);
      json["faces"] = Json::array();
      for (const auto& face : faces->value())
        json["faces"].push_back(
            FaceToJson(face, *configuration.features, bodies));
      AddNodes(*configuration.features, faces->value(), json["features"]);
    } else {
      json["faces_error"] = faces->error();
    }
  }
  json["document_states"] =
      configuration.states ? ListToJson(*configuration.states) : Json(nullptr);
  return json;
}

std::string ScalarText(const Json& value) {
  return value.dump(-1, ' ', false, Json::error_handler_t::replace);
}

// Appends the value without line breaks. Returns false as soon as the text is
// longer than the limit.
bool AppendLine(const Json& value, std::size_t limit, std::string& text) {
  if (!value.is_structured()) {
    text += ScalarText(value);
    return text.size() <= limit;
  }
  text += value.is_object() ? '{' : '[';
  bool is_first = true;
  for (const auto& [key, member] : value.items()) {
    if (!is_first) text += ", ";
    is_first = false;
    if (value.is_object()) text += ScalarText(key) + ": ";
    if (!AppendLine(member, limit, text)) return false;
  }
  text += value.is_object() ? '}' : ']';
  return text.size() <= limit;
}

void AppendPretty(const Json& value, std::size_t indent, std::string& text) {
  // Without the indentation, so that equal values look the same everywhere.
  constexpr std::size_t kLineWidth = 120, kIndent = 2;
  std::string line;
  if (!value.is_structured() || AppendLine(value, kLineWidth, line)) {
    text += value.is_structured() ? line : ScalarText(value);
    return;
  }
  text += value.is_object() ? '{' : '[';
  bool is_first = true;
  for (const auto& [key, member] : value.items()) {
    text += is_first ? "\n" : ",\n";
    is_first = false;
    text.append(indent + kIndent, ' ');
    if (value.is_object()) text += ScalarText(key) + ": ";
    AppendPretty(member, indent + kIndent, text);
  }
  text += '\n';
  text.append(indent, ' ');
  text += value.is_object() ? '}' : ']';
}

// Null if the document does not have the configuration.
const openswx::Configuration* FindProperties(
    const openswx::Result<openswx::Document>& document,
    const openswfeat::ConfigurationFeatures& configuration) {
  if (!document.ok()) return nullptr;
  const auto& all = document.value().configurations;
  const auto found = std::ranges::find_if(all, [&](const auto& candidate) {
    return std::cmp_equal(candidate.index, configuration.index);
  });
  return found == all.end() ? nullptr : &*found;
}

// Properties of configurations that the tree does not have, such as deleted
// ones.
Json UnlistedToJson(const openswx::Document& document,
                    const openswfeat::FeatureTree& tree) {
  Json list = Json::array();
  for (const auto& configuration : document.configurations) {
    if (std::ranges::any_of(tree.configurations, [&](const auto& listed) {
          return std::cmp_equal(listed.index, configuration.index);
        }))
      continue;
    Json json{{"name", configuration.name}, {"index", configuration.index}};
    json.update(ConfigurationMembers(&configuration));
    list.push_back(std::move(json));
  }
  return list;
}

}  // namespace

Json PartToJson(const std::string& file, const openswfeat::FeatureTree& tree,
                const openswx::Result<openswx::Document>& document,
                std::span<const ConfigurationFaces> faces) {
  Json part{{"file", file}};
  if (document.ok())
    part.update(DocumentMembers(document.value()));
  else
    part["document_error"] = document.error();

  part["limitations"] = Json::array();
  for (const auto& limitation : tree.limitations) {
    Json json{{"code", ToString(limitation.code)}};
    json["configuration"] = limitation.configuration_index
                                ? Json(*limitation.configuration_index)
                                : Json(nullptr);
    part["limitations"].push_back(std::move(json));
  }

  part["configurations"] = Json::array();
  for (std::size_t i = 0; i < tree.configurations.size(); ++i)
    part["configurations"].push_back(
        ConfigurationToJson(tree.configurations[i],
                            FindProperties(document, tree.configurations[i]),
                            i < faces.size() ? faces[i] : std::nullopt));
  if (document.ok())
    if (Json unlisted = UnlistedToJson(document.value(), tree);
        !unlisted.empty())
      part["unlisted_configurations"] = std::move(unlisted);
  return part;
}

Json ErrorToJson(const std::string& file, const std::string& message) {
  return {{"file", file}, {"error", message}};
}

Json DocumentToJson(std::vector<Json> files) {
  Json list = Json::array();
  for (auto& file : files) list.push_back(std::move(file));
  return {{"format", "swx_features"},
          {"version", kFormatVersion},
          {"units", {{"length", "m"}, {"angle", "rad"}}},
          {"files", std::move(list)}};
}

std::string PrettyPrint(const Json& value) {
  std::string text;
  AppendPretty(value, 0, text);
  return text + "\n";
}

}  // namespace swx_features
