// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "class_numbers.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <utility>

#include "object_stream.h"

namespace openswfeat::internal {
namespace {

// Position of the first class. Up to SolidWorks 2014, the stream does not show
// its number.
constexpr std::size_t kFirstClass = 6, kFirstClassWithoutNumber = 2;

bool IsLetter(uint8_t c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
bool IsNameCharacter(uint8_t c) {
  return IsLetter(c) || (c >= '0' && c <= '9') || c == '_';
}

// Whether the list at the start of the stream begins with objects that another
// stream has stored already. They take no numbers.
//
// @param begin Of the first class.
// @param first The number of the first class.
bool HasOnlyStoredObjects(std::span<const uint8_t> data, std::size_t begin,
                          uint32_t first) {
  if (begin < kFirstClass || (begin - kFirstClass) % kTagSize != 0)
    return false;
  for (std::size_t at = kFirstClass; at < begin; at += kTagSize)
    if (const uint32_t number = U16At(data, at); number == 0 || number >= first)
      return false;
  return true;
}

class ClassNumbers {
 public:
  ClassNumbers(std::span<const uint8_t> data,
               const std::vector<ClassDeclaration>& declarations,
               const std::vector<KnownObject>& objects,
               const AllowedClasses& allowed)
      : declarations_(declarations), allowed_(allowed) {
    FindTags(data, objects);
    CountCertainObjects(objects);
    for (const auto& object : objects)
      if (object.class_number != 0)
        all_uses_.try_emplace(object.class_number,
                              Use{object.begin, object.kind});
  }

  /// @param start The number of the first class.
  ResolvedClasses Resolve(ClassNumberRange start) {
    constexpr int kMaxRounds = 8;
    start_ = start;
    // Smaller numbers can belong to classes of another stream.
    uses_ = all_uses_;
    std::erase_if(uses_, [&](const auto& use) {
      return use.first <
             (use.second.kind == ObjectKind::kFeature ? start.low : start.high);
    });
    std::map<uint32_t, std::vector<std::size_t>> result;
    low_.clear();
    for (const int64_t count : certain_) low_.push_back(start.low + count);
    high_.assign(declarations_.size(), std::numeric_limits<int32_t>::max());
    for (int round = 0; round < kMaxRounds; ++round) {
      const auto old_low = low_;
      const auto old_high = high_;
      CountPossibleObjects();
      Tighten();
      // Bounds that exclude each other mean that a count is wrong.
      for (std::size_t i = 0; i < low_.size(); ++i)
        if (low_[i] > high_[i]) return {};
      result = Candidates();
      for (const auto& [number, candidates] : result)
        if (candidates.size() == 1)
          low_[candidates.front()] = high_[candidates.front()] = number;
      if (low_ == old_low && high_ == old_high) break;
    }
    ResolvedClasses resolved{std::move(result), {}, FindTakenNumbers()};
    for (std::size_t i = 0; i < low_.size(); ++i)
      resolved.ranges.push_back({low_[i], high_[i]});
    return resolved;
  }

  /// Tries all numbers that the first class can have. The classes of features
  /// have to be declared in this stream.
  ResolvedClasses ResolveWithoutStart() {
    const auto least =
        std::ranges::find(all_uses_, ObjectKind::kFeature,
                          [](const auto& use) { return use.second.kind; });
    if (least == all_uses_.end()) return {};
    ResolvedClasses result;
    attempts_ = 0;
    CollectStarts({1, least->first}, result);
    if (attempts_ > kMaxAttempts) return {};
    return result;
  }

 private:
  struct Use {
    std::size_t begin;
    ObjectKind kind;
  };
  struct Tag {
    std::size_t at;
    int64_t number;
  };

  [[nodiscard]] bool ResolvesFeatures(const ResolvedClasses& classes) const {
    return !classes.ranges.empty() &&
           std::ranges::all_of(all_uses_, [&](const auto& use) {
             return use.second.kind != ObjectKind::kFeature ||
                    classes.by_number.contains(use.first);
           });
  }
  // Halves the range until each number is excluded or known to be possible.
  // Gives up if this takes too long, which only damaged streams need.
  void CollectStarts(ClassNumberRange range, ResolvedClasses& result) {
    if (++attempts_ > kMaxAttempts) return;
    auto classes = Resolve(range);
    if (!ResolvesFeatures(classes)) return;
    if (range.low == range.high) {
      Merge(std::move(classes), result);
      return;
    }
    const int64_t middle = range.low + (range.high - range.low) / 2;
    CollectStarts({range.low, middle}, result);
    CollectStarts({middle + 1, range.high}, result);
  }
  // Keeps everything that is possible in one of the two cases.
  static void Merge(ResolvedClasses classes, ResolvedClasses& result) {
    if (result.ranges.empty()) {
      result = std::move(classes);
      return;
    }
    std::vector<std::size_t> possible;
    std::ranges::set_union(result.taken.possible, classes.taken.possible,
                           std::back_inserter(possible));
    result.taken.possible = std::move(possible);
    for (std::size_t i = 0; i < result.ranges.size(); ++i) {
      auto& range = result.ranges[i];
      range.low = std::min(range.low, classes.ranges[i].low);
      range.high = std::max(range.high, classes.ranges[i].high);
    }
    std::erase_if(result.by_number, [&](auto& entry) {
      const auto other = classes.by_number.find(entry.first);
      if (other == classes.by_number.end()) return true;
      std::vector<std::size_t> both;
      std::ranges::set_union(entry.second, other->second,
                             std::back_inserter(both));
      entry.second = std::move(both);
      return false;
    });
  }

  // Finds everything that looks like the start of an object of a known class,
  // except where the bytes are known to be something else.
  void FindTags(std::span<const uint8_t> data,
                const std::vector<KnownObject>& objects) {
    std::vector<std::pair<std::size_t, std::size_t>> known;
    for (const auto& declaration : declarations_)
      known.push_back({declaration.begin, declaration.end});
    for (const auto& object : objects)
      known.push_back({object.begin, object.end});
    std::sort(known.begin(), known.end());
    auto skip = known.begin();
    // Only the number of the first class can be in front of it.
    for (std::size_t at = declarations_.front().begin;
         at + kTagSize <= data.size(); ++at) {
      while (skip != known.end() && skip->second <= at) ++skip;
      if (skip != known.end() && skip->first <= at) {
        at = skip->second - 1;
        continue;
      }
      const uint32_t tag = U16At(data, at);
      if (tag == kLongIndex && at + kLongTagSize <= data.size() &&
          (U32At(data, at + kTagSize) & kLongClassFlag) != 0)
        tags_.push_back({at, U32At(data, at + kTagSize) & ~kLongClassFlag});
      else if (tag > kClassFlag && tag != kNewClass)
        tags_.push_back({at, tag & ~kClassFlag});
    }
  }
  void CountCertainObjects(const std::vector<KnownObject>& objects) {
    // A class and its object take two numbers, the name of a feature one, and a
    // feature of a known class one.
    constexpr int64_t kClassAndObject = 2;
    std::vector<std::pair<std::size_t, int64_t>> numbers;
    for (const auto& declaration : declarations_)
      numbers.push_back({declaration.begin, kClassAndObject});
    for (const auto& object : objects) {
      if (object.name_object) numbers.push_back({*object.name_object, 1});
      if (object.class_number != 0) numbers.push_back({object.begin, 1});
    }
    std::sort(numbers.begin(), numbers.end());
    for (const auto& [position, taken] : numbers)
      certain_positions_.insert(certain_positions_.end(),
                                static_cast<std::size_t>(taken), position);
    int64_t count = 0;
    auto next = numbers.begin();
    for (const auto& declaration : declarations_) {
      for (; next != numbers.end() && next->first < declaration.begin; ++next)
        count += next->second;
      certain_.push_back(count);
    }
  }
  void CountPossibleObjects() {
    possible_ = certain_;
    int64_t count = 0;
    std::size_t next = 0;
    for (std::size_t i = 0; i < declarations_.size(); ++i) {
      for (; next < tags_.size() && tags_[next].at < declarations_[i].begin;
           ++next)
        if (IsPossible(tags_[next].number, i)) ++count;
      possible_[i] += count;
    }
  }
  [[nodiscard]] TakenNumbers FindTakenNumbers() const {
    std::vector<std::size_t> tags;
    std::size_t declared = 0;
    for (const auto& tag : tags_) {
      while (declared < declarations_.size() &&
             declarations_[declared].begin <= tag.at)
        ++declared;
      if (IsPossible(tag.number, declared)) tags.push_back(tag.at);
    }
    TakenNumbers result{certain_positions_, {}};
    std::ranges::merge(certain_positions_, tags,
                       std::back_inserter(result.possible));
    return result;
  }
  // Whether the number can be a class that is known before declaration `end`.
  [[nodiscard]] bool IsPossible(int64_t number, std::size_t end) const {
    if (number < start_.high) return true;  // declared in another stream
    const auto last = std::upper_bound(
        low_.begin(), low_.begin() + static_cast<std::ptrdiff_t>(end), number);
    return last != low_.begin() &&
           number <= high_[static_cast<std::size_t>(last - low_.begin()) - 1];
  }
  void Tighten() {
    const std::size_t size = declarations_.size();
    for (std::size_t i = 0; i < size; ++i)
      high_[i] = std::min(high_[i], start_.high + possible_[i]);
    for (std::size_t i = 1; i < size; ++i) {
      low_[i] = std::max(low_[i], low_[i - 1] + certain_[i] - certain_[i - 1]);
      high_[i] =
          std::min(high_[i], high_[i - 1] + possible_[i] - possible_[i - 1]);
    }
    for (std::size_t i = size - 1; i > 0; --i) {
      low_[i - 1] =
          std::max(low_[i - 1], low_[i] - (possible_[i] - possible_[i - 1]));
      high_[i - 1] =
          std::min(high_[i - 1], high_[i] - (certain_[i] - certain_[i - 1]));
    }
  }
  [[nodiscard]] bool IsAllowed(uint32_t number, std::string_view name) const {
    const auto names = allowed_.find(number);
    return names == allowed_.end() || names->second.contains(name);
  }
  [[nodiscard]] std::map<uint32_t, std::vector<std::size_t>> Candidates()
      const {
    std::map<uint32_t, std::vector<std::size_t>> result;
    for (const auto& [number, first_use] : uses_) {
      auto& candidates = result[number];
      for (std::size_t i = 0; i < declarations_.size(); ++i)
        if (declarations_[i].kind == first_use.kind &&
            declarations_[i].begin < first_use.begin && low_[i] <= number &&
            number <= high_[i] && IsAllowed(number, declarations_[i].name))
          candidates.push_back(i);
      // The class is not declared where it can be recognised. This says nothing
      // about the others.
      if (candidates.empty()) result.erase(number);
    }
    // Neighbours have to fit together.
    for (bool changed = true; changed;) {
      changed = false;
      for (auto a = result.begin(); a != result.end(); ++a) {
        const auto b = std::next(a);
        if (b == result.end()) break;
        const int64_t distance = int64_t{b->first} - a->first;
        const auto fits = [&](std::size_t i, std::size_t j) {
          return i < j && certain_[j] - certain_[i] <= distance &&
                 distance <= possible_[j] - possible_[i];
        };
        const auto removed =
            std::erase_if(a->second,
                          [&](std::size_t i) {
                            return std::none_of(
                                b->second.begin(), b->second.end(),
                                [&](std::size_t j) { return fits(i, j); });
                          }) +
            std::erase_if(b->second, [&](std::size_t j) {
              return std::none_of(a->second.begin(), a->second.end(),
                                  [&](std::size_t i) { return fits(i, j); });
            });
        changed = changed || removed > 0;
      }
    }
    return result;
  }

  // Real files needed up to 657.
  static constexpr int kMaxAttempts = 2000;

  const std::vector<ClassDeclaration>& declarations_;
  const AllowedClasses& allowed_;
  ClassNumberRange start_;
  int attempts_ = 0;
  std::vector<Tag> tags_;
  // Number of a class and first use.
  std::map<uint32_t, Use> all_uses_, uses_;
  // Numbers taken between the start and each declaration, at least and at most.
  std::vector<int64_t> certain_, possible_;
  std::vector<std::size_t> certain_positions_;  // see TakenNumbers
  // Bounds for the number of each declaration, both in ascending order.
  std::vector<int64_t> low_, high_;
};

}  // namespace

uint32_t U16At(std::span<const uint8_t> data, std::size_t at) {
  return data[at] | uint32_t{data[at + 1]} << 8;
}
uint32_t U32At(std::span<const uint8_t> data, std::size_t at) {
  return U16At(data, at) | U16At(data, at + 2) << 16;
}

std::vector<ClassDeclaration> FindDeclarations(std::span<const uint8_t> data) {
  constexpr std::size_t kHeader = 6, kMinName = 5, kMaxName = 128;
  std::vector<ClassDeclaration> result;
  for (std::size_t at = 0; at + kHeader < data.size();) {
    const std::size_t size = U16At(data, at + 4);
    const std::size_t name = at + kHeader;
    if (U16At(data, at) != kNewClass || size < kMinName || size > kMaxName ||
        size > data.size() - name || !IsLetter(data[name]) ||
        !std::all_of(data.begin() + static_cast<std::ptrdiff_t>(name),
                     data.begin() + static_cast<std::ptrdiff_t>(name + size),
                     IsNameCharacter)) {
      ++at;
      continue;
    }
    result.push_back(
        {at,
         name + size,
         {reinterpret_cast<const char*>(data.data()) + name, size}});
    at = name + size;
  }
  return result;
}

TagFinder::TagFinder(std::span<const uint8_t> data,
                     const std::vector<ClassDeclaration>& declarations)
    : data_(data), declarations_(declarations) {
  for (std::size_t i = 0; i < declarations.size(); ++i)
    by_end_[declarations[i].end] = i;
}

std::optional<KnownObject> TagFinder::EndingAt(std::size_t end) const {
  KnownObject object;
  object.end = end;
  if (const auto declared = by_end_.find(end); declared != by_end_.end()) {
    object.declaration = declared->second;
    object.begin = declarations_[declared->second].begin;
    return object;
  }
  if (end > data_.size() || end < kTagSize) return {};
  if (end >= kLongTagSize && U16At(data_, end - kLongTagSize) == kLongIndex &&
      (U32At(data_, end - 4) & kLongClassFlag) != 0) {
    object.begin = end - kLongTagSize;
    object.class_number = U32At(data_, end - 4) & ~kLongClassFlag;
    return object;
  }
  const uint32_t tag = U16At(data_, end - kTagSize);
  if (tag <= kClassFlag || tag == kNewClass) return {};
  object.begin = end - kTagSize;
  object.class_number = tag & ~kClassFlag;
  return object;
}

ClassNumberRange TakenNumbers::CountBetween(std::size_t begin,
                                            std::size_t end) const {
  const auto count = [&](const std::vector<std::size_t>& positions) {
    return std::ranges::lower_bound(positions, end) -
           std::ranges::lower_bound(positions, begin);
  };
  return {count(certain), count(possible)};
}

ResolvedClasses ResolveClassNumbers(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const std::vector<KnownObject>& objects, const AllowedClasses& allowed) {
  if (declarations.empty()) return {};
  ClassNumbers numbers(data, declarations, objects, allowed);
  const std::size_t begin = declarations.front().begin;
  if (begin == kFirstClassWithoutNumber) return numbers.ResolveWithoutStart();
  if (begin < kFirstClass) return {};
  const uint32_t first = U32At(data, 0);
  if (!HasOnlyStoredObjects(data, begin, first)) return {};
  return numbers.Resolve({first, first});
}

ResolvedClasses ResolveConfigurationClasses(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations,
    const std::vector<KnownObject>& objects, uint32_t first_number,
    const AllowedClasses& allowed) {
  if (declarations.empty() || declarations.front().begin != 0) return {};
  return ClassNumbers(data, declarations, objects, allowed)
      .Resolve({first_number, first_number});
}

std::set<std::string_view> PossibleClasses(const StreamClasses& classes,
                                           const KnownObject& object) {
  const auto& declarations = classes.declarations;
  if (object.class_number == 0) return {declarations[object.declaration].name};
  const auto& ranges = classes.numbers.ranges;
  std::set<std::string_view> names;
  if (ranges.empty()) return names;
  const uint32_t number = object.class_number;
  for (std::size_t i = 0; i < ranges.size(); ++i)
    if (declarations[i].begin < object.begin && number >= ranges[i].low &&
        number <= ranges[i].high)
      names.insert(declarations[i].name);
  if (number < classes.numbers.FirstNumber())
    for (const auto& declaration : classes.earlier_declarations)
      names.insert(declaration.name);
  return names;
}

}  // namespace openswfeat::internal
