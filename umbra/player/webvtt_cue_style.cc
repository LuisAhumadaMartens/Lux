#include "umbra/player/webvtt_cue_style.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/player/text_track.h"
#include "umbra/player/webvtt_parser.h"

namespace umbra::player {
namespace {

using Rule = WebVttCueStyleSheet::Rule;
using Declarations = WebVttCueStyleSheet::Declarations;
using Tag = WebVttCueStyleSheet::Tag;

constexpr std::string_view kCueSelector = "::cue";
constexpr std::string_view kWhitespace = " \t\n\f";
constexpr int kClassSpecificity = 10;
constexpr int kTagSpecificity = 1;
constexpr std::size_t kMaximumRules = 4096;
constexpr std::uint32_t kOpaque = 0xFF000000U;
constexpr int kByteMaximum = 255;
constexpr int kBoldWeight = 600;

std::string_view Trim(std::string_view text) {
  const std::size_t begin = text.find_first_not_of(kWhitespace);
  if (begin == std::string_view::npos) {
    return {};
  }
  const std::size_t end = text.find_last_not_of(kWhitespace);
  return text.substr(begin, end - begin + 1);
}

std::string Lower(std::string_view text) {
  std::string lower(text);
  for (char& c : lower) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return lower;
}

std::string StripComments(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  std::size_t position = 0;
  while (position < text.size()) {
    if (text.substr(position, 2) == "/*") {
      const std::size_t close = text.find("*/", position + 2);
      if (close == std::string_view::npos) {
        break;
      }
      out.push_back(' ');
      position = close + 2;
      continue;
    }
    out.push_back(text[position]);
    ++position;
  }
  return out;
}

std::vector<std::string_view> SplitTopLevel(std::string_view text,
                                            char separator) {
  std::vector<std::string_view> parts;
  std::size_t begin = 0;
  int depth = 0;
  char quote = '\0';
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (quote != '\0') {
      if (c == quote) {
        quote = '\0';
      }
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '(' || c == '[') {
      ++depth;
    } else if (c == ')' || c == ']') {
      depth = std::max(0, depth - 1);
    } else if (c == separator && depth == 0) {
      parts.push_back(text.substr(begin, i - begin));
      begin = i + 1;
    }
  }
  parts.push_back(text.substr(begin));
  return parts;
}

bool IsIdentifierCharacter(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '-' || c == '_' ||
         static_cast<unsigned char>(c) >= 0x80;
}

std::string_view ReadIdentifier(std::string_view text, std::size_t* position) {
  const std::size_t begin = *position;
  while (*position < text.size() && IsIdentifierCharacter(text[*position])) {
    ++*position;
  }
  return text.substr(begin, *position - begin);
}

std::optional<Tag> TagOf(std::string_view type) {
  if (type.empty()) {
    return Tag::kAny;
  }
  if (type == "b") {
    return Tag::kBold;
  }
  if (type == "i") {
    return Tag::kItalic;
  }
  if (type == "u") {
    return Tag::kUnderline;
  }
  if (type == "c") {
    return Tag::kClass;
  }
  if (type == "v") {
    return Tag::kVoice;
  }
  if (type == "lang") {
    return Tag::kLanguage;
  }
  return std::nullopt;
}

std::optional<std::pair<std::string, std::string>> ParseAttribute(
    std::string_view text, std::size_t* position) {
  const std::size_t close = text.find(']', *position);
  if (close == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view body =
      text.substr(*position + 1, close - *position - 1);
  *position = close + 1;
  const std::size_t equals = body.find('=');
  if (equals == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view name = Trim(body.substr(0, equals));
  std::string_view value = Trim(body.substr(equals + 1));
  if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') &&
      value.back() == value.front()) {
    value = value.substr(1, value.size() - 2);
  } else if (!value.empty() &&
             (value.front() == '"' || value.front() == '\'')) {
    return std::nullopt;
  }
  return std::pair<std::string, std::string>(Lower(name), std::string(value));
}

bool ParseCompound(std::string_view text, Rule* rule) {
  text = Trim(text);
  std::size_t position = 0;
  const std::optional<Tag> tag = TagOf(ReadIdentifier(text, &position));
  if (!tag.has_value()) {
    return false;
  }
  rule->tag = *tag;
  if (*tag != Tag::kAny) {
    rule->specificity += kTagSpecificity;
  }
  while (position < text.size()) {
    if (text[position] == '.') {
      ++position;
      const std::string_view name = ReadIdentifier(text, &position);
      if (name.empty()) {
        return false;
      }
      rule->classes.emplace_back(name);
      rule->specificity += kClassSpecificity;
    } else if (text[position] == '[') {
      const auto attribute = ParseAttribute(text, &position);
      if (!attribute.has_value()) {
        return false;
      }
      if (attribute->first == "voice") {
        rule->voice = attribute->second;
      } else if (attribute->first == "lang") {
        rule->language = attribute->second;
      } else {
        return false;
      }
      rule->specificity += kClassSpecificity;
    } else {
      return false;
    }
  }
  return true;
}

std::optional<int> ParseInteger(std::string_view text) {
  text = Trim(text);
  if (text.empty() || text.size() > 6) {
    return std::nullopt;
  }
  int value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') {
      return std::nullopt;
    }
    value = (value * 10) + (c - '0');
  }
  return value;
}

