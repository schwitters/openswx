// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include "drawing_section_views.h"

#include <gtest/gtest.h>

#include <string_view>

namespace openswx::internal {
namespace {

using Bytes = std::vector<uint8_t>;

void AppendId(Bytes& data, uint32_t id) {
  for (unsigned shift = 0; shift < 32u; shift += 8u)
    data.push_back(static_cast<uint8_t>(id >> shift));
}

void AppendString(Bytes& data, std::string_view text) {
  data.insert(data.end(), {0xFF, 0xFE, 0xFF, uint8_t(text.size())});
  for (const char character : text) {
    data.push_back(static_cast<uint8_t>(character));
    data.push_back(0u);
  }
}

void AppendEntry(Bytes& data, uint32_t id, std::string_view name) {
  data.insert(data.end(), 12u, uint8_t{0x0A});
  AppendString(data, "Created");
  AppendId(data, id);
  AppendString(data, name);
}

/// The section assembly, its `folders` and the view.
void AppendSection(Bytes& data, std::string_view assembly, uint32_t view_id,
                   int folders = 8) {
  AppendEntry(data, 0u, assembly);
  for (int folder = 0; folder < folders; ++folder)
    AppendEntry(data, view_id + 100u, "Folder");
  AppendEntry(data, view_id, "View");
}

/// Adds the object of a view to `data` and returns its placement.
DrawingViewPlacement AppendView(Bytes& data, std::string_view name, uint32_t id,
                                double direction_z, double scale) {
  DrawingViewPlacement placement;
  placement.name = name;
  placement.name_offset = data.size();
  placement.model_to_view = {1, 0, 0, 0, 1, 0, 0, 0, direction_z};
  placement.scale = scale;
  placement.center = {0.2, 0.2};
  placement.clip_bounds = {{0.1, 0.1}, {0.3, 0.3}};
  AppendString(data, name);
  data.insert(data.end(), 8u, uint8_t{0});
  AppendId(data, id);
  return placement;
}

CachedDrawingView Bucket(std::string_view name, std::string_view component,
                         double direction_z, double scale,
                         Vec3 start = {0, 0, 0.1}, Vec3 end = {1, 0, 0.1}) {
  CachedDrawingView bucket;
  bucket.name = name;
  bucket.components = {std::string(component)};
  bucket.direction = {0, 0, direction_z};
  bucket.scale_denominator = 1.0 / scale;
  bucket.source_lines = {{start, end, 0u, 0x21u}};
  return bucket;
}

TEST(DrawingSectionViewsTest, ReadsViewsFromHistory) {
  Bytes data;
  AppendSection(data, "Model-SectionAssembly-2", 40u);
  AppendEntry(data, 41u, "Sketch");
  AppendSection(data, "Model-SectionAssembly-13", 50u);
  const auto views = ReadSectionViews(data);
  ASSERT_EQ(views.size(), 2u);
  EXPECT_EQ(views[0].assembly_number, 2u);
  EXPECT_EQ(views[0].view_id, 40u);
  EXPECT_EQ(views[1].assembly_number, 13u);
  EXPECT_EQ(views[1].view_id, 50u);
}

TEST(DrawingSectionViewsTest, ReadsNumberOfAssembly) {
  EXPECT_EQ(SectionAssemblyNumber("Model-SectionAssembly-12"), 12u);
  EXPECT_FALSE(SectionAssemblyNumber("Model"));
  EXPECT_FALSE(SectionAssemblyNumber("Model-SectionAssembly-"));
  EXPECT_FALSE(SectionAssemblyNumber("Model-SectionAssembly-1/Part-1"));
}

TEST(DrawingSectionViewsTest, FindsIdBehindNameOfView) {
  Bytes data(3u, uint8_t{0});
  DrawingViewPlacement placement = AppendView(data, "View", 0x12345u, 1, 1);
  EXPECT_EQ(FindViewId(data, placement), 0x12345u);
  // In some versions, a tag precedes the name.
  placement.name_offset -= 2u;
  EXPECT_EQ(FindViewId(data, placement), 0x12345u);

  placement.name_offset = 0u;
  EXPECT_EQ(FindViewId(data, placement), std::nullopt);
  placement.name_offset = 3u;
  EXPECT_EQ(FindViewId(std::span(data).first(data.size() - 1u), placement),
            std::nullopt);
}

TEST(DrawingSectionViewsTest, IgnoresOtherNames) {
  Bytes data;
  AppendSection(data, "Model-SectionAssembly-", 40u);
  AppendSection(data, "Model-SectionAssembly-2-1", 40u);
  AppendSection(data, "Model-2", 40u);
  // A mere string is no entry of the history.
  AppendString(data, "Model-SectionAssembly-2");
  AppendEntry(data, 60u, "View");
  EXPECT_TRUE(ReadSectionViews(data).empty());
  EXPECT_TRUE(ReadSectionViews({}).empty());
}

TEST(DrawingSectionViewsTest, AcceptsCutOffData) {
  Bytes data;
  AppendSection(data, "Model-SectionAssembly-2", 40u);
  ASSERT_EQ(ReadSectionViews(data).size(), 1u);
  for (std::size_t size = 0; size < data.size(); ++size) {
    const Bytes part(data.begin(),
                     data.begin() + static_cast<std::ptrdiff_t>(size));
    EXPECT_TRUE(ReadSectionViews(part).empty()) << size;
  }
}

TEST(DrawingSectionViewsTest, NamesBucketsOfParallelSections) {
  Bytes data;
  AppendSection(data, "Model-SectionAssembly-1", 40u);
  AppendSection(data, "Model-SectionAssembly-2", 50u);
  // Both have the same direction and scale, so only the history tells them.
  const std::vector<DrawingViewPlacement> placements = {
      AppendView(data, "B-B", 50u, -1, 0.5),
      AppendView(data, "A-A", 40u, -1, 0.5)};
  constexpr std::string_view kFirst = "part-1@Model-SectionAssembly-1/x";
  constexpr std::string_view kSecond = "part-1@Model-SectionAssembly-2/x";
  std::vector<CachedDrawingView> buckets = {Bucket("a", kFirst, -1, 0.5),
                                            Bucket("b", kSecond, -1, 0.5),
                                            Bucket("c", "part-1", -1, 0.5)};
  ResolveSectionBuckets(data, placements, buckets);
  ASSERT_EQ(buckets.size(), 3u);
  EXPECT_EQ(buckets[0].name, "A-A");
  EXPECT_EQ(buckets[1].name, "B-B");
  EXPECT_EQ(buckets[2].name, "c");
}

TEST(DrawingSectionViewsTest, SkipsFolderBeforeTheView) {
  Bytes data;
  AppendSection(data, "Model-SectionAssembly-1", 40u, 9);
  const auto views = ReadSectionViews(data);
  ASSERT_EQ(views.size(), 1u);
  EXPECT_EQ(views[0].view_id, 140u);
  EXPECT_EQ(views[0].next_id, 40u);
  std::vector<DrawingViewPlacement> placements = {
      AppendView(data, "A-A", 40u, -1, 0.5)};
  constexpr std::string_view kComponent = "part-1@Model-SectionAssembly-1/x";
  std::vector<CachedDrawingView> buckets = {Bucket("a", kComponent, -1, 0.5)};
  ResolveSectionBuckets(data, placements, buckets);
  EXPECT_EQ(buckets[0].name, "A-A");

  // The first entry is a view, so the next one is another view.
  placements.push_back(AppendView(data, "B-B", 140u, -1, 0.5));
  buckets = {Bucket("a", kComponent, -1, 0.5)};
  ResolveSectionBuckets(data, placements, buckets);
  EXPECT_EQ(buckets[0].name, "B-B");
}

TEST(DrawingSectionViewsTest, DoesNotGuess) {
  Bytes data;
  AppendSection(data, "Model-SectionAssembly-1", 40u);
  const std::vector<DrawingViewPlacement> placements = {
      AppendView(data, "A-A", 40u, -1, 0.5)};
  constexpr std::string_view kComponent = "part-1@Model-SectionAssembly-1/x";
  const auto resolve = [&](std::vector<CachedDrawingView> buckets) {
    ResolveSectionBuckets(data, placements, buckets);
    return buckets.front().name;
  };
  EXPECT_EQ(resolve({Bucket("a", kComponent, -1, 0.5)}), "A-A");
  // Another scale or direction, two candidates, or an owner that is known.
  EXPECT_EQ(resolve({Bucket("a", kComponent, -1, 0.25)}), "a");
  EXPECT_EQ(resolve({Bucket("a", kComponent, 1, 0.5)}), "a");
  EXPECT_EQ(resolve({Bucket("a", kComponent, -1, 0.5),
                     Bucket("b", kComponent, -1, 0.5)}),
            "a");
  EXPECT_EQ(resolve({Bucket("a", kComponent, -1, 0.5),
                     Bucket("A-A", "part-1", -1, 0.5)}),
            "a");
}

TEST(DrawingSectionViewsTest, JoinsPiecesOnTheSheet) {
  Bytes data;
  AppendSection(data, "Model-SectionAssembly-1", 40u);
  const std::vector<DrawingViewPlacement> placements = {
      AppendView(data, "A-A", 40u, -1, 0.5)};
  constexpr std::string_view kComponent = "part-1@Model-SectionAssembly-1/x";
  const auto piece = [&](double y) {
    return Bucket("piece", kComponent, 1, 0.5, {-0.05, y, 0}, {0.05, y, 0});
  };
  std::vector<CachedDrawingView> buckets = {piece(-0.08), piece(0.08)};
  ResolveSectionBuckets(data, placements, buckets);
  ASSERT_EQ(buckets.size(), 1u);
  EXPECT_EQ(buckets[0].name, "A-A");
  EXPECT_TRUE(buckets[0].on_sheet);
  EXPECT_TRUE(buckets[0].joined_pieces);
  EXPECT_EQ(buckets[0].source_lines.size(), 2u);

  // A view along the z axis has the direction of the sheet.
  const std::vector<DrawingViewPlacement> along_z = {
      AppendView(data, "A-A", 40u, 1, 0.5)};
  buckets = {piece(-0.08), piece(0.08)};
  ResolveSectionBuckets(data, along_z, buckets);
  ASSERT_EQ(buckets.size(), 1u);
  EXPECT_TRUE(buckets[0].joined_pieces);

  // The second one is outside of the view, so it belongs to another one.
  buckets = {piece(-0.08), piece(0.2)};
  ResolveSectionBuckets(data, placements, buckets);
  ASSERT_EQ(buckets.size(), 2u);
  EXPECT_FALSE(buckets[0].joined_pieces);
  EXPECT_EQ(buckets[1].name, "piece");
}

}  // namespace
}  // namespace openswx::internal
