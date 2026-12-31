// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "mate_sides.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <utility>

namespace openswx::internal {
namespace {

using Owner = MateEntity::Owner;
using Path = std::vector<std::string>;

bool IsOfComponent(const MateEntity& entity) {
  return entity.owner != Owner::kAssembly;
}

// Whether the entity can be what was selected for the side.
bool Fits(const NamedMateSide& side, const MateEntity& entity) {
  if (side.is_face)
    return !entity.feature_id && (!entity.shape_class.empty() ||
                                  entity.kind == MateReferenceKind::kVertex ||
                                  entity.kind == MateReferenceKind::kUnknown);
  if (side.reference.feature_id)
    return side.reference.feature_id == entity.feature_id;
  // The text does not have the number of all features.
  return entity.kind == MateReferenceKind::kCoordinateSystem ||
         entity.kind == MateReferenceKind::kSketch ||
         entity.kind == MateReferenceKind::kUnknown;
}

// The lists of these mates can have different orders.
bool HasSameOrder(MateType type) {
  return type != MateType::kUnknown && type != MateType::kWidth &&
         type != MateType::kSymmetric && type != MateType::kInPlace;
}

// Pairs both lists by their order.
//
// @return For each entity its side, or null if it belongs to the assembly.
// Nothing if the lists do not fit.
std::optional<std::vector<const NamedMateSide*>> PairByOrder(
    const MateSides& mate) {
  if (!HasSameOrder(mate.type)) return std::nullopt;
  std::vector<const NamedMateSide*> result;
  auto side = mate.named.begin();
  for (const auto& entity : mate.entities) {
    if (!IsOfComponent(entity)) {
      result.push_back(nullptr);
      continue;
    }
    if (side == mate.named.end() || !Fits(*side, entity)) return std::nullopt;
    result.push_back(&*side++);
  }
  if (side != mate.named.end()) return std::nullopt;
  return result;
}

// Something that several mates can tell. It is not known if they contradict.
template <typename Key, typename Value>
class Knowledge {
 public:
  void Add(const Key& key, const Value& value) {
    const auto [found, is_new] = values_.try_emplace(key, value);
    if (!is_new && found->second != value) found->second.reset();
  }
  [[nodiscard]] std::optional<Value> Find(const Key& key) const {
    const auto found = values_.find(key);
    return found == values_.end() ? std::nullopt : found->second;
  }

 private:
  std::map<Key, std::optional<Value>> values_;
};

class Resolver {
 public:
  explicit Resolver(std::span<const MateSides> mates) {
    for (const auto& mate : mates) Learn(mate);
  }

  [[nodiscard]] ResolvedMateSides Resolve(const MateSides& mate) const {
    if (const auto pairs = PairByOrder(mate)) {
      ResolvedMateSides result;
      for (std::size_t i = 0; i < pairs->size(); ++i)
        Add((*pairs)[i], mate.entities[i], result);
      return result;
    }
    return ResolveByComponent(mate);
  }

 private:
  void Learn(const MateSides& mate) {
    const auto pairs = PairByOrder(mate);
    if (!pairs) return;
    for (std::size_t i = 0; i < pairs->size(); ++i) {
      const auto* side = (*pairs)[i];
      const auto& entity = mate.entities[i];
      if (side == nullptr) continue;
      if (entity.owner == Owner::kNumbered)
        components_.Add(entity.component, side->reference.component);
      if (side->is_face && !entity.shape_class.empty())
        shapes_.Add(entity.shape_class, *side->is_face);
    }
  }

  [[nodiscard]] MateReferenceKind FindKind(const NamedMateSide* side,
                                           const MateEntity& entity) const {
    if (side != nullptr && side->is_origin &&
        entity.kind == MateReferenceKind::kSketch)
      return MateReferenceKind::kOrigin;
    if (entity.shape_class.empty()) return entity.kind;
    auto is_face = side != nullptr ? side->is_face : std::nullopt;
    if (!is_face) is_face = shapes_.Find(entity.shape_class);
    if (!is_face) return MateReferenceKind::kUnknown;
    return *is_face ? MateReferenceKind::kFace : MateReferenceKind::kEdge;
  }

  [[nodiscard]] MateReference Complete(const NamedMateSide& side,
                                       const MateEntity& entity) const {
    auto reference = side.reference;
    reference.kind = FindKind(&side, entity);
    if (!reference.feature_id && entity.feature_id) {
      reference.feature_id = entity.feature_id;
      reference.feature_name = side.feature_name;
    }
    return reference;
  }

