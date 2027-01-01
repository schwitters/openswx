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

TEST(DecompressorTest, InflateRawLimitsTheOutput) {
  const std::vector<uint8_t> payload(1000u, 0x42u);
  const std::vector<uint8_t> compressed = test::DeflateRaw(payload);
  EXPECT_EQ(InflateRaw(compressed, 1001u), payload);
  EXPECT_FALSE(InflateRaw(compressed, 999u));
}

TEST(DecompressorTest, InflateRawUsesTheHintOnlyForTheAllocation) {
  const std::vector<uint8_t> payload(1000u, 0x42u);
  const std::vector<uint8_t> compressed = test::DeflateRaw(payload);
  for (const std::size_t hint : {1u, 1000u, 5000u})
    EXPECT_EQ(InflateRaw(compressed, kMaxInflatedSize, hint), payload);
  EXPECT_FALSE(InflateRaw(compressed, 2000u, 2001u));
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

TEST(DecompressorTest, ExplodesPlainAndCodedLiterals) {
  const auto text = [](const std::optional<std::vector<uint8_t>>& data) {
    return data ? std::string(data->begin(), data->end()) : "error";
  };
  EXPECT_EQ(text(Explode(std::to_array<uint8_t>(
                {0x00, 0x04, 0x82, 0x24, 0x25, 0x8F, 0x80, 0x7F}))),
            "AIAIAIAIAIAIA");
  // Coded literals and copies with lengths of 8, 2 and 300.
  const std::array<uint8_t, 24> coded = {
      0x01, 0x06, 0x20, 0xA1, 0xC2, 0x23, 0xEB, 0x74, 0xDB, 0xF4, 0x40, 0x02,
      0xA8, 0xC2, 0x04, 0x2B, 0xCF, 0xEC, 0x05, 0x90, 0x0C, 0x04, 0xFC, 0x03};
  EXPECT_EQ(text(Explode(coded)),
            "<swModel \xC3\xB6/><swModelel" + std::string(300, 'l'));
  EXPECT_EQ(text(Explode(test::Implode({}))), "");
  for (std::size_t size = 0; size < coded.size(); ++size)
    EXPECT_FALSE(Explode(std::span(coded).first(size)).has_value()) << size;
}

TEST(DecompressorTest, ExplodeRejectsInvalidData) {
  auto data = test::Implode({});
  data[0] = 2;
  EXPECT_FALSE(Explode(data).has_value());
  data[0] = 0;
  data[1] = 7;
  EXPECT_FALSE(Explode(data).has_value());
  // A copy from before the beginning of the output.
  EXPECT_FALSE(Explode(std::to_array<uint8_t>({0, 4, 0x07, 0, 0, 0, 0}))
                   .has_value());
}

}  // namespace
}  // namespace openswx::internal
