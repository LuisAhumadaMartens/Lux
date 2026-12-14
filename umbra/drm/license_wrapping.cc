#include "umbra/drm/license_wrapping.h"

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/escaping.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "penumbra/interface/http_transport.h"

namespace umbra::drm {
namespace {

constexpr int kMaxJsonDepth = 64;
constexpr size_t kMaxPathSegments = 16;

bool HasLineBreak(std::string_view text) {
  return text.find_first_of("\r\n") != std::string_view::npos;
}

bool IsHeaderNameCharacter(char c) {
  const auto u = static_cast<unsigned char>(c);
  return std::isalnum(u) != 0 ||
         std::string_view("!#$%&'*+-.^_`|~").find(c) != std::string_view::npos;
}

void AppendUtf8(uint32_t code_point, std::string& out) {
  if (code_point < 0x80) {
    out.push_back(static_cast<char>(code_point));
  } else if (code_point < 0x800) {
    out.push_back(static_cast<char>(0xc0 | (code_point >> 6)));
    out.push_back(static_cast<char>(0x80 | (code_point & 0x3f)));
  } else {
    out.push_back(static_cast<char>(0xe0 | (code_point >> 12)));
    out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3f)));
    out.push_back(static_cast<char>(0x80 | (code_point & 0x3f)));
  }
}

bool SkipDigits(std::string_view text, size_t& position) {
  const size_t start = position;
  while (position < text.size() && text[position] >= '0' &&
         text[position] <= '9') {
    ++position;
  }
  return position > start;
}

bool IsJsonNumber(std::string_view text) {
  size_t position = 0;
  if (position < text.size() && text[position] == '-') {
    ++position;
  }
  if (position < text.size() && text[position] == '0') {
    ++position;
  } else if (!SkipDigits(text, position)) {
    return false;
  }
  if (position < text.size() && text[position] == '.') {
    ++position;
    if (!SkipDigits(text, position)) {
      return false;
    }
  }
  if (position < text.size() &&
      (text[position] == 'e' || text[position] == 'E')) {
    ++position;
    if (position < text.size() &&
        (text[position] == '+' || text[position] == '-')) {
      ++position;
    }
    if (!SkipDigits(text, position)) {
      return false;
    }
  }
  return position == text.size();
}

bool IsJsonLiteral(std::string_view text) {
  return text == "true" || text == "false" || text == "null" ||
         IsJsonNumber(text);
}

class JsonCursor {
 public:
  explicit JsonCursor(std::string_view text) : text_(text) {}

  bool Select(const std::vector<std::string_view>& path) {
    SkipWhitespace();
    return SelectFrom(path, 0, 0);
  }

  bool ReadString(std::string& out) {
    SkipWhitespace();
    return ParseString(&out);
  }

  bool AtArray() {
    SkipWhitespace();
    return position_ < text_.size() && text_[position_] == '[';
  }

  bool SkipDocument() {
    strict_ = true;
    if (!SkipValue(0)) {
      return false;
    }
    SkipWhitespace();
    return position_ == text_.size();
  }

 private:
  void SkipWhitespace() {
    while (position_ < text_.size() &&
           (text_[position_] == ' ' || text_[position_] == '\t' ||
            text_[position_] == '\n' || text_[position_] == '\r')) {
      ++position_;
    }
  }

  bool Consume(char expected) {
    SkipWhitespace();
    if (position_ < text_.size() && text_[position_] == expected) {
      ++position_;
      return true;
    }
    return false;
  }

