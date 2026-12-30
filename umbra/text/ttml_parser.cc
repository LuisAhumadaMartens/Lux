#include "umbra/text/ttml_parser.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/charconv.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/status.h"
#include "umbra/base/url_redactor.h"
#include "umbra/base/xml_character_reference.h"
#include "umbra/player/text_track.h"
#include "umbra/text/png_decoder.h"

namespace umbra::text {
namespace {

constexpr double kIndefinite = std::numeric_limits<double>::infinity();

struct Node {
  std::string name;
  std::map<std::string, std::string, std::less<>> attributes;
  std::vector<std::string> text_segments{1};
  std::vector<Node> children;
  bool timed = false;
  bool sequential = false;
  double begin = 0.0;
  double end = kIndefinite;
  bool foreign = false;
};

std::string_view LocalName(std::string_view name) {
  const std::size_t colon = name.rfind(':');
  return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

std::string_view Prefix(std::string_view name) {
  const std::size_t colon = name.rfind(':');
  return colon == std::string_view::npos ? std::string_view()
                                         : name.substr(0, colon);
}

bool IsSmpteNamespace(std::string_view uri) {
  return uri.starts_with("http://www.smpte-ra.org/schemas/2052-1/");
}

bool IsTtmlElementNamespace(std::string_view uri) {
  return uri == "http://www.w3.org/ns/ttml" ||
         (uri.starts_with("http://www.w3.org/2006/") && uri.ends_with("ttaf1"));
}

bool IsTtmlAttributeNamespace(std::string_view uri) {
  return uri.starts_with("http://www.w3.org/ns/ttml") ||
         uri.starts_with("http://www.w3.org/2006/") || IsSmpteNamespace(uri);
}

absl::Status Invalid(std::string reason) {
  return base::MakeError(base::ErrorCode::kMediaCorrupt, base::UrlRedactor{},
                         {{"reason", std::move(reason)}});
}

class XmlReader {
 public:
  XmlReader(std::string_view input, std::size_t max_depth,
            std::size_t max_nodes)
      : input_(input), max_depth_(max_depth), max_nodes_(max_nodes) {}

  absl::StatusOr<Node> Parse() {
    SkipSpace();
    if (StartsWith("<?xml")) {
      absl::Status status = SkipProcessingInstruction();
      if (!status.ok()) {
        return status;
      }
    }
    Node root;
    std::vector<Node*> stack;
    while (position_ < input_.size()) {
      absl::Status status;
      if (StartsWith("<!--")) {
        status = SkipComment();
      } else if (StartsWith("<!")) {
        return Invalid("DTD and declarations are disabled");
      } else if (StartsWith("<?")) {
        status = SkipProcessingInstruction();
      } else if (StartsWith("</")) {
        status = CloseElement(stack);
      } else if (StartsWith("<")) {
        status = OpenElement(root, stack);
      } else {
        status = ReadText(stack);
      }
      if (!status.ok()) {
        return status;
      }
    }
    if (!stack.empty() || root.name.empty()) {
      return Invalid("incomplete XML document");
    }
    return root;
  }

 private:
  absl::Status SkipComment() {
    const std::size_t end = input_.find("-->", position_ + 4);
    if (end == std::string_view::npos) {
      return Invalid("unterminated XML comment");
    }
    position_ = end + 3;
    return absl::OkStatus();
  }

  absl::Status SkipProcessingInstruction() {
    const std::size_t end = input_.find("?>", position_ + 2);
    if (end == std::string_view::npos) {
      return Invalid("unterminated processing instruction");
    }
    position_ = end + 2;
    return absl::OkStatus();
  }

  absl::Status CloseElement(std::vector<Node*>& stack) {
    position_ += 2;
    auto name = ReadName();
    if (!name.ok()) {
      return name.status();
    }
    SkipSpace();
    if (!Consume(">") || stack.empty() || stack.back()->name != *name) {
      return Invalid("mismatched XML closing tag");
    }
    const bool foreign = stack.back()->foreign;
    stack.pop_back();
    Undeclare(scopes_.back());
    scopes_.pop_back();
    if (foreign) {
      DropLastChild(*stack.back());
    }
    return absl::OkStatus();
  }

  static void DropLastChild(Node& parent) {
    parent.children.pop_back();
    parent.text_segments.pop_back();
  }

  using Attributes = std::vector<std::pair<std::string, std::string>>;

  std::vector<std::string> Declare(const Attributes& attributes) {
    std::vector<std::string> declared;
    for (const auto& [name, value] : attributes) {
      std::string prefix;
      if (name.starts_with("xmlns:")) {
        prefix = name.substr(6);
      } else if (name != "xmlns") {
        continue;
      }
      namespaces_[prefix].push_back(value);
      declared.push_back(std::move(prefix));
    }
    return declared;
  }

  void Undeclare(const std::vector<std::string>& declared) {
    for (const std::string& prefix : declared) {
      namespaces_[prefix].pop_back();
    }
  }

  [[nodiscard]] std::string_view NamespaceOf(std::string_view prefix) const {
    const auto found = namespaces_.find(prefix);
    return found == namespaces_.end() || found->second.empty()
               ? std::string_view()
               : std::string_view(found->second.back());
  }

  [[nodiscard]] bool IsForeignElement(std::string_view name) const {
    const std::string_view uri = NamespaceOf(Prefix(name));
    if (uri.empty() || uri == root_namespace_ || IsTtmlElementNamespace(uri)) {
      return false;
    }
    return !IsSmpteNamespace(uri) || LocalName(name) != "image";
  }

  [[nodiscard]] std::string AttributeKey(const std::string& name) const {
    const std::string_view prefix = Prefix(name);
    if (prefix.empty()) {
      return name;
    }
    if (name == "xml:space" || prefix == "xmlns") {
      return name;
    }
    const std::string_view uri = NamespaceOf(prefix);
    const bool known = prefix == "xml" || uri.empty() ||
                       uri == root_namespace_ || IsTtmlAttributeNamespace(uri);
    return known ? std::string(LocalName(name)) : name;
  }

  absl::Status OpenElement(Node& root, std::vector<Node*>& stack) {
    if (stack.size() >= max_depth_) {
      return Invalid("XML nesting depth limit exceeded");
    }
    if (++node_count_ > max_nodes_) {
      return Invalid("XML node limit exceeded");
    }
    position_++;
    auto name = ReadName();
    if (!name.ok()) {
      return name.status();
    }
    Node node;
    node.name = std::move(*name);
    bool self_closing = false;
    Attributes attributes;
    while (true) {
      SkipSpace();
      if (Consume("/>")) {
        self_closing = true;
        break;
      }
      if (Consume(">")) {
        break;
      }
      const absl::Status status = ReadAttribute(attributes);
      if (!status.ok()) {
        return status;
      }
    }
    std::vector<std::string> declared = Declare(attributes);
    if (stack.empty()) {
      root_namespace_ = NamespaceOf(Prefix(node.name));
    }
    for (auto& [key, value] : attributes) {
      if (!node.attributes.emplace(AttributeKey(key), std::move(value))
               .second) {
        return Invalid("duplicate XML attribute");
      }
    }
    node.foreign = !stack.empty() && IsForeignElement(node.name);
    const bool foreign = node.foreign;
    if (stack.empty()) {
      if (!root.name.empty()) {
        return Invalid("multiple XML root elements");
      }
      root = std::move(node);
      if (!self_closing) {
        stack.push_back(&root);
      }
    } else {
      stack.back()->children.push_back(std::move(node));
      stack.back()->text_segments.emplace_back();
      if (!self_closing) {
        stack.push_back(&stack.back()->children.back());
      }
    }
    if (!self_closing) {
      scopes_.push_back(std::move(declared));
      return absl::OkStatus();
    }
    Undeclare(declared);
    if (foreign) {
      DropLastChild(*stack.back());
    }
    return absl::OkStatus();
  }

  absl::Status ReadAttribute(Attributes& attributes) {
    auto key = ReadName();
    if (!key.ok()) {
      return key.status();
    }
    SkipSpace();
    if (!Consume("=")) {
      return Invalid("XML attribute has no value");
    }
    SkipSpace();
    auto value = ReadQuotedValue();
    if (!value.ok()) {
      return value.status();
    }
    if (*key == "xml:space" && *value != "default" && *value != "preserve") {
      return Invalid("invalid xml:space value");
    }
    attributes.emplace_back(std::move(*key), std::move(*value));
    return absl::OkStatus();
  }

  absl::Status ReadText(std::vector<Node*>& stack) {
    const std::size_t end = input_.find('<', position_);
    const std::size_t length =
        (end == std::string_view::npos ? input_.size() : end) - position_;
    auto text = Decode(input_.substr(position_, length), true);
    if (!text.ok()) {
      return text.status();
    }
    if (!stack.empty()) {
      stack.back()->text_segments.back().append(*text);
    } else if (!text->empty() && !OnlySpace(*text)) {
      return Invalid("text outside the XML root element");
    }
    position_ += length;
    return absl::OkStatus();
  }

  [[nodiscard]] bool StartsWith(std::string_view value) const {
    return input_.substr(position_).starts_with(value);
  }

  bool Consume(std::string_view value) {
    if (!StartsWith(value)) {
      return false;
    }
    position_ += value.size();
    return true;
  }

  void SkipSpace() {
    while (position_ < input_.size() &&
           (input_[position_] == ' ' || input_[position_] == '\t' ||
            input_[position_] == '\r' || input_[position_] == '\n')) {
      position_++;
    }
  }

  absl::StatusOr<std::string> ReadName() {
    const std::size_t begin = position_;
    while (position_ < input_.size()) {
      const char value = input_[position_];
      if ((value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
          (value >= '0' && value <= '9') || value == '_' || value == '-' ||
          value == ':' || value == '.') {
        position_++;
      } else {
        break;
      }
    }
    if (position_ == begin) {
      return Invalid("invalid XML name");
    }
    return std::string(input_.substr(begin, position_ - begin));
  }

  absl::StatusOr<std::string> ReadQuotedValue() {
    if (position_ >= input_.size() ||
        (input_[position_] != '\'' && input_[position_] != '"')) {
      return Invalid("XML attribute is not quoted");
    }
    const char quote = input_[position_++];
    const std::size_t end = input_.find(quote, position_);
    if (end == std::string_view::npos) {
      return Invalid("unterminated XML attribute");
    }
    auto value = Decode(input_.substr(position_, end - position_));
    position_ = end + 1;
    return value;
  }

  static bool OnlySpace(std::string_view value) {
    return std::ranges::all_of(value, [](char character) {
      return character == ' ' || character == '\t' || character == '\r' ||
             character == '\n';
    });
  }

  static absl::StatusOr<std::string> Decode(std::string_view value,
                                            bool normalize_lines = false) {
    std::string result;
    result.reserve(value.size());
    for (std::size_t index = 0; index < value.size(); index++) {
      if (value[index] != '&') {
        if (normalize_lines && value[index] == '\r') {
          result.push_back('\n');
          if (index + 1 < value.size() && value[index + 1] == '\n') {
            ++index;
          }
          continue;
        }
        result.push_back(value[index]);
        continue;
      }
      const std::size_t end = value.find(';', index + 1);
      if (end == std::string_view::npos) {
        return Invalid("unterminated XML entity reference");
      }
      const std::string_view entity = value.substr(index + 1, end - index - 1);
      if (entity == "amp") {
        result.push_back('&');
      } else if (entity == "lt") {
        result.push_back('<');
      } else if (entity == "gt") {
        result.push_back('>');
      } else if (entity == "quot") {
        result.push_back('"');
      } else if (entity == "apos") {
        result.push_back('\'');
      } else if (entity.starts_with('#')) {
        const auto code_point = base::ParseXmlCharacterReference(
            value.substr(index, end - index + 1));
        if (!code_point.has_value()) {
          return Invalid("invalid XML character reference");
        }
        base::AppendXmlCharacterUtf8(*code_point, result);
      } else {
        return Invalid("unsupported XML entity reference");
      }
      index = end;
    }
    return result;
  }

  std::string_view input_;
  std::size_t max_depth_;
  std::size_t max_nodes_;
  std::size_t node_count_ = 0;
  std::size_t position_ = 0;
  std::map<std::string, std::vector<std::string>, std::less<>> namespaces_;
  std::vector<std::vector<std::string>> scopes_;
  std::string root_namespace_;
};

std::optional<double> Number(std::string_view value) {
  const char* const first = std::to_address(value.begin());
  const char* const last = std::to_address(value.end());
  double result = 0.0;
  const absl::from_chars_result parsed = absl::from_chars(first, last, result);
  if (parsed.ec != std::errc() || parsed.ptr != last ||
      !std::isfinite(result)) {
    return std::nullopt;
  }
  return result;
}

bool IsXmlSpace(char value) {
  return value == ' ' || value == '\t' || value == '\r' || value == '\n';
}

std::optional<std::array<std::uint64_t, 2>> ParseFrameRateMultiplier(
    std::string_view value) {
  std::array<std::uint64_t, 2> parts{};
  std::size_t position = 0;
  for (std::uint64_t& part : parts) {
    while (position < value.size() && IsXmlSpace(value[position])) {
      position++;
    }
    const std::size_t start = position;
    while (position < value.size() && !IsXmlSpace(value[position])) {
      position++;
    }
    if (start == position) {
      return std::nullopt;
    }
    const std::string_view token = value.substr(start, position - start);
    if (!std::ranges::all_of(token, [](char character) {
          return character >= '0' && character <= '9';
        })) {
      return std::nullopt;
    }
    const char* const first = std::to_address(token.begin());
    const char* const last = std::to_address(token.end());
    const auto parsed = std::from_chars(first, last, part);
    if (parsed.ec != std::errc() || parsed.ptr != last || part == 0) {
      return std::nullopt;
    }
  }
  while (position < value.size() && IsXmlSpace(value[position])) {
    position++;
  }
  if (position != value.size()) {
    return std::nullopt;
  }
  return parts;
}

bool Digits(std::string_view value) {
  return !value.empty() && std::ranges::all_of(value, [](char character) {
    return character >= '0' && character <= '9';
  });
}

std::optional<double> ClockSeconds(std::string_view value, bool has_frames) {
  const std::size_t dot = value.find('.');
  const std::string_view seconds = value.substr(0, dot);
  if (seconds.size() != 2 || !Digits(seconds) ||
      (dot != std::string_view::npos &&
       (has_frames || !Digits(value.substr(dot + 1))))) {
    return std::nullopt;
  }
  if (seconds == "60" && dot != std::string_view::npos &&
      !std::ranges::all_of(value.substr(dot + 1),
                           [](char digit) { return digit == '0'; })) {
    return std::nullopt;
  }
  const auto parsed = Number(value);
  if (!parsed.has_value() || *parsed > 60.0) {
    return std::nullopt;
  }
  return parsed;
}

std::optional<double> ClockFrames(std::string_view value,
                                  double nominal_frame_rate,
                                  double sub_frame_rate) {
  const std::size_t dot = value.find('.');
  const std::string_view frames = value.substr(0, dot);
  if (frames.size() < 2 || !Digits(frames)) {
    return std::nullopt;
  }
  const auto parsed = Number(frames);
  if (!parsed.has_value() || *parsed >= nominal_frame_rate) {
    return std::nullopt;
  }
  if (dot == std::string_view::npos) {
    return parsed;
  }
  const std::string_view digits = value.substr(dot + 1);
  if (!Digits(digits)) {
    return std::nullopt;
  }
  const auto sub_frames = Number(digits);
  if (!sub_frames.has_value() || *sub_frames >= sub_frame_rate) {
    return std::nullopt;
  }
  return *parsed + (*sub_frames / sub_frame_rate);
}

std::optional<double> ParseClockTime(std::string_view value,
                                     double nominal_frame_rate,
                                     double frame_rate, double sub_frame_rate) {
  std::array<std::string_view, 4> parts{};
  std::size_t start = 0;
  std::size_t count = 0;
  while (count < parts.size()) {
    const std::size_t end = value.find(':', start);
    const std::size_t stop = end == std::string_view::npos ? value.size() : end;
    parts.at(count++) = value.substr(start, stop - start);
    start = stop + 1;
    if (end == std::string_view::npos) {
      break;
    }
  }
  if ((count != 3 && count != 4) || start <= value.size()) {
    return std::nullopt;
  }
  if (parts[0].size() < 2 || !Digits(parts[0]) || parts[1].size() != 2 ||
      !Digits(parts[1])) {
    return std::nullopt;
  }
  const auto hours_value = Number(parts[0]);
  const auto minutes_value = Number(parts[1]);
  const auto seconds_value = ClockSeconds(parts[2], count == 4);
  if (!hours_value.has_value() || !minutes_value.has_value() ||
      !seconds_value.has_value() || *minutes_value >= 60.0) {
    return std::nullopt;
  }
  const double clock =
      (*hours_value * 3600.0) + (*minutes_value * 60.0) + *seconds_value;
  if (count == 3) {
    return clock;
  }
  const auto frames = ClockFrames(parts[3], nominal_frame_rate, sub_frame_rate);
  return frames.has_value()
             ? std::optional<double>(clock + (*frames / frame_rate))
             : std::nullopt;
}

bool IsOffsetNumber(std::string_view value) {
  std::size_t index = 0;
  while (index < value.size() && value[index] >= '0' && value[index] <= '9') {
    ++index;
  }
  if (index == 0) {
    return false;
  }
  if (index < value.size() && value[index] == '.') {
    const std::size_t fraction_start = ++index;
    while (index < value.size() && value[index] >= '0' && value[index] <= '9') {
      ++index;
    }
    if (index == fraction_start) {
      return false;
    }
  }
  return index == value.size();
}

std::optional<double> ParseOffsetTime(std::string_view value, double frame_rate,
                                      double tick_rate) {
  if (value.ends_with("ms")) {
    const std::string_view digits = value.substr(0, value.size() - 2);
    if (!IsOffsetNumber(digits)) {
      return std::nullopt;
    }
    const auto number = Number(digits);
    return number.has_value() ? std::optional<double>(*number / 1000.0)
                              : std::nullopt;
  }
  if (value.ends_with("h") || value.ends_with("m") || value.ends_with("s") ||
      value.ends_with("f") || value.ends_with("t")) {
    const char unit = value.back();
    const std::string_view digits = value.substr(0, value.size() - 1);
    if (!IsOffsetNumber(digits)) {
      return std::nullopt;
    }
    const auto number = Number(digits);
    if (!number.has_value()) {
      return std::nullopt;
    }
    if (unit == 'h') {
      return *number * 3600.0;
    }
    if (unit == 'm') {
      return *number * 60.0;
    }
    if (unit == 'f') {
      return frame_rate > 0.0 ? std::optional<double>(*number / frame_rate)
                              : std::nullopt;
    }
    if (unit == 't') {
      return tick_rate > 0.0 ? std::optional<double>(*number / tick_rate)
                             : std::nullopt;
    }
    return number;
  }
  return std::nullopt;
}

std::optional<double> ParseTime(std::string_view value,
                                double nominal_frame_rate, double frame_rate,
                                double sub_frame_rate, double tick_rate) {
  if (value.find(':') != std::string_view::npos) {
    return ParseClockTime(value, nominal_frame_rate, frame_rate,
                          sub_frame_rate);
  }
  return ParseOffsetTime(value, frame_rate, tick_rate);
}

std::string_view Attribute(const Node& node, std::string_view name) {
  const auto found = node.attributes.find(name);
  return found == node.attributes.end() ? std::string_view() : found->second;
}

enum class LengthUnit { kPercent, kPixel, kRootWidth, kRootHeight };

struct Length {
  double value = 0.0;
  LengthUnit unit = LengthUnit::kPercent;
};

std::optional<Length> ParseLength(std::string_view token) {
  struct Suffix {
    std::string_view text;
    LengthUnit unit;
  };
  constexpr std::array kSuffixes{
      Suffix{.text = "px", .unit = LengthUnit::kPixel},
      Suffix{.text = "rw", .unit = LengthUnit::kRootWidth},
      Suffix{.text = "rh", .unit = LengthUnit::kRootHeight},
      Suffix{.text = "%", .unit = LengthUnit::kPercent}};
  for (const Suffix& suffix : kSuffixes) {
    if (!token.ends_with(suffix.text)) {
      continue;
    }
    token.remove_suffix(suffix.text.size());
    std::string_view digits = token;
    if (digits.starts_with('-') || digits.starts_with('+')) {
      digits.remove_prefix(1);
    }
    if (!IsOffsetNumber(digits) &&
        !(digits.starts_with('.') && Digits(digits.substr(1)))) {
      return std::nullopt;
    }
    const auto parsed = Number(token.starts_with('+') ? digits : token);
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    return Length{.value = *parsed, .unit = suffix.unit};
  }
  return std::nullopt;
}

std::string_view NextToken(std::string_view value, std::size_t* position) {
  while (*position < value.size() && IsXmlSpace(value[*position])) {
    ++*position;
  }
  const std::size_t start = *position;
  while (*position < value.size() && !IsXmlSpace(value[*position])) {
    ++*position;
  }
  return value.substr(start, *position - start);
}

std::optional<std::array<Length, 2>> ParseLengths(std::string_view value) {
  std::array<Length, 2> result{};
  std::size_t position = 0;
  for (Length& length : result) {
    const auto parsed = ParseLength(NextToken(value, &position));
    if (!parsed.has_value()) {
      return std::nullopt;
    }
    length = *parsed;
  }
  return NextToken(value, &position).empty() ? std::optional(result)
                                             : std::nullopt;
}

enum class PositionKeyword { kNone, kCentre, kLeft, kRight, kTop, kBottom };

struct PositionAxis {
  Length offset{.value = 50.0, .unit = LengthUnit::kPercent};
  bool from_far_edge = false;
};

struct Position {
  PositionAxis horizontal;
  PositionAxis vertical;
};

struct PositionTerm {
  PositionKeyword keyword = PositionKeyword::kNone;
  std::optional<Length> offset;
};

PositionKeyword ParsePositionKeyword(std::string_view token) {
  if (token == "center") {
    return PositionKeyword::kCentre;
  }
  if (token == "left") {
    return PositionKeyword::kLeft;
  }
  if (token == "right") {
    return PositionKeyword::kRight;
  }
  if (token == "top") {
    return PositionKeyword::kTop;
  }
  return token == "bottom" ? PositionKeyword::kBottom : PositionKeyword::kNone;
}

bool IsHorizontalEdge(PositionKeyword keyword) {
  return keyword == PositionKeyword::kLeft ||
         keyword == PositionKeyword::kRight;
}

bool IsVerticalEdge(PositionKeyword keyword) {
  return keyword == PositionKeyword::kTop ||
         keyword == PositionKeyword::kBottom;
}

bool FitsHorizontally(const PositionTerm& term) {
  return !IsVerticalEdge(term.keyword);
}

bool FitsVertically(const PositionTerm& term) {
  return !IsHorizontalEdge(term.keyword);
}

PositionAxis ResolveTerm(const PositionTerm& term) {
  PositionAxis axis;
  if (term.keyword == PositionKeyword::kNone) {
    axis.offset = term.offset.value_or(axis.offset);
  } else if (term.keyword != PositionKeyword::kCentre) {
    axis.offset = term.offset.value_or(Length{});
    axis.from_far_edge = term.keyword == PositionKeyword::kRight ||
                         term.keyword == PositionKeyword::kBottom;
  }
  return axis;
}

std::optional<std::vector<PositionTerm>> ReadPositionTerms(
    std::string_view value, std::size_t token_count) {
  std::vector<PositionTerm> terms;
  std::size_t position = 0;
  for (std::size_t index = 0; index < token_count; ++index) {
    const std::string_view token = NextToken(value, &position);
    const PositionKeyword keyword = ParsePositionKeyword(token);
    if (keyword != PositionKeyword::kNone) {
      terms.push_back({.keyword = keyword, .offset = std::nullopt});
      continue;
    }
    const auto length = ParseLength(token);
    if (!length.has_value()) {
      return std::nullopt;
    }
    const bool offsets_edge = token_count > 2 && !terms.empty() &&
                              !terms.back().offset.has_value() &&
                              (IsHorizontalEdge(terms.back().keyword) ||
                               IsVerticalEdge(terms.back().keyword));
    if (offsets_edge) {
      terms.back().offset = length;
    } else if (token_count > 2) {
      return std::nullopt;
    } else {
      terms.push_back({.keyword = PositionKeyword::kNone, .offset = length});
    }
  }
  return terms;
}

std::optional<Position> ParsePosition(std::string_view value) {
  std::size_t token_count = 0;
  std::size_t position = 0;
  while (token_count <= 4 && !NextToken(value, &position).empty()) {
    ++token_count;
  }
  if (token_count == 0 || token_count > 4) {
    return std::nullopt;
  }
  const auto terms = ReadPositionTerms(value, token_count);
  if (!terms.has_value() || terms->size() > 2) {
    return std::nullopt;
  }
  const PositionTerm& first = terms->front();
  if (terms->size() == 1) {
    if (token_count > 2) {
      return std::nullopt;
    }
    return IsVerticalEdge(first.keyword)
               ? Position{.horizontal = {}, .vertical = ResolveTerm(first)}
               : Position{.horizontal = ResolveTerm(first), .vertical = {}};
  }
  const PositionTerm& second = terms->back();
  if (FitsHorizontally(first) && FitsVertically(second)) {
    return Position{.horizontal = ResolveTerm(first),
                    .vertical = ResolveTerm(second)};
  }
  const bool keywords = first.keyword != PositionKeyword::kNone &&
                        second.keyword != PositionKeyword::kNone;
  if (keywords && FitsVertically(first) && FitsHorizontally(second)) {
    return Position{.horizontal = ResolveTerm(second),
                    .vertical = ResolveTerm(first)};
  }
  return std::nullopt;
}

std::optional<std::array<double, 2>> ParsePixelExtent(std::string_view value) {
  const auto lengths = ParseLengths(value);
  if (!lengths.has_value() ||
      !std::ranges::all_of(*lengths, [](const Length& length) {
        return length.unit == LengthUnit::kPixel && length.value > 0.0;
      })) {
    return std::nullopt;
  }
  return std::array{(*lengths)[0].value, (*lengths)[1].value};
}

std::optional<std::array<Length, 2>> ParseRegionExtent(std::string_view value) {
  if (absl::StripAsciiWhitespace(value) == "auto") {
    constexpr Length kFullLength{.value = 100.0, .unit = LengthUnit::kPercent};
    return std::array{kFullLength, kFullLength};
  }
  const auto lengths = ParseLengths(value);
  if (!lengths.has_value() || (*lengths)[0].value < 0.0 ||
      (*lengths)[1].value < 0.0) {
    return std::nullopt;
  }
  return lengths;
}

struct Timing {
  double begin = 0.0;
  std::optional<double> end;
  double nominal_frame_rate = 30.0;
  double frame_rate = 30.0;
  double sub_frame_rate = 1.0;
  double tick_rate = 1.0;
};

absl::StatusOr<double> ParseTickRate(const Node& root, double frame_rate,
                                     double sub_frame_rate,
                                     bool has_frame_rate) {
  const std::string_view tick_rate_value = Attribute(root, "tickRate");
  if (!tick_rate_value.empty()) {
    const auto parsed = Number(tick_rate_value);
    if (!parsed.has_value() || *parsed <= 0.0) {
      return Invalid("invalid TTML tick rate");
    }
    return *parsed;
  }
  const double tick_rate = has_frame_rate ? frame_rate * sub_frame_rate : 1.0;
  if (!std::isfinite(tick_rate)) {
    return Invalid("invalid TTML tick rate");
  }
  return tick_rate;
}

absl::StatusOr<Timing> ParseTimingParameters(const Node& root) {
  Timing timing;
  double frame_rate = 30.0;
  const std::string_view frame_rate_value = Attribute(root, "frameRate");
  if (!frame_rate_value.empty()) {
    const auto parsed = Number(frame_rate_value);
    if (!parsed.has_value() || *parsed <= 0.0) {
      return Invalid("invalid TTML frame rate");
    }
    frame_rate = *parsed;
  }
  timing.nominal_frame_rate = frame_rate;
  const std::string_view sub_frame_rate = Attribute(root, "subFrameRate");
  if (!sub_frame_rate.empty()) {
    std::uint64_t parsed_rate = 0;
    const char* const first = std::to_address(sub_frame_rate.begin());
    const char* const last = std::to_address(sub_frame_rate.end());
    const auto parsed = std::from_chars(first, last, parsed_rate);
    if (parsed.ec != std::errc() || parsed.ptr != last || parsed_rate == 0) {
      return Invalid("invalid TTML sub-frame rate");
    }
    timing.sub_frame_rate = static_cast<double>(parsed_rate);
  }
  const std::string_view multiplier = Attribute(root, "frameRateMultiplier");
  if (!multiplier.empty()) {
    const auto parsed = ParseFrameRateMultiplier(multiplier);
    if (!parsed.has_value()) {
      return Invalid("invalid TTML frame rate multiplier");
    }
    frame_rate *=
        static_cast<double>((*parsed)[0]) / static_cast<double>((*parsed)[1]);
    if (!std::isfinite(frame_rate) || frame_rate <= 0.0) {
      return Invalid("invalid TTML frame rate multiplier");
    }
  }
  timing.frame_rate = frame_rate;
  const auto tick_rate = ParseTickRate(root, frame_rate, timing.sub_frame_rate,
                                       !frame_rate_value.empty());
  if (!tick_rate.ok()) {
    return tick_rate.status();
  }
  timing.tick_rate = *tick_rate;
  return timing;
}

bool ResolveTiming(const Node& node, const Timing& parent, Timing* result) {
  *result = parent;
  const std::string_view begin = Attribute(node, "begin");
  if (!begin.empty()) {
    const auto offset =
        ParseTime(begin, parent.nominal_frame_rate, parent.frame_rate,
                  parent.sub_frame_rate, parent.tick_rate);
    if (!offset.has_value() || !std::isfinite(*offset)) {
      return false;
    }
    result->begin = parent.begin + *offset;
    if (!std::isfinite(result->begin)) {
      return false;
    }
  }
  const std::string_view end = Attribute(node, "end");
  const std::string_view dur = Attribute(node, "dur");
  if (!end.empty()) {
    const auto offset =
        ParseTime(end, parent.nominal_frame_rate, parent.frame_rate,
                  parent.sub_frame_rate, parent.tick_rate);
    if (!offset.has_value() || !std::isfinite(*offset)) {
      return false;
    }
    result->end = parent.begin + *offset;
    if (!std::isfinite(*result->end)) {
      return false;
    }
  }
  if (!dur.empty()) {
    const auto duration =
        ParseTime(dur, parent.nominal_frame_rate, parent.frame_rate,
                  parent.sub_frame_rate, parent.tick_rate);
    if (!duration.has_value() || !std::isfinite(*duration)) {
      return false;
    }
    const double duration_end = result->begin + *duration;
    if (!std::isfinite(duration_end)) {
      return false;
    }
    if (end.empty() || !result->end.has_value() ||
        duration_end < *result->end) {
      result->end = duration_end;
    }
  }
  if (parent.end.has_value() &&
      (!result->end.has_value() || *result->end > *parent.end)) {
    result->end = parent.end;
  }
  return true;
}

bool HasText(const Node& node) {
  return std::ranges::any_of(
      node.text_segments,
      [](const std::string& segment) { return !segment.empty(); });
}

std::optional<double> ParseOffset(const Node& node, std::string_view name,
                                  const Timing& parameters) {
  const std::string_view value = Attribute(node, name);
  if (value.empty()) {
    return std::nullopt;
  }
  const auto parsed =
      ParseTime(value, parameters.nominal_frame_rate, parameters.frame_rate,
                parameters.sub_frame_rate, parameters.tick_rate);
  if (!parsed.has_value() || !std::isfinite(*parsed)) {
    return std::nullopt;
  }
  return parsed;
}

absl::Status ResolveContainment(Node* node, const Timing& parameters,
                                double implicit_begin, bool in_sequence);

double ExplicitEnd(const Node& node, const Timing& parameters,
                   double implicit_begin, double implicit_end) {
  const std::optional<double> end_offset = ParseOffset(node, "end", parameters);
  const std::optional<double> duration = ParseOffset(node, "dur", parameters);
  if (end_offset.has_value() && duration.has_value()) {
    return std::min(node.begin + *duration, implicit_begin + *end_offset);
  }
  if (duration.has_value()) {
    return node.begin + *duration;
  }
  if (end_offset.has_value()) {
    return implicit_begin + *end_offset;
  }
  return implicit_end;
}

bool IsMetadata(const Node& node) { return LocalName(node.name) == "metadata"; }

absl::Status ResolveChildren(Node* node, const Timing& parameters,
                             double* implicit_end) {
  for (Node& child : node->children) {
    if (IsMetadata(child)) {
      continue;
    }
    const double child_begin = node->sequential ? *implicit_end : node->begin;
    absl::Status status =
        ResolveContainment(&child, parameters, child_begin, node->sequential);
    if (!status.ok()) {
      return status;
    }
    *implicit_end =
        node->sequential ? child.end : std::max(*implicit_end, child.end);
  }
  return absl::OkStatus();
}

absl::Status ValidateTimeAttributes(const Node& node,
                                    const Timing& parameters) {
  for (const std::string_view attribute : {"begin", "end", "dur"}) {
    if (!Attribute(node, attribute).empty() &&
        !ParseOffset(node, attribute, parameters).has_value()) {
      return Invalid("invalid TTML timing expression");
    }
  }
  return absl::OkStatus();
}

absl::Status ResolveContainment(Node* node, const Timing& parameters,
                                double implicit_begin, bool in_sequence) {
  const std::string_view name = LocalName(node->name);
  node->timed = true;
  node->sequential = Attribute(*node, "timeContainer") == "seq";
  absl::Status status = ValidateTimeAttributes(*node, parameters);
  if (!status.ok()) {
    return status;
  }
  node->begin =
      implicit_begin + ParseOffset(*node, "begin", parameters).value_or(0.0);
  if (!std::isfinite(node->begin)) {
    return Invalid("invalid TTML timing expression");
  }
  const bool leaf =
      name == "br" || (name == "image" && !Attribute(*node, "src").empty()) ||
      (name == "span" && std::ranges::all_of(node->children, IsMetadata) &&
       HasText(*node));
  double implicit_end = node->begin;
  if (leaf) {
    implicit_end = in_sequence ? node->begin : kIndefinite;
  } else {
    const bool accepts_text = name == "p" || name == "span";
    if (!node->sequential && accepts_text && HasText(*node)) {
      implicit_end = kIndefinite;
    }
    status = ResolveChildren(node, parameters, &implicit_end);
    if (!status.ok()) {
      return status;
    }
  }
  node->end = ExplicitEnd(*node, parameters, implicit_begin, implicit_end);
  if (std::isnan(node->end)) {
    return Invalid("invalid TTML timing expression");
  }
  return absl::OkStatus();
}

bool PreserveSpace(const Node& node, bool inherited) {
  const auto space = node.attributes.find("xml:space");
  return space == node.attributes.end() ? inherited
                                        : space->second == "preserve";
}

struct TextFragment {
  player::StyledTextRun run;
  bool preserve;
  bool ruby_text;
  bool line_break;
  double begin;
  double end;
  bool hidden;
};

enum class FontSizeUnit {
  kCell,
  kPercent,
  kPixel,
  kEm,
  kRootWidth,
  kRootHeight
};

struct FontSizeSpec {
  double value = 0.0;
  FontSizeUnit unit = FontSizeUnit::kCell;
};

std::optional<FontSizeSpec> ParseLengthSpec(std::string_view value,
                                            bool allow_zero) {
  value = absl::StripAsciiWhitespace(value);
  struct Suffix {
    std::string_view text;
    FontSizeUnit unit;
  };
  constexpr std::array kSuffixes{
      Suffix{.text = "px", .unit = FontSizeUnit::kPixel},
      Suffix{.text = "rw", .unit = FontSizeUnit::kRootWidth},
      Suffix{.text = "rh", .unit = FontSizeUnit::kRootHeight},
      Suffix{.text = "em", .unit = FontSizeUnit::kEm},
      Suffix{.text = "%", .unit = FontSizeUnit::kPercent},
      Suffix{.text = "c", .unit = FontSizeUnit::kCell}};
  for (const Suffix& suffix : kSuffixes) {
    if (!value.ends_with(suffix.text)) {
      continue;
    }
    value.remove_suffix(suffix.text.size());
    if (!IsOffsetNumber(value) &&
        !(value.starts_with('.') && Digits(value.substr(1)))) {
      return std::nullopt;
    }
    const auto parsed = Number(value);
    if (!parsed.has_value() || *parsed < 0.0 ||
        (*parsed == 0.0 && !allow_zero)) {
      return std::nullopt;
    }
    return FontSizeSpec{.value = *parsed, .unit = suffix.unit};
  }
  return std::nullopt;
}

std::optional<FontSizeSpec> ParseFontSize(std::string_view value) {
  return ParseLengthSpec(value, false);
}

Length RootLength(const FontSizeSpec& spec) {
  switch (spec.unit) {
    case FontSizeUnit::kPixel:
      return {.value = spec.value, .unit = LengthUnit::kPixel};
    case FontSizeUnit::kRootWidth:
      return {.value = spec.value, .unit = LengthUnit::kRootWidth};
    case FontSizeUnit::kRootHeight:
      return {.value = spec.value, .unit = LengthUnit::kRootHeight};
    case FontSizeUnit::kCell:
    case FontSizeUnit::kPercent:
    case FontSizeUnit::kEm:
      break;
  }
  return {.value = spec.value, .unit = LengthUnit::kPercent};
}

using PaddingSpec = std::array<FontSizeSpec, 4>;

std::optional<PaddingSpec> ParsePadding(std::string_view value) {
  std::vector<FontSizeSpec> given;
  std::size_t position = 0;
  while (true) {
    while (position < value.size() && IsXmlSpace(value[position])) {
      ++position;
    }
    if (position == value.size()) {
      break;
    }
    const std::size_t start = position;
    while (position < value.size() && !IsXmlSpace(value[position])) {
      ++position;
    }
    if (given.size() == 4) {
      return std::nullopt;
    }
    const auto length =
        ParseLengthSpec(value.substr(start, position - start), true);
    if (!length.has_value()) {
      return std::nullopt;
    }
    given.push_back(*length);
  }
  switch (given.size()) {
    case 1:
      return PaddingSpec{given[0], given[0], given[0], given[0]};
    case 2:
      return PaddingSpec{given[0], given[1], given[0], given[1]};
    case 3:
      return PaddingSpec{given[0], given[1], given[2], given[1]};
    case 4:
      return PaddingSpec{given[0], given[1], given[2], given[3]};
    default:
      return std::nullopt;
  }
}

struct RunStyle {
  std::optional<FontSizeSpec> font_size_spec;
  std::optional<double> font_size;
  std::optional<bool> bold;
  std::optional<bool> italic;
  std::optional<bool> underline;
  std::optional<std::uint32_t> foreground;
  std::optional<std::uint32_t> background;
  std::optional<std::string> font_family;
  std::optional<bool> display_none;
  std::optional<bool> hidden;
  std::optional<bool> right_to_left;
  std::optional<std::string_view> origin;
  std::optional<Position> position;
  std::optional<std::array<Length, 2>> extent;
  std::optional<std::string_view> writing_mode;
  std::optional<std::string_view> text_align;
  std::optional<std::string_view> display_align;
  std::optional<PaddingSpec> padding;
  std::optional<double> opacity;
  std::optional<FontSizeSpec> line_height_spec;
  std::optional<player::TextEmphasis> emphasis;
  std::optional<double> shear_percent;
};

void MergeStyle(const RunStyle& source, RunStyle* target) {
  if (source.font_size_spec.has_value()) {
    target->font_size_spec = source.font_size_spec;
  }
  if (source.font_size.has_value()) {
    target->font_size = source.font_size;
  }
  if (source.bold.has_value()) {
    target->bold = source.bold;
  }
  if (source.italic.has_value()) {
    target->italic = source.italic;
  }
  if (source.underline.has_value()) {
    target->underline = source.underline;
  }
  if (source.foreground.has_value()) {
    target->foreground = source.foreground;
  }
  if (source.background.has_value()) {
    target->background = source.background;
  }
  if (source.font_family.has_value()) {
    target->font_family = source.font_family;
  }
  if (source.display_none.has_value()) {
    target->display_none = source.display_none;
  }
  if (source.hidden.has_value()) {
    target->hidden = source.hidden;
  }
  if (source.right_to_left.has_value()) {
    target->right_to_left = source.right_to_left;
  }
  if (source.origin.has_value()) {
    target->origin = source.origin;
  }
  if (source.position.has_value()) {
    target->position = source.position;
  }
  if (source.extent.has_value()) {
    target->extent = source.extent;
  }
  if (source.writing_mode.has_value()) {
    target->writing_mode = source.writing_mode;
  }
  if (source.text_align.has_value()) {
    target->text_align = source.text_align;
  }
  if (source.padding.has_value()) {
    target->padding = source.padding;
  }
  if (source.display_align.has_value()) {
    target->display_align = source.display_align;
  }
  if (source.opacity.has_value()) {
    target->opacity = source.opacity;
  }
  if (source.line_height_spec.has_value()) {
    target->line_height_spec = source.line_height_spec;
  }
  if (source.emphasis.has_value()) {
    target->emphasis = source.emphasis;
  }
  if (source.shear_percent.has_value()) {
    target->shear_percent = source.shear_percent;
  }
}

std::optional<std::uint32_t> ParseColourFunction(std::string_view value,
                                                 bool with_alpha) {
  if (!value.ends_with(')')) {
    return std::nullopt;
  }
  value.remove_suffix(1);
  const int channel_count = with_alpha ? 4 : 3;
  std::uint32_t rgba = 0;
  for (int index = 0; index < channel_count; ++index) {
    const std::size_t comma = value.find(',');
    const bool last = index == channel_count - 1;
    if (last != (comma == std::string_view::npos)) {
      return std::nullopt;
    }
    const std::string_view token =
        absl::StripAsciiWhitespace(value.substr(0, comma));
    std::uint32_t channel = 0;
    const auto* first = std::to_address(token.begin());
    const auto* end = std::to_address(token.end());
    const auto result = std::from_chars(first, end, channel);
    if (result.ec != std::errc{} || result.ptr != end || channel > 255U) {
      return std::nullopt;
    }
    rgba = (rgba << 8U) | channel;
    if (!last) {
      value.remove_prefix(comma + 1);
    }
  }
  if (!with_alpha) {
    rgba = (rgba << 8U) | 0xFFU;
  }
  return std::rotr(rgba, 8);
}

std::optional<std::uint32_t> ParseColour(std::string_view value) {
  value = absl::StripAsciiWhitespace(value);
  if (value.starts_with('#')) {
    value.remove_prefix(1);
    if (value.size() != 6 && value.size() != 8) {
      return std::nullopt;
    }
    std::uint32_t hex = 0;
    const auto* first = std::to_address(value.begin());
    const auto* end = std::to_address(value.end());
    const auto result = std::from_chars(first, end, hex, 16);
    if (result.ec != std::errc{} || result.ptr != end) {
      return std::nullopt;
    }
    return value.size() == 8 ? std::rotr(hex, 8) : 0xFF000000U | hex;
  }
  if (value.starts_with("rgb(")) {
    return ParseColourFunction(value.substr(4), false);
  }
  if (value.starts_with("rgba(")) {
    return ParseColourFunction(value.substr(5), true);
  }
  constexpr auto kNamedColours =
      std::to_array<std::pair<std::string_view, std::uint32_t>>({
          {"aqua", 0xFF00FFFFU},    {"black", 0xFF000000U},
          {"blue", 0xFF0000FFU},    {"cyan", 0xFF00FFFFU},
          {"fuchsia", 0xFFFF00FFU}, {"gray", 0xFF808080U},
          {"green", 0xFF008000U},   {"lime", 0xFF00FF00U},
          {"magenta", 0xFFFF00FFU}, {"maroon", 0xFF800000U},
          {"navy", 0xFF000080U},    {"olive", 0xFF808000U},
          {"purple", 0xFF800080U},  {"red", 0xFFFF0000U},
          {"silver", 0xFFC0C0C0U},  {"teal", 0xFF008080U},
          {"transparent", 0U},      {"white", 0xFFFFFFFFU},
          {"yellow", 0xFFFFFF00U},
      });
  for (const auto& [name, colour] : kNamedColours) {
    if (absl::EqualsIgnoreCase(value, name)) {
      return colour;
    }
  }
  return std::nullopt;
}

std::string_view NextStyleToken(std::string_view* remaining) {
  std::size_t start = 0;
  while (start < remaining->size() && IsXmlSpace((*remaining)[start])) {
    ++start;
  }
  std::size_t end = start;
  int depth = 0;
  while (end < remaining->size() &&
         (depth > 0 || !IsXmlSpace((*remaining)[end]))) {
    if ((*remaining)[end] == '(') {
      ++depth;
    } else if ((*remaining)[end] == ')') {
      --depth;
    }
    ++end;
  }
  const std::string_view token = remaining->substr(start, end - start);
  remaining->remove_prefix(end);
  return token;
}

template <typename Value, std::size_t kCount>
std::optional<Value> NamedValue(
    std::string_view token, const std::array<std::string_view, kCount>& names) {
  const auto index = static_cast<std::size_t>(
      std::distance(names.begin(), std::ranges::find(names, token)));
  if (index == names.size()) {
    return std::nullopt;
  }
  return static_cast<Value>(index);
}

template <typename Value>
bool SetOnce(std::optional<Value>* target, Value value) {
  if (target->has_value()) {
    return false;
  }
  *target = value;
  return true;
}

struct EmphasisTokens {
  std::optional<player::TextEmphasisStyle> style;
  std::optional<player::TextEmphasisSymbol> symbol;
  std::optional<player::TextEmphasisPosition> position;
  std::optional<std::uint32_t> colour;
  bool current_colour = false;

  bool Take(std::string_view token) {
    constexpr std::array<std::string_view, 4> kStyles = {"none", "auto",
                                                         "filled", "open"};
    constexpr std::array<std::string_view, 3> kSymbols = {"circle", "dot",
                                                          "sesame"};
    constexpr std::array<std::string_view, 3> kPositions = {"outside", "before",
                                                            "after"};
    if (const auto value =
            NamedValue<player::TextEmphasisStyle>(token, kStyles);
        value.has_value()) {
      return SetOnce(&style, *value);
    }
    if (const auto value =
            NamedValue<player::TextEmphasisSymbol>(token, kSymbols);
        value.has_value()) {
      return SetOnce(&symbol, *value);
    }
    if (const auto value =
            NamedValue<player::TextEmphasisPosition>(token, kPositions);
        value.has_value()) {
      return SetOnce(&position, *value);
    }
    return TakeColour(token);
  }

  bool TakeColour(std::string_view token) {
    if (colour.has_value() || current_colour) {
      return false;
    }
    if (token == "current") {
      current_colour = true;
      return true;
    }
    colour = ParseColour(token);
    return colour.has_value();
  }

  [[nodiscard]] std::optional<player::TextEmphasis> Resolve() const {
    const bool shapeless = style == player::TextEmphasisStyle::kNone ||
                           style == player::TextEmphasisStyle::kAuto;
    if (shapeless && symbol.has_value()) {
      return std::nullopt;
    }
    player::TextEmphasis emphasis;
    emphasis.style =
        style.value_or(symbol.has_value() ? player::TextEmphasisStyle::kFilled
                                          : player::TextEmphasisStyle::kAuto);
    emphasis.symbol = symbol.value_or(player::TextEmphasisSymbol::kCircle);
    emphasis.position =
        position.value_or(player::TextEmphasisPosition::kOutside);
    emphasis.color_argb = colour.value_or(0U);
    emphasis.has_color = colour.has_value();
    return emphasis;
  }
};

std::optional<player::TextEmphasis> ParseTextEmphasis(std::string_view value) {
  EmphasisTokens tokens;
  std::string_view remaining = value;
  std::string_view token = NextStyleToken(&remaining);
  if (token.empty()) {
    return std::nullopt;
  }
  for (; !token.empty(); token = NextStyleToken(&remaining)) {
    if (!tokens.Take(token)) {
      return std::nullopt;
    }
  }
  return tokens.Resolve();
}

std::optional<double> ParseShear(std::string_view value) {
  constexpr double kMaxShearPercent = 100.0;
  const auto length = ParseLength(absl::StripAsciiWhitespace(value));
  if (!length.has_value() || length->unit != LengthUnit::kPercent) {
    return std::nullopt;
  }
  return std::clamp(length->value, -kMaxShearPercent, kMaxShearPercent);
}

void ApplyEmphasisAndShearAttributes(const Node& node, RunStyle* style) {
  if (const auto emphasis = ParseTextEmphasis(Attribute(node, "textEmphasis"));
      emphasis.has_value()) {
    style->emphasis = emphasis;
  }
  if (const auto shear = ParseShear(Attribute(node, "shear"));
      shear.has_value()) {
    style->shear_percent = shear;
  }
}

std::uint32_t CompositeOver(std::uint32_t top, std::uint32_t bottom) {
  constexpr std::uint32_t kChannelMax = 255;
  constexpr std::uint32_t kByteBits = 8;
  const std::uint32_t top_alpha = top >> 24U;
  const std::uint32_t bottom_alpha = bottom >> 24U;
  const std::uint32_t bottom_weight =
      bottom_alpha * (kChannelMax - top_alpha) / kChannelMax;
  const std::uint32_t alpha = top_alpha + bottom_weight;
  if (alpha == 0) {
    return 0;
  }
  std::uint32_t result = alpha << 24U;
  for (std::uint32_t shift = 0; shift < 3 * kByteBits; shift += kByteBits) {
    const std::uint32_t top_channel = (top >> shift) & kChannelMax;
    const std::uint32_t bottom_channel = (bottom >> shift) & kChannelMax;
    const std::uint32_t channel =
        (top_channel * top_alpha + bottom_channel * bottom_weight + alpha / 2) /
        alpha;
    result |= std::min(channel, kChannelMax) << shift;
  }
  return result;
}

std::optional<std::uint32_t> CompositeBackground(
    const std::optional<std::uint32_t>& top,
    const std::optional<std::uint32_t>& bottom) {
  if (!top.has_value()) {
    return bottom;
  }
  return CompositeOver(*top, bottom.value_or(0U));
}

constexpr double kDefaultCellRows = 15.0;
constexpr double kDefaultCellColumns = 32.0;
constexpr double kMaxFontSizePercent = 100.0;
constexpr double kFontSizeBasisHeight = 100.0;
constexpr std::size_t kMaxFontFamilyBytes = 512;
constexpr std::size_t kMaxFontFamilyNames = 16;

void AddFontFamily(std::string family, std::vector<std::string>* families) {
  if (std::ranges::find(*families, family) == families->end()) {
    families->push_back(std::move(family));
  }
}

void AddQuotedFontFamily(std::string_view name,
                         std::vector<std::string>* families) {
  std::string quoted = "\"";
  for (const char character : name) {
    if (character == '"' || character == '\\') {
      quoted.push_back('\\');
    }
    quoted.push_back(character);
  }
  quoted.push_back('"');
  AddFontFamily(std::move(quoted), families);
}

bool IsFontFamilyName(std::string_view name) {
  return !name.empty() && name.size() <= kMaxFontFamilyBytes &&
         std::ranges::none_of(name, [](char character) {
           const auto code = static_cast<unsigned char>(character);
           return code < 0x20U || code == 0x7FU;
         });
}

void AddGenericFontFamily(std::string_view generic,
                          std::vector<std::string>* families) {
  if (generic == "default" || generic == "monospaceSerif") {
    AddQuotedFontFamily("Courier New", families);
    AddQuotedFontFamily("Liberation Mono", families);
    AddQuotedFontFamily("Courier", families);
    AddFontFamily("monospace", families);
  } else if (generic == "proportionalSansSerif") {
    AddQuotedFontFamily("Arial", families);
    AddQuotedFontFamily("Helvetica", families);
    AddQuotedFontFamily("Liberation Sans", families);
    AddFontFamily("sans-serif", families);
  } else if (generic == "monospace") {
    AddFontFamily("monospace", families);
  } else if (generic == "sansSerif") {
    AddFontFamily("sans-serif", families);
  } else if (generic == "serif" || generic == "proportionalSerif") {
    AddFontFamily("serif", families);
  } else if (generic == "monospaceSansSerif") {
    AddQuotedFontFamily("Consolas", families);
    AddFontFamily("monospace", families);
  } else {
    AddQuotedFontFamily(generic, families);
  }
}

struct FontFamilyEntry {
  std::string_view name;
  bool quoted;
  std::size_t next;
};

FontFamilyEntry ReadFontFamilyEntry(std::string_view value, std::size_t index) {
  const std::size_t start = value.find_first_not_of(" \t\r\n", index);
  index = start == std::string_view::npos ? value.size() : start;
  if (index < value.size() && (value[index] == '"' || value[index] == '\'')) {
    const std::size_t close = value.find(value[index], index + 1);
    const std::size_t stop =
        close == std::string_view::npos ? value.size() : close;
    return {.name = value.substr(index + 1, stop - index - 1),
            .quoted = true,
            .next = value.find(',', stop)};
  }
  const std::size_t comma = value.find(',', index);
  const std::size_t stop =
      comma == std::string_view::npos ? value.size() : comma;
  return {.name = absl::StripAsciiWhitespace(value.substr(index, stop - index)),
          .quoted = false,
          .next = comma};
}

std::optional<std::string> ParseFontFamily(std::string_view value) {
  std::vector<std::string> families;
  std::size_t index = 0;
  while (index <= value.size() && families.size() < kMaxFontFamilyNames) {
    const FontFamilyEntry entry = ReadFontFamilyEntry(value, index);
    if (IsFontFamilyName(entry.name)) {
      if (entry.quoted) {
        AddQuotedFontFamily(entry.name, &families);
      } else {
        AddGenericFontFamily(entry.name, &families);
      }
    }
    if (entry.next == std::string_view::npos) {
      break;
    }
    index = entry.next + 1;
  }
  std::string css;
  for (const std::string& family : families) {
    if (!css.empty()) {
      css.append(", ");
    }
    css.append(family);
  }
  if (css.empty() || css.size() > kMaxFontFamilyBytes) {
    return std::nullopt;
  }
  return css;
}

std::optional<std::string_view> ParseTextAlign(std::string_view value) {
  if (value == "left") {
    return "left";
  }
  if (value == "right") {
    return "right";
  }
  if (value == "start") {
    return "start";
  }
  if (value == "end") {
    return "end";
  }
  if (value == "center") {
    return "center";
  }
  return std::nullopt;
}

std::string_view LogicalTextAlign(std::string_view value, bool right_to_left) {
  if (value == "left") {
    return right_to_left ? "end" : "start";
  }
  if (value == "right") {
    return right_to_left ? "start" : "end";
  }
  return value;
}

std::optional<std::string_view> ParseDisplayAlign(std::string_view value) {
  if (value == "before") {
    return "before";
  }
  if (value == "center") {
    return "center";
  }
  if (value == "after") {
    return "after";
  }
  return std::nullopt;
}

std::optional<bool> Keyword(std::string_view value, std::string_view on,
                            std::string_view off) {
  if (value == on) {
    return true;
  }
  if (value == off) {
    return false;
  }
  return std::nullopt;
}

void ApplyFontFamilyAttribute(const Node& node, RunStyle* style) {
  const auto family = node.attributes.find("fontFamily");
  if (family == node.attributes.end()) {
    return;
  }
  if (auto parsed = ParseFontFamily(family->second); parsed.has_value()) {
    style->font_family = std::move(parsed);
  }
}

void ApplyBackgroundAttribute(const Node& node, RunStyle* style) {
  const auto fill = node.attributes.find("backgroundColor");
  if (fill == node.attributes.end()) {
    return;
  }
  if (const auto background = ParseColour(fill->second);
      background.has_value()) {
    style->background = background;
  }
}

void ApplyOpacityAttribute(const Node& node, RunStyle* style) {
  const auto found = node.attributes.find("opacity");
  if (found == node.attributes.end()) {
    return;
  }
  if (const auto value = Number(absl::StripAsciiWhitespace(found->second));
      value.has_value()) {
    style->opacity = std::clamp(*value, 0.0, 1.0);
  }
}

void ApplyDisplayAlignAttribute(const Node& node, RunStyle* style) {
  if (const auto align = ParseDisplayAlign(Attribute(node, "displayAlign"));
      align.has_value()) {
    style->display_align = align;
  }
}

void ApplyPaddingAttribute(const Node& node, RunStyle* style) {
  if (const auto padding = ParsePadding(Attribute(node, "padding"));
      padding.has_value()) {
    style->padding = padding;
  }
}

void ApplyLineHeightAttribute(const Node& node, RunStyle* style) {
  const std::string_view value = Attribute(node, "lineHeight");
  if (absl::StripAsciiWhitespace(value) == "normal") {
    style->line_height_spec =
        FontSizeSpec{.value = 0.0, .unit = FontSizeUnit::kCell};
  } else if (const auto parsed = ParseFontSize(value); parsed.has_value()) {
    style->line_height_spec = parsed;
  }
}

void ApplyGeometryAttributes(const Node& node, RunStyle* style) {
  if (const auto origin = node.attributes.find("origin");
      origin != node.attributes.end()) {
    style->origin = origin->second;
  }
  if (const auto position = ParsePosition(Attribute(node, "position"));
      position.has_value()) {
    style->position = position;
  }
  if (const auto extent = ParseRegionExtent(Attribute(node, "extent"));
      extent.has_value()) {
    style->extent = extent;
  }
  if (const auto writing_mode = node.attributes.find("writingMode");
      writing_mode != node.attributes.end()) {
    style->writing_mode = writing_mode->second;
  }
}

constexpr std::array<std::string_view, 21> kInlineStyleAttributes = {
    "backgroundColor", "color",          "direction",    "display",
    "displayAlign",    "extent",         "fontFamily",   "fontSize",
    "fontStyle",       "fontWeight",     "lineHeight",   "opacity",
    "origin",          "padding",        "position",     "shear",
    "textAlign",       "textDecoration", "textEmphasis", "visibility",
    "writingMode"};

static_assert(std::ranges::is_sorted(kInlineStyleAttributes));

bool HasInlineStyleAttribute(const Node& node) {
  return std::ranges::any_of(node.attributes, [](const auto& attribute) {
    return std::ranges::binary_search(kInlineStyleAttributes,
                                      std::string_view(attribute.first));
  });
}

void ApplyInlineStyle(const Node& node, RunStyle* style) {
  if (!HasInlineStyleAttribute(node)) {
    return;
  }
  ApplyDisplayAlignAttribute(node, style);
  ApplyLineHeightAttribute(node, style);
  ApplyPaddingAttribute(node, style);
  ApplyGeometryAttributes(node, style);
  if (const auto alignment = node.attributes.find("textAlign");
      alignment != node.attributes.end()) {
    if (const auto parsed = ParseTextAlign(alignment->second);
        parsed.has_value()) {
      style->text_align = parsed;
    }
  }
  const std::string_view direction = Attribute(node, "direction");
  if (!direction.empty()) {
    style->right_to_left = direction == "rtl";
  }
  if (const auto display = Keyword(Attribute(node, "display"), "none", "auto");
      display.has_value()) {
    style->display_none = display;
  }
  if (const auto visibility =
          Keyword(Attribute(node, "visibility"), "hidden", "visible");
      visibility.has_value()) {
    style->hidden = visibility;
  }
  if (const auto weight =
          Keyword(Attribute(node, "fontWeight"), "bold", "normal");
      weight.has_value()) {
    style->bold = weight;
  }
  const std::string_view font_style = Attribute(node, "fontStyle");
  if (font_style == "italic" || font_style == "oblique" ||
      font_style == "normal") {
    style->italic = font_style != "normal";
  }
  if (const auto colour = node.attributes.find("color");
      colour != node.attributes.end()) {
    if (const auto foreground = ParseColour(colour->second);
        foreground.has_value()) {
      style->foreground = foreground;
    }
  }
  ApplyBackgroundAttribute(node, style);
  ApplyOpacityAttribute(node, style);
  ApplyFontFamilyAttribute(node, style);
  ApplyEmphasisAndShearAttributes(node, style);
  if (const auto size = ParseFontSize(Attribute(node, "fontSize"));
      size.has_value()) {
    style->font_size_spec = size;
  }
  const std::string_view decoration = Attribute(node, "textDecoration");
  std::string_view remaining = decoration;
  while (!remaining.empty()) {
    const std::size_t start = remaining.find_first_not_of(" \t\r\n");
    if (start == std::string_view::npos) {
      break;
    }
    remaining.remove_prefix(start);
    const std::size_t end = remaining.find_first_of(" \t\r\n");
    const std::string_view token = remaining.substr(0, end);
    if (token == "underline") {
      style->underline = true;
    } else if (token == "noUnderline" || token == "none") {
      style->underline = false;
    }
    if (end == std::string_view::npos) {
      break;
    }
    remaining.remove_prefix(end);
  }
}

void ApplyRunStyle(const RunStyle& resolved, player::StyledTextRun* style) {
  style->bold = resolved.bold.value_or(style->bold);
  style->italic = resolved.italic.value_or(style->italic);
  style->underline = resolved.underline.value_or(style->underline);
  if (resolved.foreground.has_value()) {
    style->foreground_argb = *resolved.foreground;
    style->has_foreground_color = true;
  }
  if (resolved.background.has_value()) {
    style->background_argb = CompositeOver(
        *resolved.background,
        style->has_background_color ? style->background_argb : 0U);
    style->has_background_color = true;
  }
  if (resolved.font_family.has_value()) {
    style->font_family = *resolved.font_family;
  }
  if (resolved.font_size.has_value()) {
    style->font_size = *resolved.font_size;
  }
  style->emphasis = resolved.emphasis.value_or(style->emphasis);
}

std::vector<std::string_view> StyleReferences(const Node& node) {
  std::vector<std::string_view> references;
  const auto found = node.attributes.find("style");
  if (found == node.attributes.end()) {
    return references;
  }
  std::string_view remaining = found->second;
  while (!remaining.empty()) {
    const std::size_t start = remaining.find_first_not_of(" \t\r\n");
    if (start == std::string_view::npos) {
      break;
    }
    remaining.remove_prefix(start);
    const std::size_t end = remaining.find_first_of(" \t\r\n");
    references.push_back(remaining.substr(0, end));
    if (end == std::string_view::npos) {
      break;
    }
    remaining.remove_prefix(end);
  }
  return references;
}

std::optional<double> ParseAspectRatio(std::string_view value) {
  std::array<std::uint32_t, 2> parts{};
  std::size_t position = 0;
  for (std::uint32_t& part : parts) {
    const std::size_t start = position;
    while (position < value.size() && IsXmlSpace(value[position])) {
      ++position;
    }
    if (&part != parts.data() && position == start) {
      return std::nullopt;
    }
    const char* first = value.data() + position;
    const char* last = value.data() + value.size();
    const auto [end, error] = std::from_chars(first, last, part);
    if (error != std::errc() || end == first || part == 0) {
      return std::nullopt;
    }
    position += static_cast<std::size_t>(end - first);
  }
  while (position < value.size() && IsXmlSpace(value[position])) {
    ++position;
  }
  if (position != value.size()) {
    return std::nullopt;
  }
  return static_cast<double>(parts[0]) / static_cast<double>(parts[1]);
}

std::optional<double> RootAspectRatio(const Node& root) {
  if (const auto display =
          ParseAspectRatio(Attribute(root, "displayAspectRatio"));
      display.has_value()) {
    return display;
  }
  return ParseAspectRatio(Attribute(root, "aspectRatio"));
}

std::array<double, 2> ParseCellResolution(std::string_view value) {
  constexpr std::array kDefault{kDefaultCellColumns, kDefaultCellRows};
  std::array<std::uint64_t, 2> parts{};
  std::size_t position = 0;
  for (std::uint64_t& part : parts) {
    while (position < value.size() && IsXmlSpace(value[position])) {
      ++position;
    }
    const std::size_t start = position;
    while (position < value.size() && value[position] >= '0' &&
           value[position] <= '9') {
      ++position;
    }
    const std::string_view digits = value.substr(start, position - start);
    if (digits.empty() || digits.size() > 6) {
      return kDefault;
    }
    part = 0;
    for (const char digit : digits) {
      part = (part * 10) + static_cast<std::uint64_t>(digit - '0');
    }
  }
  return std::array{
      parts[0] > 0 ? static_cast<double>(parts[0]) : kDefaultCellColumns,
      parts[1] > 0 ? static_cast<double>(parts[1]) : kDefaultCellRows};
}

bool IsContentElement(std::string_view name) {
  return name == "body" || name == "div" || name == "p" || name == "span";
}

class StyleResolver {
 public:
  absl::Status Initialize(const Node& root) {
    pixel_extent_ = ParsePixelExtent(Attribute(root, "extent"));
    const auto cells = ParseCellResolution(Attribute(root, "cellResolution"));
    cell_columns_ = cells[0];
    cell_rows_ = cells[1];
    absl::Status status = IndexDefinitions(root);
    if (!status.ok()) {
      return status;
    }
    ApplyInitialValues(root);
    return ResolveDefinitions();
  }

  [[nodiscard]] double CellRows() const { return cell_rows_; }

  [[nodiscard]] RunStyle InitialRegionStyle() const {
    RunStyle style = initial_;
    ResolveFontSize(&style, 0.0);
    return style;
  }

  [[nodiscard]] std::optional<double> InitialFontSize() const {
    RunStyle style;
    style.font_size_spec = initial_.font_size_spec;
    ResolveFontSize(&style, 0.0);
    return style.font_size;
  }

  [[nodiscard]] std::optional<std::array<double, 2>> ResolvePosition(
      const Position& position, const std::array<double, 2>& extent) const {
    const auto x = PlaceAxis(position.horizontal, false, extent[0]);
    const auto y = PlaceAxis(position.vertical, true, extent[1]);
    if (!x.has_value() && !y.has_value()) {
      return std::nullopt;
    }
    return std::array{x.value_or(0.0), y.value_or(0.0)};
  }

  [[nodiscard]] std::optional<std::array<double, 2>> ResolveOrigin(
      std::string_view value) const {
    const auto lengths = ParseLengths(value);
    return lengths.has_value() ? ResolvePercentages(*lengths) : std::nullopt;
  }

  [[nodiscard]] std::optional<std::array<double, 4>> ResolvePadding(
      const PaddingSpec& padding, std::string_view writing_mode,
      const std::array<double, 2>& region_extent,
      double font_size_percent) const {
    const bool right_to_left = writing_mode == "rltb" || writing_mode == "rl";
    if (!writing_mode.empty() && !right_to_left && writing_mode != "lrtb" &&
        writing_mode != "lr") {
      return std::nullopt;
    }
    const auto& [before, end, after, start] = padding;
    const auto side = [&](const FontSizeSpec& length, bool vertical_side) {
      return PaddingPercent(length, vertical_side, region_extent,
                            font_size_percent);
    };
    const auto top = side(before, true);
    const auto left = side(right_to_left ? end : start, false);
    const auto bottom = side(after, true);
    const auto right = side(right_to_left ? start : end, false);
    if (!top.has_value() || !left.has_value() || !bottom.has_value() ||
        !right.has_value()) {
      return std::nullopt;
    }
    return std::array{*top, *left, *bottom, *right};
  }

  [[nodiscard]] std::optional<std::array<double, 2>> ResolvePercentages(
      const std::array<Length, 2>& lengths) const {
    const auto x = ResolveLength(lengths[0], false);
    const auto y = ResolveLength(lengths[1], true);
    if (!x.has_value() || !y.has_value()) {
      return std::nullopt;
    }
    return std::array{std::clamp(*x, 0.0, 100.0), std::clamp(*y, 0.0, 100.0)};
  }

  void ResolveFontSize(RunStyle* style, double parent_percent) const {
    const std::optional<FontSizeSpec> spec = style->font_size_spec;
    style->font_size_spec.reset();
    if (!spec.has_value()) {
      return;
    }
    const double parent =
        parent_percent > 0.0 ? parent_percent : 100.0 / cell_rows_;
    double percent = 0.0;
    switch (spec->unit) {
      case FontSizeUnit::kCell:
        percent = spec->value * 100.0 / cell_rows_;
        break;
      case FontSizeUnit::kPercent:
        percent = parent * spec->value / 100.0;
        break;
      case FontSizeUnit::kEm:
        percent = parent * spec->value;
        break;
      case FontSizeUnit::kPixel:
      case FontSizeUnit::kRootWidth:
      case FontSizeUnit::kRootHeight: {
        const auto length = ResolveLength(RootLength(*spec), true);
        if (!length.has_value()) {
          return;
        }
        percent = *length;
        break;
      }
    }
    if (std::isfinite(percent) && percent > 0.0) {
      style->font_size = std::min(percent, kMaxFontSizePercent);
    }
  }

  [[nodiscard]] double ResolveLineHeight(const FontSizeSpec& spec,
                                         double font_size_percent) const {
    const double font_size =
        font_size_percent > 0.0 ? font_size_percent : 100.0 / cell_rows_;
    double percent = 0.0;
    switch (spec.unit) {
      case FontSizeUnit::kCell:
        percent = spec.value * 100.0 / cell_rows_;
        break;
      case FontSizeUnit::kPercent:
        percent = font_size * spec.value / 100.0;
        break;
      case FontSizeUnit::kEm:
        percent = font_size * spec.value;
        break;
      case FontSizeUnit::kPixel:
      case FontSizeUnit::kRootWidth:
      case FontSizeUnit::kRootHeight:
        percent = ResolveLength(RootLength(spec), true).value_or(0.0);
        break;
    }
    return std::isfinite(percent) && percent > 0.0
               ? std::min(percent, kMaxFontSizePercent)
               : 0.0;
  }

  absl::Status Resolve(const Node& node, RunStyle* resolved) const {
    absl::Status status = ResolveReferences(node, resolved);
    if (!status.ok()) {
      return status;
    }
    ApplyInlineStyle(node, resolved);
    const std::string_view name = LocalName(node.name);
    if (name == "b" && !resolved->bold.has_value()) {
      resolved->bold = true;
    }
    if (name == "i" && !resolved->italic.has_value()) {
      resolved->italic = true;
    }
    if (name == "u" && !resolved->underline.has_value()) {
      resolved->underline = true;
    }
    if (IsContentElement(name)) {
      if (!resolved->background.has_value()) {
        resolved->background = initial_.background;
      }
      if (!resolved->display_none.has_value()) {
        resolved->display_none = initial_.display_none;
      }
    }
    return absl::OkStatus();
  }

  absl::Status ResolveRegion(const Node& node, RunStyle* resolved) const {
    RunStyle specified;
    absl::Status status = ResolveReferences(node, &specified);
    if (!status.ok()) {
      return status;
    }
    for (const Node& child : node.children) {
      if (LocalName(child.name) != "style") {
        continue;
      }
      status = Resolve(child, &specified);
      if (!status.ok()) {
        return status;
      }
    }
    ApplyInlineStyle(node, &specified);
    *resolved = initial_;
    if (specified.position.has_value()) {
      resolved->origin.reset();
    }
    if (specified.origin.has_value()) {
      resolved->position.reset();
    }
    MergeStyle(specified, resolved);
    ResolveFontSize(resolved, 0.0);
    return absl::OkStatus();
  }

 private:
  [[nodiscard]] std::optional<double> ResolveLength(const Length& length,
                                                    bool vertical) const {
    if (length.unit == LengthUnit::kPercent ||
        length.unit ==
            (vertical ? LengthUnit::kRootHeight : LengthUnit::kRootWidth)) {
      return length.value;
    }
    if (!pixel_extent_.has_value()) {
      return std::nullopt;
    }
    const auto [width, height] = *pixel_extent_;
    double pixels = length.value;
    if (length.unit == LengthUnit::kRootWidth) {
      pixels *= width / 100.0;
    } else if (length.unit == LengthUnit::kRootHeight) {
      pixels *= height / 100.0;
    }
    const double percent = pixels * 100.0 / (vertical ? height : width);
    return std::isfinite(percent) ? std::optional(percent) : std::nullopt;
  }

  [[nodiscard]] std::optional<double> PlaceAxis(const PositionAxis& axis,
                                                bool vertical,
                                                double extent) const {
    const double free_space = 100.0 - extent;
    const auto offset =
        axis.offset.unit == LengthUnit::kPercent
            ? std::optional(axis.offset.value * free_space / 100.0)
            : ResolveLength(axis.offset, vertical);
    if (!offset.has_value()) {
      return std::nullopt;
    }
    const double start = axis.from_far_edge ? free_space - *offset : *offset;
    return std::isfinite(start) ? std::optional(std::clamp(start, 0.0, 100.0))
                                : std::nullopt;
  }

  void ApplyInitialValues(const Node& root) {
    for (const Node& head : root.children) {
      if (LocalName(head.name) != "head") {
        continue;
      }
      for (const Node& styling : head.children) {
        if (LocalName(styling.name) != "styling") {
          continue;
        }
        for (const Node& initial : styling.children) {
          if (LocalName(initial.name) == "initial") {
            ApplyInlineStyle(initial, &initial_);
          }
        }
      }
    }
  }

  [[nodiscard]] std::optional<double> PaddingPercent(
      const FontSizeSpec& length, bool vertical_side,
      const std::array<double, 2>& region_extent,
      double font_size_percent) const {
    const auto [region_width, region_height] = region_extent;
    double percent = 0.0;
    switch (length.unit) {
      case FontSizeUnit::kCell:
        percent =
            length.value * 100.0 / (vertical_side ? cell_rows_ : cell_columns_);
        break;
      case FontSizeUnit::kPercent:
        percent = length.value *
                  (vertical_side ? region_height : region_width) / 100.0;
        break;
      case FontSizeUnit::kPixel:
      case FontSizeUnit::kRootWidth:
      case FontSizeUnit::kRootHeight:
        return ResolveLength(RootLength(length), vertical_side);
      case FontSizeUnit::kEm:
        percent = length.value * font_size_percent;
        if (!vertical_side) {
          if (!pixel_extent_.has_value()) {
            return std::nullopt;
          }
          percent *= (*pixel_extent_)[1] / (*pixel_extent_)[0];
        }
        break;
    }
    return std::isfinite(percent) ? std::optional(percent) : std::nullopt;
  }

  absl::Status ResolveReferences(const Node& node, RunStyle* resolved) const {
    for (const std::string_view reference : StyleReferences(node)) {
      const auto found = index_.find(reference);
      if (found == index_.end()) {
        return Invalid("unknown TTML style reference");
      }
      MergeStyle(definitions_[found->second].style, resolved);
    }
    return absl::OkStatus();
  }

  struct Definition {
    const Node* node;
    std::vector<std::string_view> references;
    RunStyle style;
    int state;
  };

  absl::Status IndexDefinitions(const Node& root) {
    std::vector<std::pair<const Node*, bool>> nodes{{&root, false}};
    std::map<std::string_view, const Node*, std::less<>> ids;
    while (!nodes.empty()) {
      const auto [node, in_styling] = nodes.back();
      nodes.pop_back();
      const auto id = node->attributes.find("id");
      if (id != node->attributes.end() && !id->second.empty()) {
        if (!ids.emplace(id->second, node).second) {
          return Invalid("duplicate TTML identifier");
        }
        if (in_styling && LocalName(node->name) == "style") {
          index_.emplace(id->second, definitions_.size());
          definitions_.push_back({node, StyleReferences(*node), {}, 0});
        }
      }
      const bool child_in_styling =
          in_styling || LocalName(node->name) == "styling";
      for (const Node& child : node->children) {
        nodes.emplace_back(&child, child_in_styling);
      }
    }
    return absl::OkStatus();
  }

  absl::Status ResolveDefinitions() {
    struct Frame {
      std::size_t index;
      std::size_t next = 0;
    };
    for (std::size_t i = 0; i < definitions_.size(); ++i) {
      if (definitions_[i].state == 2) {
        continue;
      }
      definitions_[i].state = 1;
      std::vector<Frame> stack{{i}};
      while (!stack.empty()) {
        Frame& frame = stack.back();
        Definition& definition = definitions_[frame.index];
        if (frame.next == definition.references.size()) {
          ApplyInlineStyle(*definition.node, &definition.style);
          definition.state = 2;
          stack.pop_back();
          continue;
        }
        const auto found = index_.find(definition.references[frame.next]);
        if (found == index_.end()) {
          return Invalid("unknown TTML style reference");
        }
        Definition& referenced = definitions_[found->second];
        if (referenced.state == 1) {
          return Invalid("cyclic TTML style reference");
        }
        if (referenced.state == 0) {
          referenced.state = 1;
          stack.push_back({found->second});
        } else {
          MergeStyle(referenced.style, &definition.style);
          ++frame.next;
        }
      }
    }
    return absl::OkStatus();
  }

  std::map<std::string_view, std::size_t, std::less<>> index_;
  std::vector<Definition> definitions_;
  std::optional<std::array<double, 2>> pixel_extent_;
  RunStyle initial_;
  double cell_columns_ = kDefaultCellColumns;
  double cell_rows_ = kDefaultCellRows;
};

struct Region {
  RunStyle style;
  Timing timing;
  std::optional<std::array<double, 2>> extent;
  std::optional<std::array<double, 2>> origin;
  std::optional<std::array<double, 4>> padding;
};

using RegionMap = std::map<std::string_view, Region, std::less<>>;

std::optional<std::array<double, 4>> ResolveRegionPadding(
    const StyleResolver& styles, const Region& region) {
  if (!region.style.padding.has_value()) {
    return std::nullopt;
  }
  return styles.ResolvePadding(
      *region.style.padding,
      region.style.writing_mode.value_or(std::string_view()),
      region.extent.value_or(std::array{100.0, 100.0}),
      region.style.font_size.value_or(100.0 / styles.CellRows()));
}

void ResolveRegionGeometry(const StyleResolver& styles, Region* region) {
  if (region->style.extent.has_value()) {
    region->extent = styles.ResolvePercentages(*region->style.extent);
  }
  if (region->style.position.has_value()) {
    region->origin = styles.ResolvePosition(
        *region->style.position,
        region->extent.value_or(std::array{100.0, 100.0}));
  } else if (region->style.origin.has_value()) {
    region->origin = styles.ResolveOrigin(*region->style.origin);
  }
  region->padding = ResolveRegionPadding(styles, *region);
}

Region DefaultRegion(const StyleResolver& styles) {
  Region region{.style = styles.InitialRegionStyle(),
                .timing = {},
                .extent = std::nullopt,
                .origin = std::nullopt,
                .padding = std::nullopt};
  ResolveRegionGeometry(styles, &region);
  return region;
}

struct SelectedRegion {
  const Region* declared = nullptr;
  Region fallback;

  [[nodiscard]] const Region& Area() const {
    return declared != nullptr ? *declared : fallback;
  }
};

SelectedRegion SelectRegion(const StyleResolver& styles,
                            const RegionMap& regions, std::string_view id) {
  const auto found = regions.find(id);
  if (found != regions.end()) {
    return {.declared = &found->second, .fallback = {}};
  }
  return {.declared = nullptr, .fallback = DefaultRegion(styles)};
}

void ClipToRegion(const Timing& region, double* begin,
                  std::optional<double>* end) {
  *begin = std::max(*begin, region.begin);
  if (region.end.has_value() && (!end->has_value() || *region.end < **end)) {
    *end = region.end;
  }
}

std::optional<double> InheritedFontSize(const StyleResolver& styles,
                                        const RegionMap& regions,
                                        std::string_view region,
                                        const RunStyle& content_style) {
  if (content_style.font_size.has_value()) {
    return content_style.font_size;
  }
  const auto found = regions.find(region);
  return found == regions.end() ? styles.InitialFontSize()
                                : found->second.style.font_size;
}

void DropAnimatedOpacity(const Node& region, RunStyle* style) {
  const bool animated =
      std::ranges::any_of(region.children, [](const Node& child) {
        return LocalName(child.name) == "set" &&
               child.attributes.contains("opacity");
      });
  if (animated) {
    style->opacity.reset();
  }
}

absl::Status IndexRegions(const Node& root, const StyleResolver& styles,
                          const Timing& document_timing, RegionMap* regions) {
  std::vector<std::pair<const Node*, bool>> nodes{{&root, false}};
  while (!nodes.empty()) {
    const auto [node, in_layout] = nodes.back();
    nodes.pop_back();
    if (in_layout && LocalName(node->name) == "region") {
      const auto id = node->attributes.find("id");
      if (id != node->attributes.end() && !id->second.empty()) {
        Region resolved;
        absl::Status status = styles.ResolveRegion(*node, &resolved.style);
        if (!status.ok()) {
          return status;
        }
        ResolveRegionGeometry(styles, &resolved);
        DropAnimatedOpacity(*node, &resolved.style);
        if (!ResolveTiming(*node, document_timing, &resolved.timing)) {
          return Invalid("invalid TTML region timing expression");
        }
        regions->emplace(id->second, resolved);
      }
    }
    const bool child_in_layout = in_layout || LocalName(node->name) == "layout";
    for (const Node& child : node->children) {
      nodes.emplace_back(&child, child_in_layout);
    }
  }
  return absl::OkStatus();
}

bool IsVertical(std::string_view mode) {
  return mode == "tb" || mode == "tbrl" || mode == "tblr" || mode == "tb-rl" ||
         mode == "tb-lr";
}

bool IsVerticalGrowingRight(std::string_view mode) {
  return mode == "tblr" || mode == "tb-lr";
}

struct RegionScope {
  std::string_view target;
  std::string_view associated;
  bool filtered = false;

  [[nodiscard]] bool Keeps() const { return !filtered || associated == target; }

  [[nodiscard]] bool Enters() const { return associated.empty() || Keeps(); }

  [[nodiscard]] RegionScope Child(const Node& child) const {
    RegionScope scope = *this;
    if (const auto reference = child.attributes.find("region");
        reference != child.attributes.end() && !reference->second.empty()) {
      scope.associated = reference->second;
    }
    return scope;
  }
};

struct SpanRegions {
  std::vector<std::string_view> declared;
  std::set<std::string_view> seen;
  std::size_t elements = 0;
  bool foreign = false;
};

void FindSpanRegions(const Node& node, std::string_view paragraph_region,
                     const RegionMap& regions, SpanRegions* found) {
  for (const Node& child : node.children) {
    if (IsMetadata(child)) {
      continue;
    }
    ++found->elements;
    if (const auto reference = child.attributes.find("region");
        reference != child.attributes.end() && !reference->second.empty() &&
        reference->second != paragraph_region) {
      found->foreign = true;
      if (regions.contains(reference->second) &&
          found->seen.insert(reference->second).second) {
        found->declared.emplace_back(reference->second);
      }
    }
    FindSpanRegions(child, paragraph_region, regions, found);
  }
}

bool IsRubyContainer(const Node& node) {
  const std::string_view ruby = Attribute(node, "ruby");
  return ruby == "container" || ruby == "baseContainer" ||
         ruby == "textContainer";
}

bool IsContentText(const Node& node, std::string_view segment) {
  return !segment.empty() &&
         !(IsRubyContainer(node) && std::ranges::all_of(segment, IsXmlSpace));
}

void ShrinkRubyText(const Node& parent, const Node& child,
                    const RunStyle& resolved, double parent_size,
                    double cell_rows, player::StyledTextRun* style) {
  if (resolved.font_size.has_value()) {
    return;
  }
  const std::string_view ruby = Attribute(child, "ruby");
  const bool starts_ruby_text =
      ruby == "textContainer" ||
      (ruby == "text" && Attribute(parent, "ruby") != "textContainer");
  if (!starts_ruby_text) {
    return;
  }
  style->font_size =
      (parent_size > 0.0 ? parent_size : 100.0 / cell_rows) / 2.0;
}

void ApplyLanguage(const Node& node, player::StyledTextRun* style) {
  if (const auto language = node.attributes.find("lang");
      language != node.attributes.end()) {
    style->language = language->second;
  }
}

absl::Status CollectText(const Node& node, std::vector<TextFragment>* fragments,
                         const StyleResolver& styles, const RegionScope& scope,
                         player::StyledTextRun style, bool preserve,
                         bool ruby_text, bool hidden, double begin,
                         double end) {
  preserve = PreserveSpace(node, preserve);
  for (std::size_t index = 0; index < node.text_segments.size(); ++index) {
    if (fragments != nullptr && !node.sequential && scope.Keeps() &&
        IsContentText(node, node.text_segments[index])) {
      style.text = node.text_segments[index];
      fragments->push_back(
          {style, preserve, ruby_text, false, begin, end, hidden});
    }
    if (index == node.children.size()) {
      break;
    }
    const Node& child = node.children[index];
    const std::string_view name = LocalName(child.name);
    if (IsMetadata(child)) {
      continue;
    }
    RunStyle resolved;
    absl::Status status = styles.Resolve(child, &resolved);
    if (!status.ok()) {
      return status;
    }
    styles.ResolveFontSize(&resolved, style.font_size);
    player::StyledTextRun child_style = style;
    ApplyRunStyle(resolved, &child_style);
    ShrinkRubyText(node, child, resolved, style.font_size, styles.CellRows(),
                   &child_style);
    const RegionScope child_scope = scope.Child(child);
    if (name == "br") {
      if (fragments != nullptr && !node.sequential && child_scope.Keeps()) {
        child_style.text = "\n";
        fragments->push_back({std::move(child_style), true, ruby_text, true,
                              std::max(begin, child.begin),
                              std::min(end, child.end),
                              resolved.hidden.value_or(hidden)});
      }
      continue;
    }
    ApplyLanguage(child, &child_style);
    const bool omits_span = name == "span" && (resolved.display_none == true ||
                                               !child_scope.Enters());
    status =
        CollectText(child, omits_span ? nullptr : fragments, styles,
                    child_scope, std::move(child_style), preserve,
                    ruby_text || Attribute(child, "ruby") == "text",
                    resolved.hidden.value_or(hidden),
                    std::max(begin, child.begin), std::min(end, child.end));
    if (!status.ok()) {
      return status;
    }
  }
  return absl::OkStatus();
}

void AppendTextFragments(std::vector<TextFragment>* fragments,
                         player::TextCue* cue) {
  for (TextFragment& fragment : *fragments) {
    if (!fragment.run.text.empty() &&
        (!fragment.hidden || fragment.line_break)) {
      if (fragment.ruby_text) {
        cue->ruby_annotation += fragment.run.text;
      }
      if (fragment.run.font_size > 0.0) {
        cue->font_size_basis_height = kFontSizeBasisHeight;
      }
      cue->runs.push_back(std::move(fragment.run));
    }
  }
}

void NormalizeText(std::vector<TextFragment>* fragments, player::TextCue* cue) {
  std::optional<std::size_t> pending_space;
  bool previous_space = false;
  bool line_start = true;
  for (std::size_t index = 0; index < fragments->size(); ++index) {
    TextFragment& fragment = (*fragments)[index];
    const std::string input = std::move(fragment.run.text);
    fragment.run.text.clear();
    for (const char character : input) {
      if (!fragment.preserve && IsXmlSpace(character)) {
        if (!line_start && !previous_space) {
          pending_space = index;
        }
        previous_space = true;
        continue;
      }
      if (fragment.line_break || (fragment.preserve && character == '\n')) {
        pending_space.reset();
        fragment.run.text.push_back(character);
        line_start = true;
        previous_space = true;
        continue;
      }
      if (pending_space.has_value()) {
        (*fragments)[*pending_space].run.text.push_back(' ');
        pending_space.reset();
      }
      fragment.run.text.push_back(character);
      line_start = false;
      previous_space = IsXmlSpace(character);
    }
  }
  AppendTextFragments(fragments, cue);
}

void ApplyCueOrigin(const std::optional<std::array<double, 2>>& origin,
                    player::TextCue* cue) {
  if (!origin.has_value()) {
    return;
  }
  const auto [x, y] = *origin;
  cue->position = cue->vertical ? y : x;
  cue->line = cue->vertical ? x : y;
  cue->position_alignment = "line-left";
  cue->line_alignment = "start";
  cue->snap_to_lines = false;
}

double BlockShare(std::string_view align) {
  if (align == "after") {
    return 1.0;
  }
  return align == "center" ? 0.5 : 0.0;
}

std::string BlockAnchor(std::string_view align) {
  if (align == "after") {
    return "end";
  }
  return align == "center" ? "center" : "start";
}

bool HasPadding(const std::optional<std::array<double, 4>>& padding) {
  return padding.has_value() &&
         std::ranges::any_of(*padding, [](double side) { return side > 0.0; });
}

void ApplyRegionBox(const std::optional<std::array<double, 2>>& origin,
                    const std::optional<std::string_view>& display_align,
                    const std::array<double, 2>& extent,
                    const std::optional<std::array<double, 4>>& padding,
                    player::TextCue* cue) {
  const std::string_view align = display_align.value_or("before");
  const bool padded = HasPadding(padding);
  if (cue->vertical || (align == "before" && !padded)) {
    return;
  }
  const std::array<double, 2> start =
      origin.value_or(std::array<double, 2>{0.0, 0.0});
  const std::array<double, 4> inset =
      padding.value_or(std::array<double, 4>{0.0, 0.0, 0.0, 0.0});
  const double share = BlockShare(align);
  const double content_height = std::max(0.0, extent[1] - inset[0] - inset[2]);
  cue->position = std::min(start[0] + inset[1], 100.0);
  cue->line = std::min(start[1] + inset[0] + (content_height * share), 100.0);
  if (padded) {
    cue->size = std::max(0.0, extent[0] - inset[1] - inset[3]);
  }
  cue->position_alignment = "line-left";
  cue->line_alignment = BlockAnchor(align);
  cue->snap_to_lines = false;
}

bool CarriesContent(const TextFragment& fragment) {
  if (fragment.line_break) {
    return false;
  }
  if (fragment.preserve) {
    return !fragment.run.text.empty();
  }
  return !std::ranges::all_of(fragment.run.text, IsXmlSpace);
}

constexpr std::size_t kMaxSliceWork = 400000;
constexpr std::size_t kMaxRunsPerNode = 4;

struct EmitState {
  std::size_t next_id = 0;
  std::size_t emitted_runs = 0;
  std::size_t bitmap_bytes = 0;
  std::map<std::string, const Node*, std::less<>> embedded_images;
  std::map<std::string, std::optional<PngImage>, std::less<>> decoded_images;
  std::vector<const Node*> ancestors;
};

void IndexEmbeddedImages(const Node& root, EmitState* state) {
  std::vector<std::pair<const Node*, bool>> nodes{{&root, false}};
  while (!nodes.empty()) {
    const auto [node, in_metadata] = nodes.back();
    nodes.pop_back();
    if (in_metadata && LocalName(node->name) == "image") {
      const std::string_view id = Attribute(*node, "id");
      if (!id.empty()) {
        state->embedded_images.emplace(id, node);
      }
    }
    const bool child_in_metadata = LocalName(node->name) == "metadata";
    for (const Node& child : node->children) {
      nodes.emplace_back(&child, child_in_metadata);
    }
  }
}

std::optional<PngImage> DecodeEmbeddedImage(const Node& node,
                                            PngDecoder decoder) {
  if (!absl::EqualsIgnoreCase(Attribute(node, "imageType"), "png")) {
    return std::nullopt;
  }
  const std::string_view encoding = Attribute(node, "encoding");
  if (!encoding.empty() && !absl::EqualsIgnoreCase(encoding, "base64")) {
    return std::nullopt;
  }
  std::string bytes;
  if (!absl::Base64Unescape(node.text_segments.front(), &bytes)) {
    return std::nullopt;
  }
  auto image = decoder(std::span(
      reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
  return image.ok() ? std::optional<PngImage>(std::move(*image)) : std::nullopt;
}

const PngImage* ResolveImage(std::string_view reference,
                             const TtmlParserOptions& options,
                             EmitState* state) {
  const auto cached = state->decoded_images.find(reference);
  if (cached != state->decoded_images.end()) {
    return cached->second.has_value() ? &*cached->second : nullptr;
  }
  std::optional<PngImage> decoded;
  const PngDecoder decoder = options.png_decoder != nullptr
                                 ? options.png_decoder
                                 : DefaultPngDecoder();
  if (decoder != nullptr && reference.starts_with('#')) {
    const auto embedded = state->embedded_images.find(reference.substr(1));
    if (embedded != state->embedded_images.end()) {
      decoded = DecodeEmbeddedImage(*embedded->second, decoder);
    }
  } else if (const auto external = options.images.find(reference);
             decoder != nullptr && external != options.images.end()) {
    auto image = decoder(std::span(
        reinterpret_cast<const std::uint8_t*>(external->second.data()),
        external->second.size()));
    if (image.ok()) {
      decoded = std::move(*image);
    }
  }
  const auto inserted =
      state->decoded_images.emplace(std::string(reference), std::move(decoded));
  return inserted.first->second.has_value() ? &*inserted.first->second
                                            : nullptr;
}

std::vector<double> SliceBoundaries(const std::vector<TextFragment>& fragments,
                                    double begin, double end) {
  std::vector<double> boundaries{begin, end};
  for (const TextFragment& fragment : fragments) {
    for (const double time : {fragment.begin, fragment.end}) {
      if (time > begin && time < end) {
        boundaries.push_back(time);
      }
    }
  }
  std::ranges::sort(boundaries);
  boundaries.erase(std::ranges::unique(boundaries).begin(), boundaries.end());
  return boundaries;
}

std::optional<double> ContentEnd(const std::vector<TextFragment>& fragments) {
  double content_end = -kIndefinite;
  for (const TextFragment& fragment : fragments) {
    if (CarriesContent(fragment)) {
      content_end = std::max(content_end, fragment.end);
    }
  }
  if (!std::isfinite(content_end)) {
    return std::nullopt;
  }
  return content_end;
}

struct Interval {
  double begin;
  double end;
};

bool SliceHolds(const TextFragment& fragment, double begin, double end) {
  return fragment.begin <= begin && end <= fragment.end;
}

absl::Status EmitSlices(const std::vector<TextFragment>& fragments,
                        const player::TextCue& cue, Interval interval,
                        TtmlDocument* document,
                        const TtmlParserOptions& options, EmitState* state) {
  const std::vector<double> boundaries =
      SliceBoundaries(fragments, interval.begin, interval.end);
  if (boundaries.size() > 2 &&
      (boundaries.size() - 1) * fragments.size() > kMaxSliceWork) {
    return Invalid("TTML paragraph timing is too complex");
  }
  for (std::size_t slice = 0; slice + 1 < boundaries.size(); ++slice) {
    std::vector<TextFragment> active;
    for (const TextFragment& fragment : fragments) {
      if (SliceHolds(fragment, boundaries[slice], boundaries[slice + 1])) {
        active.push_back(fragment);
      }
    }
    player::TextCue slice_cue = cue;
    NormalizeText(&active, &slice_cue);
    if (slice_cue.runs.empty()) {
      continue;
    }
    state->emitted_runs += slice_cue.runs.size();
    if (state->emitted_runs > options.max_nodes * kMaxRunsPerNode) {
      return Invalid("TTML text run limit exceeded");
    }
    if (document->text_cues.size() >= options.max_cues) {
      return Invalid("TTML cue count limit exceeded");
    }
    slice_cue.id = ++state->next_id;
    slice_cue.start_time = boundaries[slice] + options.sample_time_offset;
    slice_cue.end_time = boundaries[slice + 1] + options.sample_time_offset;
    if (!std::isfinite(slice_cue.start_time) ||
        !std::isfinite(slice_cue.end_time)) {
      return Invalid("invalid TTML timing expression");
    }
    document->text_cues.push_back(std::move(slice_cue));
  }
  return absl::OkStatus();
}

player::TextCue MakeCue(const std::string& region, const RunStyle& layout,
                        const std::array<double, 2>& extent,
                        bool region_writes_right_to_left,
                        const std::optional<std::array<double, 2>>& origin,
                        const std::optional<std::string_view>& display_align,
                        const std::optional<std::array<double, 4>>& padding) {
  player::TextCue cue;
  cue.region = region;
  cue.right_to_left =
      layout.right_to_left.value_or(region_writes_right_to_left);
  if (layout.writing_mode.has_value()) {
    cue.vertical = IsVertical(*layout.writing_mode);
    cue.vertical_growing_right = IsVerticalGrowingRight(*layout.writing_mode);
  }
  cue.size = cue.vertical ? extent[1] : extent[0];
  cue.size_is_region_extent = true;
  cue.alignment =
      LogicalTextAlign(layout.text_align.value_or("start"), cue.right_to_left);
  cue.position_alignment = "center";
  cue.shear_percent = layout.shear_percent.value_or(0.0);
  ApplyCueOrigin(origin, &cue);
  ApplyRegionBox(origin, display_align, extent, padding, &cue);
  if (!cue.vertical && layout.text_align.has_value() &&
      cue.alignment != "center" && cue.position_alignment == "center") {
    cue.position = 0;
    cue.position_alignment = "line-left";
  }
  return cue;
}

struct RegionPaint {
  std::optional<std::array<double, 4>> box;
  std::optional<std::uint32_t> background;
};

void ApplyRegionPaint(const RegionPaint& paint, player::TextCue* cue) {
  if (paint.box.has_value()) {
    cue->has_region_box = true;
    cue->region_x_percent = (*paint.box)[0];
    cue->region_y_percent = (*paint.box)[1];
    cue->region_width_percent = (*paint.box)[2];
    cue->region_height_percent = (*paint.box)[3];
  }
  if (paint.background.has_value()) {
    cue->has_region_background = true;
    cue->region_background_argb = *paint.background;
  }
}

void ApplyLineHeight(const StyleResolver& styles,
                     const std::optional<FontSizeSpec>& spec,
                     double font_size_percent, player::TextCue* cue) {
  if (!spec.has_value()) {
    return;
  }
  cue->line_height = styles.ResolveLineHeight(*spec, font_size_percent);
  if (cue->line_height > 0.0) {
    cue->font_size_basis_height = kFontSizeBasisHeight;
  }
}

struct ParagraphWindow {
  double begin;
  double sample_time_offset;
  bool clipped;

  [[nodiscard]] bool Skips(double end) const { return begin >= end && clipped; }

  [[nodiscard]] bool IsFinite(double end) const {
    return std::isfinite(begin + sample_time_offset) &&
           std::isfinite(end + sample_time_offset);
  }
};

std::uint32_t ScaleAlpha(std::uint32_t argb, double opacity) {
  constexpr std::uint32_t kAlphaShift = 24;
  constexpr std::uint32_t kColourMask = 0x00FFFFFFU;
  const double alpha = static_cast<double>(argb >> kAlphaShift) * opacity;
  return (static_cast<std::uint32_t>(std::lround(alpha)) << kAlphaShift) |
         (argb & kColourMask);
}

void ApplyRegionOpacity(double opacity, std::vector<TextFragment>* fragments) {
  constexpr std::uint32_t kOpaqueWhite = 0xFFFFFFFFU;
  if (opacity >= 1.0) {
    return;
  }
  for (TextFragment& fragment : *fragments) {
    if (fragment.line_break) {
      continue;
    }
    player::StyledTextRun& run = fragment.run;
    run.foreground_argb = ScaleAlpha(
        run.has_foreground_color ? run.foreground_argb : kOpaqueWhite, opacity);
    run.has_foreground_color = true;
    if (run.emphasis.has_color) {
      run.emphasis.color_argb = ScaleAlpha(run.emphasis.color_argb, opacity);
    }
    if (run.has_background_color) {
      run.background_argb = ScaleAlpha(run.background_argb, opacity);
    }
  }
}

RegionPaint ResolveRegionPaint(const Region& region, bool declared) {
  if (!declared && !region.style.background.has_value()) {
    return {};
  }
  RegionPaint paint;
  const std::array<double, 2> extent =
      region.extent.value_or(std::array{100.0, 100.0});
  const std::array<double, 2> origin =
      region.origin.value_or(std::array<double, 2>{0.0, 0.0});
  paint.box =
      std::array{origin[0], origin[1], std::min(extent[0], 100.0 - origin[0]),
                 std::min(extent[1], 100.0 - origin[1])};
  if (region.style.background.has_value() && region.style.hidden != true) {
    const std::uint32_t colour = ScaleAlpha(*region.style.background,
                                            region.style.opacity.value_or(1.0));
    if ((colour >> 24U) != 0U) {
      paint.background = colour;
    }
  }
  return paint;
}

absl::Status CheckHiddenParagraph(const Node& node,
                                  const ParagraphWindow& window,
                                  const std::optional<double>& end,
                                  const StyleResolver& styles,
                                  const RegionScope& scope,
                                  player::StyledTextRun style, bool preserve,
                                  bool hidden) {
  if (!scope.filtered) {
    if (!end.has_value()) {
      return Invalid("TTML paragraph has no resolved end time");
    }
    if (window.Skips(*end)) {
      return absl::OkStatus();
    }
    if (!window.IsFinite(*end)) {
      return Invalid("invalid TTML timing expression");
    }
  }
  return CollectText(node, nullptr, styles, scope, std::move(style), preserve,
                     false, hidden, node.begin, node.end);
}

absl::Status EmitParagraph(const Node& node, const Timing& timing,
                           TtmlDocument* document,
                           const TtmlParserOptions& options,
                           const StyleResolver& styles, EmitState* state,
                           const RegionScope& scope,
                           const std::string& language, bool preserve,
                           const RunStyle& content_style,
                           const std::optional<std::string_view>& origin,
                           const RegionMap& regions, bool visible) {
  if (timing.end.has_value() && *timing.end < timing.begin) {
    return absl::OkStatus();
  }
  double begin = timing.begin;
  auto end = timing.end.has_value() ? timing.end : options.implicit_end;
  const SelectedRegion selected = SelectRegion(styles, regions, scope.target);
  const Region& area = selected.Area();
  RunStyle layout = area.style;
  const std::array extent = area.extent.value_or(std::array{100.0, 100.0});
  const RegionPaint region_paint =
      ResolveRegionPaint(area, selected.declared != nullptr);
  if (selected.declared != nullptr) {
    ClipToRegion(area.timing, &begin, &end);
  }
  const double region_opacity = layout.opacity.value_or(1.0);
  const bool region_hidden = layout.display_none == true;
  const bool region_writes_right_to_left =
      layout.writing_mode == "rltb" || layout.writing_mode == "rl";
  const bool vertical =
      layout.writing_mode.has_value() && IsVertical(*layout.writing_mode);
  const bool region_authors_no_origin =
      selected.declared != nullptr && !origin.has_value() &&
      !area.style.origin.has_value() && !area.style.position.has_value();
  std::optional<std::array<double, 2>> cue_origin = area.origin;
  if (origin.has_value()) {
    cue_origin = styles.ResolveOrigin(*origin);
  } else if (region_authors_no_origin && !vertical) {
    cue_origin = std::array{0.0, 0.0};
  }
  layout.background.reset();
  const auto display_align = layout.display_align;
  MergeStyle(content_style, &layout);
  const bool hidden = layout.hidden == true;
  player::StyledTextRun style;
  ApplyRunStyle(layout, &style);
  const bool shown = visible && !region_hidden;
  const ParagraphWindow window{
      .begin = begin,
      .sample_time_offset = options.sample_time_offset,
      .clipped = selected.declared != nullptr || !timing.end.has_value()};
  if (!shown) {
    return CheckHiddenParagraph(node, window, end, styles, scope,
                                std::move(style), preserve, hidden);
  }
  player::TextCue cue = MakeCue(std::string(scope.target), layout, extent,
                                region_writes_right_to_left, cue_origin,
                                display_align, area.padding);
  ApplyRegionPaint(region_paint, &cue);
  ApplyLineHeight(styles, layout.line_height_spec, style.font_size, &cue);
  style.language = language;
  std::vector<TextFragment> fragments;
  absl::Status status =
      CollectText(node, &fragments, styles, scope, std::move(style), preserve,
                  false, hidden, node.begin, node.end);
  if (!status.ok()) {
    return status;
  }
  ApplyRegionOpacity(region_opacity, &fragments);
  if (!end.has_value()) {
    if (scope.filtered && std::ranges::none_of(fragments, CarriesContent)) {
      return absl::OkStatus();
    }
    end = ContentEnd(fragments);
    if (!end.has_value()) {
      return Invalid("TTML paragraph has no resolved end time");
    }
  }
  if (window.Skips(*end)) {
    return absl::OkStatus();
  }
  if (!window.IsFinite(*end)) {
    return Invalid("invalid TTML timing expression");
  }
  return EmitSlices(fragments, cue, {.begin = begin, .end = *end}, document,
                    options, state);
}

absl::Status EmitImage(const Node& node, const Timing& timing,
                       TtmlDocument* document, const TtmlParserOptions& options,
                       const StyleResolver& styles, EmitState* state,
                       const std::string& region,
                       const std::optional<std::string_view>& origin,
                       const RegionMap& regions) {
  const bool element = LocalName(node.name) == "image";
  const std::string_view reference =
      Attribute(node, element ? "src" : "backgroundImage");
  if (reference.empty() ||
      (timing.end.has_value() && *timing.end < timing.begin)) {
    return absl::OkStatus();
  }
  double begin = timing.begin;
  auto end = timing.end.has_value() ? timing.end : options.implicit_end;
  const SelectedRegion selected = SelectRegion(styles, regions, region);
  const Region& area = selected.Area();
  if (area.style.display_none == true) {
    return absl::OkStatus();
  }
  const std::array extent = area.extent.value_or(std::array{100.0, 100.0});
  if (selected.declared != nullptr) {
    ClipToRegion(area.timing, &begin, &end);
  }
  if (!end.has_value()) {
    return Invalid("TTML image has no resolved end time");
  }
  const ParagraphWindow window{
      .begin = begin,
      .sample_time_offset = options.sample_time_offset,
      .clipped = selected.declared != nullptr || !timing.end.has_value()};
  if (window.Skips(*end)) {
    return absl::OkStatus();
  }
  if (!window.IsFinite(*end)) {
    return Invalid("invalid TTML timing expression");
  }
  if (begin >= *end) {
    return absl::OkStatus();
  }
  const std::string_view type =
      element ? Attribute(node, "type") : std::string_view();
  const PngImage* image =
      type.empty() || absl::EqualsIgnoreCase(type, "image/png")
          ? ResolveImage(reference, options, state)
          : nullptr;
  if (image == nullptr) {
    document->undecodable_image = true;
    return absl::OkStatus();
  }
  if (document->text_cues.size() + document->bitmap_cues.size() >=
      options.max_cues) {
    return Invalid("TTML cue count limit exceeded");
  }
  if (image->rgba.size() > options.max_bitmap_bytes - state->bitmap_bytes) {
    return Invalid("TTML bitmap byte limit exceeded");
  }
  state->bitmap_bytes += image->rgba.size();
  player::BitmapCue cue;
  cue.id = ++state->next_id;
  cue.start_time = begin + options.sample_time_offset;
  cue.end_time = *end + options.sample_time_offset;
  cue.rgba = image->rgba;
  cue.width = image->width;
  cue.height = image->height;
  cue.has_region = true;
  const auto cue_origin =
      origin.has_value() ? styles.ResolveOrigin(*origin) : area.origin;
  if (cue_origin.has_value()) {
    cue.region_x_percent = (*cue_origin)[0];
    cue.region_y_percent = (*cue_origin)[1];
  }
  cue.region_width_percent = std::min(extent[0], 100.0 - cue.region_x_percent);
  cue.region_height_percent = std::min(extent[1], 100.0 - cue.region_y_percent);
  document->bitmap_cues.push_back(std::move(cue));
  return absl::OkStatus();
}

bool HidesContent(std::string_view name, const RunStyle& style) {
  return style.display_none == true && IsContentElement(name);
}

bool CarriesImage(const Node& node, std::string_view name,
                  const RunStyle& style) {
  return name == "div" ||
         (name == "image" && node.timed && style.display_none != true);
}

absl::Status InheritStyle(const Node& node, const StyleResolver& styles,
                          const RegionMap& regions, std::string_view region,
                          RunStyle* content_style, RunStyle* resolved) {
  absl::Status status = styles.Resolve(node, resolved);
  if (!status.ok()) {
    return status;
  }
  styles.ResolveFontSize(
      resolved,
      InheritedFontSize(styles, regions, region, *content_style).value_or(0.0));
  const auto backdrop = content_style->background;
  MergeStyle(*resolved, content_style);
  content_style->background =
      CompositeBackground(resolved->background, backdrop);
  return absl::OkStatus();
}

absl::Status EmitByRegion(const Node& node, const Timing& timing,
                          TtmlDocument* document,
                          const TtmlParserOptions& options,
                          const StyleResolver& styles, EmitState* state,
                          const std::string& region,
                          const std::string& language, bool preserve,
                          const RunStyle& content_style,
                          const std::optional<std::string_view>& origin,
                          const RegionMap& regions, bool visible) {
  SpanRegions spans;
  FindSpanRegions(node, region, regions, &spans);
  if (!spans.foreign) {
    return EmitParagraph(node, timing, document, options, styles, state,
                         {.target = region, .associated = region}, language,
                         preserve, content_style, origin, regions, visible);
  }
  std::vector<std::string_view> targets = std::move(spans.declared);
  if (!region.empty() || regions.empty()) {
    targets.assign(1, region);
  }
  if (targets.empty()) {
    return CollectText(node, nullptr, styles, {}, {}, preserve, false, false,
                       node.begin, node.end);
  }
  if (targets.size() * (spans.elements + state->ancestors.size() + 1) >
      kMaxSliceWork) {
    return Invalid("TTML paragraph regions are too complex");
  }
  for (const std::string_view target : targets) {
    RunStyle inherited;
    RunStyle own;
    for (const Node* ancestor : state->ancestors) {
      RunStyle resolved;
      absl::Status status = InheritStyle(*ancestor, styles, regions, target,
                                         &inherited, &resolved);
      if (!status.ok()) {
        return status;
      }
    }
    absl::Status status =
        InheritStyle(node, styles, regions, target, &inherited, &own);
    if (status.ok()) {
      status = EmitParagraph(
          node, timing, document, options, styles, state,
          {.target = target, .associated = region, .filtered = true}, language,
          preserve, inherited, own.origin, regions, visible);
    }
    if (!status.ok()) {
      return status;
    }
  }
  return absl::OkStatus();
}

absl::Status Walk(const Node& node, const Timing& parent,
                  TtmlDocument* document, const TtmlParserOptions& options,
                  const StyleResolver& styles, EmitState* state,
                  std::string region, std::string language, bool preserve,
                  const RunStyle& content_style, const RegionMap& regions,
                  bool visible) {
  if (IsMetadata(node)) {
    return absl::OkStatus();
  }
  Timing timing = parent;
  const std::string_view name = LocalName(node.name);
  if (node.timed) {
    if (name == "p" && node.end < node.begin) {
      return Invalid("TTML paragraph ends before it begins");
    }
    timing.begin = node.begin;
    timing.end = std::isfinite(node.end) ? std::optional<double>(node.end)
                                         : std::nullopt;
    if (parent.end.has_value() &&
        (!timing.end.has_value() || *timing.end > *parent.end)) {
      timing.end = parent.end;
    }
  }
  if (name == "region") {
    region = Attribute(node, "id");
  } else if (const auto region_attr = node.attributes.find("region");
             region_attr != node.attributes.end()) {
    region = region_attr->second;
  }
  if (const auto language_attr = node.attributes.find("lang");
      language_attr != node.attributes.end()) {
    language = language_attr->second;
  }
  preserve = PreserveSpace(node, preserve);
  RunStyle resolved;
  RunStyle inherited = content_style;
  absl::Status style_status =
      InheritStyle(node, styles, regions, region, &inherited, &resolved);
  if (!style_status.ok()) {
    return style_status;
  }
  visible = visible && !HidesContent(name, resolved);
  if (name == "p") {
    return EmitByRegion(node, timing, document, options, styles, state, region,
                        language, preserve, inherited, resolved.origin, regions,
                        visible);
  }
  if (visible && CarriesImage(node, name, resolved)) {
    absl::Status status = EmitImage(node, timing, document, options, styles,
                                    state, region, resolved.origin, regions);
    if (!status.ok()) {
      return status;
    }
  }
  state->ancestors.push_back(&node);
  for (const Node& child : node.children) {
    absl::Status status =
        Walk(child, timing, document, options, styles, state, region, language,
             preserve, inherited, regions, visible);
    if (!status.ok()) {
      return status;
    }
  }
  state->ancestors.pop_back();
  return absl::OkStatus();
}

}

absl::StatusOr<TtmlDocument> ParseTtml(std::string_view document,
                                       const TtmlParserOptions& options) {
  if (document.size() > options.max_document_bytes) {
    return Invalid("TTML document byte limit exceeded");
  }
  if (!std::isfinite(options.sample_time_offset) ||
      options.sample_time_offset < 0.0 || options.max_depth == 0 ||
      options.max_nodes == 0 || options.max_cues == 0) {
    return Invalid("invalid TTML parser limits");
  }
  if (options.implicit_end.has_value() &&
      (!std::isfinite(*options.implicit_end) || *options.implicit_end < 0.0)) {
    return Invalid("invalid TTML implicit end time");
  }
  XmlReader reader(document, options.max_depth, options.max_nodes);
  auto root = reader.Parse();
  if (!root.ok()) {
    return root.status();
  }
  if (LocalName(root->name) != "tt") {
    return Invalid("root element is not TTML");
  }
  const auto timing = ParseTimingParameters(*root);
  if (!timing.ok()) {
    return timing.status();
  }
  const std::string_view time_base = Attribute(*root, "timeBase");
  if (!time_base.empty() && time_base != "media" && time_base != "clock") {
    return Invalid("unsupported TTML time base");
  }
  TtmlDocument result;
  StyleResolver styles;
  absl::Status status = styles.Initialize(*root);
  if (!status.ok()) {
    return status;
  }
  for (Node& child : root->children) {
    if (LocalName(child.name) == "body") {
      status = ResolveContainment(&child, *timing, 0.0, false);
      if (!status.ok()) {
        return status;
      }
    }
  }
  RegionMap regions;
  status = IndexRegions(*root, styles, *timing, &regions);
  if (!status.ok()) {
    return status;
  }
  EmitState state;
  IndexEmbeddedImages(*root, &state);
  status = Walk(*root, *timing, &result, options, styles, &state, {}, {}, false,
                {}, regions, true);
  if (!status.ok()) {
    return status;
  }
  if (const auto aspect = RootAspectRatio(*root); aspect.has_value()) {
    for (player::BitmapCue& cue : result.bitmap_cues) {
      cue.root_aspect_ratio = *aspect;
    }
  }
  return result;
}

}
