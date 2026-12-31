#include "umbra/base/number_format.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace umbra::base {
namespace {

constexpr int kFractionBits = 52;
constexpr std::uint64_t kHiddenBit = std::uint64_t{1} << kFractionBits;
constexpr std::uint64_t kFractionMask = kHiddenBit - 1;
constexpr std::uint64_t kExponentMask = 0x7FF;
constexpr int kExponentBias = 1075;
constexpr std::uint32_t kBillion = 1'000'000'000;
constexpr int kBillionDigits = 9;
constexpr int kShiftStep = 31;
constexpr double kLogTenOfTwo = 0.30102999566398114;
constexpr double kEstimateSlack = 1e-10;
constexpr double kFirstSparseWhole = 9007199254740992.0;

class Natural {
 public:
  explicit Natural(std::uint64_t value) {
    while (value != 0) {
      words_.push_back(static_cast<std::uint32_t>(value));
      value >>= 32U;
    }
  }

  void Multiply(std::uint32_t factor) {
    std::uint64_t carry = 0;
    for (std::uint32_t& word : words_) {
      const std::uint64_t product = (std::uint64_t{word} * factor) + carry;
      word = static_cast<std::uint32_t>(product);
      carry = product >> 32U;
    }
    if (carry != 0) {
      words_.push_back(static_cast<std::uint32_t>(carry));
    }
  }

  void MultiplyByPowerOfTen(int power) {
    for (; power >= kBillionDigits; power -= kBillionDigits) {
      Multiply(kBillion);
    }
    for (; power > 0; --power) {
      Multiply(10);
    }
  }

  void ShiftLeft(int bits) {
    for (; bits >= kShiftStep; bits -= kShiftStep) {
      Multiply(std::uint32_t{1} << static_cast<unsigned>(kShiftStep));
    }
    Multiply(std::uint32_t{1} << static_cast<unsigned>(bits));
  }

  void Add(const Natural& other) {
    words_.resize(std::max(words_.size(), other.words_.size()), 0);
    std::uint64_t carry = 0;
    for (std::size_t index = 0; index < words_.size(); ++index) {
      const std::uint64_t sum =
          std::uint64_t{words_[index]} + other.Word(index) + carry;
      words_[index] = static_cast<std::uint32_t>(sum);
      carry = sum >> 32U;
    }
    if (carry != 0) {
      words_.push_back(static_cast<std::uint32_t>(carry));
    }
  }

  void Subtract(const Natural& smaller) {
    std::uint64_t borrow = 0;
    for (std::size_t index = 0; index < words_.size(); ++index) {
      const std::uint64_t difference =
          std::uint64_t{words_[index]} - smaller.Word(index) - borrow;
      words_[index] = static_cast<std::uint32_t>(difference);
      borrow = (difference >> 32U) == 0 ? 0 : 1;
    }
    while (!words_.empty() && words_.back() == 0) {
      words_.pop_back();
    }
  }

  [[nodiscard]] std::strong_ordering Compare(const Natural& other) const {
    if (words_.size() != other.words_.size()) {
      return words_.size() <=> other.words_.size();
    }
    for (std::size_t index = words_.size(); index > 0; --index) {
      if (words_[index - 1] != other.words_[index - 1]) {
        return words_[index - 1] <=> other.words_[index - 1];
      }
    }
    return std::strong_ordering::equal;
  }

  char TakeDigit(const Natural& divisor) {
    char digit = '0';
    while (Compare(divisor) >= 0) {
      Subtract(divisor);
      ++digit;
    }
    return digit;
  }

 private:
  [[nodiscard]] std::uint32_t Word(std::size_t index) const {
    return index < words_.size() ? words_[index] : 0;
  }