  bool ParseHex4(uint32_t& value) {
    if (text_.size() - position_ < 4) {
      return false;
    }
    value = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = text_[position_++];
      value <<= 4;
      if (c >= '0' && c <= '9') {
        value |= static_cast<uint32_t>(c - '0');
      } else if (c >= 'a' && c <= 'f') {
        value |= static_cast<uint32_t>(c - 'a' + 10);
      } else if (c >= 'A' && c <= 'F') {
        value |= static_cast<uint32_t>(c - 'A' + 10);
      } else {
        return false;
      }
    }
    return true;
  }

  bool ParseEscape(std::string* out) {
    if (position_ >= text_.size()) {
      return false;
    }
    const char c = text_[position_++];
    char decoded = 0;
    switch (c) {
      case '"':
      case '\\':
      case '/':
        decoded = c;
        break;
      case 'b':
        decoded = '\b';
        break;
      case 'f':
        decoded = '\f';
        break;
      case 'n':
        decoded = '\n';
        break;
      case 'r':
        decoded = '\r';
        break;
      case 't':
        decoded = '\t';
        break;
      case 'u': {
        uint32_t code_point = 0;
        if (!ParseHex4(code_point)) {
          return false;
        }
        if (code_point >= 0xd800 && code_point <= 0xdfff) {
          return false;
        }
        if (out != nullptr) {
          AppendUtf8(code_point, *out);
        }
        return true;
      }
      default:
        return false;
    }
    if (out != nullptr) {
      out->push_back(decoded);
    }
    return true;
  }

  bool ParseString(std::string* out) {
    if (position_ >= text_.size() || text_[position_] != '"') {
      return false;
    }
    ++position_;
    if (out != nullptr) {
      out->clear();
    }
    while (position_ < text_.size()) {
      const char c = text_[position_++];
      if (c == '"') {
        return true;
      }
      if (static_cast<unsigned char>(c) < 0x20) {
        return false;
      }
      if (c == '\\') {
        if (!ParseEscape(out)) {
          return false;
        }
      } else if (out != nullptr) {
        out->push_back(c);
      }
    }
    return false;
  }

  bool SkipLiteral() {
    const size_t start = position_;
    while (position_ < text_.size() &&
           std::string_view(",]} \t\r\n").find(text_[position_]) ==
               std::string_view::npos) {
      ++position_;
    }
    return position_ > start &&
           (!strict_ || IsJsonLiteral(text_.substr(start, position_ - start)));
  }

  bool SkipContainer(char close, int depth) {
    ++position_;
    SkipWhitespace();
    if (Consume(close)) {
      return true;
    }
    while (true) {
      if (close == '}') {
        if (!ParseStringAt() || !Consume(':')) {
          return false;
        }
      }
      if (!SkipValue(depth + 1)) {
        return false;
      }
      if (Consume(',')) {
        continue;
      }
      return Consume(close);
    }
  }

  bool ParseStringAt() {
    SkipWhitespace();
    return ParseString(nullptr);
  }

  bool SkipValue(int depth) {
    if (depth > kMaxJsonDepth) {
      return false;
    }
    SkipWhitespace();
    if (position_ >= text_.size()) {
      return false;
    }
    switch (text_[position_]) {
      case '"':
        return ParseString(nullptr);
      case '{':
        return SkipContainer('}', depth);
      case '[':
        return SkipContainer(']', depth);
      default:
        return SkipLiteral();
    }
  }

  bool SelectFrom(const std::vector<std::string_view>& path, size_t index,
                  int depth) {
    if (depth > kMaxJsonDepth || position_ >= text_.size()) {
      return false;
    }
    if (index == path.size()) {
      return true;
    }
    const std::string_view segment = path[index];
    if (text_[position_] == '{') {
      return SelectMember(path, index, depth, segment);
    }
    if (text_[position_] == '[') {
      return SelectElement(path, index, depth, segment);
    }
    return false;
  }

  bool SelectMember(const std::vector<std::string_view>& path, size_t index,
                    int depth, std::string_view segment) {
    ++position_;
    if (Consume('}')) {
      return false;
    }
    std::string key;
    while (true) {
      SkipWhitespace();
      if (!ParseString(&key) || !Consume(':')) {
        return false;
      }
      SkipWhitespace();
      if (key == segment) {
        return SelectFrom(path, index + 1, depth + 1);
      }
      if (!SkipValue(depth + 1)) {
        return false;
      }
      if (!Consume(',')) {
        return false;
      }
    }
  }

  bool SelectElement(const std::vector<std::string_view>& path, size_t index,
                     int depth, std::string_view segment) {
    size_t wanted = 0;
    if (!absl::SimpleAtoi(segment, &wanted)) {
      return false;
    }
    ++position_;
    if (Consume(']')) {
      return false;
    }
    for (size_t current = 0;; ++current) {
      SkipWhitespace();
      if (current == wanted) {
        return SelectFrom(path, index + 1, depth + 1);
      }
      if (!SkipValue(depth + 1)) {
        return false;
      }
      if (!Consume(',')) {
        return false;
      }
    }
  }

  std::string_view text_;
  size_t position_ = 0;
  bool strict_ = false;
};

void ReplaceAll(std::string& text, std::string_view token,
                std::string_view replacement) {
  size_t position = 0;
  while ((position = text.find(token, position)) != std::string::npos) {
    text.replace(position, token.size(), replacement);
    position += replacement.size();
  }
}

