// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "equation_stream.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <map>
#include <numbers>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "dimension_stream.h"
#include "object_stream.h"

// All equations are in a moRelMgr_c:
//
//   u16 number of equations, equations
//   u16 number of values, for each of them a text and f64 (older files)
//   text with the path of the linked file, u32 one if there is one, 8 bytes,
//   u32 last number, u16 number of disabled equations, these equations
//
// An equation is a moRelation_c:
//
//   tag, text, u8 (1 not solved, 8 not in this configuration),
//   u8 (always 2, 1 not in this configuration, 4 disabled), u8 one if it is
//   linked, 3 zeros
//   tag, u16 one, target, name in quotes and more
//   the parts of the expression, each of them with a text
//   text with the right side, 8 zeros, u32, u16 zero, u32 number of the
//   equation, unit, u32, u32 (both are zero or one), u32 zero
//
// The text of the right side can be outdated. The target begins with:
//
//   dimension        tag, 4 zeros, tag, f64 in metres, radians or as number
//   global variable  tag, 2 zeros, tag
//   feature          tag, 6 zeros, tag
//   not found        tag, 4 zeros, name in quotes
//
// In the expression, a name has its quotes, in contrast to other texts such as
// "suppressed". In front of a global variable is its value as a text, which is
// empty if there is none. In front of a file property is its name without the
// quotes.
//
// A feature has no copy of a dimension that an equation sets or uses. The
// first equation with it, or with another dimension of the same sketch, has
// the parameter in front of its name.

