// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "component_stream.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>

#include "face_reader.h"
#include "object_stream.h"
#include "vector.h"

// A component is an object with a name, like a feature. These fields of it are
// known:
//
//   text with the name, 4 zeros, 4 bytes with flags, u32 number of the
//   FeatureId
//   u8 one, u8 has a rotation, 9 f64 rotation (if there is one), three f64
//   translation, f64 one
//   the text with the name once more, number of the object, u32 number of the
//   pattern
//   ffffffff once or twice, u32 number of the pattern, item
//
// The first number of the pattern can have no meaning. Behind that of a
// component that no pattern has made, there are other fields. The item of a
// linear or circular pattern and of a mirror is
//
//   tag, u32 position in the first direction, u32 position in the second one or
//   ffffffff, 9 zeros, number of the object that is repeated
//
// and that of a pattern that follows points or another pattern can also be
//
//   tag, u32 position, number of the object that is repeated, 8 zeros
//
// The feature of a pattern or a mirror has the numbers of what it repeats:
//
//   tag of a list, u16 count, the numbers, 12, 16 or 20 zeros
//
// In a pattern that follows another one, u16 zero and a tag can be in front of
// these zeros.
//
// In a linear or circular pattern, a second list follows. It has the numbers of
// the components of another pattern instead of the number of that pattern:
//
//   tag, number of the feature, tag of a list, u16 count, the numbers

