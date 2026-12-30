// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "body_stream.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "object_stream.h"

// The bodies of a feature are listed some way behind its name:
//
//   ten zero bytes, u32 one, u16 number of results, their numbers,
//   u32 one if bodies are changed, then u16 number of these and their numbers,
//   u16 zero, u32 number of ids, at least one for each result, these u32 ids,
//   u32 zero or three, u32 zero or one
//
// After a one, the bodies follow once more as objects. This is not read. The
// objects can be missing, or be there without changed bodies.
//
// The numbers in the first two lists are u16, or 7fff and a u32. Each result
// has a number of its own, by which a later feature refers to it.

namespace openswfeat::internal {
namespace {

using StoredBodies = BodyReader::StoredBodies;

std::vector<uint32_t> ReadNumbers(Cursor& in) {
  const std::size_t count = in.U16();
  std::vector<uint32_t> numbers;
  for (std::size_t i = 0; i < count && in.ok(); ++i) {
    const auto number = ReadNumber(in);
    if (!number) {
      in.Fail();
      break;
    }
    numbers.push_back(*number);
  }
  return numbers;
}

std::optional<StoredBodies> ReadLists(Cursor in) {
  constexpr std::size_t kZeros = 10, kNumberSize = 4;
  constexpr uint32_t kUsualKind = 3;
  in.Zeros(kZeros);
  if (in.U32() != 1) return std::nullopt;
  StoredBodies bodies;
  bodies.results = ReadNumbers(in);
  const uint32_t has_changed = in.U32();
  if (bodies.results.empty() || has_changed > 1) return std::nullopt;
  if (has_changed == 1) {
    bodies.changed = ReadNumbers(in);
    if (bodies.changed.empty()) return std::nullopt;
  }
  in.Zeros(2);
  const std::size_t id_count = in.U32();
  if (id_count < bodies.results.size()) return std::nullopt;
  in.Skip(kNumberSize * id_count);
  const uint32_t kind = in.U32();
  if (kind != 0 && kind != kUsualKind) return std::nullopt;
  const uint32_t has_objects = in.U32();
  if (!in.ok() || has_objects > 1) return std::nullopt;
  return bodies;
}

}  // namespace

std::optional<BodyReader::StoredBodies> BodyReader::Find(
    std::size_t begin, std::size_t end) const {
  const auto data = data_.first(std::min(end, data_.size()));
  std::optional<StoredBodies> result;
  for (std::size_t at = begin; at < data.size(); ++at) {
    auto lists = ReadLists(Cursor(data, at));
    if (!lists) continue;
    if (result) return std::nullopt;
    lists->position = at;
    result = std::move(lists);
  }
  return result;
}

FeatureBodies BodyReader::Resolve(const StoredBodies& stored,
                                  const BodyReference& feature) {
  FeatureBodies result;
  result.result_count = stored.results.size();
  for (const uint32_t number : stored.changed) {
    const auto body = bodies_.find(number);
    if (body != bodies_.end() && body->second)
      result.changed.push_back(*body->second);
    else
      ++result.unreadable;
  }
  for (std::size_t i = 0; i < stored.results.size(); ++i) {
    BodyReference body = feature;
    body.position = i;
    const auto [known, is_new] = bodies_.try_emplace(stored.results[i], body);
    if (!is_new && known->second != body) known->second.reset();
  }
  return result;
}

}  // namespace openswfeat::internal
