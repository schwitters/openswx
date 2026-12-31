// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "dimension_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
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
             const ResolvedClasses& classes,
             const std::vector<ClassDeclaration>& earlier_classes,
             const std::vector<Parameter>& parameters)
      : declarations_(declarations), classes_(classes) {
    // Classes with a smaller number come from the stream before. Only the
    // classes of dimensions matter.
    std::vector<std::string_view> names;
    for (const auto& declaration : earlier_classes)
      if (Find(kParameterClasses, declaration.name) != nullptr)
        names.push_back(declaration.name);
    std::set<uint32_t> numbers;
    for (const auto& parameter : parameters)
      if (parameter.dimension && parameter.object.class_number != 0 &&
          classes_.IsOfOtherStream(parameter.object.class_number))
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
    if (classes_.IsOfOtherStream(object.class_number)) {
      const auto found = earlier_.find(object.class_number);
      return found == earlier_.end() ? std::vector<std::string_view>{}
                                     : found->second;
    }
    std::vector<std::string_view> result;
    if (const auto found = classes_.by_number.find(object.class_number);
        found != classes_.by_number.end())
      for (const std::size_t i : found->second)
        result.push_back(declarations_[i].name);
    return result;
  }

 private:
  const std::vector<ClassDeclaration>& declarations_;
  const ResolvedClasses& classes_;
  std::map<uint32_t, std::vector<std::string_view>> earlier_;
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
  // Some dimensions have no number.
  if (!in.ok() || number == 0) return {};
  return number;
}

// Finds the features to which dimensions belong.
//
// Usually, the dimensions follow their feature. A feature can be stored inside
// another one, whose dimensions then come after both. The numbers tell them
// apart: a feature gets its number after its dimensions.
//
// Features are thus nested like brackets. Behind the dimensions of the outer
// one, no more follow for those inside. With the next feature, all that had
// dimensions are complete. This matters because not all numbers fit: dimensions
// that were added later have higher ones, and those that come from another
// part, such as from a library feature, have the numbers of that part. Those
// that fit are close to the number of the feature.
class OwnerFinder {
 public:
  explicit OwnerFinder(const std::vector<DimensionOwner>& owners)
      : owners_(owners), complete_(owners.size()) {
    for (std::size_t i = 0; i < owners.size(); ++i)
      complete_[i] = owners[i].has_ends;
  }

  /// The last feature in front of the parameter.
  [[nodiscard]] std::optional<std::size_t> FindLast(
      const Parameter& parameter) const {
    const auto after = std::ranges::upper_bound(owners_, parameter.object.begin,
                                                {}, &DimensionOwner::begin);
    if (after == owners_.begin()) return {};
    return static_cast<std::size_t>(after - owners_.begin()) - 1;
  }

  /// Has to be called for the dimensions in the order of the stream.
  ///
  /// @param number That of the dimension, if it is known.
  std::optional<std::size_t> FindNext(const Parameter& parameter,
                                      std::optional<uint32_t> number) {
    const auto last = FindLast(parameter);
    if (!last) return {};
    if (last != last_) {
      Complete();
      last_ = last;
      owner_ = *last;
    }
    if (number && !owners_[*last].is_component_pattern)
      if (const auto outer = FindOuter(*number)) owner_ = *outer;
    if (owners_[owner_].is_folder) return {};
    return owner_;
  }

 private:
  [[nodiscard]] bool CanHaveDimensions(std::size_t index) const {
    const auto& owner = owners_[index];
    return !owner.is_folder && (!owner.is_sketch || owner.simple_hole);
  }
  void Complete() {
    if (!last_ || !CanHaveDimensions(owner_)) return;
    for (std::size_t i = owner_; i <= *last_; ++i) complete_[i] = true;
  }
  // The feature with the next number of those that can still have dimensions.
  // It has to be close, except for the last one.
  [[nodiscard]] std::optional<std::size_t> FindOuter(uint32_t number) const {
    std::optional<std::size_t> next;
    for (std::size_t i = 0; i <= owner_; ++i) {
      if (owners_[i].id.value <= number || !CanHaveDimensions(i)) continue;
      if (owners_[i].has_no_dimensions) continue;
      if (i != *last_ &&
          (complete_[i] || owners_[i].id.value - number > kFarthestNumber))
        continue;
      if (!next || owners_[i].id < owners_[*next].id) next = i;
    }
    return next;
  }

  // A feature has few dimensions, and what is stored inside it can have
  // numbers in between.
  static constexpr uint32_t kFarthestNumber = 10;

  const std::vector<DimensionOwner>& owners_;
  std::vector<bool> complete_;
  // The last feature in front of the latest dimension and its owner.
  std::optional<std::size_t> last_;
  std::size_t owner_ = 0;
};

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