namespace openswfeat::internal {
namespace {

constexpr std::string_view kManagerClass = "moRelMgr_c";

struct StoredFlags {
  EquationState state = EquationState::kUnknown;
  bool is_linked = false;
};

/// A dimension that an equation sets or uses.
struct StoredOperand {
  std::string name;
  /// Its parameter can be here.
  std::size_t begin = 0;
  std::size_t end = 0;
  std::optional<double> value;
};

struct StoredEquation {
  std::string text;
  StoredFlags flags;
  /// Unknown if only the text can tell the kind.
  EquationSymbolKind target = EquationSymbolKind::kUnknown;
  /// Of a dimension.
  std::optional<double> value;
  std::string unit;
  /// The texts between the target and the right side that follow another text
  /// directly, with that one.
  std::vector<std::pair<std::string, std::string>> names;
  /// Its dimensions in the order of the stream.
  std::vector<StoredOperand> dimensions;
};

struct StoredEquations {
  std::vector<StoredEquation> equations;
  std::string linked_file;
  std::size_t begin = 0;
  std::size_t end = 0;
};

bool SkipTag(std::span<const uint8_t> data, Cursor& in) {
  // The mark of a text looks like the number of a class.
  if (HasTextAt(data, in.at())) return false;
  Cursor known = in;
  if (ReadClassTag(known)) {
    in = known;
    return true;
  }
  if (in.U16() != kNewClass) return false;
  in.Skip(2);
  in.Skip(in.U16());
  return in.ok();
}

StoredFlags ReadFlags(Cursor& in) {
  constexpr uint8_t kIsUnsolved = 1, kIsLeftOut = 8;
  constexpr uint8_t kAlways = 2, kIsSuppressed = 1, kIsDisabled = 4;
  constexpr std::size_t kZeros = 3;
  const uint8_t first = in.U8(), second = in.U8(), linked = in.U8();
  in.Zeros(kZeros);
  StoredFlags flags;
  flags.is_linked = linked == 1;
  if ((first & ~(kIsUnsolved | kIsLeftOut)) != 0 || (second & kAlways) == 0 ||
      (second & ~(kAlways | kIsSuppressed | kIsDisabled)) != 0 || linked > 1)
    return flags;
  if ((second & kIsDisabled) != 0)
    flags.state = EquationState::kDisabled;
  else if ((first & kIsLeftOut) != 0 || (second & kIsSuppressed) != 0)
    flags.state = EquationState::kSuppressed;
  else if ((first & kIsUnsolved) != 0)
    flags.state = EquationState::kUnresolved;
  else
    flags.state = EquationState::kActive;
  return flags;
}

bool HasTagBehindZeros(std::span<const uint8_t> data, Cursor in,
                       std::size_t zeros) {
  in.Zeros(zeros);
  return in.ok() && SkipTag(data, in);
}

constexpr std::size_t kZerosOfDimension = 4;

/// @return Nothing if this is no dimension.
std::optional<double> ReadDimensionValue(std::span<const uint8_t> data,
                                         Cursor in) {
  if (!SkipTag(data, in)) return std::nullopt;
  in.Zeros(kZerosOfDimension);
  if (!in.ok() || !SkipTag(data, in)) return std::nullopt;
  const double value = in.F64();
  if (!in.ok() || !std::isfinite(value)) return std::nullopt;
  return value;
}

void ReadTarget(std::span<const uint8_t> data, Cursor in,
                StoredEquation& equation) {
  constexpr std::size_t kOfVariable = 2, kOfFeature = 6;
  equation.value = ReadDimensionValue(data, in);
  if (!SkipTag(data, in)) return;
  if (HasTagBehindZeros(data, in, kOfFeature)) {
    equation.target = EquationSymbolKind::kFeature;
  } else if (equation.value) {
    equation.target = EquationSymbolKind::kDimension;
  } else if (HasTagBehindZeros(data, in, kOfVariable)) {
    equation.target = EquationSymbolKind::kGlobalVariable;
  } else if (equation.flags.state == EquationState::kActive) {
    equation.flags.state = EquationState::kUnresolved;
  }
}

/// Reads what follows the text of the right side.
///
/// @return The unit.
std::optional<std::string> ReadEnd(Cursor& in) {
  constexpr std::size_t kZeros = 8, kMoreZeros = 2;
  constexpr uint32_t kMaxNumber = 0xffff;
  in.Zeros(kZeros);
  in.Skip(sizeof(uint32_t));
  in.Zeros(kMoreZeros);
  if (in.U32() > kMaxNumber || !in.ok()) return std::nullopt;
  std::string unit = in.Text();
  if (!unit.empty() && !unit.starts_with("uu")) return std::nullopt;
  if (in.U32() > 1 || in.U32() > 1 || in.U32() != 0 || !in.ok())
    return std::nullopt;
  return unit;
}

std::optional<StoredEquation> ReadEquation(std::span<const uint8_t> data,
                                           Cursor& in) {
  StoredEquation equation;
  if (!SkipTag(data, in)) return std::nullopt;
  equation.text = in.Text();
  equation.flags = ReadFlags(in);
  if (!in.ok() || !SkipTag(data, in) || in.U16() != 1) return std::nullopt;
  ReadTarget(data, in, equation);
  std::optional<std::pair<std::string, std::size_t>> before;
  StoredOperand operand;
  operand.begin = in.at();
  operand.value = equation.value;
  // Other fields can look like a long text, so the next one can be inside.
  for (std::size_t at = in.at(); at < data.size(); ++at) {
    if (!HasTextAt(data, at)) continue;
    Cursor text(data, at);
    std::string found = text.Text();
    if (!text.ok()) continue;
    Cursor end = text;
    if (auto unit = ReadEnd(end)) {
      equation.unit = std::move(*unit);
      in = end;
      return equation;
    }
    if (before && before->second == at)
      equation.names.emplace_back(before->first, found);
    if (found.starts_with('"') && found.ends_with('"') &&
        found.find('@') != std::string::npos) {
      operand.name = found.substr(1, found.size() - 2);
      operand.end = at;
      equation.dimensions.push_back(std::exchange(operand, {}));
      operand.begin = text.at();
    }
    // Each part of the expression ends with four numbers.
    constexpr std::size_t kNumbers = 16;
    if (!operand.value && text.at() + kNumbers < data.size())
      operand.value =
          ReadDimensionValue(data, Cursor(data, text.at() + kNumbers));
    before.emplace(std::move(found), text.at());
  }
  return std::nullopt;
}

bool ReadEquationList(std::span<const uint8_t> data, std::size_t count,
                      Cursor& in, std::vector<StoredEquation>& equations) {
  for (; count > 0; --count) {
    auto equation = ReadEquation(data, in);
    if (!equation) return false;
    equations.push_back(std::move(*equation));
  }
  return true;
}

std::string FileName(std::string_view path) {
  const auto folder = path.find_last_of("\\/");
  if (folder != std::string_view::npos) path.remove_prefix(folder + 1);
  return std::string(path);
}

std::optional<StoredEquations> ReadManager(std::span<const uint8_t> data,
                                           std::size_t begin) {
  Cursor in(data, begin);
  StoredEquations result;
  const std::size_t count = in.U16();
  // The fields of an empty list are not known.
  if (count == 0 && in.ok()) return result;
  if (!ReadEquationList(data, count, in, result.equations)) return std::nullopt;
  for (std::size_t values = in.U16(); values > 0 && in.ok(); --values) {
    static_cast<void>(in.Text());
    in.Skip(sizeof(double));
  }
  const std::string path = in.Text();
  const uint32_t is_linked = in.U32();
  if (is_linked > 1) return std::nullopt;
  if (is_linked == 1) result.linked_file = FileName(path);
  constexpr std::size_t kFields = 12;
  in.Skip(kFields);
  const std::size_t disabled = in.U16();
  if (!in.ok() || !ReadEquationList(data, disabled, in, result.equations))
    return std::nullopt;
  result.begin = begin;
  result.end = in.at();
  return result;
}

std::string_view Trim(std::string_view text) {
  constexpr std::string_view kBlanks = " \t\r\n";
  const auto begin = text.find_first_not_of(kBlanks);
  if (begin == std::string_view::npos) return {};
  return text.substr(begin, text.find_last_not_of(kBlanks) - begin + 1);
}

struct EquationText {
  std::string_view target;
  std::string_view expression;
  std::string_view comment;
};

// Splits `"target" = expression 'comment`.
EquationText SplitText(std::string_view text) {
  EquationText parts;
  bool is_quoted = false;
  std::size_t comment = text.size(), equals = text.size();
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '"') {
      is_quoted = !is_quoted;
    } else if (!is_quoted && text[i] == '\'') {
      comment = i;
      parts.comment = Trim(text.substr(i + 1));
      break;
    } else if (!is_quoted && text[i] == '=' && equals == text.size()) {
      equals = i;
    }
  }
  if (equals == text.size()) return parts;
  parts.expression = Trim(text.substr(equals + 1, comment - equals - 1));
  auto target = Trim(text.substr(0, equals));
  if (target.size() > 2 && target.front() == '"' && target.back() == '"')
    parts.target = target.substr(1, target.size() - 2);
  return parts;
}

