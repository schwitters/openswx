// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "face_numbers.h"

#include <algorithm>
#include <limits>
#include <set>
#include <utility>

#include "face_reader.h"
#include "object_stream.h"

// The objects of a stream are numbered in the order in which they begin. In a
// list of faces all objects are known, and so are their distances. Lists of
// edges that follow each other directly form a block with this property. The
// number of a block is limited by
//
// - classes with a known number, inside of it or elsewhere,
// - the bytes between them, which have at least the objects that declare a
//   class and at most as many as there are possible tags,
// - the references: a number inside of a block has to be that of a step, and
//   each number has to be somewhere in front of its first use.
//
// Only blocks for which one number is left are used.

namespace openswfeat::internal {
namespace {

constexpr int64_t kUnlimited = std::numeric_limits<int32_t>::max();

// Skips the fields between a list and the edge behind it. Newer files have the
// version there.
bool SkipEndOfEdge(Cursor& in, bool has_version, bool has_more) {
  constexpr uint16_t kMinVersion = 1000;
  in.Zeros(8);
  if (has_version) {
    if (in.U16() < kMinVersion) return false;
    in.Zeros(6);
  }
  if (has_more) in.Zeros(4);
  return in.ok();
}

// The number of objects between the end of a list and the beginning of the
// next one, if there is only the start of an edge between them:
//
//   8 zeros, u16 version and 6 zeros in newer files, 4 zeros in some files,
//   tag, u32 one, u32 zero, u32 number of faces, 8 bytes, kFacesMark
std::optional<int64_t> CountObjectsOfEdge(std::span<const uint8_t> data,
                                          std::size_t end, std::size_t begin) {
  constexpr std::size_t kFields = 20;
  if (end > begin || begin > data.size()) return std::nullopt;
  for (const bool has_version : {false, true})
    for (const bool has_more : {false, true}) {
      Cursor in(data.first(begin), end);
      StoredObjects objects;
      if (SkipEndOfEdge(in, has_version, has_more) &&
          SkipClass(in, data, &objects) && in.U32() == 1 && in.ok() &&
          in.at() + kFields - 4 + kFacesMark.size() == begin)
        return objects.count;
    }
  return std::nullopt;
}

// The greatest number of objects that can begin in these bytes.
int64_t CountPossibleObjects(std::span<const uint8_t> data) {
  constexpr std::size_t kHeader = 6;
  int64_t count = 0;
  for (std::size_t at = 0; at + kTagSize <= data.size();) {
    const uint32_t tag = U16At(data, at);
    if (tag == kNewClass && at + kHeader <= data.size() &&
        U16At(data, at + 2) == 1) {
      count += 2;
      at += kHeader;
    } else if (tag == kLongIndex && at + kLongTagSize <= data.size() &&
               (U32At(data, at + kTagSize) & kLongClassFlag) != 0) {
      ++count;
      at += kLongTagSize;
    } else if (tag > kClassFlag && tag != kNewClass) {
      ++count;
      at += kTagSize;
    } else {
      ++at;
    }
  }
  return count;
}

class FaceNumbers {
 public:
  FaceNumbers(std::span<const uint8_t> data,
              const std::vector<ClassDeclaration>& declarations,
              const std::vector<ClassNumberRange>& ranges,
              const std::vector<FaceList>& lists) {
    for (const auto& list : lists)
      for (const uint32_t number : list.references)
        first_uses_.try_emplace(number, list.begin);
    CollectBlocks(data, lists);
    AddDeclarations(declarations, ranges);
    CountGaps(data, declarations);
  }

  [[nodiscard]] KnownNumbers Find() {
    constexpr int kMaxRounds = 40;
    for (int round = 0; round < kMaxRounds; ++round) {
      has_changed_ = false;
      LimitByNeighbours();
      for (auto& part : parts_)
        if (part.is_block) RemoveUnfit(part);
      // Something was not understood.
      if (std::ranges::any_of(parts_,
                              [](const Part& p) { return p.low > p.high; }))
        return {};
      for (const auto& [number, first_use] : first_uses_)
        UseReference(number, first_use);
      if (!has_changed_) break;
    }
    KnownNumbers result;
    for (const auto& part : parts_) {
      // The object with a list is directly in front of the first one in it.
      for (const auto& [begin, offset] : part.lists)
        result.lists[begin] = {result.blocks.size(), offset - 1};
      if (part.is_block)
        result.blocks.push_back({part.low, part.high, part.numbers});
      if (part.low != part.high) continue;
      const auto number = [&](int64_t offset) {
        return static_cast<uint32_t>(part.low + offset);
      };
      for (const auto& [offset, face] : part.steps)
        if (face) result.faces[number(offset)] = *face;
      for (const auto& declared : part.classes)
        result.classes[number(declared.offset)] = declared.begin;
    }
    return result;
  }