std::string_view AsText(std::span<const uint8_t> bytes) {
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

enum class JsonRead : uint8_t { kFound, kUnusablePath, kMissing, kNotString };

JsonRead ReadJsonPath(std::string_view json_path, std::span<const uint8_t> body,
                      std::string& out) {
  std::string_view text = AsText(body);
  text = absl::StripPrefix(text, "\xef\xbb\xbf");
  const std::vector<std::string_view> path =
      absl::StrSplit(json_path, '.', absl::SkipEmpty());
  if (path.empty() || path.size() > kMaxPathSegments) {
    return JsonRead::kUnusablePath;
  }
  JsonCursor cursor(text);
  if (!cursor.Select(path)) {
    return JsonRead::kMissing;
  }
  return cursor.ReadString(out) ? JsonRead::kFound : JsonRead::kNotString;
}

}

std::vector<penumbra::HttpHeader> ParseLicenseHeaders(
    std::span<const std::string> entries) {
  std::vector<penumbra::HttpHeader> headers;
  for (const std::string& entry : entries) {
    const size_t colon = entry.find(':');
    if (colon == std::string::npos) {
      continue;
    }
    const std::string_view name =
        absl::StripAsciiWhitespace(std::string_view(entry).substr(0, colon));
    const std::string_view value =
        absl::StripAsciiWhitespace(std::string_view(entry).substr(colon + 1));
    if (name.empty() || HasLineBreak(value)) {
      continue;
    }
    bool valid = true;
    for (const char c : name) {
      valid = valid && IsHeaderNameCharacter(c);
    }
    if (valid) {
      headers.push_back({std::string(name), std::string(value)});
    }
  }
  return headers;
}

std::string BuildLicenseBody(std::string_view body_template,
                             std::span<const uint8_t> challenge) {
  if (body_template.empty()) {
    return std::string(AsText(challenge));
  }
  std::string body(body_template);
  const std::string_view raw = AsText(challenge);
  std::string standard;
  absl::Base64Escape(raw, &standard);
  std::string url_safe;
  absl::WebSafeBase64Escape(raw, &url_safe);
  ReplaceAll(body, kChallengeBase64UrlToken, url_safe);
  ReplaceAll(body, kChallengeBase64Token, standard);
  return body;
}

absl::StatusOr<std::string> ReadJsonString(std::string_view json_path,
                                           std::span<const uint8_t> body) {
  std::string value;
  switch (ReadJsonPath(json_path, body, value)) {
    case JsonRead::kFound:
      return value;
    case JsonRead::kUnusablePath:
      return absl::InvalidArgumentError("JSON path is not usable");
    case JsonRead::kMissing:
      return absl::NotFoundError("JSON has no value at the path");
    case JsonRead::kNotString:
      return absl::InvalidArgumentError(
          "JSON value at the path is not a string");
  }
  return absl::InternalError("unknown JSON read result");
}

bool IsJsonArrayAt(std::string_view json_path, std::span<const uint8_t> body) {
  const std::vector<std::string_view> path =
      absl::StrSplit(json_path, '.', absl::SkipEmpty());
  if (path.empty() || path.size() > kMaxPathSegments) {
    return false;
  }
  JsonCursor cursor(absl::StripPrefix(AsText(body), "\xef\xbb\xbf"));
  return cursor.Select(path) && cursor.AtArray();
}

bool IsCompleteJson(std::span<const uint8_t> body) {
  JsonCursor cursor(absl::StripPrefix(AsText(body), "\xef\xbb\xbf"));
  return cursor.SkipDocument();
}

absl::StatusOr<std::vector<uint8_t>> UnwrapLicenseResponse(
    std::string_view json_path, std::span<const uint8_t> body) {
  if (json_path.empty()) {
    return std::vector<uint8_t>(body.begin(), body.end());
  }
  std::string encoded;
  switch (ReadJsonPath(json_path, body, encoded)) {
    case JsonRead::kFound:
      break;
    case JsonRead::kUnusablePath:
      return absl::InvalidArgumentError("licence response path is not usable");
    case JsonRead::kMissing:
      return absl::InvalidArgumentError(
          "licence response has no value at the configured path");
    case JsonRead::kNotString:
      return absl::InvalidArgumentError(
          "licence response value at the configured path is not a string");
  }
  std::string decoded;
  if (!absl::Base64Unescape(encoded, &decoded) &&
      !absl::WebSafeBase64Unescape(encoded, &decoded)) {
    return absl::InvalidArgumentError("licence response value is not base64");
  }
  if (decoded.empty()) {
    return absl::InvalidArgumentError("licence response value is empty");
  }
  return std::vector<uint8_t>(decoded.begin(), decoded.end());
}

}