std::vector<std::string_view> FindQuoted(std::string_view text) {
  std::vector<std::string_view> names;
  for (auto begin = text.find('"'); begin != std::string_view::npos;) {
    const auto end = text.find('"', begin + 1);
    if (end == std::string_view::npos) break;
    names.push_back(text.substr(begin + 1, end - begin - 1));
    begin = text.find('"', end + 1);
  }
  return names;
}

// SolidWorks does not distinguish the case of names. Letters outside of ASCII
// stay as they are.
std::string ToLower(std::string_view text) {
  std::string lower(text);
  for (char& c : lower)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return lower;
}

const Feature* FindFeature(std::span<const Feature> features,
                           std::string_view name) {
  const auto find = [&](const auto& is_same) -> const Feature* {
    const Feature* found = nullptr;
    for (const auto& feature : features) {
      if (feature.is_folder_end || !is_same(feature.name)) continue;
      if (found != nullptr) return nullptr;
      found = &feature;
    }
    return found;
  };
  if (const auto* same =
          find([&](const std::string& other) { return other == name; }))
    return same;
  return find([lower = ToLower(name)](const std::string& other) {
    return ToLower(other) == lower;
  });
}

// The parts of a name such as D1@Sketch1. Longer names also have a document,
// which can be another one.
std::optional<std::pair<std::string_view, std::string_view>> SplitDimension(
    std::string_view name) {
  const auto at = name.find('@');
  if (at == std::string_view::npos ||
      name.find('@', at + 1) != std::string_view::npos)
    return std::nullopt;
  return std::pair{name.substr(0, at), name.substr(at + 1)};
}

// The number that an equation stores for a dimension.
struct ToNumber {
  double operator()(Length length) const { return length.metres; }
  double operator()(Angle angle) const { return angle.radians; }
  double operator()(Count count) const { return count.value; }
  double operator()(Factor factor) const { return factor.value; }
};

// Finds the dimensions that the equations have instead of the features. A
// sketch also has the earlier states of its parameters.
class OperandDimensions {
 public:
  struct Entry {
    /// Absent if they are not certain. The value can be so without the rest.
    std::optional<DimensionValue> value;
    std::optional<Dimension> dimension;
  };

