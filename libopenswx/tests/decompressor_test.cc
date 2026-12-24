// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "internal/decompressor.h"
#include "test_helpers.h"

namespace openswx::internal {
namespace {

TEST(DecompressorTest, InflateRawAcceptsEmptyInput) {
  const auto result = InflateRaw({});
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->empty());
}

TEST(DecompressorTest, InflateRawRejectsInvalidData) {
  const std::array<uint8_t, 4> invalid = {0x01, 0x02, 0x03, 0x04};
  EXPECT_FALSE(InflateRaw(invalid).has_value());
}

TEST(DecompressorTest, InflateRawDecompressesValidPayload) {
  const std::string payload = "solidworks-stream";
  const std::vector<uint8_t> compressed =
      test::DeflateRaw(std::span<const uint8_t>(
          reinterpret_cast<const uint8_t*>(payload.data()), payload.size()));

  const auto result = InflateRaw(compressed);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(std::string(result->begin(), result->end()), payload);
}

TEST(DecompressorTest, InflateZlbRejectsTruncatedHeader) {
  const std::array<uint8_t, 12> short_block = {0};
  EXPECT_FALSE(InflateZlb(short_block).has_value());
}

TEST(DecompressorTest, InflateZlbRejectsInvalidCompressedLength) {
  std::vector<uint8_t> block(24, 0);
  block[16] = 0x04;
  block[20] = 0x20;
  EXPECT_FALSE(InflateZlb(block).has_value());
}

TEST(DecompressorTest, InflateZlbRejectsOverflowingCompressedLength) {
  const std::string payload = "zlb payload";
  std::vector<uint8_t> block = test::MakeZlbBlock(
      std::span<const uint8_t>(
          reinterpret_cast<const uint8_t*>(payload.data()), payload.size()));
  // Adding the 24-byte header to 0xFFFFFFF0 wraps to 8 in 32-bit arithmetic.
  block[20] = 0xF0;
  block[21] = 0xFF;
  block[22] = 0xFF;
  block[23] = 0xFF;

  EXPECT_FALSE(InflateZlb(block).has_value());
}

TEST(DecompressorTest, InflateZlbRejectsOversizedDeclaredOutput) {
  const std::string payload = "zlb payload";
  std::vector<uint8_t> block = test::MakeZlbBlock(
      std::span<const uint8_t>(
          reinterpret_cast<const uint8_t*>(payload.data()), payload.size()));
  block[16] = 0x01;
  block[17] = 0x00;
  block[18] = 0x00;
  block[19] = 0x08;

  EXPECT_FALSE(InflateZlb(block).has_value());
}

TEST(DecompressorTest, InflateZlbDecompressesValidBlock) {
  const std::string payload = "zlb payload";
  const std::vector<uint8_t> block = test::MakeZlbBlock(
      std::span<const uint8_t>(
          reinterpret_cast<const uint8_t*>(payload.data()), payload.size()));

  const auto result = InflateZlb(block);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(std::string(result->begin(), result->end()), payload);
}

// Appends one {uncompressed size, compressed size, zlib data} frame.
void AppendZlbFrame(std::vector<uint8_t>* block, const std::string& payload) {
  const std::vector<uint8_t> compressed = test::DeflateZlib(
      std::span<const uint8_t>(
          reinterpret_cast<const uint8_t*>(payload.data()), payload.size()));
  test::AppendU32Le(block, static_cast<uint32_t>(payload.size()));
  test::AppendU32Le(block, static_cast<uint32_t>(compressed.size()));
  block->insert(block->end(), compressed.begin(), compressed.end());
}

TEST(DecompressorTest, InflateZlbConcatenatesZlibFrames) {
  std::vector<uint8_t> block(16, 0);
  AppendZlbFrame(&block, "first ");
  AppendZlbFrame(&block, "second");
  block.insert(block.end(), 8, 0);  // terminator

  const auto result = InflateZlb(block);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(std::string(result->begin(), result->end()), "first second");
}

TEST(DecompressorTest, InflateZlbAcceptsBlockWithoutFrames) {
  const std::vector<uint8_t> block(24, 0);
  const auto result = InflateZlb(block);
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->empty());
}

TEST(DecompressorTest, InflateZlbRejectsDamagedLaterFrame) {
  std::vector<uint8_t> block(16, 0);
  AppendZlbFrame(&block, "first ");
  AppendZlbFrame(&block, "second");
  block.pop_back();
  EXPECT_FALSE(InflateZlb(block).has_value());
}

TEST(DecompressorTest, InflateZlbRejectsWrongDeclaredSize) {
  std::vector<uint8_t> block(16, 0);
  AppendZlbFrame(&block, "payload");
  block[16] = 6;
  EXPECT_FALSE(InflateZlb(block).has_value());
}

}  // namespace
}  // namespace openswx::internal
