// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#ifndef OPENSWFEAT_TESTS_ASSEMBLY_WRITER_H_
#define OPENSWFEAT_TESTS_ASSEMBLY_WRITER_H_

/// @file
/// @brief Writes streams of assemblies for the tests.
#include <cstdint>
#include <string>
#include <vector>

#include "stream_writer.h"

namespace openswfeat::test {

inline constexpr uint32_t kListTag = 8, kStepTag = 9, kTextTag = 10;
inline constexpr uint32_t kNoNumber = 0xffffffff;

// A component in a path, or the number of one that is stored already.
struct PathStep {
  uint32_t id = 0;
  std::string name;
  uint32_t number = 0;
};

// Newer files have more fields.
enum class AssemblyVersion { kOld, kNew };

class AssemblyWriter : public HoleWriter {
 public:
  explicit AssemblyWriter(AssemblyVersion version = AssemblyVersion::kNew)
      : version_(version) {}

  void BeginList(uint32_t count) {
    Object("moAsmFeatData_c");
    AppendU32(out, 1);
    Tag(kListTag);
    AppendU16(out, count);
  }
  /// @return The number that others can refer to it with.
  uint32_t Chain(const std::vector<PathStep>& steps) {
    Object("moChainComponent_c");
    AppendMark();
    Object("moReferenceChain_c");
    const uint32_t number = next() - 1;
    AppendMark();
    Object("moExtFeatureList_c");
    AppendU32(out, steps.size());
    for (const auto& step : steps) Append(step);
    AppendU32(out, 77);
    AppendText(out, "");
    AppendU32(out, kNoNumber);
    AppendU32(out, 205);
    return number;
  }
  void ChainNumber(uint32_t number) {
    Object("moChainComponent_c");
    AppendMark();
    AppendU16(out, number);
    AppendU32(out, 205);
  }
  void EndList(const std::vector<uint32_t>& changed, uint32_t is_limited = 1,
               uint32_t propagates = 0) {
    Tag(kListTag);
    AppendU16(out, 0);
    Tag(kListTag);
    AppendU16(out, changed.size());
    for (const uint32_t value : changed) AppendU16(out, value);
    AppendU32(out, is_limited);
    AppendU32(out, propagates);
    AppendZeros(out, 20);
  }
  /// Number of the last step that was stored.
  [[nodiscard]] uint32_t last_step() const { return last_step_; }

 private:
  void AppendMark() {
    AppendU16(out, version_ == AssemblyVersion::kNew ? 0 : 2);
  }
  void AppendName(const std::string& text) {
    Tag(kTextTag);
    AppendText(out, text);
  }
  void Append(const PathStep& step) {
    if (step.number != 0) {
      AppendU16(out, step.number);
      return;
    }
    last_step_ = next();
    Tag(kStepTag);
    AppendName("path");
    AppendName("assembly");
    AppendZeros(out, 7);
    for (int i = 0; i < 3; ++i) AppendText(out, "");
    if (version_ == AssemblyVersion::kNew) AppendZeros(out, 1);
    AppendText(out, "");
    AppendU32(out, kNoNumber);
    AppendZeros(out, 1);
    AppendU32(out, step.id);
    if (step.name.empty())
      AppendU16(out, 5);  // the number of a text elsewhere
    else
      AppendName(step.name);
    AppendU16(out, 0);
    AppendU32(out, kNoNumber);
  }

  AssemblyVersion version_;
  uint32_t last_step_ = 0;
};

}  // namespace openswfeat::test
#endif  // OPENSWFEAT_TESTS_ASSEMBLY_WRITER_H_