  OperandDimensions(std::span<const uint8_t> data,
                    const StoredEquations& stored) {
    const auto placed = ReadPlacedDimensions(data, stored.begin, stored.end);
    std::map<std::string, std::optional<double>> values;
    for (const auto& equation : stored.equations) {
      if (equation.flags.state == EquationState::kDisabled) continue;
      for (const auto& [name, begin, end, value] : equation.dimensions) {
        if (!value) continue;
        const auto [known, is_new] = values.try_emplace(ToLower(name), value);
        if (known->second != value) known->second.reset();
      }
    }
    for (const auto& equation : stored.equations)
      for (const auto& operand : equation.dimensions)
        AddThoseOf(operand, placed, values);
  }

  /// @param name Such as D1@Sketch1.
  [[nodiscard]] Entry Find(std::string_view name) const {
    const auto found = dimensions_.find(ToLower(name));
    return found == dimensions_.end() ? Entry{} : found->second;
  }

 private:
  void AddThoseOf(const StoredOperand& operand,
                  const std::vector<PlacedDimension>& placed,
                  const std::map<std::string, std::optional<double>>& values) {
    const std::string feature =
        ToLower(operand.name.substr(operand.name.find('@')));
    for (const auto& [name_at, dimension] : placed) {
      if (name_at < operand.begin || name_at >= operand.end) continue;
      const std::string name = ToLower(dimension.name) + feature;
      const auto current = values.find(name);
      if (current == values.end() ||
          current->second != std::visit(ToNumber{}, dimension.value))
        continue;
      const auto [known, is_new] =
          dimensions_.try_emplace(name, Entry{dimension.value, dimension});
      auto& entry = known->second;
      if (entry.value != dimension.value) entry.value.reset();
      if (entry.dimension != dimension) entry.dimension.reset();
    }
  }

  std::map<std::string, Entry> dimensions_;
};

struct Unit {
  std::string_view name;
  double factor = 1;
  bool is_angle = false;
};
constexpr double kDegree = std::numbers::pi / 180;
constexpr double kInch = 0.0254, kFoot = 0.3048;
// Units in the text of an equation.
constexpr std::array<Unit, 7> kUnits{{{"mm", 1e-3},
                                      {"cm", 1e-2},
                                      {"m", 1},
                                      {"in", kInch},
                                      {"ft", kFoot},
                                      {"deg", kDegree, true},
                                      {"rad", 1, true}}};
// Units that are stored for the result.
constexpr std::array<Unit, 3> kStoredUnits{
    {{"uuMM", 1e-3}, {"uuINCHES", kInch}, {"uuDEGREES", kDegree, true}}};

template <std::size_t kSize>
std::optional<DimensionValue> ToValue(double number, std::string_view unit,
                                      const std::array<Unit, kSize>& units) {
  const auto found = std::ranges::find(units, unit, &Unit::name);
  if (found == units.end()) return std::nullopt;
  const double value = number * found->factor;
  if (found->is_angle) return Angle{value};
  return Length{value};
}

std::optional<std::pair<double, std::string_view>> ReadNumberText(
    std::string_view text) {
  if (text.starts_with('+')) text.remove_prefix(1);
  double number = 0;
  const auto [end, error] = std::from_chars(
      text.data(), text.data() + text.size(), number, std::chars_format::fixed);
  if (error != std::errc()) return std::nullopt;
  text.remove_prefix(static_cast<std::size_t>(end - text.data()));
  return std::pair{number, Trim(text)};
}

bool HasNoUnit(std::string_view unit) {
  return unit.empty() || unit == "uuUNDEFINED";
}

// Collects the values that other equations use for the global variables.
class Values {
 public:
  explicit Values(const std::vector<StoredEquation>& equations) {
    for (const auto& equation : equations) {
      if (equation.flags.state != EquationState::kActive) continue;
      if (equation.target == EquationSymbolKind::kGlobalVariable)
        ++definitions_[ToLower(SplitText(equation.text).target)];
      for (const auto& [value, name] : equation.names)
        if (const auto number = ReadNumberText(value);
            number && number->second.empty())
          Add(name, number->first);
    }
  }

