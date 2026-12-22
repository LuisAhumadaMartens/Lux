#include "umbra/base/json.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"

namespace umbra::base {

namespace {

bool IsDigit(char value) { return value >= '0' && value <= '9'; }

void AppendUtf8(uint32_t value, std::string& output) {
  if (value <= 0x7f) {
    output.push_back(static_cast<char>(value));
  } else if (value <= 0x7ff) {
    output.push_back(static_cast<char>(0xc0 | (value >> 6)));
    output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
  } else if (value <= 0xffff) {
    output.push_back(static_cast<char>(0xe0 | (value >> 12)));
    output.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
    output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
  } else {
    output.push_back(static_cast<char>(0xf0 | (value >> 18)));
    output.push_back(static_cast<char>(0x80 | ((value >> 12) & 0x3f)));
    output.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
    output.push_back(static_cast<char>(0x80 | (value & 0x3f)));
  }
}

std::u16string ToUtf16(std::string_view text) {
  std::u16string result;
  size_t index = 0;
  while (index < text.size()) {
    const auto lead = static_cast<unsigned char>(text[index]);
    uint32_t code_point = lead;
    size_t length = 1;
    if (lead >= 0xf0) {
      code_point = lead & 0x07;
      length = 4;
    } else if (lead >= 0xe0) {
      code_point = lead & 0x0f;
      length = 3;
    } else if (lead >= 0xc0) {
      code_point = lead & 0x1f;
      length = 2;
    }
    for (size_t offset = 1; offset < length && index + offset < text.size();
         ++offset) {
      code_point = (code_point << 6) |
                   (static_cast<unsigned char>(text[index + offset]) & 0x3f);
    }
    index += length;
    if (code_point >= 0x10000) {
      code_point -= 0x10000;
      result.push_back(static_cast<char16_t>(0xd800 + (code_point >> 10)));
      result.push_back(static_cast<char16_t>(0xdc00 + (code_point & 0x3ff)));
    } else {
      result.push_back(static_cast<char16_t>(code_point));
    }
  }
  return result;
}

class Parser {
 public:
  Parser(std::string_view input, const JsonLimits& limits)
      : input_(input), limits_(limits) {}

  absl::StatusOr<JsonValue> Parse() {
    auto value = Read(0);
    if (!value.ok()) {
      return value;
    }
    Space();
    if (position_ != input_.size()) {
      return Invalid("unexpected content after the document");
    }
    return value;
  }

 private:
  absl::Status Invalid(std::string_view reason) const {
    return absl::InvalidArgumentError(
        absl::StrCat("invalid JSON at byte ", position_, ": ", reason));
  }

  void Space() {
    while (position_ < input_.size() &&
           (input_[position_] == ' ' || input_[position_] == '\n' ||
            input_[position_] == '\r' || input_[position_] == '\t')) {
      ++position_;
    }
  }

  bool Take(char value) {
    Space();
    if (position_ < input_.size() && input_[position_] == value) {
      ++position_;
      return true;
    }
    return false;
  }

  absl::StatusOr<JsonValue> Read(size_t nesting) {
    Space();
    if (position_ == input_.size()) {
      return Invalid("the document ends early");
    }
    const char first = input_[position_];
    if (first == '{' || first == '[') {
      if (nesting + 1 > limits_.max_nesting) {
        return absl::ResourceExhaustedError(
            absl::StrCat("JSON nesting is deeper than ", limits_.max_nesting));
      }
      ++position_;
      return first == '{' ? ReadObject(nesting + 1) : ReadArray(nesting + 1);
    }
    if (first == '"') {
      auto text = String();
      if (!text.ok()) {
        return text.status();
      }
      return JsonValue{std::move(*text)};
    }
    if (ReadLiteral("null")) {
      return JsonValue{nullptr};
    }
    if (ReadLiteral("true")) {
      return JsonValue{true};
    }
    if (ReadLiteral("false")) {
      return JsonValue{false};
    }
    return ReadNumber();
  }

  absl::StatusOr<JsonValue> ReadObject(size_t nesting) {
    JsonValue::Object object;
    std::set<std::string> keys;
    if (Take('}')) {
      return JsonValue{std::move(object)};
    }
    for (;;) {
      if (object.size() >= limits_.max_entries) {
        return absl::ResourceExhaustedError(absl::StrCat(
            "a JSON object has more than ", limits_.max_entries, " members"));
      }
      Space();
      auto key = String();
      if (!key.ok()) {
        return key.status();
      }
      if (!Take(':')) {
        return Invalid("expected a colon after a member name");
      }
      if (!keys.insert(*key).second) {
        return absl::InvalidArgumentError(
            absl::StrCat("duplicate JSON member name \"", *key, "\""));
      }
      auto value = Read(nesting);
      if (!value.ok()) {
        return value;
      }
      object.push_back({.key = std::move(*key), .value = std::move(*value)});
      if (Take('}')) {
        return JsonValue{std::move(object)};
      }
      if (!Take(',')) {
        return Invalid("expected a comma or a closing brace");
      }
    }
  }

