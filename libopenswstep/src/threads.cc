// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors
#include "threads.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <string_view>
#include <system_error>

#include "openswfeat/feature_tree.h"

namespace openswstep::internal {
namespace {
using openswfeat::Thread;
using openswfeat::ThreadPlacement;
using openswfeat::ThreadSide;

constexpr double kMillimetres = 1000;

double Dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vector3 Difference(Vector3 a, Vector3 b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}

// Whether the thread lies on the cylinder. All lengths are in metres.
bool LiesOn(const Thread& thread, const ThreadPlacement& placement,
            const CylinderFace& face) {
  constexpr double kTolerance = 1e-6;
  constexpr double kAngleTolerance = 1e-6;
  const bool is_internal = thread.side == ThreadSide::kInternal;
  const double diameter =
      is_internal ? thread.minor_diameter : thread.major_diameter;
  if (face.is_hole != is_internal ||
      std::abs(2 * face.radius - diameter) > kTolerance)
    return false;
  const Vector3 axis{placement.direction.x, placement.direction.y,
                     placement.direction.z};
  const Vector3 start{placement.start.x, placement.start.y, placement.start.z};
  const double cosine = Dot(axis, face.axis);
  if (std::abs(std::abs(cosine) - 1) > kAngleTolerance) return false;
  // Distance between the two axes, at the start of the thread
  const Vector3 offset = Difference(start, face.origin);
  const double along = Dot(offset, face.axis);
  if (Dot(offset, offset) - along * along > kTolerance * kTolerance)
    return false;
  // The part of the axis that both cover, seen from the start of the thread
  const double first = (face.low - along) * cosine;
  const double second = (face.high - along) * cosine;
  const double low = std::max(std::min(first, second), 0.);
  const double high = std::min(std::max(first, second), thread.length);
  return high - low > kTolerance;
}

// Millimetres without the noise of the conversion.
std::string MillimetreText(double metres) {
  constexpr double kDigits = 1e6;
  const double value = std::round(metres * kMillimetres * kDigits) / kDigits;
  std::array<char, 32> buffer{};
  const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(),
                                 value, std::chars_format::fixed);
  return end.ec == std::errc{} ? std::string(buffer.data(), end.ptr) : "";
}

const char* SideText(const Thread& thread) {
  return thread.side == ThreadSide::kInternal ? "INTERNAL" : "EXTERNAL";
}
}  // namespace

PartThreads ReadThreads(const openswx::ContainerInspection& part,
                        const std::string& configuration) {
  PartThreads result;
  const auto tree = openswfeat::ReadFeatureTree(part);
  if (!tree.ok()) return {{}, true};
  const auto found =
      std::ranges::find(tree.value().configurations, configuration,
                        &openswfeat::ConfigurationFeatures::configuration);
  if (found == tree.value().configurations.end() || !found->features)
    return {{}, true};
  for (const auto& feature : *found->features)
    if (feature.thread && !feature.rolled_back &&
        feature.suppression != openswfeat::Suppression::kSuppressed)
      result.threads.push_back(*feature.thread);
  result.is_incomplete = std::ranges::any_of(
      tree.value().limitations, [&](const openswfeat::Limitation& limitation) {
        return limitation.code ==
                   openswfeat::LimitationCode::kUnreadableThreads &&
               limitation.configuration_index == found->index;
      });
  return result;
}

std::vector<ThreadFace> FindThreadFaces(std::span<const Thread> threads,
                                        const BodyShape& body) {
  std::vector<ThreadFace> result;
  for (std::size_t i = 0; i < threads.size(); ++i)
    for (std::size_t k = 0; k < threads[i].placements.size(); ++k)
      for (const auto& face : body.cylinders)
        if (LiesOn(threads[i], threads[i].placements[k], face))
          result.push_back({i, k, face.face});
  return result;
}

