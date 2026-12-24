// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "internal/ole2_parser.h"
#include "test_helpers.h"

namespace openswx::internal {
namespace {

constexpr uint32_t kFree = 0xFFFFFFFF;
constexpr uint32_t kEnd = 0xFFFFFFFE;
constexpr uint32_t kFat = 0xFFFFFFFD;
constexpr uint8_t kStorage = 1;
constexpr uint8_t kStream = 2;
constexpr uint8_t kRoot = 5;

std::vector<uint8_t> Bytes(std::string_view text) {
  return {text.begin(), text.end()};
}

// Builds small compound files. Sector 0 holds the FAT; other sectors are
// appended and linked by the caller.
class CfbBuilder {
 public:
  explicit CfbBuilder(uint16_t sector_shift = 9)
      : sector_size_(std::size_t{1} << sector_shift),
        file_(2 * sector_size_, 0) {
    const std::array<uint8_t, 8> magic = {0xD0, 0xCF, 0x11, 0xE0,
                                          0xA1, 0xB1, 0x1A, 0xE1};
    std::copy(magic.begin(), magic.end(), file_.begin());
    file_[26] = sector_shift == 12 ? 4 : 3;
    file_[30] = static_cast<uint8_t>(sector_shift);
    file_[32] = 6;
    SetHeader(48, kEnd);  // first directory sector
    SetHeader(56, 4096);  // mini-stream cutoff
    SetHeader(60, kEnd);  // first mini-FAT sector
    SetHeader(68, kEnd);  // first DIFAT sector
    for (std::size_t i = 0; i < 109; ++i) SetHeader(76 + i * 4, kFree);
    SetHeader(76, 0);
    for (std::size_t i = 0; i < sector_size_ / 4; ++i)
      Put(sector_size_ + i * 4, kFree);
    Link(0, kFat);
  }

  void SetHeader(std::size_t offset, uint32_t value) { Put(offset, value); }
  void Link(uint32_t sector, uint32_t next) {
    Put(sector_size_ + sector * 4, next);
  }

  // Appends data as a chain of sectors and returns the first sector.
  uint32_t AddChain(std::vector<uint8_t> data) {
    const auto first =
        static_cast<uint32_t>(file_.size() / sector_size_ - 1);
    const std::size_t count =
        std::max<std::size_t>(1, (data.size() + sector_size_ - 1) / sector_size_);
    data.resize(count * sector_size_, 0);
    file_.insert(file_.end(), data.begin(), data.end());
    for (std::size_t i = 0; i < count; ++i) {
      const auto sector = static_cast<uint32_t>(first + i);
      Link(sector, i + 1 == count ? kEnd : sector + 1);
    }
    return first;
  }

  // Adds a directory entry and returns its index.
  uint32_t AddEntry(std::string_view name, uint8_t type, uint32_t start = kEnd,
                    uint64_t size = 0) {
    const std::size_t base = directory_.size();
    directory_.resize(base + 128, 0);
    for (std::size_t i = 0; i < name.size(); ++i)
      directory_[base + i * 2] = static_cast<uint8_t>(name[i]);
    directory_[base + 64] = static_cast<uint8_t>((name.size() + 1) * 2);
    directory_[base + 66] = type;
    const auto index = static_cast<uint32_t>(base / 128);
    SetLinks(index, kFree, kFree, kFree);
    PutTo(directory_, base + 116, start);
    PutTo(directory_, base + 120, static_cast<uint32_t>(size));
    PutTo(directory_, base + 124, static_cast<uint32_t>(size >> 32));
    return index;
  }

  void SetLinks(uint32_t index, uint32_t left, uint32_t right,
                uint32_t child) {
    PutTo(directory_, index * 128u + 68, left);
    PutTo(directory_, index * 128u + 72, right);
    PutTo(directory_, index * 128u + 76, child);
  }

  // Writes the directory and returns its first sector.
  uint32_t WriteDirectory() {
    const uint32_t first = AddChain(directory_);
    SetHeader(48, first);
    return first;
  }

  [[nodiscard]] const std::vector<uint8_t>& file() const { return file_; }

 private:
  static void PutTo(std::vector<uint8_t>& out, std::size_t offset,
                    uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i)
      out[offset + i] = static_cast<uint8_t>(value >> (8 * i));
  }
  void Put(std::size_t offset, uint32_t value) { PutTo(file_, offset, value); }