std::optional<double> ParseFraction(std::string_view text) {
  text = Trim(text);
  const std::size_t point = text.find('.');
  const std::string_view whole = text.substr(0, point);
  const std::optional<int> integer =
      whole.empty() ? std::optional<int>(0) : ParseInteger(whole);
  if (!integer.has_value()) {
    return std::nullopt;
  }
  double value = *integer;
  if (point != std::string_view::npos) {
    double scale = 0.1;
    for (const char c : text.substr(point + 1)) {
      if (c < '0' || c > '9') {
        return std::nullopt;
      }
      value += (c - '0') * scale;
      scale /= 10;
    }
  }
  return value;
}

int ScaleToByte(double fraction) {
  return static_cast<int>(std::lround(fraction * kByteMaximum));
}

std::optional<int> ParseChannel(std::string_view text) {
  text = Trim(text);
  if (!text.empty() && text.back() == '%') {
    const std::optional<double> percent =
        ParseFraction(text.substr(0, text.size() - 1));
    if (!percent.has_value()) {
      return std::nullopt;
    }
    return ScaleToByte(std::clamp(*percent, 0.0, 100.0) / 100.0);
  }
  const std::optional<int> value = ParseInteger(text);
  if (!value.has_value()) {
    return std::nullopt;
  }
  return std::min(*value, kByteMaximum);
}

std::uint32_t Pack(int alpha, int red, int green, int blue) {
  return (static_cast<std::uint32_t>(alpha) << 24) |
         (static_cast<std::uint32_t>(red) << 16) |
         (static_cast<std::uint32_t>(green) << 8) |
         static_cast<std::uint32_t>(blue);
}

std::optional<int> HexDigit(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  return std::nullopt;
}

std::optional<std::uint32_t> ParseHexColour(std::string_view digits) {
  constexpr int kNibble = 16;
  std::vector<int> values;
  for (const char c : digits) {
    const std::optional<int> value = HexDigit(c);
    if (!value.has_value()) {
      return std::nullopt;
    }
    values.push_back(*value);
  }
  if (values.size() == 3 || values.size() == 4) {
    const int alpha =
        values.size() == 4 ? values[3] * (kNibble + 1) : kByteMaximum;
    return Pack(alpha, values[0] * (kNibble + 1), values[1] * (kNibble + 1),
                values[2] * (kNibble + 1));
  }
  if (values.size() == 6 || values.size() == 8) {
    const int alpha =
        values.size() == 8 ? (values[6] * kNibble) + values[7] : kByteMaximum;
    return Pack(alpha, (values[0] * kNibble) + values[1],
                (values[2] * kNibble) + values[3],
                (values[4] * kNibble) + values[5]);
  }
  return std::nullopt;
}

