// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "dimension_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "object_stream.h"

// A dimension of a feature is stored as
//
//   object ...Dim_c, u32 number of uses, parameter
//
// and a parameter as
//
//   object, name, u32 zero, u32 flags, u32 ffffffff, u32 zero or one, text,
//   u16 zero, value (f64, or u32 for a count), u8, tolerance, u32 number
//
// In a sketch, the first two are missing and the number of uses is zero. There
// it also keeps the earlier states of each parameter.
//
// The dimensions that features share are parameters without tolerance and
// number. The stream of the configuration lists them behind their count (u16),
// directly in front of the first moEnvFolder_c.

namespace openswfeat::internal {
namespace {

constexpr uint32_t kNoFeature = 0xffffffff;
constexpr std::size_t kUsesSize = 4;
constexpr std::size_t kFlagsSize = 4;

enum class Quantity { kLength, kAngle, kCount, kFactor };

struct ParameterClass {
  std::string_view name;
  Quantity quantity;
};
constexpr std::array kParameterClasses{
    ParameterClass{"moLengthParameter_c", Quantity::kLength},
    ParameterClass{"moAngleParameter_c", Quantity::kAngle},
    ParameterClass{"moIntegerParameter_c", Quantity::kCount},
    ParameterClass{"moScalerParameter_c", Quantity::kFactor},
};

struct DimensionClass {
  std::string_view name;
  Quantity quantity;
  DimensionForm form;
};
constexpr std::array kDimensionClasses{
    DimensionClass{"ParallelPlaneDistanceDim_c", Quantity::kLength,
                   DimensionForm::kDistance},
    DimensionClass{"ThreeDRadiusDim_c", Quantity::kLength,
                   DimensionForm::kRadius},
    DimensionClass{"ThreeDdiameterDim_c", Quantity::kLength,
                   DimensionForm::kDiameter},
    DimensionClass{"moRevolvedRadiusDim_c", Quantity::kLength,
                   DimensionForm::kUnknown},
    DimensionClass{"ThreeDRadialOrDiameterDim_c", Quantity::kLength,
                   DimensionForm::kUnknown},
    DimensionClass{"AngleDim_c", Quantity::kAngle, DimensionForm::kUnknown},
    DimensionClass{"moNumberDim_c", Quantity::kCount, DimensionForm::kUnknown},
    DimensionClass{"moScalerDim_c", Quantity::kFactor, DimensionForm::kUnknown},
};

template <typename Class, std::size_t kSize>
const Class* Find(const std::array<Class, kSize>& classes,
                  std::string_view name) {
  const auto found = std::find_if(
      classes.begin(), classes.end(),
      [name](const Class& candidate) { return candidate.name == name; });
  return found == classes.end() ? nullptr : &*found;
}

// Finds the names that the class of an object can have.
class ClassNames {
 public:
  ClassNames(const std::vector<ClassDeclaration>& declarations,
             const std::map<uint32_t, std::vector<std::size_t>>& classes,
             const std::vector<ClassDeclaration>& earlier_classes,
             uint32_t first_number, const std::vector<Parameter>& parameters)
      : declarations_(declarations),
        classes_(classes),
        first_number_(first_number) {
    // Classes with a smaller number come from the stream before. Only the
    // classes of dimensions matter.
    std::vector<std::string_view> names;
    for (const auto& declaration : earlier_classes)
      if (Find(kParameterClasses, declaration.name) != nullptr)
        names.push_back(declaration.name);
    std::set<uint32_t> numbers;
    for (const auto& parameter : parameters)
      if (parameter.dimension && parameter.object.class_number != 0 &&
          parameter.object.class_number < first_number_)
        numbers.insert(parameter.object.class_number);
    // The numbers have the order of the declarations.
    const bool all_used = numbers.size() == names.size();
    std::size_t i = 0;
    for (const uint32_t number : numbers) {
      earlier_[number] = all_used ? std::vector{names[i]} : names;
      ++i;
    }
  }

  [[nodiscard]] std::vector<std::string_view> Of(
      const KnownObject& object) const {
    if (object.class_number == 0)
      return {declarations_[object.declaration].name};
    if (object.class_number < first_number_) {
      const auto found = earlier_.find(object.class_number);
      return found == earlier_.end() ? std::vector<std::string_view>{}
                                     : found->second;
    }
    std::vector<std::string_view> result;
    if (const auto found = classes_.find(object.class_number);
        found != classes_.end())
      for (const std::size_t i : found->second)
        result.push_back(declarations_[i].name);
    return result;
  }