  std::vector<std::uint32_t> words_;
};

struct Binary {
  std::uint64_t significand;
  int exponent;
  bool narrow_below;
};

Binary Split(double magnitude) {
  const auto bits = std::bit_cast<std::uint64_t>(magnitude);
  const auto biased = static_cast<int>((bits >> kFractionBits) & kExponentMask);
  const std::uint64_t fraction = bits & kFractionMask;
  return {.significand = biased == 0 ? fraction : fraction | kHiddenBit,
          .exponent = std::max(biased, 1) - kExponentBias,
          .narrow_below = fraction == 0 && biased > 1};
}

int EstimatePower(const Binary& binary) {
  const int top = static_cast<int>(std::bit_width(binary.significand)) - 1 +
                  binary.exponent;
  return static_cast<int>(std::ceil((top * kLogTenOfTwo) - kEstimateSlack));
}

struct Decimal {
  std::string digits;
  int exponent = 0;
};

class Interval {
 public:
  explicit Interval(const Binary& binary)
      : value_(binary.significand),
        scale_(1),
        above_(1),
        below_(1),
        even_((binary.significand & 1U) == 0) {
    const int widen = binary.narrow_below ? 2 : 1;
    value_.ShiftLeft(widen);
    scale_.ShiftLeft(widen);
    above_.ShiftLeft(widen - 1);
    if (binary.exponent >= 0) {
      value_.ShiftLeft(binary.exponent);
      above_.ShiftLeft(binary.exponent);
      below_.ShiftLeft(binary.exponent);
    } else {
      scale_.ShiftLeft(-binary.exponent);
    }
    power_ = EstimatePower(binary);
    if (power_ >= 0) {
      scale_.MultiplyByPowerOfTen(power_);
    } else {
      value_.MultiplyByPowerOfTen(-power_);
      above_.MultiplyByPowerOfTen(-power_);
      below_.MultiplyByPowerOfTen(-power_);
    }
    while (ReachesScale(1)) {
      scale_.Multiply(10);
      ++power_;
    }
    while (!ReachesScale(10)) {
      Advance();
      --power_;
    }
  }

  Decimal Shortest() {
    Decimal decimal{.digits = {}, .exponent = power_ - 1};
    while (true) {
      Advance();
      char digit = value_.TakeDigit(scale_);
      const auto to_below = value_.Compare(below_);
      const bool may_truncate = even_ ? to_below <= 0 : to_below < 0;
      const bool may_round_up = ReachesScale(1);
      if (!may_truncate && !may_round_up) {
        decimal.digits.push_back(digit);
        continue;
      }
      if (may_round_up && (!may_truncate || RoundsUp(digit))) {
        ++digit;
      }
      decimal.digits.push_back(digit);
      return decimal;
    }
  }

 private:
  void Advance() {
    value_.Multiply(10);
    above_.Multiply(10);
    below_.Multiply(10);
  }

  [[nodiscard]] bool ReachesScale(std::uint32_t factor) const {
    Natural high = value_;
    high.Add(above_);
    high.Multiply(factor);
    const auto order = high.Compare(scale_);
    return even_ ? order >= 0 : order > 0;
  }

  [[nodiscard]] bool RoundsUp(char digit) const {
    Natural twice = value_;
    twice.Multiply(2);
    const auto order = twice.Compare(scale_);
    return order > 0 || (order == 0 && (digit - '0') % 2 != 0);
  }

