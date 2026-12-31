#include "umbra/base/number_format.h"

#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>

#include "gtest/gtest.h"

namespace umbra::base {
namespace {

constexpr std::size_t kBytes = 64;

std::string Library(double value) {
  std::array<char, kBytes> buffer{};
  char* const end =
      std::to_chars(buffer.data(), std::to_address(buffer.end()), value).ptr;
  return {buffer.data(), end};
}

std::string Library(double value, std::chars_format format) {
  std::array<char, kBytes> buffer{};
  char* const end =
      std::to_chars(buffer.data(), std::to_address(buffer.end()), value, format)
          .ptr;
  return {buffer.data(), end};
}

std::string Library(double value, int precision) {
  std::array<char, kBytes> buffer{};
  char* const end = std::to_chars(buffer.data(), std::to_address(buffer.end()),
                                  value, std::chars_format::general, precision)
                        .ptr;
  return {buffer.data(), end};
}

class Sequence {
 public:
  explicit Sequence(std::uint64_t start) : state_(start) {}

  std::uint64_t Next() {
    state_ += 0x9E3779B97F4A7C15U;
    std::uint64_t mixed = state_;
    mixed = (mixed ^ (mixed >> 30U)) * 0xBF58476D1CE4E5B9U;
    mixed = (mixed ^ (mixed >> 27U)) * 0x94D049BB133111EBU;
    return mixed ^ (mixed >> 31U);
  }

  std::int64_t Within(std::int64_t lowest, std::int64_t highest) {
    return lowest +
           static_cast<std::int64_t>(
               Next() % static_cast<std::uint64_t>(highest - lowest + 1));
  }

 private:
  std::uint64_t state_;
};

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
  Sequence sequence(1);
  for (int round = 0; round < 20'000; ++round) {
    const auto whole =
        static_cast<double>(sequence.Within(-2'000'000, 2'000'000));
    ExpectSameAsTheLibrary(
        whole / std::pow(10.0, static_cast<double>(sequence.Within(0, 9))));
    ASSERT_FALSE(HasFatalFailure());
  }
}

TEST(NumberFormatTest, MatchesTheLibraryForLargeWholeNumbers) {
  Sequence sequence(2);
  for (int round = 0; round < 10'000; ++round) {
    const auto digits =
        static_cast<double>(sequence.Within(100'000'000, 999'999'999));
    const auto exponent = static_cast<double>(sequence.Within(0, 17));
    ExpectSameAsTheLibrary(std::round(digits * std::pow(10.0, exponent - 3)));
    ASSERT_FALSE(HasFatalFailure());
  }
}

TEST(NumberFormatTest, MatchesTheLibraryForArbitraryBits) {
  Sequence sequence(3);
  for (int round = 0; round < 20'000; ++round) {
    const auto value = std::bit_cast<double>(sequence.Next());
    if (std::isfinite(value)) {
      ExpectSameAsTheLibrary(value);
      ASSERT_FALSE(HasFatalFailure());
    }
  }
}

}
}