std::string ThreadFaceName(const Thread& thread) {
  auto designation = openswfeat::ThreadDesignation(thread);
  std::ranges::replace(designation, ';', ',');
  std::string result = "THREAD:" + designation;
  result += ";D=" + MillimetreText(thread.major_diameter);
  result += ";CORE=" + MillimetreText(thread.minor_diameter);
  if (const auto pitch = openswfeat::ThreadPitch(thread))
    result += ";PITCH=" + MillimetreText(*pitch);
  result += ";DEPTH=" + MillimetreText(thread.length);
  return result + ";SIDE=" + SideText(thread);
}

void NameThreadFaces(std::span<const Thread> threads,
                     std::span<const ThreadFace> faces, BodyShape& body) {
  std::map<Id, std::string> names;  // empty if they contradict each other
  for (const auto& face : faces) {
    auto name = ThreadFaceName(threads[face.thread]);
    const auto [known, is_new] = names.try_emplace(face.face, name);
    if (!is_new && known->second != name) known->second.clear();
  }
  std::string text;
  std::size_t copied = 0;
  for (const auto& [id, name] : names) {
    if (name.empty()) continue;
    // The entities are in the order of their numbers.
    const std::string record = Reference(id) + "=ADVANCED_FACE(";
    const auto at = body.entities.find("\n" + record + "'',", copied);
    if (at == std::string::npos) continue;
    const std::size_t end = at + 1 + record.size();
    text.append(body.entities, copied, end - copied);
    text += QuoteUtf8(name);
    copied = end + 2;  // behind the empty name
  }
  text.append(body.entities, copied);
  body.entities = std::move(text);
}

void WriteThreads(std::span<const Thread> threads,
                  std::span<const ThreadFace> faces,
                  const ThreadTargets& targets, StepWriter& writer) {
  const auto text_item = [&](std::string_view name, std::string_view text) {
    return writer.Add("DESCRIPTIVE_REPRESENTATION_ITEM(" + Quote(name) + ',' +
                      QuoteUtf8(text) + ')');
  };
  const auto length_item = [&](std::string_view name, double metres) {
    return writer.Add("MEASURE_REPRESENTATION_ITEM(" + Quote(name) +
                      ",LENGTH_MEASURE(" + writer.Number(metres) + ")," +
                      Reference(writer.length_unit()) + ')');
  };
  const auto properties = [&](const Thread& thread) {
    std::vector<Id> items{
        text_item("designation", openswfeat::ThreadDesignation(thread)),
        text_item("side", SideText(thread)),
        length_item("major diameter", thread.major_diameter),
        length_item("minor diameter", thread.minor_diameter),
        length_item("depth", thread.length)};
    if (const auto pitch = openswfeat::ThreadPitch(thread))
      items.push_back(length_item("pitch", *pitch));
    if (!thread.standard.empty())
      items.push_back(text_item("standard", thread.standard));
    if (!thread.callout.empty())
      items.push_back(text_item("callout", thread.callout));
    return writer.Add("REPRESENTATION('thread'," + References(items) + ',' +
                      Reference(targets.context) + ')');
  };
  std::map<std::size_t, Id> representations;
  for (const auto& face : faces) {
    const auto& thread = threads[face.thread];
    auto& representation = representations[face.thread];
    if (representation == 0) representation = properties(thread);
    const auto aspect = writer.Add(
        "SHAPE_ASPECT(" + QuoteUtf8(openswfeat::ThreadDesignation(thread)) +
        ",'thread'," + Reference(targets.product_shape) + ",.T.)");
    const auto property = writer.Add("PROPERTY_DEFINITION('thread',''," +
                                     Reference(aspect) + ')');
    writer.Add("PROPERTY_DEFINITION_REPRESENTATION(" + Reference(property) +
               ',' + Reference(representation) + ')');
    writer.Add("GEOMETRIC_ITEM_SPECIFIC_USAGE('',''," + Reference(aspect) +
               ',' + Reference(targets.representation) + ',' +
               Reference(face.face) + ')');
  }
}
}  // namespace openswstep::internal