namespace openswfeat::internal {
namespace {

constexpr uint32_t kNone = 0xffffffff;

struct ComponentName {
  std::string name;
  FeatureId id;
  std::size_t text = 0;
  /// Behind the number of the FeatureId.
  std::size_t end = 0;
};

// Whether the name ends with the number of the instance, as in "bolt-3".
bool IsComponentName(std::string_view name) {
  const auto dash = name.rfind('-');
  return dash != name.npos && dash > 0 && dash + 1 < name.size() &&
         name.find_first_not_of("0123456789", dash + 1) == name.npos;
}

std::optional<ComponentName> ReadName(std::span<const uint8_t> data,
                                      std::size_t at) {
  constexpr std::size_t kNameZeros = 4;
  constexpr uint32_t kFlagsMask = 0x7fffff00, kFlags = 0x40000000;
  if (!HasTextAt(data, at)) return std::nullopt;
  Cursor in(data, at);
  ComponentName result{.name = in.Text(), .id = {}, .text = at};
  in.Zeros(kNameZeros);
  const uint32_t flags = in.U32();
  result.id = FeatureId{in.U32()};
  result.end = in.at();
  if (!in.ok() || (flags & kFlagsMask) != kFlags || result.id.value == 0 ||
      result.id.value == kNone || !IsComponentName(result.name))
    return std::nullopt;
  return result;
}

std::optional<BodyTransform> ReadPlacementAt(std::span<const uint8_t> data,
                                             std::size_t at) {
  if (at + 2 > data.size() || data[at] != 1 || data[at + 1] > 1)
    return std::nullopt;
  Cursor in(data, at + 2);
  // The stream multiplies the point from the left, so its rows are columns.
  Rotation stored{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
  if (data[at + 1] == 1)
    for (auto& row : stored) row = ReadVector(in);
  const auto translation = ReadVector(in);
  if (in.F64() != 1 || !in.ok() || !IsPoint(translation) || !IsRotation(stored))
    return std::nullopt;
  BodyTransform result;
  for (std::size_t i = 0; i < stored.size(); ++i)
    for (std::size_t j = 0; j < stored.size(); ++j)
      result.rotation[i][j] = stored[j][i];
  result.translation = ToPoint(translation);
  return result;
}

// Returns nothing if there are several possible places.
std::optional<BodyTransform> FindPlacement(std::span<const uint8_t> data,
                                           std::size_t begin, std::size_t end) {
  std::optional<BodyTransform> result;
  for (std::size_t at = begin; at < end; ++at) {
    const auto placement = ReadPlacementAt(data.first(end), at);
    if (!placement) continue;
    if (result) return std::nullopt;
    result = placement;
  }
  return result;
}

// @param at Behind the tag of the item.
std::optional<ComponentOrigin> ReadGridItem(std::span<const uint8_t> data,
                                            std::size_t at) {
  constexpr std::size_t kZeros = 9;
  ComponentOrigin origin;
  Cursor in(data, at);
  origin.position.first = in.U32();
  if (const uint32_t second = in.U32(); second != kNone)
    origin.position.second = second;
  in.Zeros(kZeros);
  const auto seed = ReadNumber(in);
  if (!seed) return std::nullopt;
  origin.seed_number = *seed;
  return origin;
}

// @param at As above.
std::optional<ComponentOrigin> ReadListItem(std::span<const uint8_t> data,
                                            std::size_t at) {
  constexpr std::size_t kZeros = 8;
  ComponentOrigin origin;
  Cursor in(data, at);
  origin.position.first = in.U32();
  const auto seed = ReadNumber(in);
  in.Zeros(kZeros);
  if (!in.ok() || !seed) return std::nullopt;
  origin.seed_number = *seed;
  return origin;
}

const StoredComponent* FindComponent(
    const std::vector<StoredComponent>& components, uint32_t number) {
  const auto found =
      std::ranges::find(components, number, &StoredComponent::number);
  return found == components.end() ? nullptr : &*found;
}

struct ItemPlace {
  FeatureId pattern;
  std::size_t at = 0;  // behind the tag
};

// @param begin Behind the number of the object.
// @param patterns All patterns and mirrors.
std::optional<ItemPlace> FindItem(std::span<const uint8_t> data,
                                  std::size_t begin,
                                  std::span<const FeatureId> patterns) {
  constexpr std::size_t kMaxFieldsSize = 100;
  const std::size_t last = std::min(data.size(), begin + kMaxFieldsSize);
  for (std::size_t at = begin; at < last; ++at) {
    Cursor in(data, at);
    if (in.U32() != kNone) continue;
    const FeatureId pattern{in.U32()};
    if (std::ranges::find(patterns, pattern) == patterns.end() ||
        !SkipClass(in, data))
      continue;
    return ItemPlace{pattern, in.at()};
  }
  return std::nullopt;
}

struct FoundComponent {
  StoredComponent component;
  std::optional<ItemPlace> item;
  std::size_t end = 0;
};

// @param end Where the name of the next component is.
std::optional<FoundComponent> ReadComponent(
    std::span<const uint8_t> data, const ComponentName& name, std::size_t end,
    std::span<const FeatureId> patterns) {
  constexpr std::size_t kFieldsSize = 12;  // behind the text
  const auto text = data.subspan(name.text, name.end - kFieldsSize - name.text);
  const auto part = data.first(end);
  const auto again = std::ranges::search(part.subspan(name.end), text);
  if (again.empty()) return std::nullopt;
  const auto again_at = static_cast<std::size_t>(again.begin() - part.begin());
  Cursor in(part, again_at + text.size());
  const auto number = ReadNumber(in);
  if (!number) return std::nullopt;
  const auto item = FindItem(part, in.at(), patterns);
  return FoundComponent{
      {.component = {name.id, name.name},
       .number = *number,
       .placement = FindPlacement(part, name.end, again_at),
       .made_by = item ? std::optional(item->pattern) : std::nullopt,
       .origin = std::nullopt},
      item,
      end};
}

// Only one of the two kinds of items has the number of a component.
std::optional<ComponentOrigin> FindOrigin(
    std::span<const uint8_t> data, const FoundComponent& found,
    const std::vector<StoredComponent>& components) {
  if (!found.item) return std::nullopt;
  const auto part = data.first(found.end);
  auto grid = ReadGridItem(part, found.item->at);
  if (grid && FindComponent(components, grid->seed_number) == nullptr)
    grid.reset();
  auto list = ReadListItem(part, found.item->at);
  if (list && FindComponent(components, list->seed_number) == nullptr)
    list.reset();
  if (grid && list) return std::nullopt;
  return grid ? grid : list;
}

// Reads a list from its tag up to its last number.
std::optional<std::vector<uint32_t>> ReadNumbers(
    Cursor& in, std::span<const uint8_t> data) {
  constexpr uint32_t kMaxCount = 10000;
  if (!SkipClass(in, data)) return std::nullopt;
  const uint32_t count = in.U16();
  if (!in.ok() || count == 0 || count > kMaxCount) return std::nullopt;
  std::vector<uint32_t> numbers;
  for (uint32_t i = 0; i < count; ++i) {
    const auto number = ReadNumber(in);
    if (!number) return std::nullopt;
    numbers.push_back(*number);
  }
  return numbers;
}

std::optional<StoredSeeds> ReadSeeds(std::span<const uint8_t> data,
                                     std::size_t at) {
  constexpr std::size_t kMinZeros = 12, kZerosStep = 4, kMaxSteps = 2;
  constexpr std::size_t kNoObjectSize = 2;
  Cursor in(data, at);
  auto numbers = ReadNumbers(in, data);
  if (!numbers) return std::nullopt;
  const Cursor behind = in;
  in.Zeros(kMinZeros);
  if (!in.ok()) {
    in = behind;
    in.Zeros(kNoObjectSize);
    if (!in.ok() || !SkipClass(in, data)) return std::nullopt;
    in.Zeros(kMinZeros);
    if (!in.ok()) return std::nullopt;
  }
  for (std::size_t i = 0; i < kMaxSteps; ++i) {
    Cursor more = in;
    more.Zeros(kZerosStep);
    if (!more.ok()) break;
    in = more;
  }
  StoredSeeds seeds{
      .numbers = std::move(*numbers), .components = {}, .end = in.at()};
  if (!SkipClass(in, data) || !ReadNumber(in)) return seeds;
  if (auto components = ReadNumbers(in, data)) {
    seeds.components = std::move(components);
    seeds.end = in.at();
  }
  return seeds;
}

}  // namespace

std::vector<StoredComponent> ReadComponents(
    std::span<const uint8_t> configuration_data,
    std::span<const FeatureId> patterns) {
  std::vector<ComponentName> names;
  for (std::size_t at = 0; at < configuration_data.size(); ++at) {
    auto name = ReadName(configuration_data, at);
    if (!name) continue;
    at = name->end - 1;
    names.push_back(std::move(*name));
  }
  std::vector<FoundComponent> found;
  std::vector<StoredComponent> components;
  for (std::size_t i = 0; i < names.size(); ++i) {
    const std::size_t end =
        i + 1 < names.size() ? names[i + 1].text : configuration_data.size();
    auto component = ReadComponent(configuration_data, names[i], end, patterns);
    if (!component) continue;
    components.push_back(component->component);
    found.push_back(std::move(*component));
  }
  for (std::size_t i = 0; i < found.size(); ++i)
    components[i].origin = FindOrigin(configuration_data, found[i], components);
  return components;
}

std::optional<StoredSeeds> FindSeeds(
    std::span<const uint8_t> data, std::size_t begin, std::size_t end,
    const std::vector<StoredComponent>& components) {
  // Between the name and the list are the parents of the feature, with one
  // number for each.
  constexpr std::size_t kMaxDistance = 4000;
  const auto is_component = [&](uint32_t number) {
    return FindComponent(components, number) != nullptr;
  };
  const auto part = data.first(end);
  const std::size_t last = std::min(end, begin + kMaxDistance);
  std::optional<StoredSeeds> incomplete;
  for (std::size_t at = begin; at < last; ++at) {
    auto seeds = ReadSeeds(part, at);
    if (!seeds) continue;
    if (seeds->components &&
        !std::ranges::all_of(*seeds->components, is_component))
      seeds->components.reset();
    if (seeds->components || std::ranges::all_of(seeds->numbers, is_component))
      return seeds;
    if (!incomplete && std::ranges::any_of(seeds->numbers, is_component))
      incomplete = std::move(seeds);
  }
  return incomplete;
}

RepeatedComponents ToRepeatedComponents(
    const StoredSeeds& seeds, FeatureId pattern,
    std::span<const SkippedInstance> skipped,
    const std::vector<StoredComponent>& components) {
  RepeatedComponents result;
  for (const uint32_t number : seeds.numbers)
    if (FindComponent(components, number) == nullptr) ++result.unreadable;
  const auto& numbers = seeds.components.value_or(seeds.numbers);
  for (const uint32_t number : numbers) {
    const auto* seed = FindComponent(components, number);
    if (seed == nullptr) continue;
    result.seeds.push_back(seed->component);
    if (std::ranges::find(seeds.numbers, number) != seeds.numbers.end() ||
        !seed->made_by)
      continue;
    auto& patterns = result.seed_patterns;
    if (std::ranges::find(patterns, *seed->made_by) == patterns.end())
      patterns.push_back(*seed->made_by);
  }
  // Otherwise it is not certain which patterns these are.
  if (result.seed_patterns.size() == result.unreadable)
    result.unreadable = 0;
  else
    result.seed_patterns.clear();

  for (const auto& stored : components) {
    if (stored.made_by != pattern) continue;
    GeneratedComponent generated;
    generated.component = stored.component;
    generated.placement = stored.placement;
    if (const auto& origin = stored.origin) {
      const SkippedInstance instance{origin->position.first,
                                     origin->position.second};
      if (std::ranges::find(skipped, instance) != skipped.end()) continue;
      generated.position = origin->position;
      if (std::ranges::find(numbers, origin->seed_number) != numbers.end())
        if (const auto* seed = FindComponent(components, origin->seed_number))
          generated.seed = seed->component;
    }
    result.generated.push_back(std::move(generated));
  }
  return result;
}

}  // namespace openswfeat::internal

namespace openswfeat {

bool IsComplete(const RepeatedComponents& components) {
  const auto is_known = [](const GeneratedComponent& generated) {
    return generated.seed && generated.placement;
  };
  if (components.unreadable > 0 ||
      !std::ranges::all_of(components.generated, is_known))
    return false;
  const auto& mirror = components.mirror;
  return !mirror || (mirror->center &&
                     std::ranges::all_of(mirror->orientations,
                                         [](const auto& orientation) {
                                           return orientation.has_value();
                                         }));
}

const char* ToString(MirroredOrientation orientation) noexcept {
  switch (orientation) {
    case MirroredOrientation::kReversedZ:
      return "reversed z";
    case MirroredOrientation::kReversedX:
      return "reversed x";
    case MirroredOrientation::kReversedY:
      return "reversed y";
    case MirroredOrientation::kReversedAll:
      return "reversed all";
  }
  return "unknown";
}

const char* ToString(MirroredCenter center) noexcept {
  switch (center) {
    case MirroredCenter::kCenterOfMass:
      return "center of mass";
    case MirroredCenter::kCenterOfBoundingBox:
      return "center of bounding box";
    case MirroredCenter::kOrigin:
      return "origin";
  }
  return "unknown";
}

}  // namespace openswfeat