  std::size_t sector_size_;
  std::vector<uint8_t> file_;
  std::vector<uint8_t> directory_;
};

// Builds a file with a single stream stored in regular sectors.
std::vector<uint8_t> SingleStreamFile(std::string_view name,
                                      const std::vector<uint8_t>& data,
                                      uint16_t sector_shift = 9) {
  CfbBuilder cfb(sector_shift);
  cfb.SetHeader(56, 0);  // store even small streams in regular sectors
  const uint32_t start = cfb.AddChain(data);
  cfb.AddEntry("Root Entry", kRoot);
  const uint32_t stream = cfb.AddEntry(name, kStream, start, data.size());
  cfb.SetLinks(0, kFree, kFree, stream);
  cfb.WriteDirectory();
  return cfb.file();
}

TEST(Ole2ParserTest, DetectsOle2Magic) {
  const std::array<uint8_t, 8> file = {
      0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
  EXPECT_TRUE(IsOle2(file));
}

TEST(Ole2ParserTest, RejectsTruncatedHeader) {
  const std::array<uint8_t, 32> file = {0};
  StreamMap streams;
  EXPECT_FALSE(ParseOle2Format(file, streams));
  EXPECT_TRUE(streams.empty());
}

TEST(Ole2ParserTest, ReadsVersion3And4Sectors) {
  std::vector<uint8_t> data(5000);
  for (std::size_t i = 0; i < data.size(); ++i)
    data[i] = static_cast<uint8_t>(i * 7);
  for (const uint16_t shift : {uint16_t{9}, uint16_t{12}}) {
    SCOPED_TRACE(shift);
    StreamMap streams;
    ASSERT_TRUE(
        ParseOle2Format(SingleStreamFile("Data", data, shift), streams));
    EXPECT_EQ(streams["Data"], data);
  }
}

TEST(Ole2ParserTest, IgnoresUpperSizeHalfInVersion3Only) {
  for (const uint16_t shift : {uint16_t{9}, uint16_t{12}}) {
    SCOPED_TRACE(shift);
    CfbBuilder cfb(shift);
    cfb.SetHeader(56, 0);
    const uint32_t start = cfb.AddChain(Bytes("data"));
    cfb.AddEntry("Root Entry", kRoot);
    const uint32_t stream =
        cfb.AddEntry("Data", kStream, start, (uint64_t{1} << 32) + 4);
    cfb.SetLinks(0, kFree, kFree, stream);
    cfb.WriteDirectory();
    StreamMap streams;
    ASSERT_TRUE(ParseOle2Format(cfb.file(), streams));
    // In v4 the declared size exceeds the file, so the stream is damaged.
    EXPECT_EQ(streams.contains("Data"), shift == 9);
  }
}

TEST(Ole2ParserTest, StripsPropertySetPrefix) {
  StreamMap streams;
  ASSERT_TRUE(ParseOle2Format(
      SingleStreamFile("\x05SummaryInformation", Bytes("properties")),
      streams));
  EXPECT_EQ(streams["SummaryInformation"], Bytes("properties"));

  streams.clear();
  ASSERT_TRUE(ParseOle2Format(
      SingleStreamFile("\x01" "CompObj", Bytes("metadata")), streams));
  EXPECT_TRUE(streams.empty());
}

TEST(Ole2ParserTest, DecompressesZipAndZlbStreams) {
  const auto payload = Bytes("compressed payload");
  StreamMap streams;
  ASSERT_TRUE(ParseOle2Format(
      SingleStreamFile("Data__Zip", test::DeflateRaw(payload)), streams));
  EXPECT_EQ(streams["Data"], payload);

  streams.clear();
  ASSERT_TRUE(ParseOle2Format(
      SingleStreamFile("Data__ZLB", test::MakeZlbBlock(payload)), streams));
  EXPECT_EQ(streams["Data"], payload);
  EXPECT_FALSE(streams.contains("Data__ZLB"));
}

TEST(Ole2ParserTest, ReadsNestedMiniStreamsAndSkipsMiniCycles) {
  CfbBuilder cfb;
  std::vector<uint8_t> container(192, 'a');
  std::fill(container.begin() + 64, container.end(), uint8_t{'b'});
  const uint32_t mini_stream = cfb.AddChain(container);
  std::vector<uint8_t> mini_fat;
  for (const uint32_t next : {kEnd, 2u, 1u}) test::AppendU32Le(&mini_fat, next);
  cfb.SetHeader(60, cfb.AddChain(mini_fat));
  cfb.AddEntry("Root Entry", kRoot, mini_stream, container.size());
  const uint32_t storage = cfb.AddEntry("Contents", kStorage);
  const uint32_t good = cfb.AddEntry("Good", kStream, 0, 64);
  const uint32_t cyclic = cfb.AddEntry("Cyclic", kStream, 1, 1000);
  cfb.SetLinks(0, kFree, kFree, storage);
  cfb.SetLinks(storage, kFree, kFree, good);
  cfb.SetLinks(good, cyclic, kFree, kFree);
  cfb.WriteDirectory();

  StreamMap streams;
  ASSERT_TRUE(ParseOle2Format(cfb.file(), streams));
  EXPECT_EQ(streams["Contents/Good"], std::vector<uint8_t>(64, 'a'));
  EXPECT_FALSE(streams.contains("Contents/Cyclic"));
}

TEST(Ole2ParserTest, SkipsCyclicStreamChain) {
  CfbBuilder cfb;
  // Enough sectors that the declared size passes the file size check.
  cfb.AddChain(std::vector<uint8_t>(8192));
  const uint32_t start = cfb.AddChain(std::vector<uint8_t>(512));
  cfb.Link(start, start);
  cfb.AddEntry("Root Entry", kRoot);
  const uint32_t stream = cfb.AddEntry("Cyclic", kStream, start, 10700);
  cfb.SetLinks(0, kFree, kFree, stream);
  cfb.WriteDirectory();

  StreamMap streams;
  ASSERT_TRUE(ParseOle2Format(cfb.file(), streams));
  EXPECT_TRUE(streams.empty());
}

TEST(Ole2ParserTest, RejectsCyclicDirectoryChain) {
  CfbBuilder cfb;
  cfb.AddEntry("Root Entry", kRoot);
  const uint32_t directory = cfb.WriteDirectory();
  cfb.Link(directory, directory);
  StreamMap streams;
  EXPECT_FALSE(ParseOle2Format(cfb.file(), streams));
}

TEST(Ole2ParserTest, RejectsCyclicMiniFatChain) {
  CfbBuilder cfb;
  const uint32_t mini_fat = cfb.AddChain(std::vector<uint8_t>(512));
  cfb.SetHeader(60, mini_fat);
  cfb.Link(mini_fat, mini_fat);
  cfb.AddEntry("Root Entry", kRoot);
  cfb.WriteDirectory();
  StreamMap streams;
  EXPECT_FALSE(ParseOle2Format(cfb.file(), streams));
}

TEST(Ole2ParserTest, RejectsCyclicDifatChain) {
  CfbBuilder cfb;
  std::vector<uint8_t> difat;
  for (int i = 0; i < 127; ++i) test::AppendU32Le(&difat, kFree);
  test::AppendU32Le(&difat, 1);  // the DIFAT sector itself
  ASSERT_EQ(cfb.AddChain(difat), 1u);
  cfb.SetHeader(68, 1);
  cfb.AddEntry("Root Entry", kRoot);
  cfb.WriteDirectory();
  std::vector<uint8_t> file = cfb.file();
  // Grow the file so that one FAT sector cannot cover it.
  file.resize(file.size() + 200 * 512);
  StreamMap streams;
  EXPECT_FALSE(ParseOle2Format(file, streams));
}

TEST(Ole2ParserTest, VisitsEachEntryOnceInCyclicDirectoryTree) {
  CfbBuilder cfb;
  cfb.AddEntry("Root Entry", kRoot);
  const uint32_t storage = cfb.AddEntry("Storage", kStorage);
  const uint32_t stream = cfb.AddEntry("Data", kStream);
  cfb.SetLinks(0, kFree, kFree, storage);
  cfb.SetLinks(storage, storage, stream, storage);
  cfb.SetLinks(stream, storage, stream, kFree);
  cfb.WriteDirectory();

  StreamMap streams;
  ASSERT_TRUE(ParseOle2Format(cfb.file(), streams));
  EXPECT_EQ(streams.size(), 1u);
  EXPECT_TRUE(streams.contains("Data"));
}

TEST(Ole2ParserTest, LimitsStreamsSharingSectors) {
  CfbBuilder cfb;
  const uint32_t start = cfb.AddChain(std::vector<uint8_t>(8192, 'x'));
  cfb.AddEntry("Root Entry", kRoot);
  cfb.SetLinks(0, kFree, kFree, 1);
  constexpr uint32_t kCount = 8;
  for (uint32_t i = 1; i <= kCount; ++i) {
    cfb.AddEntry("S" + std::to_string(i), kStream, start, 8192);
    cfb.SetLinks(i, kFree, i < kCount ? i + 1 : kFree, kFree);
  }
  cfb.WriteDirectory();

  StreamMap streams;
  ASSERT_TRUE(ParseOle2Format(cfb.file(), streams));
  EXPECT_EQ(streams.size(), 1u);
}

}  // namespace
}  // namespace openswx::internal
