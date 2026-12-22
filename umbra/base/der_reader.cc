#include "umbra/base/der_reader.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "umbra/base/byte_reader.h"

namespace umbra::base {
namespace {

using Bytes = std::span<const std::uint8_t>;

constexpr std::size_t kMaximumBytes = std::size_t{1024} * 1024;
constexpr unsigned kMaximumDepth = 32;
constexpr unsigned kMaximumElements = 65536;

bool IsInteger(Bytes value) {
  if (value.size() < 2) {
    return !value.empty();
  }
  const bool negative = (value[1] & 0x80U) != 0;
  return negative ? value.front() != 0xff : value.front() != 0;
}

bool IsBitString(Bytes value) {
  if (value.empty() || value.front() > 7) {
    return false;
  }
  return value.front() == 0 ||
         (value.size() > 1 &&
          (value.back() & ((1U << value.front()) - 1)) == 0);
}

bool IsOid(Bytes bytes) {
  bool at_start = true;
  for (const auto octet : bytes) {
    if (at_start && octet == 0x80) {
      return false;
    }
    at_start = octet < 0x80;
  }
  return at_start && !bytes.empty();
}

bool IsScalar(std::uint32_t scalar) {
  return scalar <= 0x10ffffU && (scalar < 0xd800U || scalar > 0xdfffU);
}

bool IsWideString(Bytes bytes, std::size_t width) {
  ByteReader input(bytes);
  while (input.remaining() != 0) {
    const auto scalar = input.ReadUnsigned(width);
    if (!scalar.ok() || !IsScalar(static_cast<std::uint32_t>(*scalar))) {
      return false;
    }
  }
  return true;
}

bool IsDigit(std::uint8_t value) { return value >= '0' && value <= '9'; }

bool IsPrintable(std::uint8_t value) {
  constexpr std::string_view kPunctuation = " '()+,-./:=?";
  return IsDigit(value) || (value >= 'a' && value <= 'z') ||
         (value >= 'A' && value <= 'Z') ||
         kPunctuation.find(static_cast<char>(value)) != std::string_view::npos;
}

int Decimal(Bytes digits) {
  int result = 0;
  for (const auto digit : digits) {
    result = (result * 10) + (digit - '0');
  }
  return result;
}

std::optional<std::chrono::sys_seconds> ParseTime(Bytes value,
                                                  bool generalised) {
  const std::size_t year_width = generalised ? 4 : 2;
  const std::size_t digits = year_width + 10;
  if (value.size() < digits + 1 || value.back() != 'Z' ||
      !std::ranges::all_of(value.first(digits), IsDigit)) {
    return std::nullopt;
  }
  if (value.size() > digits + 1) {
    if (!generalised || value[digits] != '.' || value.size() < digits + 3) {
      return std::nullopt;
    }
    const Bytes fraction = value.subspan(digits + 1, value.size() - digits - 2);
    if (fraction.back() == '0' || !std::ranges::all_of(fraction, IsDigit)) {
      return std::nullopt;
    }
  }
  int year = Decimal(value.first(year_width));
  if (!generalised) {
    year += year < 50 ? 2000 : 1900;
  }
  const Bytes fields = value.subspan(year_width, 10);
  const auto month = static_cast<unsigned>(Decimal(fields.first(2)));
  const auto day = static_cast<unsigned>(Decimal(fields.subspan(2, 2)));
  const std::chrono::year_month_day date{std::chrono::year(year),
                                         std::chrono::month(month),
                                         std::chrono::day(day)};
  const int hour = Decimal(fields.subspan(4, 2));
  const int minute = Decimal(fields.subspan(6, 2));
  const int second = Decimal(fields.subspan(8, 2));
  if (!date.ok() || hour >= 24 || minute >= 60 || second >= 60) {
    return std::nullopt;
  }
  return std::chrono::sys_days(date) + std::chrono::hours(hour) +
         std::chrono::minutes(minute) + std::chrono::seconds(second);
}

bool IsCanonical(std::uint8_t tag, Bytes value) {
  if ((tag & 0xc0U) != 0) {
    return true;
  }
  switch (tag) {
    case 0x01:
      return value.size() == 1 && (value.front() == 0 || value.front() == 0xff);
    case 0x02:
    case 0x0a:
      return IsInteger(value);
    case 0x03:
      return IsBitString(value);
    case 0x04:
    case 0x14:
    case 0x30:
    case 0x31:
      return true;
    case 0x05:
      return value.empty();
    case 0x06:
    case 0x0d:
      return IsOid(value);
    case 0x0c:
      return IsDerUtf8String(value);
    case 0x12:
      return std::ranges::all_of(value,
                                 [](auto c) { return c == ' ' || IsDigit(c); });
    case 0x13:
      return std::ranges::all_of(value, IsPrintable);
    case 0x16:
      return std::ranges::all_of(value, [](auto c) { return c < 0x80; });
    case 0x17:
    case 0x18:
      return ParseTime(value, tag == 0x18).has_value();
    case 0x1a:
      return std::ranges::all_of(value,
                                 [](auto c) { return c >= 0x20 && c <= 0x7e; });
    case 0x1c:
      return IsWideString(value, 4);
    case 0x1e:
      return IsWideString(value, 2);
    default:
      return false;
  }
}

std::optional<std::size_t> ReadLength(ByteReader& reader) {
  const auto first = reader.ReadU8();
  if (!first.ok()) {
    return std::nullopt;
  }
  if (*first < 0x80) {
    return *first;
  }
  const auto width = static_cast<std::size_t>(*first & 0x7fU);
  if (width == 0 || width > 3) {
    return std::nullopt;
  }
  const auto length = reader.ReadUnsigned(width);
  if (!length.ok() || *length < 128 ||
      static_cast<std::size_t>(std::bit_width(*length)) <= 8 * (width - 1)) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(*length);
}

bool ValidateElement(DerElement element, unsigned depth, unsigned& remaining) {
  if (depth > kMaximumDepth || remaining == 0) {
    return false;
  }
  --remaining;
  if ((element.tag & 0x20U) == 0) {
    return true;
  }
  DerReader contents(element.value);
  Bytes previous;
  while (!contents.empty()) {
    const auto child = contents.Read();
    if (!child ||
        (element.tag == 0x31 &&
         std::ranges::lexicographical_compare(child->encoded, previous)) ||
        !ValidateElement(*child, depth + 1, remaining)) {
      return false;
    }
    previous = child->encoded;
  }
  return true;
}

}

bool IsDerUtf8String(Bytes bytes) {
  while (!bytes.empty()) {
    const auto first = bytes.front();
    bytes = bytes.subspan(1);
    if (first <= 0x7f) {
      continue;
    }
    const int width = std::countl_one(first);
    if (width < 2 || width > 4) {
      return false;
    }
    const auto continuation = static_cast<std::size_t>(width - 1);
    if (continuation > bytes.size()) {
      return false;
    }
    std::uint32_t scalar = first & (0x7fU >> width);
    for (const auto octet : bytes.first(continuation)) {
      if ((octet & 0xc0U) != 0x80U) {
        return false;
      }
      scalar = (scalar << 6U) | (octet & 0x3fU);
    }
    if (scalar < 0x80U || (width == 3 && scalar < 0x800U) ||
        (width == 4 && scalar < 0x10000U) || !IsScalar(scalar)) {
      return false;
    }
    bytes = bytes.subspan(continuation);
  }
  return true;
}

std::optional<std::chrono::sys_seconds> ReadDerTime(const DerElement& element) {
  if (element.tag != 0x17 && element.tag != 0x18) {
    return std::nullopt;
  }
  return ParseTime(element.value, element.tag == 0x18);
}

std::optional<DerElement> DerReader::Read() {
  if (remaining_.size() > kMaximumBytes) {
    return std::nullopt;
  }
  ByteReader input(remaining_);
  const auto tag = input.ReadU8();
  if (!tag.ok() || (*tag & 0x1fU) == 0x1fU) {
    return std::nullopt;
  }
  const auto length = ReadLength(input);
  if (!length) {
    return std::nullopt;
  }
  const auto value = input.ReadBytes(*length);
  if (!value.ok() || !IsCanonical(*tag, *value)) {
    return std::nullopt;
  }
  const auto encoded = remaining_.first(input.position());
  remaining_ = remaining_.subspan(input.position());
  return DerElement{.tag = *tag, .value = *value, .encoded = encoded};
}

std::optional<DerElement> DerReader::Read(std::uint8_t tag) {
  if (empty() || remaining_.front() != tag) {
    return std::nullopt;
  }
  return Read();
}

bool ValidateDer(Bytes input) {
  DerReader reader(input);
  const auto root = reader.Read();
  unsigned remaining = kMaximumElements;
  return root && reader.empty() && ValidateElement(*root, 1, remaining);
}

}