  // @param side Null if the entity has none.
  void Add(const NamedMateSide* side, const MateEntity& entity,
           ResolvedMateSides& result) const {
    if (side != nullptr) {
      result.references.push_back(Complete(*side, entity));
      return;
    }
    MateReference reference;
    reference.kind = FindKind(nullptr, entity);
    reference.feature_id = entity.feature_id;
    const auto component = FindComponent(entity);
    if (!component || (reference.kind == MateReferenceKind::kUnknown &&
                       !reference.feature_id)) {
      ++result.unknown;
      return;
    }
    reference.component = *component;
    result.references.push_back(std::move(reference));
  }

  // @return Empty for the assembly itself.
  [[nodiscard]] std::optional<Path> FindComponent(
      const MateEntity& entity) const {
    if (entity.owner == Owner::kAssembly) return Path{};
    if (entity.owner == Owner::kNew) return std::nullopt;
    return components_.Find(entity.component);
  }

  // Pairs the lists by the component and the feature. The order is that of the
  // texts if some have no entity, or if it can differ, with further sides at
  // the end.
  [[nodiscard]] ResolvedMateSides ResolveByComponent(
      const MateSides& mate) const {
    std::vector<const MateEntity*> entity_of(mate.named.size());
    std::vector<const NamedMateSide*> side_of(mate.entities.size());
    std::size_t free = mate.named.size();
    const auto pair = [&](std::size_t entity, std::size_t side) {
      entity_of[side] = &mate.entities[entity];
      side_of[entity] = &mate.named[side];
      --free;
    };
    for (std::size_t i = 0; i < mate.entities.size(); ++i) {
      const auto& entity = mate.entities[i];
      const auto component = FindComponent(entity);
      if (!component || component->empty()) continue;
      for (std::size_t j = 0; j < mate.named.size(); ++j)
        if (entity_of[j] == nullptr && Fits(mate.named[j], entity) &&
            mate.named[j].reference.component == *component) {
          pair(i, j);
          break;
        }
    }

    // What is left over must belong together.
    std::vector<std::size_t> left;
    for (std::size_t i = 0; i < mate.entities.size(); ++i)
      if (side_of[i] == nullptr && IsOfComponent(mate.entities[i]))
        left.push_back(i);
    if (free == 1 && left.size() == 1) {
      const auto side = static_cast<std::size_t>(
          std::ranges::find(entity_of, nullptr) - entity_of.begin());
      if (Fits(mate.named[side], mate.entities[left.front()]))
        pair(left.front(), side);
    }

    ResolvedMateSides result;
    if (free == 0 && HasSameOrder(mate.type)) {
      for (std::size_t i = 0; i < mate.entities.size(); ++i)
        Add(side_of[i], mate.entities[i], result);
      return result;
    }
    for (std::size_t j = 0; j < mate.named.size(); ++j) {
      const auto& side = mate.named[j];
      if (entity_of[j] != nullptr) {
        result.references.push_back(Complete(side, *entity_of[j]));
        continue;
      }
      result.references.push_back(side.reference);
      if (side.is_face == true)
        result.references.back().kind = MateReferenceKind::kFace;
    }
    // One of these can be a side that is there already.
    std::size_t uncertain = 0;
    for (std::size_t i = 0; i < mate.entities.size(); ++i) {
      if (side_of[i] != nullptr) continue;
      const auto& entity = mate.entities[i];
      if (mate.type == MateType::kInPlace ||
          (IsOfComponent(entity) && free > 0))
        ++uncertain;
      else
        Add(nullptr, entity, result);
    }
    result.unknown += uncertain - std::min(uncertain, free);
    return result;
  }

  Knowledge<uint32_t, Path> components_;
  // Whether a class of shapes is that of the faces or that of the edges.
  Knowledge<std::string, bool> shapes_;
};

}  // namespace

std::vector<ResolvedMateSides> ResolveMateSides(
    std::span<const MateSides> mates) {
  const Resolver resolver(mates);
  std::vector<ResolvedMateSides> result;
  result.reserve(mates.size());
  for (const auto& mate : mates) result.push_back(resolver.Resolve(mate));
  return result;
}

}  // namespace openswx::internal