  Natural value_;
  Natural scale_;
  Natural above_;
  Natural below_;
  int power_ = 0;
  bool even_;
};

Decimal ShortestOf(double magnitude) {
  if (magnitude < kFirstSparseWhole && magnitude == std::trunc(magnitude)) {
    std::string digits = std::to_string(static_cast<std::uint64_t>(magnitude));
    const int exponent = static_cast<int>(digits.size()) - 1;
    digits.erase(digits.find_last_not_of('0') + 1);
    return {.digits = digits, .exponent = exponent};
  }
  return Interval(Split(magnitude)).Shortest();
}

Decimal Rounded(double magnitude, int count) {
  if (magnitude == 0) {
    return {.digits = std::string(static_cast<std::size_t>(count), '0'),
            .exponent = 0};
  }
  const Binary binary = Split(magnitude);
  Natural value(binary.significand);
  Natural scale(1);
  if (binary.exponent >= 0) {
    value.ShiftLeft(binary.exponent);
  } else {
    scale.ShiftLeft(-binary.exponent);
  }
  int power = EstimatePower(binary);
  if (power >= 0) {
    scale.MultiplyByPowerOfTen(power);
  } else {
    value.MultiplyByPowerOfTen(-power);
  }
  while (value.Compare(scale) >= 0) {
    scale.Multiply(10);
    ++power;
  }
  const auto below_a_tenth = [&value, &scale] {
    Natural tenfold = value;
    tenfold.Multiply(10);
    return tenfold.Compare(scale) < 0;
  };
  while (below_a_tenth()) {
    value.Multiply(10);
    --power;
  }
  Decimal decimal{.digits = {}, .exponent = power - 1};
  for (int place = 0; place < count; ++place) {
    value.Multiply(10);
    decimal.digits.push_back(value.TakeDigit(scale));
  }
  value.Multiply(2);
  const auto half = value.Compare(scale);
  if (half < 0 || (half == 0 && (decimal.digits.back() - '0') % 2 == 0)) {
    return decimal;
  }
  for (std::size_t place = decimal.digits.size(); place > 0; --place) {
    if (decimal.digits[place - 1] != '9') {
      ++decimal.digits[place - 1];
      return decimal;
    }
    decimal.digits[place - 1] = '0';
  }
  decimal.digits.front() = '1';
  ++decimal.exponent;
  return decimal;
}

std::string Scientific(const Decimal& decimal) {
  std::string text(1, decimal.digits.front());
  if (decimal.digits.size() > 1) {
    text.push_back('.');
    text.append(decimal.digits, 1);
  }
  text.push_back('e');
  text.push_back(decimal.exponent < 0 ? '-' : '+');
  const int magnitude = std::abs(decimal.exponent);
  if (magnitude < 10) {
    text.push_back('0');
  }
  text.append(std::to_string(magnitude));
  return text;
}

std::string Positional(const Decimal& decimal) {
  if (decimal.exponent < 0) {
    return "0." +
           std::string(static_cast<std::size_t>(-decimal.exponent - 1), '0') +
           decimal.digits;
  }
  const auto point = static_cast<std::size_t>(decimal.exponent) + 1;
  std::string text = decimal.digits;
  if (point < text.size()) {
    text.insert(point, 1, '.');
  } else {
    text.resize(point, '0');
  }
  return text;
}

std::optional<std::string> NotFinite(double value) {
  if (std::isfinite(value)) {
    return std::nullopt;
  }
  const std::string_view name = std::isnan(value) ? "nan" : "inf";
  return std::string(std::signbit(value) ? "-" : "") + std::string(name);
}

std::string Sign(double value) { return std::signbit(value) ? "-" : ""; }

void DropTrailingZeros(std::string& digits) {
  digits.erase(std::max<std::size_t>(digits.find_last_not_of('0') + 1, 1));
}

}

std::string FormatShortest(double value) {
  if (const auto text = NotFinite(value)) {
    return *text;
  }
  if (value == 0) {
    return Sign(value) + "0";
  }
  const double magnitude = std::abs(value);
  const Decimal decimal = ShortestOf(magnitude);
  const auto count = static_cast<int>(decimal.digits.size());
  const int exponent = decimal.exponent;
  int positional = count + 1;
  if (exponent >= count - 1) {
    positional = exponent + 1;
  } else if (exponent < 0) {
    positional = count + 1 - exponent;
  }
  const std::string scientific = Scientific(decimal);
  if (positional > static_cast<int>(scientific.size())) {
    return Sign(value) + scientific;
  }
  if (exponent >= count - 1) {
    return Sign(value) + Rounded(magnitude, exponent + 1).digits;
  }
  return Sign(value) + Positional(decimal);
}

std::string FormatScientific(double value) {
  if (const auto text = NotFinite(value)) {
    return *text;
  }
  if (value == 0) {
    return Sign(value) + "0e+00";
  }
  return Sign(value) + Scientific(ShortestOf(std::abs(value)));
}

std::string FormatSignificant(double value, int precision) {
  if (const auto text = NotFinite(value)) {
    return *text;
  }
  const int count = std::max(precision, 1);
  Decimal decimal = Rounded(std::abs(value), count);
  const int exponent = decimal.exponent;
  DropTrailingZeros(decimal.digits);
  if (exponent < -4 || exponent >= count) {
    return Sign(value) + Scientific(decimal);
  }
  return Sign(value) + Positional(decimal);
}

}