 private:
  const std::vector<ClassDeclaration>& declarations_;
  const std::map<uint32_t, std::vector<std::size_t>>& classes_;
  std::map<uint32_t, std::vector<std::string_view>> earlier_;
  uint32_t first_number_;
};

enum class ClassStatus { kKnown, kAmbiguous, kNoDimension };

struct ValueClass {
  ClassStatus status = ClassStatus::kAmbiguous;
  Quantity quantity = Quantity::kLength;
  DimensionForm form = DimensionForm::kUnknown;
};

// The classes of the parameter and of the dimension have to fit together.
ValueClass FindValueClass(const ClassNames& names, const Parameter& parameter) {
  std::set<Quantity> quantities;
  const auto parameter_names = names.Of(parameter.object);
  for (const auto name : parameter_names)
    if (const auto* found = Find(kParameterClasses, name))
      quantities.insert(found->quantity);
  if (quantities.empty())
    return {parameter_names.empty() ? ClassStatus::kAmbiguous
                                    : ClassStatus::kNoDimension};
  std::set<DimensionForm> forms;
  if (parameter.dimension) {
    std::set<Quantity> fitting;
    bool is_known = false;
    for (const auto name : names.Of(*parameter.dimension)) {
      const auto* found = Find(kDimensionClasses, name);
      if (found == nullptr) continue;
      is_known = true;
      if (!quantities.contains(found->quantity)) continue;
      fitting.insert(found->quantity);
      forms.insert(found->form);
    }
    if (is_known) quantities = fitting;
  }
  if (quantities.size() != 1) return {};
  return {ClassStatus::kKnown, *quantities.begin(),
          forms.size() == 1 ? *forms.begin() : DimensionForm::kUnknown};
}

ToleranceType ToToleranceType(uint32_t type) {
  constexpr std::array kTypes{
      ToleranceType::kBasic,
      ToleranceType::kBilateral,
      ToleranceType::kLimit,
      ToleranceType::kSymmetric,
      ToleranceType::kMin,
      ToleranceType::kMax,
      ToleranceType::kFit,
      ToleranceType::kFitWithTolerance,
      ToleranceType::kFitToleranceOnly,
      ToleranceType::kBlock,
      ToleranceType::kGeneral,
  };
  return type >= 1 && type <= kTypes.size() ? kTypes[type - 1]
                                            : ToleranceType::kUnknown;
}

// The stream keeps values that the type does not use.
void RemoveUnusedValues(Tolerance& tolerance) {
  bool has_deviations = false, has_fits = false;
  switch (tolerance.type) {
    case ToleranceType::kSymmetric:
      tolerance.lower = -tolerance.upper;
      has_deviations = true;
      break;
    case ToleranceType::kBilateral:
    case ToleranceType::kLimit:
      has_deviations = true;
      break;
    case ToleranceType::kFit:
      has_fits = true;
      break;
    case ToleranceType::kFitWithTolerance:
    case ToleranceType::kFitToleranceOnly:
      has_deviations = has_fits = true;
      break;
    default:
      break;
  }
  if (!has_deviations) tolerance.upper = tolerance.lower = 0;
  if (!has_fits) {
    tolerance.hole_fit.clear();
    tolerance.shaft_fit.clear();
  }
}

// Reads the tolerance, which can be absent, and the fields behind it.
std::optional<Tolerance> ReadTolerance(Cursor& in) {
  constexpr std::size_t kFont = 25;  // size and height of the text
  constexpr std::size_t kSecondFont = 36;
  constexpr int kOtherTexts = 3;
  const uint32_t tag = in.U16();
  if (tag == 0) return {};
  if (tag == kNewClass) {
    in.Skip(kTagSize);
    if (in.Characters(in.U16()) != "moDimTolerance_c") in.Fail();
  } else if (tag == kLongIndex) {
    if ((in.U32() & kLongClassFlag) == 0) in.Fail();
  } else if ((tag & kClassFlag) == 0) {
    in.Fail();
  }
  const uint32_t type = in.U32();
  in.Zeros(4);
  Tolerance tolerance;
  tolerance.upper = in.F64();
  tolerance.lower = in.F64();
  in.Skip(kFont);
  tolerance.hole_fit = in.Text();
  tolerance.shaft_fit = in.Text();
  in.Skip(kSecondFont);
  for (int i = 0; i < kOtherTexts; ++i) in.Text();
  in.Zeros(4);
  if (type == 0) return {};
  tolerance.type = ToToleranceType(type);
  RemoveUnusedValues(tolerance);
  if (!std::isfinite(tolerance.upper) || !std::isfinite(tolerance.lower))
    in.Fail();
  return tolerance;
}

std::optional<DimensionValue> ToValue(double value, Quantity quantity) {
  if (!std::isfinite(value)) return {};
  switch (quantity) {
    case Quantity::kLength:
      return Length{value};
    case Quantity::kAngle:
      return Angle{value};
    case Quantity::kFactor:
      return Factor{value};
    case Quantity::kCount:
      break;  // not stored as a floating-point number
  }
  return {};
}

std::optional<Dimension> ReadDimension(std::span<const uint8_t> data,
                                       const Parameter& parameter,
                                       const ValueClass& value_class) {
  Dimension result;
  result.name = parameter.name;
  result.form = value_class.form;
  Cursor in(data, parameter.value_at);
  if (value_class.quantity == Quantity::kCount) {
    result.value = Count{in.U32()};
  } else {
    const auto value = ToValue(in.F64(), value_class.quantity);
    if (!value) return {};
    result.value = *value;
  }
  if (!in.ok()) return {};
  auto end = ReadParameterEnd(data, in.at());
  if (!end) return {};
  result.tolerance = std::move(end->tolerance);
  return result;
}

std::optional<uint32_t> ReadNumber(std::span<const uint8_t> data,
                                   const Parameter& parameter,
                                   Quantity quantity) {
  Cursor in(data, parameter.value_at);
  in.Skip(quantity == Quantity::kCount ? sizeof(uint32_t) : sizeof(double));
  in.Skip(1);
  ReadTolerance(in);
  const uint32_t number = in.U32();
  if (!in.ok()) return {};
  return number;
}

// Usually, the dimensions follow their feature. A feature can be stored inside
// another one, whose dimensions then come after both. The numbers tell them
// apart: a feature gets its number after its dimensions.
std::optional<std::size_t> FindOwner(const std::vector<DimensionOwner>& owners,
                                     const Parameter& parameter,
                                     std::optional<uint32_t> number) {
  const auto after =
      std::upper_bound(owners.begin(), owners.end(), parameter.object.begin,
                       [](std::size_t at, const DimensionOwner& owner) {
                         return at < owner.begin;
                       });
  if (after == owners.begin()) return {};
  const auto last = after - 1;
  if (number) {
    auto next = owners.end();
    for (auto owner = owners.begin(); owner != owners.end(); ++owner)
      if (owner->id.value > *number &&
          (next == owners.end() || owner->id < next->id))
        next = owner;
    if (next < last && !next->is_folder)
      return static_cast<std::size_t>(next - owners.begin());
  }
  if (last->is_folder) return {};
  return static_cast<std::size_t>(last - owners.begin());
}

// SolidWorks calls the dimensions of a sketch D1, D2 and so on. Only the hole
// wizard and users choose other names.
bool HasDefaultName(std::string_view name) {
  return name.size() > 1 && name.front() == 'D' &&
         std::all_of(name.begin() + 1, name.end(),
                     [](char c) { return c >= '0' && c <= '9'; });
}
bool HasLetter(std::string_view name) {
  return std::any_of(name.begin(), name.end(),
                     [](char c) { return c < '0' || c > '9'; });
}

void Add(OwnedDimensions& owner, const std::string& name,
         std::optional<Dimension> dimension) {
  if (std::find(owner.unreadable.begin(), owner.unreadable.end(), name) !=
      owner.unreadable.end())
    return;
  const auto same =
      std::find_if(owner.dimensions.begin(), owner.dimensions.end(),
                   [&](const Dimension& other) { return other.name == name; });
  if (same == owner.dimensions.end() && dimension) {
    owner.dimensions.push_back(std::move(*dimension));
    return;
  }
  if (dimension && same != owner.dimensions.end() && *same == *dimension)
    return;
  // Two different values. Neither of them is certain.
  if (same != owner.dimensions.end()) owner.dimensions.erase(same);
  owner.unreadable.push_back(name);
}

// Without the class numbers of the stream, the class of an object is only
// certain if a single one is possible.
std::optional<Quantity> FindSharedQuantity(
    const std::vector<ClassDeclaration>& declarations,
    const KnownObject& object) {
  std::set<Quantity> quantities;
  for (std::size_t i = 0; i < declarations.size(); ++i) {
    const bool is_possible = object.class_number == 0
                                 ? i == object.declaration
                                 : declarations[i].begin < object.begin;
    const auto* found = Find(kParameterClasses, declarations[i].name);
    if (is_possible && found != nullptr) quantities.insert(found->quantity);
  }
  if (quantities.size() != 1) return {};
  return *quantities.begin();
}

}  // namespace

bool IsDimensionClass(std::string_view name) {
  return Find(kDimensionClasses, name) != nullptr;
}

std::optional<Parameter> ReadParameter(std::span<const uint8_t> data,
                                       const TagFinder& tags,
                                       std::size_t name_at) {
  constexpr uint32_t kMaxUses = 64;
  constexpr uint32_t kMaxState = 1;  // not interpreted
  auto object = tags.EndingAt(name_at);
  if (!object) return {};
  Cursor in(data, name_at + kTagSize);
  Parameter result;
  result.name = in.Text();
  in.Zeros(4);
  in.Skip(kFlagsSize);
  if (in.U32() != kNoFeature) return {};
  const std::size_t end = in.at();
  if (in.U32() > kMaxState) return {};
  in.Text();
  in.Zeros(2);
  if (!in.ok()) return {};
  result.value_at = in.at();
  object->kind = ObjectKind::kParameter;
  object->name_object = name_at;
  object->end = end;
  result.object = *object;
  if (object->begin < kUsesSize) return result;
  const std::size_t uses_at = object->begin - kUsesSize;
  const uint32_t uses = U32At(data, uses_at);
  if (uses == 0 || uses > kMaxUses) return result;
  result.dimension = tags.EndingAt(uses_at);
  if (result.dimension) result.dimension->kind = ObjectKind::kDimension;
  return result;
}

std::optional<ParameterEnd> ReadParameterEnd(std::span<const uint8_t> data,
                                             std::size_t value_end) {
  constexpr uint32_t kMaxNumber = 100'000'000;
  Cursor in(data, value_end);
  in.Skip(1);
  ParameterEnd result;
  result.tolerance = ReadTolerance(in);
  // The number shows that the value was read at the right place.
  const uint32_t number = in.U32();
  if (!in.ok() || number == 0 || number > kMaxNumber) return {};
  result.end = in.at();
  return result;
}

DimensionStream ReadDimensions(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const std::map<uint32_t, std::vector<std::size_t>>& classes,
    const std::vector<ClassDeclaration>& earlier_classes,
    const std::vector<Parameter>& parameters,
    const std::vector<DimensionOwner>& owners, std::size_t feature_count) {
  DimensionStream result;
  result.features.resize(feature_count);
  const uint32_t first_number =
      HasFirstNumber(declarations) ? U32At(data, 0) : 0;
  const ClassNames names(declarations, classes, earlier_classes, first_number,
                         parameters);
  // Parameters of a sketch that have more than one state.
  std::set<std::pair<std::size_t, std::string>> seen, repeated;
  std::vector<std::pair<std::size_t, const Parameter*>> of_sketches;
  for (const auto& parameter : parameters) {
    auto value_class = FindValueClass(names, parameter);
    if (value_class.status == ClassStatus::kNoDimension) continue;
    if (!parameter.dimension) {
      const auto owner = FindOwner(owners, parameter, {});
      if (!owner || !owners[*owner].is_sketch ||
          HasDefaultName(parameter.name) || !HasLetter(parameter.name))
        continue;
      const std::size_t feature = owners[*owner].feature_index;
      if (!seen.insert({feature, parameter.name}).second)
        repeated.insert({feature, parameter.name});
      of_sketches.push_back({feature, &parameter});
      continue;
    }
    const bool known = value_class.status == ClassStatus::kKnown;
    const auto owner =
        FindOwner(owners, parameter,
                  known ? ReadNumber(data, parameter, value_class.quantity)
                        : std::nullopt);
    // Behind a sketch, the dimension belongs to an object that is not known.
    if (!owner || owners[*owner].is_sketch) {
      ++result.without_feature;
      continue;
    }
    // The thickness of a shell is stored as a radius.
    if (owners[*owner].is_shell && value_class.form == DimensionForm::kRadius)
      value_class.form = DimensionForm::kDistance;
    Add(result.features[owners[*owner].feature_index], parameter.name,
        known ? ReadDimension(data, parameter, value_class) : std::nullopt);
  }
  // Which state of a parameter is the current one is not certain.
  for (const auto& [feature, parameter] : of_sketches) {
    const auto value_class = FindValueClass(names, *parameter);
    const bool known = value_class.status == ClassStatus::kKnown &&
                       !repeated.contains({feature, parameter->name});
    Add(result.features[feature], parameter->name,
        known ? ReadDimension(data, *parameter, value_class) : std::nullopt);
  }
  return result;
}

std::optional<std::vector<Dimension>> ReadSharedDimensions(
    std::span<const uint8_t> configuration_data) {
  constexpr std::size_t kValueSize = sizeof(double) + 1;
  constexpr std::size_t kCountSize = 2;
  const auto declarations = FindDeclarations(configuration_data);
  const auto list_end =
      std::find_if(declarations.begin(), declarations.end(),
                   [](const ClassDeclaration& declaration) {
                     return declaration.name == "moEnvFolder_c";
                   });
  if (list_end == declarations.end() || list_end->begin < kCountSize) return {};

  // The start of the list is not known, so it is read from back to front.
  const TagFinder tags(configuration_data, declarations);
  std::map<std::size_t, Parameter> by_end;
  for (std::size_t at = 0; at + kTagSize < list_end->begin; ++at)
    if (configuration_data[at + kTagSize] == 0xff)
      if (auto parameter = ReadParameter(configuration_data, tags, at))
        by_end[parameter->value_at + kValueSize] = std::move(*parameter);
  std::vector<Dimension> result;
  std::size_t begin = list_end->begin;
  std::size_t count = 0;
  for (auto entry = by_end.find(begin); entry != by_end.end();
       entry = by_end.find(begin)) {
    const auto& parameter = entry->second;
    begin = parameter.object.begin;
    ++count;
    if (HasDefaultName(parameter.name)) continue;
    const auto quantity = FindSharedQuantity(declarations, parameter.object);
    if (!quantity) return {};
    const auto value = ToValue(
        Cursor(configuration_data, parameter.value_at).F64(), *quantity);
    if (!value) return {};
    result.push_back({parameter.name, *value, DimensionForm::kUnknown, {}});
  }
  if (begin < kCountSize ||
      U16At(configuration_data, begin - kCountSize) != count)
    return {};
  std::reverse(result.begin(), result.end());
  return result;
}

}  // namespace openswfeat::internal

namespace openswfeat {

const char* ToString(DimensionForm form) noexcept {
  switch (form) {
    case DimensionForm::kUnknown:
      return "unknown";
    case DimensionForm::kDistance:
      return "distance";
    case DimensionForm::kRadius:
      return "radius";
    case DimensionForm::kDiameter:
      return "diameter";
  }
  return "invalid";
}

const char* ToString(ToleranceType type) noexcept {
  switch (type) {
    case ToleranceType::kUnknown:
      return "unknown";
    case ToleranceType::kBasic:
      return "basic";
    case ToleranceType::kBilateral:
      return "bilateral";
    case ToleranceType::kLimit:
      return "limit";
    case ToleranceType::kSymmetric:
      return "symmetric";
    case ToleranceType::kMin:
      return "min";
    case ToleranceType::kMax:
      return "max";
    case ToleranceType::kFit:
      return "fit";
    case ToleranceType::kFitWithTolerance:
      return "fit with tolerance";
    case ToleranceType::kFitToleranceOnly:
      return "fit tolerance only";
    case ToleranceType::kBlock:
      return "block";
    case ToleranceType::kGeneral:
      return "general";
  }
  return "invalid";
}

}  // namespace openswfeat
