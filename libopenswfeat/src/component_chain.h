// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_SRC_COMPONENT_CHAIN_H_
#define OPENSWFEAT_SRC_COMPONENT_CHAIN_H_

// Reads which component of an assembly an object refers to:
//
//   tag of moChainComponent_c, u16 0 or 2, object moReferenceChain_c, u32
//
// with the object, which can also be the number of an earlier one:
//
//   tag of moReferenceChain_c, u16 0 or 2, tag of moExtFeatureList_c,
//   u32 count, for each: object moExtFeature_c, from the assembly to the part
//   u32, text, ffffffff
//
// and the object of a component, which can be the number of an earlier one,
// too:
//
//   tag of moExtFeature_c, path and name of the assembly, 7 bytes, 3 texts,
//   newer files: u8 zero
//   text, u32, u8, u32 number of the component, its name, number of an object,
//   u32
//
// Path and names are texts behind a tag, or numbers of earlier ones.
//
// The numbers count all objects and classes of `Contents/Config-N` and then of
// `Contents/Config-N-ResolvedFeatures`. As not every object is known, a number
// is only certain if all chains that fit it and the other numbers that are used
// have the same path.

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "class_numbers.h"
#include "component_stream.h"
#include "object_stream.h"
#include "openswfeat/component_pattern.h"

namespace openswfeat::internal {

using ComponentPath = std::vector<ComponentReference>;

/// A stream with the numbers of its classes.
struct NumberedStream {
  std::span<const uint8_t> data;
  const std::vector<ClassDeclaration>& declarations;
  const ResolvedClasses& classes;
};

class ComponentChains {
 public:
  /// The parameters have to outlive the object.
  ///
  /// @param configuration The stream `Contents/Config-N`.
  /// @param features The stream behind it.
  /// @param components Those of the configuration.
  /// @param chain_class Number of the class moChainComponent_c.
  ComponentChains(const NumberedStream& configuration,
                  const NumberedStream& features,
                  const std::vector<StoredComponent>& components,
                  uint32_t chain_class);

  /// Reads a moChainComponent_c of the stream with the features. The cursor
  /// fails if it cannot be skipped.
  ///
  /// @return Nothing if the component is not certain.
  [[nodiscard]] std::optional<ComponentPath> Read(Cursor& in) const;

 private:
  /// Part of a path that is stored in it, or the number of an earlier one.
  struct Step {
    std::optional<uint32_t> number;
    ComponentReference component;
    /// Of the object, from the number of the chain.
    int64_t offset = 0;
  };
  struct Chain {
    std::size_t stream = 0;
    std::size_t begin = 0;
    /// Whether its class is declared here, too.
    bool is_declared = false;
    /// Empty if it cannot be read.
    std::vector<Step> steps;
    /// From its number to the first one behind it. One if it cannot be read.
    int64_t count = 1;
    ClassNumberRange number;
  };

  /// Where the three classes are declared, one inside the other.
  struct Declared {
    std::size_t stream = 0;
    std::size_t index = 0;
  };
  [[nodiscard]] std::optional<Declared> FindDeclared() const;
  /// Skips the tag of a class if the object has it.
  [[nodiscard]] bool SkipTag(Cursor& in, std::size_t stream,
                             std::size_t offset) const;
  /// @param count Becomes Chain::count.
  [[nodiscard]] std::optional<std::vector<Step>> ReadChain(
      Cursor& in, std::size_t stream, int64_t& count) const;
  [[nodiscard]] static Step ReadStep(Cursor& in, int64_t& offset);
  void FindChains();
  void FindNumbers();
  void LimitNumbersByNeighbours();
  void FindUses();
  void MatchUses();
  /// How many numbers there are from one chain to a later one.
  [[nodiscard]] ClassNumberRange Distance(const Chain& from,
                                          const Chain& to) const;
  /// Finds the path of the moReferenceChain_c with a number.
  [[nodiscard]] std::optional<ComponentPath> FindPath(uint32_t number) const;
  [[nodiscard]] std::optional<ComponentPath> Resolve(
      const std::vector<Step>& steps) const;
  [[nodiscard]] std::optional<ComponentReference> FindStored(
      uint32_t number) const;

  std::array<NumberedStream, 2> streams_;
  const std::vector<StoredComponent>& components_;
  uint32_t chain_class_;
  std::optional<Declared> declared_;
  /// In their order.
  std::vector<Chain> chains_;
  struct Use {
    std::size_t stream = 0;
    std::size_t begin = 0;
    std::vector<std::size_t> chains;  // that can have the number
  };
  std::map<uint32_t, Use> uses_;
};

}  // namespace openswfeat::internal
#endif  // OPENSWFEAT_SRC_COMPONENT_CHAIN_H_