  [[nodiscard]] bool IsDefined(std::string_view name) const {
    return definitions_.contains(ToLower(name));
  }
  /// @return Nothing if there is none, or if it is not certain.
  [[nodiscard]] std::optional<double> Find(std::string_view name) const {
    const std::string lower = ToLower(name);
    const auto definition = definitions_.find(lower);
    const auto used = used_.find(lower);
    if (definition == definitions_.end() || definition->second != 1 ||
        used == used_.end())
      return std::nullopt;
    return used->second;
  }

 private:
  void Add(std::string_view quoted, double number) {
    const auto names = FindQuoted(quoted);
    if (names.size() != 1) return;
    const auto [used, is_new] = used_.try_emplace(ToLower(names[0]), number);
    if (!is_new && used->second != number) used->second.reset();
  }

  std::map<std::string, std::size_t> definitions_;
  std::map<std::string, std::optional<double>> used_;
};

// If a feature gets another name, SolidWorks only changes the text of the
// equation. The name behind the target stays the old one.
std::string_view StoredTarget(const StoredEquation& stored,
                              const EquationText& parts) {
  return stored.target == EquationSymbolKind::kDimension &&
                 !stored.dimensions.empty()
             ? stored.dimensions.front().name
             : parts.target;
}

class EquationResolver {
 public:
  EquationResolver(const StoredEquations& stored,
                   const OperandDimensions& dimensions,
                   std::span<const Feature> features)
      : values_(stored.equations),
        dimensions_(dimensions),
        features_(features) {}

  [[nodiscard]] Equation Resolve(const StoredEquation& stored) const {
    const auto parts = SplitText(stored.text);
    Equation equation;
    equation.text = stored.text;
    equation.expression = parts.expression;
    equation.comment = parts.comment;
    equation.is_linked = stored.flags.is_linked;
    equation.state = stored.flags.state;
    if (parts.target.empty()) {
      // A comment has nothing to be solved.
      if (equation.state == EquationState::kUnresolved)
        equation.state = EquationState::kActive;
      return equation;
    }
    const bool has_kind = stored.target != EquationSymbolKind::kUnknown;
    equation.target =
        ToSymbol(has_kind || parts.target.find('@') == std::string_view::npos
                     ? stored.target
                     : EquationSymbolKind::kDimension,
                 parts.target);
    for (const auto name : FindQuoted(parts.expression))
      AddReference(stored, name, equation);
    if (equation.state == EquationState::kActive)
      equation.value = FindValue(stored, parts);
    return equation;
  }

 private:
  [[nodiscard]] EquationSymbol ToSymbol(EquationSymbolKind kind,
                                        std::string_view name) const {
    EquationSymbol symbol{kind, std::string(name), std::nullopt};
    const Feature* feature = nullptr;
    if (kind == EquationSymbolKind::kFeature)
      feature = FindFeature(features_, name);
    else if (const auto parts = SplitDimension(name);
             parts && kind == EquationSymbolKind::kDimension)
      feature = FindFeature(features_, parts->second);
    if (feature != nullptr) symbol.feature_id = feature->id;
    return symbol;
  }

  // The expression can also have texts that are no names.
  void AddReference(const StoredEquation& stored, std::string_view name,
                    Equation& equation) const {
    const std::string quoted = '"' + std::string(name) + '"';
    const auto is_known = [&](const EquationSymbol& symbol) {
      return symbol.name == name;
    };
    if (std::ranges::any_of(equation.references, is_known)) return;
    if (name.find('@') != std::string_view::npos) {
      equation.references.push_back(
          ToSymbol(EquationSymbolKind::kDimension, name));
      return;
    }
    const auto found = std::ranges::find(
        stored.names, quoted, &std::pair<std::string, std::string>::second);
    if (found == stored.names.end()) return;
    auto kind = EquationSymbolKind::kUnknown;
    if (found->first == name)
      kind = EquationSymbolKind::kFileProperty;
    else if (values_.IsDefined(name))
      kind = EquationSymbolKind::kGlobalVariable;
    else if (equation.state == EquationState::kActive)
      equation.state = EquationState::kUnresolved;
    equation.references.push_back(ToSymbol(kind, name));
  }