std::optional<std::uint32_t> ParseFunctionColour(std::string_view text) {
  const std::size_t open = text.find('(');
  if (open == std::string_view::npos || text.back() != ')') {
    return std::nullopt;
  }
  const std::string_view name = Trim(text.substr(0, open));
  if (name != "rgb" && name != "rgba") {
    return std::nullopt;
  }
  const std::vector<std::string_view> arguments =
      SplitTopLevel(text.substr(open + 1, text.size() - open - 2), ',');
  if (arguments.size() != 3 && arguments.size() != 4) {
    return std::nullopt;
  }
  std::vector<int> channels;
  for (std::size_t i = 0; i < 3; ++i) {
    const std::optional<int> channel = ParseChannel(arguments[i]);
    if (!channel.has_value()) {
      return std::nullopt;
    }
    channels.push_back(*channel);
  }
  int alpha = kByteMaximum;
  if (arguments.size() == 4) {
    const std::string_view text_alpha = Trim(arguments[3]);
    double fraction = 0;
    if (!text_alpha.empty() && text_alpha.back() == '%') {
      const std::optional<double> percent =
          ParseFraction(text_alpha.substr(0, text_alpha.size() - 1));
      if (!percent.has_value()) {
        return std::nullopt;
      }
      fraction = *percent / 100.0;
    } else {
      const std::optional<double> parsed = ParseFraction(text_alpha);
      if (!parsed.has_value()) {
        return std::nullopt;
      }
      fraction = *parsed;
    }
    alpha = ScaleToByte(std::clamp(fraction, 0.0, 1.0));
  }
  return Pack(alpha, channels[0], channels[1], channels[2]);
}

struct NamedColour {
  std::string_view name;
  std::uint32_t rgb;
};

constexpr std::array<NamedColour, 20> kNamedColours = {{
    {.name = "black", .rgb = 0x000000},   {.name = "silver", .rgb = 0xC0C0C0},
    {.name = "gray", .rgb = 0x808080},    {.name = "grey", .rgb = 0x808080},
    {.name = "white", .rgb = 0xFFFFFF},   {.name = "maroon", .rgb = 0x800000},
    {.name = "red", .rgb = 0xFF0000},     {.name = "purple", .rgb = 0x800080},
    {.name = "fuchsia", .rgb = 0xFF00FF}, {.name = "magenta", .rgb = 0xFF00FF},
    {.name = "green", .rgb = 0x008000},   {.name = "lime", .rgb = 0x00FF00},
    {.name = "olive", .rgb = 0x808000},   {.name = "yellow", .rgb = 0xFFFF00},
    {.name = "navy", .rgb = 0x000080},    {.name = "blue", .rgb = 0x0000FF},
    {.name = "teal", .rgb = 0x008080},    {.name = "aqua", .rgb = 0x00FFFF},
    {.name = "cyan", .rgb = 0x00FFFF},    {.name = "orange", .rgb = 0xFFA500},
}};

std::optional<std::uint32_t> ParseColour(std::string_view value) {
  const std::string text = Lower(Trim(value));
  if (text.empty()) {
    return std::nullopt;
  }
  if (text.front() == '#') {
    return ParseHexColour(std::string_view(text).substr(1));
  }
  if (text.back() == ')') {
    return ParseFunctionColour(text);
  }
  if (text == "transparent") {
    return 0U;
  }
  for (const NamedColour& named : kNamedColours) {
    if (named.name == text) {
      return kOpaque | named.rgb;
    }
  }
  return std::nullopt;
}

void ApplyDeclaration(std::string_view property, std::string_view raw_value,
                      Declarations* declarations) {
  std::string value = Lower(Trim(raw_value));
  const std::size_t important = value.find("!important");
  if (important != std::string::npos) {
    value = std::string(Trim(std::string_view(value).substr(0, important)));
  }
  if (property == "color") {
    if (const auto colour = ParseColour(value); colour.has_value()) {
      declarations->foreground_argb = colour;
    }
  } else if (property == "background-color") {
    if (const auto colour = ParseColour(value); colour.has_value()) {
      declarations->background_argb = colour;
    }
  } else if (property == "font-weight") {
    if (value == "bold" || value == "bolder") {
      declarations->bold = true;
    } else if (value == "normal" || value == "lighter") {
      declarations->bold = false;
    } else if (const std::optional<int> weight = ParseInteger(value);
               weight.has_value()) {
      declarations->bold = *weight >= kBoldWeight;
    }
  } else if (property == "font-style") {
    if (value == "italic" || value == "oblique") {
      declarations->italic = true;
    } else if (value == "normal") {
      declarations->italic = false;
    }
  } else if (property == "text-decoration" ||
             property == "text-decoration-line") {
    if (value.find("underline") != std::string::npos) {
      declarations->underline = true;
    } else if (value.find("none") != std::string::npos) {
      declarations->underline = false;
    }
  }
}

