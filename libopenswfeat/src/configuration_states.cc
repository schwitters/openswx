// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "configuration_states.h"

#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "object_stream.h"
#include "visual_properties.h"

namespace openswfeat::internal {
namespace {

using States = std::vector<std::vector<ObjectState>>;

// The stream does not say which of these it has. All of them are tried, and
// only the right one ends exactly at the end of the stream.
struct Layout {
  bool second_text = false;  // after the objects of a configuration
  VisualLayout colours;
};

// Sizes in bytes of the fields that are not interpreted.
constexpr std::size_t kReferenceTail = 4;
constexpr std::size_t kParameterValue = 24;
constexpr std::size_t kZerosBehindParameters = 10;
constexpr std::size_t kWrapperHead = 4;
constexpr std::size_t kWrapperTail = 6;
constexpr std::size_t kZerosBehindWrappers = 6;
constexpr std::size_t kZerosBehindTexts = 2;
constexpr std::size_t kToleranceValues = 20;
constexpr std::size_t kToleranceTail = 2;
constexpr std::size_t kObjectTail = 14;
constexpr std::size_t kZerosBehindObjects = 2;

class Reader {
 public:
  Reader(std::span<const uint8_t> data, const Layout& layout)
      : in_(data), layout_(layout) {}

  std::optional<States> Read(std::size_t configurations) {
    States result;
    while (in_.ok() && !in_.AtEnd()) {
      if (result.size() == configurations) return {};
      result.push_back(ReadConfiguration());
    }
    if (!in_.ok() || result.size() != configurations) return {};
    return result;
  }

 private:
  std::vector<ObjectState> ReadConfiguration() {
    std::vector<ObjectState> result;
    for (uint32_t i = in_.U16(); i > 0 && in_.ok(); --i)
      result.push_back(ReadObject());
    in_.Zeros(kZerosBehindObjects);
    in_.Text();
    if (layout_.second_text) in_.Text();
    return result;
  }
  ObjectState ReadObject() {
    constexpr uint32_t kSuppressed = 1;
    Expect("moPartConfigObject_c");
    const uint32_t state = in_.U32();
    ObjectState result;
    result.id = FeatureId{in_.U32()};
    // Other values are rare, and their meaning is not known.
    if (state == 0) result.suppression = Suppression::kActive;
    if (state == kSuppressed) result.suppression = Suppression::kSuppressed;
    if (ExpectOrNone("moReferencedConfiguration_c")) {
      in_.Text();
      in_.Skip(kReferenceTail);
    }
    if (ExpectOrNone("moVisualProperties_c"))
      ReadVisualProperties(in_, layout_.colours);
    for (uint32_t i = in_.U16(); i > 0 && in_.ok(); --i) {
      Expect("moParameterNameValuePair");
      in_.Text();
      in_.Skip(kParameterValue);
    }
    in_.Zeros(kZerosBehindParameters);
    for (uint32_t i = in_.U16(); i > 0 && in_.ok(); --i) {
      Expect("moRefWrapperConfigData_c");
      in_.Skip(kWrapperHead);
      in_.Text();
      in_.Skip(kWrapperTail);
    }
    in_.Zeros(kZerosBehindWrappers);
    for (uint32_t i = in_.U16(); i > 0 && in_.ok(); --i) in_.Text();
    in_.Zeros(kZerosBehindTexts);
    for (uint32_t i = in_.U16(); i > 0 && in_.ok(); --i) {
      Expect("moParameterToleranceData_c");
      in_.Text();
      in_.Skip(kToleranceValues);
      in_.Text();
      in_.Text();
      in_.Skip(kToleranceTail);
    }
    in_.Skip(kObjectTail);
    return result;
  }
  void Expect(std::string_view name) {
    if (!ExpectOrNone(name)) in_.Fail();
  }
  // Reads the start of an object. False if there is none.
  bool ExpectOrNone(std::string_view name) {
    const uint32_t tag = in_.U16();
    if (tag == 0) return false;
    if (tag == kNewClass) {
      if (in_.U16() != 1) in_.Fail();
      const std::size_t size = in_.U16();
      classes_[++count_] = in_.Characters(size);
    }
    const auto known =
        classes_.find(tag == kNewClass ? count_ : tag & ~kClassFlag);
    if ((tag & kClassFlag) == 0 || known == classes_.end() ||
        known->second != name)
      in_.Fail();
    ++count_;
    return in_.ok();
  }

  Cursor in_;
  Layout layout_;
  std::map<uint32_t, std::string_view> classes_;
  uint32_t count_ = 0;
};

bool Same(const States& a, const States& b) {
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].size() != b[i].size()) return false;
    for (std::size_t j = 0; j < a[i].size(); ++j)
      if (a[i][j].id != b[i][j].id ||
          a[i][j].suppression != b[i][j].suppression)
        return false;
  }
  return true;
}

}  // namespace

std::optional<States> ReadConfigurationStates(std::span<const uint8_t> data,
                                              std::size_t configurations) {
  std::optional<States> result;
  for (const bool second_text : {false, true}) {
    for (const auto& colours : VisualLayouts()) {
      auto states = Reader(data, {second_text, colours}).Read(configurations);
      if (!states) continue;
      if (result && !Same(*result, *states)) return {};
      result = std::move(states);
    }
  }
  return result;
}

}  // namespace openswfeat::internal
