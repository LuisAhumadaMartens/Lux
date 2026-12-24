#include "umbra/theme/font_spdx.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

namespace umbra::theme {
namespace {

constexpr size_t kMaxDepth = 8;

bool IsIdentifierChar(char value) {
  return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
         (value >= '0' && value <= '9') || value == '.' || value == '-';
}

std::vector<std::string_view> Tokenise(std::string_view text, bool& valid) {
  std::vector<std::string_view> tokens;
  size_t index = 0;
  while (index < text.size()) {
    const char value = text[index];
    if (value == ' ') {
      ++index;
    } else if (value == '(' || value == ')') {
      tokens.push_back(text.substr(index, 1));
      ++index;
    } else if (IsIdentifierChar(value)) {
      size_t end = index;
      while (end < text.size() &&
             (IsIdentifierChar(text[end]) || text[end] == '+')) {
        ++end;
      }
      tokens.push_back(text.substr(index, end - index));
      index = end;
    } else {
      valid = false;
      return tokens;
    }
  }
  return tokens;
}

class Parser {
 public:
  explicit Parser(std::vector<std::string_view> tokens)
      : tokens_(std::move(tokens)) {}

  bool Parse() { return ParseExpression(0) && position_ == tokens_.size(); }

 private:
  [[nodiscard]] static bool IsOperator(std::string_view token) {
    return token == "AND" || token == "OR" || token == "WITH";
  }

  bool ParseExpression(size_t depth) {
    if (depth > kMaxDepth || !ParseTerm(depth)) {
      return false;
    }
    while (position_ < tokens_.size() &&
           (tokens_[position_] == "AND" || tokens_[position_] == "OR")) {
      ++position_;
      if (!ParseTerm(depth)) {
        return false;
      }
    }
    return true;
  }

  bool ParseTerm(size_t depth) {
    if (position_ >= tokens_.size()) {
      return false;
    }
    if (tokens_[position_] == "(") {
      ++position_;
      if (!ParseExpression(depth + 1) || position_ >= tokens_.size() ||
          tokens_[position_] != ")") {
        return false;
      }
      ++position_;
      return true;
    }
    if (!ParseLicence()) {
      return false;
    }
    if (position_ < tokens_.size() && tokens_[position_] == "WITH") {
      ++position_;
      return ParseException();
    }
    return true;
  }

  bool ParseLicence() {
    const std::string_view token = tokens_[position_];
    if (token == ")" || token == "(" || IsOperator(token)) {
      return false;
    }
    const size_t plus = token.find('+');
    if (plus != std::string_view::npos && plus + 1 != token.size()) {
      return false;
    }
    const std::string_view name = token.substr(0, plus);
    if (name.empty() || name == "LicenseRef-" ||
        !std::ranges::all_of(name, IsIdentifierChar)) {
      return false;
    }
    ++position_;
    return true;
  }

  bool ParseException() {
    if (position_ >= tokens_.size()) {
      return false;
    }
    const std::string_view token = tokens_[position_];
    if (token == ")" || token == "(" || IsOperator(token) ||
        token.find('+') != std::string_view::npos) {
      return false;
    }
    ++position_;
    return true;
  }

  std::vector<std::string_view> tokens_;
  size_t position_ = 0;
};

}

bool IsSpdxExpression(std::string_view text) {
  bool valid = true;
  std::vector<std::string_view> tokens = Tokenise(text, valid);
  if (!valid || tokens.empty()) {
    return false;
  }
  return Parser(std::move(tokens)).Parse();
}

}