 private:
  // A declaration outside of the lists, or a block of lists.
  struct Part {
    std::size_t begin = 0;
    std::size_t end = 0;
    bool is_block = false;
    /// Unknown faces can follow.
    bool is_incomplete = false;
    int64_t count = 0;  // of its objects
    std::map<int64_t, std::optional<std::size_t>> steps = {};
    std::vector<StoredObjects::Class> classes = {};
    /// The first object of each list.
    std::map<std::size_t, int64_t> lists = {};
    /// Objects between the part before and this one.
    int64_t least_gap = 0, greatest_gap = 0;
    /// Limits for the number of the first object. Both are included.
    int64_t low = 1, high = kUnlimited;
    /// What is possible, once the limits are close enough.
    std::optional<std::vector<int64_t>> numbers = std::nullopt;
  };

  void CollectBlocks(std::span<const uint8_t> data,
                     const std::vector<FaceList>& lists) {
    for (const auto& list : lists) {
      std::optional<int64_t> gap;
      if (!parts_.empty() && !parts_.back().is_incomplete)
        gap = CountObjectsOfEdge(data, parts_.back().end, list.begin);
      if (!gap) parts_.push_back({.begin = list.begin, .is_block = true});
      auto& block = parts_.back();
      const int64_t start = block.count + gap.value_or(0);
      block.lists[list.begin] = start;
      for (const auto& step : list.steps)
        block.steps[start + step.offset] = step.face;
      for (const auto& declared : list.objects.classes)
        block.classes.push_back({declared.begin, start + declared.offset});
      block.count = start + list.objects.count;
      block.end = list.end;
      block.is_incomplete = !list.is_complete;
    }
  }

  void AddDeclarations(const std::vector<ClassDeclaration>& declarations,
                       const std::vector<ClassNumberRange>& ranges) {
    std::map<std::size_t, ClassNumberRange> known;
    for (std::size_t i = 0; i < declarations.size(); ++i)
      known[declarations[i].begin] = ranges[i];
    for (auto& block : parts_)
      for (const auto& declared : block.classes)
        if (const auto found = known.find(declared.begin);
            found != known.end()) {
          block.low = std::max(block.low, found->second.low - declared.offset);
          block.high =
              std::min(block.high, found->second.high - declared.offset);
          known.erase(found);
        }
    for (const auto& [begin, range] : known)
      parts_.push_back(
          {.begin = begin, .end = begin, .low = range.low, .high = range.high});
    std::ranges::stable_sort(parts_, {}, &Part::begin);
  }

  void CountGaps(std::span<const uint8_t> data,
                 const std::vector<ClassDeclaration>& declarations) {
    auto declared = declarations.begin();
    for (std::size_t i = 1; i < parts_.size(); ++i) {
      const std::size_t begin = parts_[i - 1].end;
      // A declaration in a list that is not understood.
      const std::size_t end = std::max(begin, parts_[i].begin);
      while (declared != declarations.end() && declared->begin < begin)
        ++declared;
      for (; declared != declarations.end() && declared->begin < end;
           ++declared)
        parts_[i].least_gap += 2;
      parts_[i].greatest_gap =
          std::max(parts_[i].least_gap,
                   CountPossibleObjects(data.subspan(begin, end - begin)));
    }
  }

  void Limit(Part& part, int64_t low, int64_t high) {
    if (low > part.low) {
      part.low = low;
      has_changed_ = true;
    }
    if (high < part.high) {
      part.high = high;
      has_changed_ = true;
    }
  }

  void LimitByNeighbours() {
    for (std::size_t i = 1; i < parts_.size(); ++i) {
      const auto& before = parts_[i - 1];
      Limit(parts_[i], before.low + before.count + parts_[i].least_gap,
            before.high + before.count + parts_[i].greatest_gap);
    }
    for (std::size_t i = parts_.size(); i-- > 1;) {
      const auto& next = parts_[i];
      const int64_t count = parts_[i - 1].count;
      Limit(parts_[i - 1], next.low - next.greatest_gap - count,
            next.high - next.least_gap - count);
    }
  }