Declarations ParseDeclarations(std::string_view text) {
  Declarations declarations;
  for (const std::string_view item : SplitTopLevel(text, ';')) {
    const std::size_t colon = item.find(':');
    if (colon == std::string_view::npos) {
      continue;
    }
    ApplyDeclaration(Lower(Trim(item.substr(0, colon))), item.substr(colon + 1),
                     &declarations);
  }
  return declarations;
}

bool HasEffect(const Declarations& declarations) {
  return declarations.bold.has_value() || declarations.italic.has_value() ||
         declarations.underline.has_value() ||
         declarations.foreground_argb.has_value() ||
         declarations.background_argb.has_value();
}

void AddRules(std::string_view selectors, const Declarations& declarations,
              std::vector<Rule>* rules) {
  for (std::string_view selector : SplitTopLevel(selectors, ',')) {
    selector = Trim(selector);
    if (!selector.starts_with(kCueSelector)) {
      continue;
    }
    selector.remove_prefix(kCueSelector.size());
    Rule rule;
    rule.declarations = declarations;
    if (selector.empty()) {
      if (rules->size() < kMaximumRules) {
        rules->push_back(std::move(rule));
      }
      continue;
    }
    if (selector.front() != '(' || selector.back() != ')') {
      continue;
    }
    selector = selector.substr(1, selector.size() - 2);
    for (const std::string_view compound : SplitTopLevel(selector, ',')) {
      Rule candidate;
      candidate.declarations = declarations;
      if (ParseCompound(compound, &candidate) &&
          rules->size() < kMaximumRules) {
        rules->push_back(std::move(candidate));
      }
    }
  }
}

bool Matches(const Rule& rule, const StyledTextRun& run, bool in_class_span) {
  switch (rule.tag) {
    case Tag::kAny:
      break;
    case Tag::kBold:
      if (!run.bold) {
        return false;
      }
      break;
    case Tag::kItalic:
      if (!run.italic) {
        return false;
      }
      break;
    case Tag::kUnderline:
      if (!run.underline) {
        return false;
      }
      break;
    case Tag::kClass:
      if (!in_class_span) {
        return false;
      }
      break;
    case Tag::kVoice:
      if (run.voice.empty()) {
        return false;
      }
      break;
    case Tag::kLanguage:
      if (run.language.empty()) {
        return false;
      }
      break;
  }
  if (rule.voice.has_value() && run.voice != *rule.voice) {
    return false;
  }
  if (rule.language.has_value() && run.language != *rule.language) {
    return false;
  }
  return std::ranges::all_of(rule.classes, [&run](const std::string& name) {
    return std::ranges::find(run.classes, name) != run.classes.end();
  });
}

void ApplyTo(const Declarations& declarations, StyledTextRun* run) {
  if (declarations.bold.has_value()) {
    run->bold = *declarations.bold;
  }
  if (declarations.italic.has_value()) {
    run->italic = *declarations.italic;
  }
  if (declarations.underline.has_value()) {
    run->underline = *declarations.underline;
  }
  if (declarations.foreground_argb.has_value()) {
    run->foreground_argb = *declarations.foreground_argb;
    run->has_foreground_color = true;
  }
  if (declarations.background_argb.has_value()) {
    run->background_argb = *declarations.background_argb;
    run->has_background_color = true;
  }
}

}

WebVttCueStyleSheet::WebVttCueStyleSheet(std::span<const WebVttStyle> styles) {
  for (const WebVttStyle& style : styles) {
    const std::string selectors = StripComments(style.selector);
    const Declarations declarations =
        ParseDeclarations(StripComments(style.declarations));
    if (!HasEffect(declarations)) {
      continue;
    }
    AddRules(selectors, declarations, &rules_);
  }
  std::ranges::stable_sort(rules_, [](const Rule& left, const Rule& right) {
    return left.specificity < right.specificity;
  });
}

void WebVttCueStyleSheet::Apply(
    std::vector<StyledTextRun>& runs,
    std::span<const std::uint8_t> class_spans) const {
  if (rules_.empty()) {
    return;
  }
  const std::vector<StyledTextRun> original = runs;
  for (std::size_t i = 0; i < runs.size(); ++i) {
    for (const Rule& rule : rules_) {
      if (Matches(rule, original[i],
                  i < class_spans.size() && class_spans[i] != 0)) {
        ApplyTo(rule.declarations, &runs[i]);
      }
    }
  }
}

}
