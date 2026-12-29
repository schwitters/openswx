// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "document_json.h"

#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace swx_features {
namespace {

const char* PropertyTypeName(openswx::PropertyType type) {
  using openswx::PropertyType;
  switch (type) {
    case PropertyType::kText:
      return "text";
    case PropertyType::kInteger:
      return "integer";
    case PropertyType::kFloat:
      return "float";
    case PropertyType::kBoolean:
      return "boolean";
    case PropertyType::kDate:
      return "date";
    case PropertyType::kUnknown:
      break;
  }
  return "unknown";
}

const char* LengthUnitName(openswx::LengthUnit unit) {
  using openswx::LengthUnit;
  switch (unit) {
    case LengthUnit::kMillimeter:
      return "mm";
    case LengthUnit::kCentimeter:
      return "cm";
    case LengthUnit::kMeter:
      return "m";
    case LengthUnit::kInch:
      return "in";
    case LengthUnit::kFoot:
      return "ft";
    case LengthUnit::kFeetAndInches:
      return "ft-in";
    case LengthUnit::kAngstrom:
      return "angstrom";
    case LengthUnit::kNanometer:
      return "nm";
    case LengthUnit::kMicrometer:
      return "um";
    case LengthUnit::kMil:
      return "mil";
    case LengthUnit::kMicroinch:
      return "uin";
  }
  return "unknown";
}

Json PropertiesToJson(const std::map<std::string, std::string>& properties) {
  Json json = Json::object();
  for (const auto& [name, value] : properties) json[name] = value;
  return json;
}

Json TypedPropertiesToJson(
    const std::vector<openswx::TypedProperty>& properties) {
  Json list = Json::array();
  for (const auto& property : properties) {
    Json json{{"name", property.name}};
    std::visit([&](const auto& value) { json["value"] = value; },
               property.value);
    if (property.expression) json["expression"] = *property.expression;
    json["type"] = PropertyTypeName(property.type);
    json["stored_type"] = property.stored_type;
    json["raw_value"] = property.raw_value;
    list.push_back(std::move(json));
  }
  return list;
}

Json MassPropertiesToJson(const openswx::MassProperties& mass) {
  return {{"mass", mass.mass},
          {"volume", mass.volume},
          {"surface_area", mass.surface_area},
          {"center_of_gravity", mass.center_of_gravity},
          {"moments_of_inertia", mass.moments_of_inertia},
          {"products_of_inertia", mass.products_of_inertia}};
}

Json CutListToJson(const std::vector<openswx::CutListItem>& items) {
  Json list = Json::array();
  for (const auto& item : items)
    list.push_back(
        {{"name", item.name},
         {"quantity", item.quantity},
         {"properties", PropertiesToJson(item.properties)},
         {"typed_properties", TypedPropertiesToJson(item.typed_properties)}});
  return list;
}

}  // namespace

Json DocumentMembers(const openswx::Document& document) {
  Json json;
  json["model_version"] =
      document.version == 0 ? Json(nullptr) : Json(document.version);
  json["length_unit"] = document.length_unit
                            ? Json(LengthUnitName(*document.length_unit))
                            : Json(nullptr);
  json["active_configuration"] = document.active_configuration.empty()
                                     ? Json(nullptr)
                                     : Json(document.active_configuration);
  json["global_properties"] = PropertiesToJson(document.global_properties);
  json["typed_properties"] = TypedPropertiesToJson(document.typed_properties);
  return json;
}

Json ConfigurationMembers(const openswx::Configuration* configuration) {
  Json json;
  for (const char* name : {"derived_from_index", "properties",
                           "typed_properties", "mass_properties", "cut_list"})
    json[name] = nullptr;
  if (configuration == nullptr) return json;
  if (configuration->derived_from_index)
    json["derived_from_index"] = *configuration->derived_from_index;
  json["properties"] = PropertiesToJson(configuration->properties);
  json["typed_properties"] =
      TypedPropertiesToJson(configuration->typed_properties);
  if (configuration->mass_properties)
    json["mass_properties"] =
        MassPropertiesToJson(*configuration->mass_properties);
  json["cut_list"] = CutListToJson(configuration->cut_list);
  return json;
}

}  // namespace swx_features