// Finds the quantities of objects in a stream of which the class numbers are
// not known. These numbers have the order of the declarations.
template <typename Class, std::size_t kSize>
class OrderedClasses {
 public:
  OrderedClasses(const std::array<Class, kSize>& known,
                 const std::vector<ClassDeclaration>& declarations,
                 const std::vector<KnownObject>& objects)
      : declarations_(declarations), known_(known) {
    for (std::size_t i = 0; i < declarations.size(); ++i)
      if (Find(known, declarations[i].name) != nullptr) used_.push_back(i);
    for (const auto& object : objects) {
      if (object.class_number == 0) continue;
      const auto [first, is_new] =
          first_objects_.try_emplace(object.class_number, object.begin);
      if (!is_new) first->second = std::min(first->second, object.begin);
    }
  }

  /// @return All that are possible.
  [[nodiscard]] std::set<Quantity> Of(const KnownObject& object) const {
    std::set<Quantity> quantities;
    const auto number = first_objects_.lower_bound(object.class_number);
    const auto smaller =
        static_cast<std::size_t>(std::distance(first_objects_.begin(), number));
    for (std::size_t i = 0; i < used_.size(); ++i) {
      const auto& declaration = declarations_[used_[i]];
      // Each smaller and each greater number needs a class as well.
      const bool is_possible =
          object.class_number == 0
              ? used_[i] == object.declaration
              : declaration.begin < number->second && i >= smaller &&
                    used_.size() - i >= first_objects_.size() - smaller;
      if (is_possible)
        quantities.insert(Find(known_, declaration.name)->quantity);
    }
    return quantities;
  }

 private:
  const std::vector<ClassDeclaration>& declarations_;
  const std::array<Class, kSize>& known_;
  std::vector<std::size_t> used_;
  /// Where the first object with each number begins.
  std::map<uint32_t, std::size_t> first_objects_;
};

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
    const ResolvedClasses& classes,
    const std::vector<ClassDeclaration>& earlier_classes,
    const std::vector<Parameter>& parameters,
    const std::vector<DimensionOwner>& owners, std::size_t feature_count) {
  DimensionStream result;
  result.features.resize(feature_count);
  const ClassNames names(declarations, classes, earlier_classes, parameters);
  OwnerFinder finder(owners);
  // Parameters of a sketch that have more than one state.
  std::set<std::pair<std::size_t, std::string>> seen, repeated;
  std::vector<std::pair<std::size_t, const Parameter*>> of_sketches;
  for (const auto& parameter : parameters) {
    auto value_class = FindValueClass(names, parameter);
    if (value_class.status == ClassStatus::kNoDimension) continue;
    if (!parameter.dimension) {
      const auto owner = finder.FindLast(parameter);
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
    const auto owner = finder.FindNext(
        parameter, known ? ReadNumber(data, parameter, value_class.quantity)
                         : std::nullopt);
    // Behind a sketch, the dimension belongs to an object that is not known,
    // except inside a simple hole.
    if (!owner || (owners[*owner].is_sketch && !owners[*owner].simple_hole)) {
      ++result.without_feature;
      continue;
    }
    // The thickness of a shell is stored as a radius.
    if (owners[*owner].is_shell && value_class.form == DimensionForm::kRadius)
      value_class.form = DimensionForm::kDistance;
    const std::size_t feature =
        owners[*owner].simple_hole.value_or(owners[*owner].feature_index);
    Add(result.features[feature], parameter.name,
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

std::vector<PlacedDimension> ReadPlacedDimensions(
    std::span<const uint8_t> configuration_data, std::size_t begin,
    std::size_t end) {
  const auto declarations = FindDeclarations(configuration_data);
  const TagFinder tags(configuration_data, declarations);
  std::vector<Parameter> parameters;
  std::vector<KnownObject> objects, dimensions;
  for (std::size_t at = 0; at + kTagSize < configuration_data.size(); ++at) {
    if (configuration_data[at + kTagSize] != 0xff) continue;
    auto parameter = ReadParameter(configuration_data, tags, at);
    if (!parameter) continue;
    objects.push_back(parameter->object);
    if (parameter->dimension) dimensions.push_back(*parameter->dimension);
    parameters.push_back(std::move(*parameter));
  }
  const OrderedClasses parameter_classes(kParameterClasses, declarations,
                                         objects);
  const OrderedClasses dimension_classes(kDimensionClasses, declarations,
                                         dimensions);
  std::vector<PlacedDimension> result;
  for (const auto& parameter : parameters) {
    const std::size_t at = *parameter.object.name_object;
    if (at < begin || at >= end) continue;
    auto quantities = parameter_classes.Of(parameter.object);
    ValueClass value_class{ClassStatus::kKnown, Quantity::kLength};
    if (parameter.dimension) {
      const auto shown = dimension_classes.Of(*parameter.dimension);
      std::set<Quantity> both;
      std::ranges::set_intersection(quantities, shown,
                                    std::inserter(both, both.end()));
      // The object in front of a parameter is not always a dimension.
      if (!both.empty()) quantities = std::move(both);
      if (parameter.dimension->class_number == 0)
        if (const auto* shape =
                Find(kDimensionClasses,
                     declarations[parameter.dimension->declaration].name))
          value_class.form = shape->form;
    }
    if (quantities.size() != 1) continue;
    value_class.quantity = *quantities.begin();
    if (auto dimension =
            ReadDimension(configuration_data, parameter, value_class))
      result.push_back({at, std::move(*dimension)});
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
