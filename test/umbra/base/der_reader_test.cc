#include "umbra/base/der_reader.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"

namespace umbra::base {
namespace {

bool Valid(std::initializer_list<std::uint8_t> der) {
  return ValidateDer(std::span(der.begin(), der.size()));
}

bool ValidTime(std::uint8_t tag, std::string_view time) {
  std::vector<std::uint8_t> der{tag, static_cast<std::uint8_t>(time.size())};
  der.insert(der.end(), time.begin(), time.end());
  return ValidateDer(der);
}

TEST(DerReaderTest, ViewsBorrowInputAndFailedReadsLeaveCursorUnchanged) {
  constexpr std::array<std::uint8_t, 5> kFields{2, 1, 42, 5, 0};
  DerReader reader(kFields);
  EXPECT_FALSE(reader.Read(3));
  const auto field = reader.Read();
  ASSERT_TRUE(field);
  EXPECT_EQ(field->tag, 2);
  EXPECT_EQ(field->encoded.data(), kFields.data());
  EXPECT_EQ(field->encoded.size(), 3U);
  ASSERT_EQ(field->value.size(), 1U);
  EXPECT_EQ(field->value.front(), 42);
  EXPECT_TRUE(reader.Read(5));
  EXPECT_TRUE(reader.empty());
  EXPECT_FALSE(reader.Read());
}

TEST(DerReaderTest, RequiresExactlyOneCompleteTreeWithinDefiniteLengths) {
  EXPECT_TRUE(Valid({0x30, 4, 0xa0, 2, 5, 0}));
  EXPECT_FALSE(Valid({}));
  EXPECT_FALSE(Valid({5}));
  EXPECT_FALSE(Valid({5, 0, 5, 0}));
  EXPECT_FALSE(Valid({0x30, 2, 2, 1}));
  EXPECT_FALSE(Valid({0x30, 2, 0x10, 0}));
  EXPECT_FALSE(Valid({0x30, 0x80, 0, 0}));
  EXPECT_FALSE(Valid({0x30, 0x81, 0}));
  EXPECT_FALSE(Valid({0x30, 0x82, 0, 0x80}));
  EXPECT_FALSE(Valid({0x30, 0x82, 1}));
  EXPECT_FALSE(Valid({0x04, 0xff}));
  EXPECT_FALSE(Valid({0x04, 0x84, 0xff, 0xff, 0xff, 0xff}));
  EXPECT_FALSE(Valid({0x1f, 0x1e, 0}));
  EXPECT_FALSE(Valid({0, 0}));
}

TEST(DerReaderTest, ReadsMinimalLongLengthsAndRejectsLeadingZeros) {
  std::vector<std::uint8_t> der{4, 0x82, 1, 0};
  der.resize(260);
  EXPECT_TRUE(ValidateDer(der));
  der.pop_back();
  EXPECT_FALSE(ValidateDer(der));
  der[2] = 0;
  der[3] = 255;
  EXPECT_FALSE(ValidateDer(der));
  der.erase(der.begin() + 2);
  der[1] = 0x81;
  EXPECT_TRUE(ValidateDer(der));
}

TEST(DerReaderTest, EnforcesCanonicalPrimitiveContents) {
  EXPECT_TRUE(Valid({1, 1, 0xff}));
  EXPECT_FALSE(Valid({1, 1, 1}));
  EXPECT_TRUE(Valid({2, 2, 0, 0x80}));
  EXPECT_TRUE(Valid({2, 2, 0xff, 0x7f}));
  EXPECT_FALSE(Valid({2, 2, 0, 1}));
  EXPECT_FALSE(Valid({2, 2, 0xff, 0x80}));
  EXPECT_FALSE(Valid({2, 0}));
  EXPECT_FALSE(Valid({3, 1, 1}));
  EXPECT_FALSE(Valid({3, 2, 8, 0}));
  EXPECT_FALSE(Valid({3, 2, 3, 1}));
  EXPECT_TRUE(Valid({3, 2, 3, 8}));
  EXPECT_FALSE(Valid({5, 1, 0}));
  EXPECT_TRUE(Valid({6, 3, 0x81, 0x10, 0}));
  EXPECT_FALSE(Valid({6, 3, 0x2a, 0x80, 0x01}));
  EXPECT_FALSE(Valid({6, 1, 0x81}));
  EXPECT_FALSE(Valid({0x24, 2, 4, 0}));
}

TEST(DerReaderTest, ChecksCharacterStringEncodings) {
  EXPECT_TRUE(Valid({0x0c, 4, 0xf0, 0x9f, 0x98, 0x80}));
  EXPECT_FALSE(Valid({0x0c, 3, 0xe0, 0x80, 0x81}));
  EXPECT_FALSE(Valid({0x0c, 3, 0xed, 0xa0, 0x80}));
  EXPECT_FALSE(Valid({0x0c, 4, 0xf4, 0x90, 0x80, 0x80}));
  EXPECT_FALSE(Valid({0x0c, 2, 0xc2, 0x01}));
  EXPECT_FALSE(Valid({0x0c, 2, 0xe2, 0x80}));
  EXPECT_FALSE(Valid({0x13, 1, '@'}));
  EXPECT_FALSE(Valid({0x16, 1, 0x80}));
  EXPECT_FALSE(Valid({0x1e, 2, 0xd8, 0}));
  EXPECT_FALSE(Valid({0x1c, 3, 0, 0, 'a'}));
}

TEST(DerReaderTest, ChecksUtcAndGeneralisedTimeWithFractions) {
  EXPECT_TRUE(ValidTime(0x17, "000229235959Z"));
  EXPECT_FALSE(ValidTime(0x17, "990229235959Z"));
  EXPECT_FALSE(ValidTime(0x17, "9902282359Z"));
  EXPECT_FALSE(ValidTime(0x17, "990228235959.1Z"));
  EXPECT_TRUE(ValidTime(0x18, "20000229235959.012Z"));
  EXPECT_FALSE(ValidTime(0x18, "19000229235959Z"));
  EXPECT_FALSE(ValidTime(0x18, "20010229235959Z"));
  EXPECT_FALSE(ValidTime(0x18, "20000101240000Z"));
  EXPECT_FALSE(ValidTime(0x18, "20000101235959.10Z"));
  EXPECT_FALSE(ValidTime(0x18, "20000101235959.Z"));
  EXPECT_FALSE(ValidTime(0x18, "20000101235959+0000"));
}

TEST(DerReaderTest, DecodesUtcSecondsAtTheUnixEpoch) {
  constexpr std::array<std::uint8_t, 15> kEpoch{0x17, 13,  '7', '0', '0',
                                                '1',  '0', '1', '0', '0',
                                                '0',  '0', '0', '0', 'Z'};
  const auto time = DerReader(kEpoch).Read();
  ASSERT_TRUE(time);
  EXPECT_EQ(ReadDerTime(*time), std::chrono::sys_seconds{});
}

TEST(DerReaderTest, OrdersSetOfElementsByCompleteEncoding) {
  EXPECT_TRUE(Valid({0x31, 6, 2, 1, 1, 2, 1, 2}));
  EXPECT_FALSE(Valid({0x31, 6, 2, 1, 2, 2, 1, 1}));
  EXPECT_TRUE(Valid({0x30, 6, 2, 1, 2, 2, 1, 1}));
}

TEST(DerReaderTest, EnforcesDepthSizeAndElementBudgets) {
  std::vector<std::uint8_t> nested{5, 0};
  for (unsigned i = 1; i < 32; ++i) {
    nested.insert(nested.begin(),
                  {0xa0, static_cast<std::uint8_t>(nested.size())});
  }
  EXPECT_TRUE(ValidateDer(nested));
  nested.insert(nested.begin(),
                {0xa0, static_cast<std::uint8_t>(nested.size())});
  EXPECT_FALSE(ValidateDer(nested));

  std::vector<std::uint8_t> wide{0x30, 0x83, 0x01, 0xff, 0xfe};
  for (std::size_t i = 0; i < 65535; ++i) {
    wide.insert(wide.end(), {5, 0});
  }
  EXPECT_TRUE(ValidateDer(wide));
  wide[2] = 0x02;
  wide[3] = 0;
  wide[4] = 0;
  wide.insert(wide.end(), {5, 0});
  EXPECT_FALSE(ValidateDer(wide));

  std::vector<std::uint8_t> large{4, 0x83, 0x0f, 0xff, 0xfb};
  large.resize(std::size_t{1024} * 1024);
  EXPECT_TRUE(ValidateDer(large));
  ++large[4];
  large.push_back(0);
  EXPECT_FALSE(ValidateDer(large));
}

}
}
