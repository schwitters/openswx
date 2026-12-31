// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "component_chain.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <tuple>
#include <utility>

namespace openswfeat::internal {
namespace {

constexpr std::size_t kConfiguration = 0, kFeatures = 1;
// From the number of moChainComponent_c. Each class is followed by its object.
constexpr std::size_t kChainOffset = 0, kReferenceOffset = 2, kListOffset = 4;

void SkipMark(Cursor& in) {
  if (const uint32_t mark = in.U16(); mark != 0 && mark != 2) in.Fail();
}

bool Contains(const ClassNumberRange& range, int64_t number) {
  return range.low <= number && number <= range.high;
}

void Limit(const ClassNumberRange& other, ClassNumberRange& range) {
  range.low = std::max(range.low, other.low);
  range.high = std::min(range.high, other.high);
}

}  // namespace

ComponentChains::ComponentChains(const NumberedStream& configuration,
                                 const NumberedStream& features,
                                 const std::vector<StoredComponent>& components,
                                 uint32_t chain_class)
    : streams_{configuration, features},
      components_(components),
      chain_class_(chain_class),
      declared_(FindDeclared()) {
  if (!declared_) return;
  FindChains();
  FindNumbers();
  FindUses();
  MatchUses();
}

std::optional<ComponentPath> ComponentChains::Read(Cursor& in) const {
  constexpr std::size_t kEnd = 4;
  if (!declared_ || !SkipTag(in, kFeatures, kChainOffset)) {
    in.Fail();
    return std::nullopt;
  }
  SkipMark(in);
  Cursor stored = in;
  std::optional<ComponentPath> path;
  if (const auto number = ReadNumber(stored)) {
    in = stored;
    path = FindPath(*number);
  } else {
    int64_t count = 0;
    if (const auto steps = ReadChain(in, kFeatures, count))
      path = Resolve(*steps);
    else
      in.Fail();
  }
  in.Skip(kEnd);
  return in.ok() ? path : std::nullopt;
}

std::optional<ComponentPath> ComponentChains::FindPath(uint32_t number) const {
  const auto use = uses_.find(number);
  if (use == uses_.end()) return std::nullopt;
  std::optional<ComponentPath> result;
  for (const std::size_t i : use->second.chains) {
    auto path = Resolve(chains_[i].steps);
    if (!path || (result && result != path)) return std::nullopt;
    result = std::move(path);
  }
  return result;
}

std::optional<ComponentChains::Declared> ComponentChains::FindDeclared() const {
  constexpr std::size_t kMark = 2;
  for (std::size_t stream = 0; stream < streams_.size(); ++stream) {
    const auto& all = streams_[stream].declarations;
    for (std::size_t i = 0; i + 2 < all.size(); ++i)
      if (all[i].name == "moChainComponent_c" &&
          all[i + 1].name == "moReferenceChain_c" &&
          all[i + 2].name == "moExtFeatureList_c" &&
          all[i + 1].begin == all[i].end + kMark &&
          all[i + 2].begin == all[i + 1].end + kMark)
        return Declared{stream, i};
  }
  return std::nullopt;
}

bool ComponentChains::SkipTag(Cursor& in, std::size_t stream,
                              std::size_t offset) const {
  if (stream == declared_->stream) {
    const auto& declaration =
        streams_[stream].declarations[declared_->index + offset / 2];
    if (in.at() == declaration.begin) {
      in.Skip(declaration.end - declaration.begin);
      return in.ok();
    }
  }
  return ReadClassTag(in) == chain_class_ + offset;
}

ComponentChains::Step ComponentChains::ReadStep(Cursor& in, int64_t& offset) {
  constexpr std::size_t kDocument = 7;
  // Each text of its own takes a number.
  const auto read_text = [&in, &offset]() -> std::string {
    if (ReadStoredNumber(in)) return {};
    ++offset;
    return in.Text();
  };
  Step step;
  step.offset = offset++;
  read_text();
  read_text();
  in.Skip(kDocument);
  for (int i = 0; i < 3; ++i) in.Text();
  Cursor newer = in;
  if (newer.U8() == 0) in = newer;
  in.Text();
  in.Skip(4 + 1);
  step.component.id = FeatureId{in.U32()};
  step.component.name = read_text();
  if (!ReadStoredNumber(in) || step.component.id.value == 0) in.Fail();
  in.Skip(4);
  return step;
}

std::optional<std::vector<ComponentChains::Step>> ComponentChains::ReadChain(
    Cursor& in, std::size_t stream, int64_t& count) const {
  constexpr uint32_t kMaxDepth = 64, kEnd = 0xffffffff;
  const bool is_declared = in.at() + kTagSize <= streams_[stream].data.size() &&
                           U16At(streams_[stream].data, in.at()) == kNewClass;
  if (!SkipTag(in, stream, kReferenceOffset)) return std::nullopt;
  SkipMark(in);
  if (!SkipTag(in, stream, kListOffset)) return std::nullopt;
  const uint32_t depth = in.U32();
  if (depth == 0 || depth > kMaxDepth) return std::nullopt;
  std::vector<Step> steps;
  // The list has the number behind that of the chain, or its class has it.
  int64_t offset = is_declared ? 3 : 2;
  for (uint32_t i = 0; i < depth && in.ok(); ++i) {
    const auto number = ReadStoredNumber(in);
    if (number == 0U) in.Fail();
    if (number)
      steps.push_back({.number = *number, .component = {}, .offset = 0});
    else
      steps.push_back(ReadStep(in, offset));
  }
  in.Skip(4);
  in.Text();
  if (in.U32() != kEnd || !in.ok()) return std::nullopt;
  count = offset;
  return steps;
}

void ComponentChains::FindChains() {
  for (std::size_t s = declared_->stream; s < streams_.size(); ++s) {
    const auto& [data, declarations, classes] = streams_[s];
    for (std::size_t at = 0; at + kTagSize < data.size(); ++at) {
      Cursor in(data, at);
      if (!SkipTag(in, s, kReferenceOffset)) continue;
      SkipMark(in);
      if (!in.ok() || !SkipTag(in, s, kListOffset)) continue;
      Chain chain{.stream = s,
                  .begin = at,
                  .is_declared = U16At(data, at) == kNewClass,
                  .steps = {},
                  .count = 1,
                  .number = {}};
      Cursor whole(data, at);
      if (auto steps = ReadChain(whole, s, chain.count))
        chain.steps = std::move(*steps);
      chains_.push_back(std::move(chain));
    }
  }
}

void ComponentChains::FindNumbers() {
  using Points = std::vector<std::pair<std::size_t, int64_t>>;
  std::array<Points, 2> known;
  for (std::size_t s = 0; s < streams_.size(); ++s) {
    const auto& [data, declarations, classes] = streams_[s];
    for (std::size_t i = 0; i < classes.ranges.size(); ++i)
      if (classes.ranges[i].low == classes.ranges[i].high)
        known[s].push_back({declarations[i].begin, classes.ranges[i].low});
  }
  known[declared_->stream].push_back(
      {streams_[declared_->stream].declarations[declared_->index].begin,
       chain_class_});
  // The second stream continues with the next number.
  if (const auto& ranges = streams_[kFeatures].classes.ranges;
      !ranges.empty() && ranges.front().low == ranges.front().high)
    known[kConfiguration].push_back(
        {streams_[kConfiguration].data.size(), ranges.front().low});
  constexpr ClassNumberRange kAll{0, int64_t{1} << 32};
  for (auto& chain : chains_) {
    chain.number = kAll;
    // Nothing is known about the objects in between.
    const auto& taken = streams_[chain.stream].classes.taken;
    if (taken.possible.empty()) continue;
    // The class takes the first number.
    const int64_t own = chain.is_declared ? 1 : 0;
    for (const auto& [position, number] : known[chain.stream]) {
      if (position <= chain.begin) {
        const auto count = taken.CountBetween(position, chain.begin);
        Limit({number + count.low + own, number + count.high + own},
              chain.number);
      } else {
        const auto count = taken.CountBetween(chain.begin, position);
        Limit({number - count.high + own, number - count.low + own},
              chain.number);
      }
    }
  }
  LimitNumbersByNeighbours();
}

// Everything in a chain that could be read is known.
void ComponentChains::LimitNumbersByNeighbours() {
  for (std::size_t i = 1; i < chains_.size(); ++i) {
    const auto& before = chains_[i - 1];
    auto& low = chains_[i].number.low;
    low = std::max(low, before.number.low + before.count);
  }
  for (std::size_t i = chains_.size(); i > 1; --i) {
    auto& before = chains_[i - 2];
    before.number.high =
        std::min(before.number.high, chains_[i - 1].number.high - before.count);
  }
}

void ComponentChains::FindUses() {
  constexpr std::size_t kMaxUses = 2000;
  for (std::size_t s = 0; s < streams_.size(); ++s) {
    const auto data = streams_[s].data;
    for (std::size_t at = 0; at + kTagSize < data.size(); ++at) {
      Cursor in(data, at);
      if (ReadClassTag(in) != chain_class_) continue;
      SkipMark(in);
      const auto number = ReadNumber(in);
      if (!number || !in.ok() || *number <= chain_class_) continue;
      uses_.try_emplace(*number, Use{s, at, {}});
    }
  }
  if (uses_.size() > kMaxUses) uses_.clear();
  for (auto& [number, use] : uses_)
    for (std::size_t i = 0; i < chains_.size(); ++i)
      if (std::tie(chains_[i].stream, chains_[i].begin) <
              std::tie(use.stream, use.begin) &&
          Contains(chains_[i].number, number))
        use.chains.push_back(i);
}

ClassNumberRange ComponentChains::Distance(const Chain& from,
                                           const Chain& to) const {
  const auto& taken = streams_[from.stream].classes.taken;
  ClassNumberRange result;
  if (from.stream == to.stream) {
    result = taken.CountBetween(from.begin, to.begin);
  } else {
    result = taken.CountBetween(from.begin, streams_[from.stream].data.size());
    const auto more =
        streams_[to.stream].classes.taken.CountBetween(0, to.begin);
    result.low += more.low;
    result.high += more.high;
  }
  const int64_t own = int64_t{to.is_declared} - int64_t{from.is_declared};
  return {result.low + own, result.high + own};
}

// The numbers in between have to fit, too.
void ComponentChains::MatchUses() {
  const auto fits = [this](std::size_t first, std::size_t second,
                           int64_t distance) {
    return first < second &&
           Contains(Distance(chains_[first], chains_[second]), distance);
  };
  for (bool changed = true; changed;) {
    changed = false;
    for (auto a = uses_.begin(); a != uses_.end(); ++a) {
      for (auto b = std::next(a); b != uses_.end(); ++b) {
        auto& first = a->second.chains;
        auto& second = b->second.chains;
        // It is of no chain that is known, so it says nothing.
        if (first.empty() || second.empty()) continue;
        const int64_t distance = int64_t{b->first} - a->first;
        const auto removed =
            std::erase_if(first,
                          [&](std::size_t i) {
                            return std::ranges::none_of(
                                second, [&](std::size_t j) {
                                  return fits(i, j, distance);
                                });
                          }) +
            std::erase_if(second, [&](std::size_t j) {
              return std::ranges::none_of(
                  first, [&](std::size_t i) { return fits(i, j, distance); });
            });
        changed = changed || removed > 0;
      }
    }
  }
}

std::optional<ComponentPath> ComponentChains::Resolve(
    const std::vector<Step>& steps) const {
  ComponentPath path;
  for (const auto& step : steps) {
    auto component =
        step.number ? FindStored(*step.number) : std::optional(step.component);
    if (!component) return std::nullopt;
    if (path.empty()) {
      const auto known =
          std::ranges::find(components_, component->id,
                            [](const auto& c) { return c.component.id; });
      if (known != components_.end() && *component != known->component) {
        if (!component->name.empty()) return std::nullopt;
        component = known->component;
      }
    }
    path.push_back(std::move(*component));
  }
  if (path.empty()) return std::nullopt;
  return path;
}

// Finds the moExtFeature_c with a number.
std::optional<ComponentReference> ComponentChains::FindStored(
    uint32_t number) const {
  // A component is followed by the object with its name and this one, which can
  // declare its class.
  constexpr uint32_t kDistance = 2;
  for (const auto& component : components_)
    if (number == component.number + kDistance ||
        number == component.number + kDistance + 1)
      return component.component;
  std::optional<ComponentReference> result;
  for (std::size_t i = 0; i < chains_.size(); ++i) {
    // What is used says more about the number than its place.
    auto range = chains_[i].number;
    for (const auto& [used, use] : uses_)
      if (use.chains.size() == 1 && use.chains.front() == i)
        range = {used, used};
    for (const auto& step : chains_[i].steps) {
      if (step.number ||
          !Contains({range.low + step.offset, range.high + step.offset},
                    number))
        continue;
      if (result && *result != step.component) return std::nullopt;
      result = step.component;
    }
  }
  return result;
}

}  // namespace openswfeat::internal