  // Whether all references into the block are to steps.
  [[nodiscard]] bool Fits(const Part& block, int64_t start) const {
    const auto end =
        first_uses_.lower_bound(static_cast<uint32_t>(start + block.count));
    for (auto use = first_uses_.lower_bound(static_cast<uint32_t>(start));
         use != end; ++use)
      if (!block.steps.contains(use->first - start)) return false;
    return true;
  }

  void RemoveUnfit(Part& block) {
    constexpr int64_t kMaxNumbers = 400;
    if (block.low > block.high || block.high - block.low > kMaxNumbers) return;
    if (!block.numbers) {
      block.numbers.emplace();
      for (int64_t start = block.low; start <= block.high; ++start)
        if (Fits(block, start)) block.numbers->push_back(start);
      has_changed_ = true;
    }
    SetNumbers(block, [&](int64_t start) {
      return start >= block.low && start <= block.high;
    });
  }

  template <typename Predicate>
  void SetNumbers(Part& block, Predicate is_possible) {
    auto& numbers = *block.numbers;
    std::erase_if(numbers, [&](int64_t start) { return !is_possible(start); });
    if (numbers.empty())
      Limit(block, kUnlimited, 0);
    else
      Limit(block, numbers.front(), numbers.back());
  }

  // If only one block can have the number, it has to have it.
  void UseReference(uint32_t number, std::size_t first_use) {
    // The limits have the order of the parts.
    auto at = std::ranges::partition_point(parts_, [&](const Part& part) {
      return part.high + part.count <= number;
    });
    if (at != parts_.begin()) --at;
    Part* only = nullptr;
    for (; at != parts_.end() && at->low <= number && at->begin <= first_use;
         ++at) {
      const auto next = std::next(at);
      if (at->is_incomplete && at->low + at->count <= number &&
          (next == parts_.end() || number < next->high))
        return;
      if (!at->is_block || at->high + at->count <= number) continue;
      if (!at->numbers) return;
      if (std::ranges::none_of(*at->numbers, [&](int64_t start) {
            return at->steps.contains(number - start);
          }))
        continue;
      if (only != nullptr) return;
      only = &*at;
    }
    if (only != nullptr)
      SetNumbers(*only, [&](int64_t start) {
        return only->steps.contains(number - start);
      });
  }

  std::vector<Part> parts_;
  // The position of the first list that has the number.
  std::map<uint32_t, std::size_t> first_uses_;
  bool has_changed_ = false;
};

}  // namespace

KnownNumbers FindFaceNumbers(std::span<const uint8_t> data,
                             const std::vector<ClassDeclaration>& declarations,
                             const std::vector<ClassNumberRange>& ranges,
                             const std::vector<FaceList>& lists) {
  if (ranges.size() != declarations.size()) return {};
  return FaceNumbers(data, declarations, ranges, lists).Find();
}

std::optional<std::vector<uint32_t>> FindListNumbers(
    const KnownNumbers& known, std::span<const std::size_t> lists,
    std::span<const uint32_t> used) {
  std::optional<std::size_t> block;
  std::vector<int64_t> offsets;
  for (const std::size_t begin : lists) {
    const auto found = known.lists.find(begin);
    if (found == known.lists.end()) return std::nullopt;
    if (block && *block != found->second.block) return std::nullopt;
    block = found->second.block;
    offsets.push_back(found->second.offset);
  }
  if (!block || used.empty()) return std::nullopt;
  const int64_t start = std::ranges::max(used) - offsets.back();
  const auto& [low, high, possible] = known.blocks[*block];
  if (start < low || start > high ||
      (possible && std::ranges::find(*possible, start) == possible->end()))
    return std::nullopt;
  std::vector<uint32_t> numbers;
  for (const int64_t offset : offsets)
    numbers.push_back(static_cast<uint32_t>(start + offset));
  const auto is_known = [&](uint32_t number) {
    return std::ranges::find(numbers, number) != numbers.end();
  };
  if (!std::ranges::all_of(used, is_known)) return std::nullopt;
  return numbers;
}

}  // namespace openswfeat::internal
