// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "dimension_stream.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <map>
#include <numbers>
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
// directly in front of the first moEnvFolder_c. A feature that uses one has its
// object number (u16) instead of the parameter.

namespace openswfeat::internal {
namespace {

constexpr uint32_t kNoFeature = 0xffffffff;
constexpr std::size_t kUsesSize = 4;
constexpr uint32_t kMaxUses = 64;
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

// By which parameters the numbers of classes are found.
enum class UsedParameters { kOfFeatures, kAll };

// Finds the names that the class of an object can have.
class ClassNames {
 public:
  ClassNames(const std::vector<ClassDeclaration>& declarations,
             const ResolvedClasses& classes,
             const std::vector<ClassDeclaration>& earlier_classes,
             const std::vector<Parameter>& parameters,
             UsedParameters used = UsedParameters::kOfFeatures)
      : declarations_(declarations), classes_(classes) {
    // Classes with a smaller number come from the stream before. Only the
    // classes of dimensions matter.
    std::vector<std::string_view> names;
    for (const auto& declaration : earlier_classes)
      if (Find(kParameterClasses, declaration.name) != nullptr)
        names.push_back(declaration.name);
    std::set<uint32_t> numbers;
    for (const auto& parameter : parameters)
      if ((parameter.dimension || used == UsedParameters::kAll) &&
          parameter.object.class_number != 0 &&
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

  /// The classes of parameters that come from the stream before.
  [[nodiscard]] const std::map<uint32_t, std::vector<std::string_view>>&
  earlier() const {
    return earlier_;
  }

 private:
  const std::vector<ClassDeclaration>& declarations_;
  const ResolvedClasses& classes_;
  std::map<uint32_t, std::vector<std::string_view>> earlier_;
};

bool HasQuantity(const DimensionValue& value, Quantity quantity) {
  switch (quantity) {
    case Quantity::kLength:
      return std::holds_alternative<Length>(value);
    case Quantity::kAngle:
      return std::holds_alternative<Angle>(value);
    case Quantity::kCount:
      return std::holds_alternative<Count>(value);
    case Quantity::kFactor:
      return std::holds_alternative<Factor>(value);
  }
  return false;
}

enum class ClassStatus { kKnown, kAmbiguous, kNoDimension };

struct ValueClass {
  ClassStatus status = ClassStatus::kAmbiguous;
  Quantity quantity = Quantity::kLength;
  DimensionForm form = DimensionForm::kUnknown;
  /// Only if the class is ambiguous.
  std::set<Quantity> possible = {};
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
  if (quantities.size() != 1)
    return {.status = ClassStatus::kAmbiguous, .possible = quantities};
  return {ClassStatus::kKnown, *quantities.begin(),
          forms.size() == 1 ? *forms.begin() : DimensionForm::kUnknown};
}

// The form of a dimension with the value, or nothing if none of the classes
// that it can have fits.
std::optional<DimensionForm> FindForm(
    const std::vector<std::string_view>& names, const DimensionValue& value) {
  std::set<DimensionForm> forms;
  for (const auto name : names) {
    const auto* found = Find(kDimensionClasses, name);
    if (found != nullptr && HasQuantity(value, found->quantity))
      forms.insert(found->form);
  }
  if (forms.empty()) return {};
  return forms.size() == 1 ? *forms.begin() : DimensionForm::kUnknown;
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
  constexpr uint32_t kMaxFlag = 1;  // one for some fits, not interpreted
  if (in.U32() > kMaxFlag) in.Fail();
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

// Finds the class of a dimension by its value if the numbers of the classes
// leave several. Only a count has 4 bytes, and the fields behind the value show
// whether it has the right size. Other quantities cannot be told apart.
ValueClass FindClassByValue(std::span<const uint8_t> data,
                            const Parameter& parameter,
                            const ValueClass& value_class) {
  constexpr std::size_t kCountOrOther = 2;
  if (value_class.status != ClassStatus::kAmbiguous || !parameter.dimension ||
      value_class.possible.size() != kCountOrOther ||
      !value_class.possible.contains(Quantity::kCount))
    return value_class;
  std::optional<ValueClass> result;
  for (const auto quantity : value_class.possible) {
    const ValueClass candidate{ClassStatus::kKnown, quantity};
    if (!ReadDimension(data, parameter, candidate)) continue;
    if (result) return value_class;
    result = candidate;
  }
  return result.value_or(value_class);
}

// Finds the numbers of classes that can stand for lengths or angles, but have a
// parameter with the value of a full turn. No length has this value.
std::set<uint32_t> FindAngleClasses(std::span<const uint8_t> data,
                                    const ClassNames& names,
                                    const std::vector<Parameter>& parameters) {
  constexpr double kFullTurn = 2 * std::numbers::pi, kTolerance = 1e-12;
  const std::set kLengthOrAngle{Quantity::kLength, Quantity::kAngle};
  std::set<uint32_t> numbers;
  for (const auto& parameter : parameters) {
    if (!parameter.dimension ||
        FindValueClass(names, parameter).possible != kLengthOrAngle)
      continue;
    const auto dimension =
        ReadDimension(data, parameter, {ClassStatus::kKnown, Quantity::kAngle});
    if (dimension && std::abs(std::get<Angle>(dimension->value).radians -
                              kFullTurn) <= kTolerance)
      numbers.insert(parameter.object.class_number);
  }
  return numbers;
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
// A feature has few dimensions, and what is stored inside it can have numbers
// in between.
constexpr uint32_t kFarthestNumber = 10;

// What a dimension can be for a cosmetic thread. It has a length, which can be
// absent, and then a diameter.
enum class ThreadDimension { kUnknown, kLength, kDiameter, kNone };

class OwnerFinder {
 public:
  explicit OwnerFinder(const std::vector<DimensionOwner>& owners)
      : owners_(owners),
        complete_(owners.size()),
        has_diameter_(owners.size()) {
    for (std::size_t i = 0; i < owners.size(); ++i)
      complete_[i] = owners[i].has_ends;
  }

  /// The last feature in front of a position.
  [[nodiscard]] std::optional<std::size_t> FindLast(std::size_t at) const {
    const auto after =
        std::ranges::upper_bound(owners_, at, {}, &DimensionOwner::begin);
    if (after == owners_.begin()) return {};
    return static_cast<std::size_t>(after - owners_.begin()) - 1;
  }

  /// Has to be called for the dimensions in the order of the stream.
  ///
  /// @param at Position of the parameter.
  /// @param number That of the dimension, if it is known.
  /// @param kind Shows whether a cosmetic thread can have it.
  std::optional<std::size_t> FindNext(
      std::size_t at, std::optional<uint32_t> number,
      ThreadDimension kind = ThreadDimension::kUnknown) {
    const auto last = FindLast(at);
    if (!last) return {};
    if (last != last_) {
      Complete();
      last_ = last;
      owner_ = *last;
    }
    if (number && !owners_[*last].is_component_pattern)
      if (const auto outer = FindOuter(*number)) owner_ = *outer;
    if (owners_[owner_].is_thread) {
      if (kind == ThreadDimension::kNone || has_diameter_[owner_]) {
        const auto around = FindFeatureAround(owner_, kind);
        if (!around) return {};
        owner_ = *around;
      } else if (kind == ThreadDimension::kDiameter) {
        has_diameter_[owner_] = true;
      }
    }
    if (owners_[owner_].is_folder) return {};
    return owner_;
  }

 private:
  [[nodiscard]] bool CanHaveDimensions(std::size_t index) const {
    const auto& owner = owners_[index];
    return !owner.is_folder && (!owner.is_sketch || owner.outer);
  }
  void Complete() {
    if (!last_ || !CanHaveDimensions(owner_)) return;
    for (std::size_t i = owner_; i <= *last_; ++i) complete_[i] = true;
  }
  // The feature that has the threads up to `thread` inside. Dimensions that no
  // thread can have are those of a revolution. Lengths belong to an extrusion,
  // or to the hole that has the sketch in front of the threads inside.
  [[nodiscard]] std::optional<std::size_t> FindFeatureAround(
      std::size_t thread, ThreadDimension kind) const {
    std::size_t i = thread;
    while (i > 0 && owners_[i].is_thread) --i;
    const auto& owner = owners_[i];
    const bool fits = (kind == ThreadDimension::kNone && owner.is_revolution) ||
                      (kind == ThreadDimension::kLength &&
                       (owner.is_extrusion || owner.outer));
    if (!fits) return {};
    return i;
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

  const std::vector<DimensionOwner>& owners_;
  std::vector<bool> complete_;
  // Only for threads, which are then complete.
  std::vector<bool> has_diameter_;
  // The last feature in front of the latest dimension and its owner.
  std::optional<std::size_t> last_;
  std::size_t owner_ = 0;
};

// The number of the feature that has the dimensions behind an owner.
FeatureId OuterId(const std::vector<DimensionOwner>& owners,
                  std::size_t index) {
  const auto& outer = owners[index].outer;
  if (!outer) return owners[index].id;
  const auto found =
      std::ranges::find(owners, *outer, &DimensionOwner::feature_index);
  return found == owners.end() ? owners[index].id : found->id;
}

// Whether a dimension got its number shortly before the feature.
bool IsClose(std::optional<uint32_t> number, FeatureId feature) {
  return number && *number < feature.value &&
         feature.value - *number <= kFarthestNumber;
}

// A thread has no angle and no diameter of a revolution.
ThreadDimension FindThreadDimension(const ClassNames& names,
                                    const Parameter& parameter) {
  const auto possible = names.Of(*parameter.dimension);
  const auto has_only = [&](std::string_view first, std::string_view second) {
    return !possible.empty() &&
           std::ranges::all_of(possible, [&](std::string_view name) {
             return name == first || name == second;
           });
  };
  if (has_only("AngleDim_c", "moRevolvedRadiusDim_c"))
    return ThreadDimension::kNone;
  if (has_only("ThreeDdiameterDim_c", {})) return ThreadDimension::kDiameter;
  if (has_only("ParallelPlaneDistanceDim_c", {}))
    return ThreadDimension::kLength;
  return ThreadDimension::kUnknown;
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

// Collects the dimensions of the features.
//
// Each dimension of a feature has a fixed place, but the names can be there
// twice. A feature can also be stored several times. If these copies have
// different values, neither of them is certain.
class DimensionCollector {
 public:
  explicit DimensionCollector(std::size_t feature_count)
      : features_(feature_count), copies_(feature_count) {}

  /// @param copy Shows which copy of the feature has the dimension.
  /// @param dimension Nothing if it cannot be read.
  void Add(std::size_t feature, std::size_t copy, const std::string& name,
           std::optional<Dimension> dimension) {
    auto& [dimensions, unreadable] = features_[feature];
    auto& copies = copies_[feature];
    if (std::ranges::find(unreadable, name) != unreadable.end()) return;
    if (dimension &&
        std::ranges::find(dimensions, *dimension) != dimensions.end())
      return;
    bool is_certain = dimension.has_value();
    for (std::size_t i = 0; i < dimensions.size(); ++i)
      if (dimensions[i].name == name && copies[i] != copy) is_certain = false;
    if (is_certain) {
      dimensions.push_back(*std::move(dimension));
      copies.push_back(copy);
      return;
    }
    for (std::size_t i = dimensions.size(); i-- > 0;) {
      if (dimensions[i].name != name) continue;
      dimensions.erase(dimensions.begin() + static_cast<std::ptrdiff_t>(i));
      copies.erase(copies.begin() + static_cast<std::ptrdiff_t>(i));
    }
    unreadable.push_back(name);
  }

  [[nodiscard]] std::vector<OwnedDimensions> Take() {
    return std::move(features_);
  }

 private:
  std::vector<OwnedDimensions> features_;
  /// For each dimension of each feature.
  std::vector<std::vector<std::size_t>> copies_;
};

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

struct ParameterHead {
  std::size_t object_end = 0;  // of the fields that are always there
  std::size_t value_at = 0;
};

// Reads the fields between the name of a parameter and its value.
//
// @param name_tag That of the name. An object of the same class can precede the
// value. Its text is not the name of the parameter.
std::optional<ParameterHead> ReadParameterHead(
    Cursor& in, std::optional<uint32_t> name_tag) {
  constexpr uint32_t kMaxState = 1;  // not interpreted
  in.Zeros(4);
  in.Skip(kFlagsSize);
  if (in.U32() != kNoFeature) return {};
  ParameterHead result;
  result.object_end = in.at();
  if (in.U32() > kMaxState) return {};
  in.Text();
  if (const uint32_t tag = in.U16(); tag != 0) {
    if (tag != name_tag) return {};
    in.Text();
  }
  if (!in.ok()) return {};
  result.value_at = in.at();
  return result;
}

}  // namespace

bool IsDimensionClass(std::string_view name) {
  return Find(kDimensionClasses, name) != nullptr;
}

std::optional<Parameter> ReadParameter(std::span<const uint8_t> data,
                                       const TagFinder& tags,
                                       std::size_t name_at) {
  auto object = tags.EndingAt(name_at);
  if (!object) return {};
  Cursor in(data, name_at + kTagSize);
  Parameter result;
  result.name = in.Text();
  const auto head = ReadParameterHead(in, U16At(data, name_at));
  if (!head) return {};
  result.value_at = head->value_at;
  object->kind = ObjectKind::kParameter;
  object->name_object = name_at;
  object->end = head->object_end;
  result.object = *object;
  if (object->begin < kUsesSize) return result;
  const std::size_t uses_at = object->begin - kUsesSize;
  const uint32_t uses = U32At(data, uses_at);
  if (uses == 0 || uses > kMaxUses) return result;
  result.dimension = tags.EndingAt(uses_at);
  if (result.dimension) result.dimension->kind = ObjectKind::kDimension;
  return result;
}

std::optional<Parameter> ReadUnnamedParameter(std::span<const uint8_t> data,
                                              const TagFinder& tags,
                                              std::size_t at) {
  const auto object = tags.EndingAt(at);
  if (!object) return {};
  Cursor in(data, at);
  in.Zeros(kTagSize);
  const auto head = ReadParameterHead(in, {});
  if (!head) return {};
  Parameter result;
  result.object = *object;
  result.value_at = head->value_at;
  return result;
}

std::optional<ParameterEnd> ReadParameterEnd(std::span<const uint8_t> data,
                                             std::size_t value_end) {
  constexpr uint32_t kMaxNumber = 100'000'000, kNoNumber = 0xffffffff;
  Cursor in(data, value_end);
  in.Skip(1);
  ParameterEnd result;
  result.tolerance = ReadTolerance(in);
  // The number shows that the value was read at the right place.
  const uint32_t number = in.U32();
  const bool is_number =
      number == kNoNumber || (number > 0 && number <= kMaxNumber);
  if (!in.ok() || !is_number) return {};
  result.end = in.at();
  return result;
}

namespace {

// Where a feature uses a shared dimension.
struct SharedUse {
  std::size_t at = 0;
  Dimension dimension;
};

// Whether what follows shows the value: twice with 16 bytes in between, behind
// ffffffff. This proves a dimension of which the class is not known.
bool ShowsValue(std::span<const uint8_t> data, std::size_t begin,
                const DimensionValue& value) {
  constexpr std::size_t kFarthest = 1000, kBetween = 16;
  const auto* length = std::get_if<Length>(&value);
  if (length == nullptr || length->metres == 0) return false;
  const std::size_t end = std::min(data.size(), begin + kFarthest);
  for (std::size_t at = begin; at < end; ++at) {
    Cursor in(data, at);
    if (in.U32() != kNoFeature || in.F64() != length->metres) continue;
    in.Skip(kBetween);
    if (in.F64() == length->metres && in.ok()) return true;
  }
  return false;
}

// Dimensions of which the number is not certain are null.
std::map<uint32_t, const Dimension*> FindNumbers(
    const ClassNames& names, std::span<const SharedParameter> shared) {
  std::map<uint32_t, const Dimension*> by_number;
  for (const auto& [number, class_names] : names.earlier())
    for (const auto& parameter : shared) {
      if (std::ranges::find(class_names, parameter.class_name) ==
          class_names.end())
        continue;
      const auto [known, is_new] = by_number.try_emplace(
          number + parameter.number_behind_class, &parameter.dimension);
      // Two dimensions could have the number. Neither of them is certain.
      if (!is_new && known->second != &parameter.dimension)
        known->second = nullptr;
    }
  return by_number;
}

// In the order of the stream.
std::vector<SharedUse> FindSharedUses(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations, const ClassNames& names,
    std::span<const SharedParameter> shared) {
  auto by_number = FindNumbers(names, shared);
  std::erase_if(by_number, [](const auto& entry) {
    return entry.second == nullptr || HasDefaultName(entry.second->name);
  });
  if (by_number.empty()) return {};
  const TagFinder tags(data, declarations);
  std::vector<SharedUse> result;
  for (std::size_t at = kUsesSize; at + kTagSize <= data.size(); ++at) {
    const auto found = by_number.find(U16At(data, at));
    if (found == by_number.end()) continue;
    const uint32_t uses = U32At(data, at - kUsesSize);
    if (uses == 0 || uses > kMaxUses) continue;
    const auto object = tags.EndingAt(at - kUsesSize);
    if (!object) continue;
    const auto& value = found->second->value;
    const auto class_names = names.Of(*object);
    auto form = FindForm(class_names, value);
    if (class_names.empty() && ShowsValue(data, at, value))
      form = DimensionForm::kUnknown;
    if (!form) continue;
    result.push_back({at, *found->second});
    result.back().dimension.form = *form;
  }
  return result;
}

}  // namespace

NumberedDimensions NumberSharedDimensions(
    const StreamClasses& classes, const std::vector<Parameter>& parameters,
    std::span<const SharedParameter> shared) {
  const ClassNames names(classes.declarations, classes.numbers,
                         classes.earlier_declarations, parameters,
                         UsedParameters::kAll);
  NumberedDimensions result;
  for (const auto& [number, dimension] : FindNumbers(names, shared))
    if (dimension != nullptr) result.emplace(number, *dimension);
  return result;
}

NumberedDimensions NumberSharedDimensionsByUse(
    const SharedParameters& shared, std::span<const SharedDimensionUse> uses) {
  const auto& all = shared.parameters;
  const bool is_known =
      std::ranges::any_of(all, [](const SharedParameter& parameter) {
        return !parameter.class_name.empty();
      });
  if (is_known) return {};
  std::vector<SharedDimensionUse> own;
  std::ranges::copy_if(uses, std::back_inserter(own),
                       [&](const SharedDimensionUse& use) {
                         return std::ranges::find(shared.earlier, use.number) ==
                                shared.earlier.end();
                       });
  if (own.empty()) return {};
  const auto fits = [&](const SharedDimensionUse& use, uint32_t start) {
    return std::ranges::any_of(all, [&](const SharedParameter& parameter) {
      const bool has_kind =
          use.is_angle
              ? std::holds_alternative<Angle>(parameter.dimension.value)
              : std::holds_alternative<Length>(parameter.dimension.value);
      return has_kind && use.number == start + parameter.number_behind_class;
    });
  };
  std::optional<uint32_t> start;
  for (const auto& parameter : all) {
    if (parameter.number_behind_class > own.front().number) continue;
    const uint32_t candidate =
        own.front().number - parameter.number_behind_class;
    if (!std::ranges::all_of(own, [&](const SharedDimensionUse& use) {
          return fits(use, candidate);
        }))
      continue;
    if (start) return {};
    start = candidate;
  }
  NumberedDimensions result;
  if (start)
    for (const auto& parameter : all)
      result.emplace(*start + parameter.number_behind_class,
                     parameter.dimension);
  return result;
}

DimensionStream ReadDimensions(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const ResolvedClasses& classes,
    const std::vector<ClassDeclaration>& earlier_classes,
    const std::vector<Parameter>& parameters,
    const std::vector<DimensionOwner>& owners, std::size_t feature_count,
    std::span<const SharedParameter> shared) {
  DimensionStream result;
  DimensionCollector collector(feature_count);
  const ClassNames names(declarations, classes, earlier_classes, parameters);
  const auto angles = FindAngleClasses(data, names, parameters);
  OwnerFinder finder(owners);
  // Parameters of a sketch that have more than one state.
  std::set<std::pair<std::size_t, std::string>> seen, repeated;
  std::vector<std::pair<std::size_t, const Parameter*>> of_sketches;
  const auto uses = FindSharedUses(data, declarations, names, shared);
  auto next_use = uses.begin();
  const auto add_uses_before = [&](std::size_t end) {
    for (; next_use != uses.end() && next_use->at < end; ++next_use)
      if (const auto owner = finder.FindNext(next_use->at, std::nullopt))
        if (!owners[*owner].is_sketch)
          collector.Add(owners[*owner].feature_index, *owner,
                        next_use->dimension.name, next_use->dimension);
  };
  for (const auto& parameter : parameters) {
    auto value_class =
        FindClassByValue(data, parameter, FindValueClass(names, parameter));
    if (value_class.status == ClassStatus::kNoDimension) continue;
    if (value_class.status == ClassStatus::kAmbiguous &&
        angles.contains(parameter.object.class_number))
      value_class = {ClassStatus::kKnown, Quantity::kAngle};
    add_uses_before(parameter.object.begin);
    if (!parameter.dimension) {
      const auto owner = finder.FindLast(parameter.object.begin);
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
    const auto number = known
                            ? ReadNumber(data, parameter, value_class.quantity)
                            : std::nullopt;
    const auto owner = finder.FindNext(parameter.object.begin, number,
                                       FindThreadDimension(names, parameter));
    // Behind a sketch, the dimension belongs to an object that is not known,
    // except inside a simple hole.
    if (!owner || (owners[*owner].is_sketch && !owners[*owner].outer)) {
      ++result.without_feature;
      continue;
    }
    if (owners[*owner].needs_close_number &&
        !IsClose(number, OuterId(owners, *owner))) {
      ++result.without_feature;
      continue;
    }
    // The thickness of a shell is stored as a radius.
    if (owners[*owner].is_shell && value_class.form == DimensionForm::kRadius)
      value_class.form = DimensionForm::kDistance;
    const std::size_t feature =
        owners[*owner].outer.value_or(owners[*owner].feature_index);
    collector.Add(
        feature, *owner, parameter.name,
        known ? ReadDimension(data, parameter, value_class) : std::nullopt);
  }
  add_uses_before(data.size());
  // Which state of a parameter is the current one is not certain.
  for (const auto& [feature, parameter] : of_sketches) {
    const auto value_class = FindValueClass(names, *parameter);
    const bool known = value_class.status == ClassStatus::kKnown &&
                       !repeated.contains({feature, parameter->name});
    collector.Add(
        feature, 0, parameter->name,
        known ? ReadDimension(data, *parameter, value_class) : std::nullopt);
  }
  result.features = collector.Take();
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

std::optional<SharedParameters> ReadSharedDimensions(
    std::span<const uint8_t> configuration_data) {
  constexpr std::size_t kValueSize = sizeof(double) + 1;
  constexpr std::size_t kCountSize = 2;
  // Greater than any count that has been seen. The smallest number of a
  // parameter is greater, too.
  constexpr uint32_t kMinNumber = 0x40;
  constexpr std::size_t kMaxEarlier = 4;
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
  std::vector<Parameter> earlier;
  for (std::size_t at = 0; at + kTagSize < list_end->begin; ++at)
    if (configuration_data[at + kTagSize] == 0xff)
      if (auto parameter = ReadParameter(configuration_data, tags, at)) {
        earlier.push_back(*parameter);
        by_end[parameter->value_at + kValueSize] = std::move(*parameter);
      }
  std::vector<KnownObject> objects;
  for (const auto& [end, parameter] : by_end)
    objects.push_back(parameter.object);
  const OrderedClasses classes(kParameterClasses, declarations, objects);

  SharedParameters result;
  // Parameters that the stream already has are null.
  std::vector<const Parameter*> list;
  std::size_t begin = list_end->begin;
  while (true) {
    if (const auto entry = by_end.find(begin); entry != by_end.end()) {
      list.push_back(&entry->second);
      begin = entry->second.object.begin;
      continue;
    }
    if (begin < kCountSize) return {};
    const uint32_t number = U16At(configuration_data, begin - kCountSize);
    if (number == list.size()) break;
    if (number < kMinNumber || (number & kClassFlag) != 0 ||
        result.earlier.size() == kMaxEarlier)
      return {};
    result.earlier.push_back(number);
    list.push_back(nullptr);
    begin -= kCountSize;
  }
  std::ranges::reverse(list);
  result.is_complete =
      result.earlier.empty() ||
      std::ranges::all_of(earlier, [begin](const Parameter& parameter) {
        return parameter.object.begin >= begin ||
               HasDefaultName(parameter.name);
      });

  // Each entry takes a number for the parameter and one for its name.
  constexpr uint32_t kNumbersOfEntry = 2;
  std::string class_name;
  uint32_t number = 0;
  for (const auto* entry : list) {
    if (entry == nullptr) continue;
    const auto& parameter = *entry;
    number += kNumbersOfEntry;
    if (parameter.object.class_number == 0) {
      class_name = declarations[parameter.object.declaration].name;
      number = 1;
    }
    const bool has_default_name = HasDefaultName(parameter.name);
    const auto quantities = classes.Of(parameter.object);
    if (quantities.size() != 1 && has_default_name) continue;
    if (quantities.size() != 1) return {};
    const auto value =
        ToValue(Cursor(configuration_data, parameter.value_at).F64(),
                *quantities.begin());
    if (!value && has_default_name) continue;
    if (!value) return {};
    result.parameters.push_back(
        {{parameter.name, *value, DimensionForm::kUnknown, {}},
         class_name,
         number,
         has_default_name});
  }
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