  [[nodiscard]] std::optional<DimensionValue> FindValue(
      const StoredEquation& stored, const EquationText& parts) const {
    if (stored.target == EquationSymbolKind::kDimension && stored.value) {
      const auto value = dimensions_.Find(StoredTarget(stored, parts)).value;
      if (!value || std::visit(ToNumber{}, *value) != *stored.value)
        return std::nullopt;
      return value;
    }
    if (stored.target != EquationSymbolKind::kGlobalVariable)
      return std::nullopt;
    if (const auto number = ReadNumberText(parts.expression)) {
      if (auto value = ToValue(number->first, number->second, kUnits))
        return value;
      if (number->second.empty() && HasNoUnit(stored.unit))
        return Factor{number->first};
    }
    const auto used = values_.Find(parts.target);
    if (!used) return std::nullopt;
    if (HasNoUnit(stored.unit)) return Factor{*used};
    return ToValue(*used, stored.unit, kStoredUnits);
  }

  Values values_;
  const OperandDimensions& dimensions_;
  std::span<const Feature> features_;
};

// @return Nothing if there are equations that cannot be read.
std::optional<StoredEquations> FindEquations(std::span<const uint8_t> data) {
  const auto manager = std::ranges::search(
      data, kManagerClass, {}, {},
      [](char c) -> uint8_t { return static_cast<uint8_t>(c); });
  if (manager.empty()) return StoredEquations{};
  return ReadManager(data,
                     static_cast<std::size_t>(manager.end() - data.begin()));
}

}  // namespace

std::optional<EquationStream> ReadEquations(std::span<const uint8_t> data,
                                            std::span<const Feature> features) {
  const auto stored = FindEquations(data);
  if (!stored) return std::nullopt;
  EquationStream result;
  result.equations.linked_file = stored->linked_file;
  const OperandDimensions dimensions(data, *stored);
  const EquationResolver resolver(*stored, dimensions, features);
  std::set<std::string> names;
  const auto add_dimension = [&](const EquationSymbol& symbol,
                                 std::string_view stored_name) {
    if (!symbol.feature_id) return;
    auto dimension = dimensions.Find(stored_name).dimension;
    if (dimension && names.insert(ToLower(symbol.name)).second)
      result.dimensions.push_back({*symbol.feature_id, std::move(*dimension)});
  };
  for (const auto& equation : stored->equations) {
    result.equations.equations.push_back(resolver.Resolve(equation));
    const auto& resolved = result.equations.equations.back();
    if (resolved.target)
      add_dimension(*resolved.target,
                    StoredTarget(equation, SplitText(equation.text)));
    for (const auto& reference : resolved.references)
      add_dimension(reference, reference.name);
  }
  return result;
}

std::vector<EquationSketch> FindEquationSketches(
    std::span<const uint8_t> data, std::span<const Feature> features) {
  std::vector<EquationSketch> result;
  const auto stored = FindEquations(data);
  if (!stored) return result;
  const auto add = [&](const StoredOperand& operand, std::string_view name) {
    const auto parts = SplitDimension(name);
    const auto* feature =
        parts ? FindFeature(features, parts->second) : nullptr;
    if (feature != nullptr)
      result.push_back({feature->id, operand.begin, operand.end});
  };
  for (const auto& equation : stored->equations) {
    // The text has the present name of the target.
    const auto target = SplitText(equation.text).target;
    bool is_target = equation.target == EquationSymbolKind::kDimension;
    for (const auto& operand : equation.dimensions) {
      add(operand, is_target ? target : std::string_view(operand.name));
      is_target = false;
    }
  }
  return result;
}

}  // namespace openswfeat::internal

namespace openswfeat {

const char* ToString(EquationSymbolKind kind) noexcept {
  switch (kind) {
    case EquationSymbolKind::kUnknown:
      return "unknown";
    case EquationSymbolKind::kGlobalVariable:
      return "global variable";
    case EquationSymbolKind::kDimension:
      return "dimension";
    case EquationSymbolKind::kFeature:
      return "feature";
    case EquationSymbolKind::kFileProperty:
      return "file property";
  }
  return "invalid";
}

const char* ToString(EquationState state) noexcept {
  switch (state) {
    case EquationState::kUnknown:
      return "unknown";
    case EquationState::kActive:
      return "active";
    case EquationState::kSuppressed:
      return "suppressed";
    case EquationState::kDisabled:
      return "disabled";
    case EquationState::kUnresolved:
      return "unresolved";
  }
  return "invalid";
}

}  // namespace openswfeat
