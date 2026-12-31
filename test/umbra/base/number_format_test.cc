#include "umbra/base/number_format.h"

#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <string>

#include "gtest/gtest.h"

namespace umbra::base {
namespace {

std::string Library(double value) {
  std::array<char, 64> buffer{};
  const auto end =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), value).ptr;
  return {buffer.data(), end};
}

std::string Library(double value, std::chars_format format) {
  std::array<char, 64> buffer{};
  const auto end =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, format)
          .ptr;
  return {buffer.data(), end};
}

std::string Library(double value, int precision) {
  std::array<char, 64> buffer{};
  const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(),
                                 value, std::chars_format::general, precision)
                       .ptr;
  return {buffer.data(), end};
}

void ExpectSameAsTheLibrary(double value) {
  SCOPED_TRACE(std::bit_cast<std::uint64_t>(value));
  ASSERT_EQ(FormatShortest(value), Library(value));
  ASSERT_EQ(FormatScientific(value),
            Library(value, std::chars_format::scientific));
  ASSERT_EQ(FormatSignificant(value, 1), Library(value, 1));
  ASSERT_EQ(FormatSignificant(value, 6), Library(value, 6));
  ASSERT_EQ(FormatSignificant(value, 17), Library(value, 17));
}

void ExpectSameAroundTheValue(double value) {
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  for (const double near :
       {std::nextafter(value, 0.0), value, std::nextafter(value, kInfinity)}) {
    if (std::isfinite(near)) {
      ExpectSameAsTheLibrary(near);
      ExpectSameAsTheLibrary(-near);
    }
  }
}

TEST(NumberFormatTest, WritesTheFamiliarForms) {
  EXPECT_EQ(FormatShortest(0.0), "0");
  EXPECT_EQ(FormatShortest(-0.0), "-0");
  EXPECT_EQ(FormatShortest(0.1), "0.1");
  EXPECT_EQ(FormatShortest(1000.0), "1000");
  EXPECT_EQ(FormatShortest(100000.0), "1e+05");
  EXPECT_EQ(FormatShortest(123456.0), "123456");
  EXPECT_EQ(FormatShortest(-0.00012), "-0.00012");
  EXPECT_EQ(FormatScientific(1.5), "1.5e+00");
  EXPECT_EQ(FormatSignificant(0.1, 17), "0.10000000000000001");
  EXPECT_EQ(FormatSignificant(1234567.0, 6), "1.23457e+06");
  EXPECT_EQ(FormatSignificant(9.9999999, 6), "10");
}

TEST(NumberFormatTest, MatchesTheLibraryForZero) {
  ExpectSameAsTheLibrary(0.0);
  ExpectSameAsTheLibrary(-0.0);
}

TEST(NumberFormatTest, WritesValuesThatAreNotFinite) {
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  EXPECT_EQ(FormatShortest(kInfinity), "inf");
  EXPECT_EQ(FormatScientific(-kInfinity), "-inf");
  EXPECT_EQ(FormatSignificant(kNan, 6), "nan");
}

TEST(NumberFormatTest, MatchesTheLibraryAtEveryPowerOfTwo) {
  for (int exponent = -1074; exponent <= 1023; ++exponent) {
    ExpectSameAroundTheValue(std::ldexp(1.0, exponent));
    ASSERT_FALSE(HasFatalFailure());
  }
}

TEST(NumberFormatTest, MatchesTheLibraryAtEveryPowerOfTen) {
  for (int exponent = -323; exponent <= 308; ++exponent) {
    ExpectSameAroundTheValue(std::pow(10.0, exponent));
    ASSERT_FALSE(HasFatalFailure());
  }
  ExpectSameAroundTheValue(std::numeric_limits<double>::max());
  ExpectSameAroundTheValue(std::numeric_limits<double>::min());
}

TEST(NumberFormatTest, MatchesTheLibraryForSmallWholeNumbers) {
  for (int whole = 1; whole <= 20'000; ++whole) {
    ExpectSameAsTheLibrary(whole);
    ASSERT_FALSE(HasFatalFailure());
  }
}

TEST(NumberFormatTest, MatchesTheLibraryForShortDecimals) {
  std::mt19937_64 random(1);
  std::uniform_int_distribution<std::int64_t> whole(-2'000'000, 2'000'000);
  std::uniform_int_distribution<int> places(0, 9);
  for (int round = 0; round < 20'000; ++round) {
    ExpectSameAsTheLibrary(static_cast<double>(whole(random)) /
                           std::pow(10.0, places(random)));
    ASSERT_FALSE(HasFatalFailure());
  }
}

TEST(NumberFormatTest, MatchesTheLibraryForLargeWholeNumbers) {
  std::mt19937_64 random(2);
  std::uniform_real_distribution<double> fraction(1.0, 10.0);
  std::uniform_int_distribution<int> exponent(5, 25);
  for (int round = 0; round < 10'000; ++round) {
    ExpectSameAsTheLibrary(
        std::round(fraction(random) * std::pow(10.0, exponent(random))));
    ASSERT_FALSE(HasFatalFailure());
  }
}

TEST(NumberFormatTest, MatchesTheLibraryForArbitraryBits) {
  std::mt19937_64 random(3);
  for (int round = 0; round < 20'000; ++round) {
    const auto value = std::bit_cast<double>(random());
    if (std::isfinite(value)) {
      ExpectSameAsTheLibrary(value);
      ASSERT_FALSE(HasFatalFailure());
    }
  }
}

}
}