  absl::StatusOr<JsonValue> ReadArray(size_t nesting) {
    JsonValue::Array array;
    if (Take(']')) {
      return JsonValue{std::move(array)};
    }
    for (;;) {
      if (array.size() >= limits_.max_entries) {
        return absl::ResourceExhaustedError(absl::StrCat(
            "a JSON array has more than ", limits_.max_entries, " items"));
      }
      auto value = Read(nesting);
      if (!value.ok()) {
        return value;
      }
      array.push_back(std::move(*value));
      if (Take(']')) {
        return JsonValue{std::move(array)};
      }
      if (!Take(',')) {
        return Invalid("expected a comma or a closing bracket");
      }
    }
  }

  bool ReadLiteral(std::string_view literal) {
    if (input_.substr(position_, literal.size()) != literal) {
      return false;
    }
    position_ += literal.size();
    return true;
  }

  absl::StatusOr<std::string> String() {
    if (position_ >= input_.size() || input_[position_] != '"') {
      return Invalid("expected a string");
    }
    ++position_;
    std::string result;
    while (position_ < input_.size()) {
      const char value = input_[position_++];
      if (value == '"') {
        return result;
      }
      if (value == '\\') {
        if (absl::Status status = ReadEscape(result); !status.ok()) {
          return status;
        }
      } else if (static_cast<unsigned char>(value) < 0x20) {
        return Invalid("a control character in a string");
      } else {
        result.push_back(value);
      }
    }
    return Invalid("a string is not closed");
  }

  absl::Status ReadEscape(std::string& result) {
    if (position_ == input_.size()) {
      return Invalid("an escape is cut short");
    }
    const char escaped = input_[position_++];
    switch (escaped) {
      case '"':
      case '\\':
      case '/':
        result.push_back(escaped);
        return absl::OkStatus();
      case 'n':
        result.push_back('\n');
        return absl::OkStatus();
      case 'r':
        result.push_back('\r');
        return absl::OkStatus();
      case 't':
        result.push_back('\t');
        return absl::OkStatus();
      case 'b':
        result.push_back('\b');
        return absl::OkStatus();
      case 'f':
        result.push_back('\f');
        return absl::OkStatus();
      case 'u':
        return ReadUnicodeEscape(result);
      default:
        return Invalid("an unknown escape");
    }
  }

  absl::Status ReadUnicodeEscape(std::string& result) {
    auto unit = CodeUnit();
    if (!unit.has_value()) {
      return Invalid("a bad unicode escape");
    }
    uint32_t value = *unit;
    if (value >= 0xd800 && value <= 0xdbff) {
      if (position_ + 2 > input_.size() || input_[position_] != '\\' ||
          input_[position_ + 1] != 'u') {
        return Invalid("an unpaired surrogate");
      }
      position_ += 2;
      auto low = CodeUnit();
      if (!low.has_value() || *low < 0xdc00 || *low > 0xdfff) {
        return Invalid("an unpaired surrogate");
      }
      value = 0x10000 + ((value - 0xd800) << 10) + (*low - 0xdc00);
    } else if (value >= 0xdc00 && value <= 0xdfff) {
      return Invalid("an unpaired surrogate");
    }
    AppendUtf8(value, result);
    return absl::OkStatus();
  }

  std::optional<uint32_t> CodeUnit() {
    if (position_ + 4 > input_.size()) {
      return std::nullopt;
    }
    uint32_t value = 0;
    for (size_t index = 0; index < 4; ++index) {
      const char digit = input_[position_++];
      value <<= 4;
      if (IsDigit(digit)) {
        value += static_cast<uint32_t>(digit - '0');
      } else if (digit >= 'a' && digit <= 'f') {
        value += static_cast<uint32_t>(digit - 'a' + 10);
      } else if (digit >= 'A' && digit <= 'F') {
        value += static_cast<uint32_t>(digit - 'A' + 10);
      } else {
        return std::nullopt;
      }
    }
    return value;
  }

  absl::StatusOr<JsonValue> ReadNumber() {
    std::string_view remaining = input_.substr(position_);
    auto number = JsonNumber::Consume(remaining);
    if (!number.has_value()) {
      return Invalid("expected a JSON number");
    }
    position_ = input_.size() - remaining.size();
    return JsonValue{std::move(*number)};
  }

