// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "feature_stream.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "object_stream.h"

// The bodies of most objects are not understood, so the stream cannot be read
// from front to back. The features are found by the object that holds the name:
// it follows the start of the feature directly.
//
// Only the first feature of a class shows the name of the class. The others
// have its number, but the number is not stored with the name. It is found by
// counting. The stream starts with the number of its first class, and every
// class and every object takes the next one. What can be recognised for certain
// gives a lower bound for the number of a class. An upper bound also counts
// everything that could be the start of an object by chance. A class is only
// reported if these bounds leave exactly one.

namespace openswfeat::internal {
namespace {

constexpr std::size_t kFirstClass = 6;  // if the stream shows its number
constexpr std::size_t kTagSize = 2;
constexpr std::size_t kLongTagSize = 6;
constexpr std::size_t kFlagsSize = 4;     // of a feature, not interpreted
constexpr std::size_t kReservedSize = 4;  // in front of the text of a feature

struct ClassDeclaration {
  std::size_t begin = 0;
  std::size_t end = 0;
  std::string_view name;
  bool is_feature = false;
};

struct Node {
  std::size_t begin = 0;        // of the feature
  std::size_t name_object = 0;  // of the object with the name
  std::size_t end = 0;          // of the fields after the name that are read
  // Number of the class. Zero if the class is declared here.
  uint32_t class_number = 0;
  std::size_t declaration = 0;  // only if the class is declared here
  Feature feature;
};

bool IsLetter(uint8_t c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
bool IsNameCharacter(uint8_t c) {
  return IsLetter(c) || (c >= '0' && c <= '9') || c == '_';
}

uint32_t U16At(std::span<const uint8_t> data, std::size_t at) {
  return data[at] | uint32_t{data[at + 1]} << 8;
}
uint32_t U32At(std::span<const uint8_t> data, std::size_t at) {
  return U16At(data, at) | U16At(data, at + 2) << 16;
}
bool HasTextAt(std::span<const uint8_t> data, std::size_t at) {
  return at + 4 <= data.size() && data[at] == 0xff && data[at + 1] == 0xfe &&
         data[at + 2] == 0xff;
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

// The number of the class of the objects that hold a name. The class itself is
// declared in another stream. There are always folders at the start.
std::optional<uint32_t> FindNameTag(
    std::span<const uint8_t> data,
    const std::vector<ClassDeclaration>& declarations) {
  std::map<uint32_t, uint32_t> uses;
  for (const auto& declaration : declarations)
    if (declaration.name.ends_with("Folder_c") &&
        HasTextAt(data, declaration.end + kTagSize)) {
      const uint32_t tag = U16At(data, declaration.end);
      if ((tag & kClassFlag) != 0 && tag != kNewClass) ++uses[tag];
    }
  const auto most = std::max_element(
      uses.begin(), uses.end(),
      [](const auto& a, auto& b) { return a.second < b.second; });
  if (most == uses.end()) return {};
  return most->first;
}

// Reads the flag that follows the text and the inputs of a feature.
Suppression ReadSuppression(Cursor in) {
  constexpr uint32_t kMaxInputs = 64;
  constexpr std::size_t kZeros = 4, kUnknown = 2;
  in.Text();
  in.Zeros(kZeros);
  in.Skip(kUnknown);
  const uint32_t inputs = in.U16();
  if (inputs > kMaxInputs) return Suppression::kUnknown;
  // An input that is stored here and not elsewhere has an unknown size.
  for (uint32_t i = 0; i < inputs; ++i)
    if (in.U16() >= kLongIndex) return Suppression::kUnknown;
  in.Zeros(kZeros);
  const uint32_t flag = in.U16();
  if (!in.ok() || flag > 1) return Suppression::kUnknown;
  return flag == 1 ? Suppression::kSuppressed : Suppression::kActive;
}

std::vector<Node> FindNodes(std::span<const uint8_t> data,
                            std::vector<ClassDeclaration>& declarations,
                            uint32_t name_tag) {
  constexpr uint32_t kMaxId = 100'000'000;
  std::map<std::size_t, std::size_t> by_end;
  for (std::size_t i = 0; i < declarations.size(); ++i)
    by_end[declarations[i].end] = i;
  std::vector<Node> result;
  for (std::size_t at = kTagSize; at + kTagSize <= data.size(); ++at) {
    if (U16At(data, at) != name_tag || !HasTextAt(data, at + kTagSize))
      continue;
    Node node;
    node.name_object = at;
    if (const auto declared = by_end.find(at); declared != by_end.end()) {
      node.declaration = declared->second;
      node.begin = declarations[declared->second].begin;
    } else if (at >= kLongTagSize &&
               U16At(data, at - kLongTagSize) == kLongIndex &&
               (U32At(data, at - 4) & kLongClassFlag) != 0) {
      node.begin = at - kLongTagSize;
      node.class_number = U32At(data, at - 4) & ~kLongClassFlag;
    } else if ((U16At(data, at - kTagSize) & kClassFlag) != 0) {
      node.begin = at - kTagSize;
      node.class_number = U16At(data, at - kTagSize) & ~kClassFlag;
    } else {
      continue;
    }
    Cursor in(data, at + kTagSize);
    auto& feature = node.feature;
    feature.name = in.Text();
    const uint32_t rolled_back = in.U32();
    in.Skip(kFlagsSize);
    feature.id = FeatureId{in.U32()};
    if (!in.ok() || rolled_back > 1 || feature.id.value > kMaxId) continue;
    node.end = in.at();
    feature.rolled_back = rolled_back == 1;
    feature.is_folder_end = feature.name.ends_with("___EndTag___");
    feature.source_offset = at + kTagSize;
    in.Skip(kReservedSize);
    feature.suppression = ReadSuppression(in);
    if (feature.suppression != Suppression::kUnknown)
      feature.suppression_source = SuppressionSource::kConfiguration;
    if (node.class_number == 0) {
      declarations[node.declaration].is_feature = true;
      feature.class_name = declarations[node.declaration].name;
    }
    result.push_back(std::move(node));
  }
  return result;
}

class ClassNumbers {
 public:
  ClassNumbers(std::span<const uint8_t> data,
               const std::vector<ClassDeclaration>& declarations,
               const std::vector<Node>& nodes)
      : declarations_(declarations), start_(U32At(data, 0)) {
    FindTags(data, nodes);
    CountCertainObjects(nodes);
    for (const auto& node : nodes)
      if (node.class_number != 0)
        uses_.try_emplace(node.class_number, node.begin);
  }

  // For each number the declarations that it can belong to.
  std::map<uint32_t, std::vector<std::size_t>> Resolve() {
    constexpr int kMaxRounds = 8;
    std::map<uint32_t, std::vector<std::size_t>> result;
    for (const int64_t count : certain_) low_.push_back(start_ + count);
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
    return result;
  }

 private:
  struct Tag {
    std::size_t at;
    int64_t number;
  };

  // Finds everything that looks like the start of an object of a known class,
  // except where the bytes are known to be something else.
  void FindTags(std::span<const uint8_t> data, const std::vector<Node>& nodes) {
    std::vector<std::pair<std::size_t, std::size_t>> known;
    for (const auto& declaration : declarations_)
      known.push_back({declaration.begin, declaration.end});
    for (const auto& node : nodes) known.push_back({node.begin, node.end});
    std::sort(known.begin(), known.end());
    auto skip = known.begin();
    for (std::size_t at = 0; at + kTagSize <= data.size(); ++at) {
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
  void CountCertainObjects(const std::vector<Node>& nodes) {
    // A class and its object take two numbers, the name of a feature one, and a
    // feature of a known class one.
    constexpr int64_t kClassAndObject = 2;
    std::vector<std::pair<std::size_t, int64_t>> objects;
    for (const auto& declaration : declarations_)
      objects.push_back({declaration.begin, kClassAndObject});
    for (const auto& node : nodes) {
      objects.push_back({node.name_object, 1});
      if (node.class_number != 0) objects.push_back({node.begin, 1});
    }
    std::sort(objects.begin(), objects.end());
    int64_t count = 0;
    auto object = objects.begin();
    for (const auto& declaration : declarations_) {
      for (; object != objects.end() && object->first < declaration.begin;
           ++object)
        count += object->second;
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
  // Whether the number can be a class that is known before declaration `end`.
  [[nodiscard]] bool IsPossible(int64_t number, std::size_t end) const {
    if (number < start_) return true;  // declared in another stream
    const auto last = std::upper_bound(
        low_.begin(), low_.begin() + static_cast<std::ptrdiff_t>(end), number);
    return last != low_.begin() &&
           number <= high_[static_cast<std::size_t>(last - low_.begin()) - 1];
  }
  void Tighten() {
    const std::size_t size = declarations_.size();
    for (std::size_t i = 0; i < size; ++i)
      high_[i] = std::min(high_[i], start_ + possible_[i]);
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
  [[nodiscard]] std::map<uint32_t, std::vector<std::size_t>> Candidates()
      const {
    std::map<uint32_t, std::vector<std::size_t>> result;
    for (const auto& [number, first_use] : uses_) {
      auto& candidates = result[number];
      for (std::size_t i = 0; i < declarations_.size(); ++i)
        if (declarations_[i].is_feature && declarations_[i].begin < first_use &&
            low_[i] <= number && number <= high_[i])
          candidates.push_back(i);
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

  const std::vector<ClassDeclaration>& declarations_;
  int64_t start_;
  std::vector<Tag> tags_;
  std::map<uint32_t, std::size_t> uses_;  // number of a class and first use
  // Numbers taken between the start and each declaration, at least and at most.
  std::vector<int64_t> certain_, possible_;
  // Bounds for the number of each declaration, both in ascending order.
  std::vector<int64_t> low_, high_;
};

}  // namespace

std::optional<std::vector<Feature>> ReadFeatureStream(
    std::span<const uint8_t> data) {
  auto declarations = FindDeclarations(data);
  const auto name_tag = FindNameTag(data, declarations);
  if (!name_tag) return {};
  auto nodes = FindNodes(data, declarations, *name_tag);
  if (nodes.empty()) return {};
  if (declarations.front().begin == kFirstClass) {
    const auto classes = ClassNumbers(data, declarations, nodes).Resolve();
    for (auto& node : nodes) {
      const auto found = classes.find(node.class_number);
      if (node.class_number == 0 || found == classes.end()) continue;
      if (found->second.size() == 1)
        node.feature.class_name = declarations[found->second.front()].name;
      else
        for (const std::size_t i : found->second)
          node.feature.possible_classes.emplace_back(declarations[i].name);
    }
  }
  // Flat patterns can be stored several times.
  std::vector<Feature> result;
  std::set<std::pair<FeatureId, std::string>> seen;
  for (auto& node : nodes)
    if (seen.insert({node.feature.id, node.feature.name}).second)
      result.push_back(std::move(node.feature));
  return result;
}

}  // namespace openswfeat::internal