  std::string_view input_;
  JsonLimits limits_;
  size_t position_ = 0;
};

char HexDigit(unsigned value) {
  return static_cast<char>(value < 10 ? '0' + value : 'a' + (value - 10));
}

void AppendCanonicalString(std::string_view text, std::string& output) {
  output.push_back('"');
  for (const char value : text) {
    const auto unit = static_cast<unsigned char>(value);
    switch (value) {
      case '"':
        output.append("\\\"");
        break;
      case '\\':
        output.append("\\\\");
        break;
      case '\b':
        output.append("\\b");
        break;
      case '\t':
        output.append("\\t");
        break;
      case '\n':
        output.append("\\n");
        break;
      case '\f':
        output.append("\\f");
        break;
      case '\r':
        output.append("\\r");
        break;
      default:
        if (unit < 0x20) {
          output.append("\\u00");
          output.push_back(HexDigit(unit >> 4));
          output.push_back(HexDigit(unit & 0x0f));
        } else {
          output.push_back(value);
        }
    }
  }
  output.push_back('"');
}

absl::Status AppendCanonical(const JsonValue& value, std::string& output);

absl::Status AppendCanonicalArray(const JsonValue::Array& array,
                                  std::string& output) {
  output.push_back('[');
  bool first = true;
  for (const JsonValue& item : array) {
    if (!first) {
      output.push_back(',');
    }
    first = false;
    if (absl::Status status = AppendCanonical(item, output); !status.ok()) {
      return status;
    }
  }
  output.push_back(']');
  return absl::OkStatus();
}

absl::Status AppendCanonicalObject(const JsonValue::Object& object,
                                   std::string& output) {
  std::vector<std::pair<std::u16string, const JsonMember*>> ordered;
  ordered.reserve(object.size());
  for (const JsonMember& member : object) {
    ordered.emplace_back(ToUtf16(member.key), &member);
  }
  std::ranges::sort(ordered, [](const auto& left, const auto& right) {
    return left.first < right.first;
  });
  output.push_back('{');
  bool first = true;
  for (const auto& entry : ordered) {
    if (!first) {
      output.push_back(',');
    }
    first = false;
    AppendCanonicalString(entry.second->key, output);
    output.push_back(':');
    if (absl::Status status = AppendCanonical(entry.second->value, output);
        !status.ok()) {
      return status;
    }
  }
  output.push_back('}');
  return absl::OkStatus();
}

absl::Status AppendCanonical(const JsonValue& value, std::string& output) {
  if (std::holds_alternative<std::nullptr_t>(value.value)) {
    output.append("null");
  } else if (const bool* flag = std::get_if<bool>(&value.value)) {
    output.append(*flag ? "true" : "false");
  } else if (const auto* number = std::get_if<JsonNumber>(&value.value)) {
    auto text = number->Canonical();
    if (!text.ok()) {
      return text.status();
    }
    output.append(*text);
  } else if (const auto* text = std::get_if<std::string>(&value.value)) {
    AppendCanonicalString(*text, output);
  } else if (const auto* array = std::get_if<JsonValue::Array>(&value.value)) {
    return AppendCanonicalArray(*array, output);
  } else {
    return AppendCanonicalObject(std::get<JsonValue::Object>(value.value),
                                 output);
  }
  return absl::OkStatus();
}

}

std::optional<JsonNumber> JsonNumber::Consume(std::string_view& input) {
  std::string_view rest = input;
  auto take_digits = [&rest]() {
    const size_t before = rest.size();
    while (!rest.empty() && IsDigit(rest.front())) {
      rest.remove_prefix(1);
    }
    return rest.size() != before;
  };
  if (rest.starts_with('-')) {
    rest.remove_prefix(1);
  }
  if (rest.starts_with('0')) {
    rest.remove_prefix(1);
  } else if (!take_digits()) {
    return std::nullopt;
  }
  if (rest.starts_with('.')) {
    rest.remove_prefix(1);
    if (!take_digits()) {
      return std::nullopt;
    }
  }
  if (rest.starts_with('e') || rest.starts_with('E')) {
    rest.remove_prefix(1);
    if (rest.starts_with('+') || rest.starts_with('-')) {
      rest.remove_prefix(1);
    }
    if (!take_digits()) {
      return std::nullopt;
    }
  }
  JsonNumber number;
  number.literal_ = input.substr(0, input.size() - rest.size());
  input = rest;
  return number;
}

std::optional<JsonNumber> JsonNumber::FromLiteral(std::string_view literal) {
  auto number = Consume(literal);
  return literal.empty() ? number : std::nullopt;
}

std::optional<int64_t> JsonNumber::AsInt64() const {
  int64_t value = 0;
  const char* end = std::to_address(literal_.end());
  const auto result = std::from_chars(literal_.data(), end, value);
  if (result.ec != std::errc() || result.ptr != end) {
    return std::nullopt;
  }
  return value;
}

std::optional<double> JsonNumber::AsDouble() const {
  double value = 0;
  if (!absl::SimpleAtod(literal_, &value) || !std::isfinite(value)) {
    return std::nullopt;
  }
  return value;
}

absl::StatusOr<std::string> JsonNumber::Canonical() const {
  double value = 0;
  if (!absl::SimpleAtod(literal_, &value) || !std::isfinite(value)) {
    return absl::OutOfRangeError("a JSON number is out of range");
  }
  if (value == 0) {
    return std::string("0");
  }
  std::array<char, 32> buffer{};
  const auto encoded =
      std::to_chars(buffer.data(), std::to_address(buffer.end()),
                    std::abs(value), std::chars_format::scientific);
  if (encoded.ec != std::errc()) {
    return absl::InternalError("cannot format a JSON number");
  }
  const std::string_view scientific(buffer.data(), encoded.ptr);
  const size_t marker = scientific.find('e');
  const auto mantissa = scientific.substr(0, marker);
  const auto power = scientific.substr(marker + 1);
  int exponent = 0;
  if (!absl::SimpleAtoi(power, &exponent)) {
    return absl::InternalError("cannot format a JSON exponent");
  }
  std::string text = value < 0 ? "-" : "";
  if (exponent < -6 || exponent >= 21) {
    return absl::StrCat(text, mantissa, "e", exponent >= 0 ? "+" : "",
                        exponent);
  }
  std::string digits(1, mantissa.front());
  if (mantissa.size() > 1) {
    digits.append(mantissa.substr(2));
  }
  if (exponent < 0) {
    text.append("0.");
    text.append(static_cast<size_t>(-exponent - 1), '0');
  } else {
    const size_t point = static_cast<size_t>(exponent) + 1;
    if (point < digits.size()) {
      digits.insert(point, 1, '.');
    } else {
      digits.resize(point, '0');
    }
  }
  return text + digits;
}

const JsonValue* JsonValue::Find(std::string_view key) const {
  const auto* object = std::get_if<Object>(&value);
  if (object == nullptr) {
    return nullptr;
  }
  const auto found = std::ranges::find_if(
      *object, [key](const auto& entry) { return entry.key == key; });
  return found == object->end() ? nullptr : &found->value;
}

bool IsValidUtf8(std::string_view text) {
  size_t index = 0;
  while (index < text.size()) {
    const auto lead = static_cast<unsigned char>(text[index]);
    size_t length = 0;
    uint32_t minimum = 0;
    uint32_t code_point = 0;
    if (lead < 0x80) {
      ++index;
      continue;
    }
    if (lead >= 0xc2 && lead <= 0xdf) {
      length = 2;
      minimum = 0x80;
      code_point = lead & 0x1f;
    } else if (lead >= 0xe0 && lead <= 0xef) {
      length = 3;
      minimum = 0x800;
      code_point = lead & 0x0f;
    } else if (lead >= 0xf0 && lead <= 0xf4) {
      length = 4;
      minimum = 0x10000;
      code_point = lead & 0x07;
    } else {
      return false;
    }
    if (index + length > text.size()) {
      return false;
    }
    for (size_t offset = 1; offset < length; ++offset) {
      const auto next = static_cast<unsigned char>(text[index + offset]);
      if ((next & 0xc0) != 0x80) {
        return false;
      }
      code_point = (code_point << 6) | (next & 0x3f);
    }
    if (code_point < minimum || code_point > 0x10ffff ||
        (code_point >= 0xd800 && code_point <= 0xdfff)) {
      return false;
    }
    index += length;
  }
  return true;
}

absl::StatusOr<JsonValue> ParseJson(std::string_view text,
                                    const JsonLimits& limits) {
  if (!IsValidUtf8(text)) {
    return absl::InvalidArgumentError("invalid JSON: the text is not UTF-8");
  }
  return Parser(text, limits).Parse();
}

absl::StatusOr<std::string> SerializeCanonicalJson(const JsonValue& value) {
  std::string output;
  if (absl::Status status = AppendCanonical(value, output); !status.ok()) {
    return status;
  }
  return output;
}

}
