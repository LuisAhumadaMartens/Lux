#include "umbra/text/caption_style.h"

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
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "umbra/base/json.h"

namespace umbra::text {
namespace {

constexpr base::JsonLimits kJsonLimits{.max_nesting = 4, .max_entries = 16};
constexpr std::size_t kMaxIdBytes = 128;
constexpr std::size_t kMaxNameCharacters = 64;
constexpr std::size_t kMinIdLabels = 3;
constexpr std::size_t kMaxIdLabels = 8;
constexpr std::size_t kShortColourDigits = 6;
constexpr std::size_t kLongColourDigits = 8;
constexpr std::uint8_t kOpaque = 255;
constexpr std::uint8_t kMostlyOpaque = 128;
constexpr double kMinimumContrast = 4.5;
constexpr std::array<std::string_view, 8> kMembers = {
    "$schema", "format",  "id",     "name",
    "text",    "outline", "shadow", "background"};

class Findings {
 public:
  void Error(std::string_view rule, std::string_view member,
             std::string message) {
    failed_ = true;
    Add(CaptionStyleSeverity::kError, rule, member, std::move(message));
  }

  void Warning(std::string_view rule, std::string_view member,
               std::string message) {
    Add(CaptionStyleSeverity::kWarning, rule, member, std::move(message));
  }

  [[nodiscard]] bool Failed() const { return failed_; }

  [[nodiscard]] std::vector<CaptionStyleDiagnostic> Take() {
    return std::move(diagnostics_);
  }

 private:
  void Add(CaptionStyleSeverity severity, std::string_view rule,
           std::string_view member, std::string message) {
    if (diagnostics_.size() >= kCaptionStyleMaxDiagnostics) {
      return;
    }
    diagnostics_.push_back({.severity = severity,
                            .rule = std::string(rule),
                            .member = std::string(member),
                            .message = std::move(message)});
  }

  bool failed_ = false;
  std::vector<CaptionStyleDiagnostic> diagnostics_;
};

bool IsLower(char c) { return c >= 'a' && c <= 'z'; }

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool IsIdentifier(std::string_view id) {
  if (id.empty() || id.size() > kMaxIdBytes) {
    return false;
  }
  std::size_t labels = 0;
  std::size_t start = 0;
  while (start <= id.size()) {
    const std::size_t dot = std::min(id.find('.', start), id.size());
    const std::string_view label = id.substr(start, dot - start);
    if (label.empty() || !IsLower(label.front())) {
      return false;
    }
    const bool first = labels == 0;
    for (const char c : label) {
      if (!IsLower(c) && !IsDigit(c) && (first || c != '_')) {
        return false;
      }
    }
    ++labels;
    start = dot + 1;
  }
  return labels >= kMinIdLabels && labels <= kMaxIdLabels;
}

std::size_t CountCharacters(std::string_view text) {
  constexpr unsigned char kContinuationMask = 0xC0;
  constexpr unsigned char kContinuation = 0x80;
  return static_cast<std::size_t>(std::ranges::count_if(text, [](char c) {
    return (static_cast<unsigned char>(c) & kContinuationMask) != kContinuation;
  }));
}

std::optional<int> HexDigit(char c) {
  if (IsDigit(c)) {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return std::nullopt;
}

std::optional<CaptionRgba> ParseColour(std::string_view text) {
  if (text.empty() || text.front() != '#') {
    return std::nullopt;
  }
  text.remove_prefix(1);
  if (text.size() != kShortColourDigits && text.size() != kLongColourDigits) {
    return std::nullopt;
  }
  std::array<std::uint8_t, 4> channels = {0, 0, 0, kOpaque};
  for (std::size_t index = 0; index < text.size() / 2; ++index) {
    const std::optional<int> high = HexDigit(text[index * 2]);
    const std::optional<int> low = HexDigit(text[(index * 2) + 1]);
    if (!high.has_value() || !low.has_value()) {
      return std::nullopt;
    }
    channels.at(index) = static_cast<std::uint8_t>((*high * 16) + *low);
  }
  return CaptionRgba{.red = channels[0],
                     .green = channels[1],
                     .blue = channels[2],
                     .alpha = channels[3]};
}

void AppendToken(std::string& pointer, std::string_view token) {
  pointer.push_back('/');
  for (const char c : token) {
    if (c == '~') {
      pointer.append("~0");
    } else if (c == '/') {
      pointer.append("~1");
    } else {
      pointer.push_back(c);
    }
  }
}

std::string Pointer(std::string_view member) {
  std::string pointer;
  AppendToken(pointer, member);
  return pointer;
}

std::string Join(std::string_view group, std::string_view member) {
  std::string pointer;
  std::size_t start = 0;
  while (start <= group.size()) {
    const std::size_t slash = std::min(group.find('/', start), group.size());
    AppendToken(pointer, group.substr(start, slash - start));
    start = slash + 1;
  }
  AppendToken(pointer, member);
  return pointer;
}

const base::JsonValue::Object* Group(const base::JsonValue& root,
                                     std::string_view name,
                                     Findings& findings) {
  const base::JsonValue* value = root.Find(name);
  if (value == nullptr) {
    return nullptr;
  }
  const auto* object = std::get_if<base::JsonValue::Object>(&value->value);
  if (object == nullptr) {
    findings.Error("caption_style.value", Pointer(name),
                   "The member must be an object.");
  }
  return object;
}

void CheckGroupMembers(const base::JsonValue::Object& object,
                       std::string_view group,
                       std::span<const std::string_view> known,
                       Findings& findings) {
  for (const base::JsonMember& member : object) {
    if (std::ranges::find(known, member.key) == known.end()) {
      findings.Error("caption_style.member", Join(group, member.key),
                     "The member is not part of the caption style format.");
    }
  }
}

const base::JsonValue* FindIn(const base::JsonValue::Object& object,
                              std::string_view key) {
  const auto found = std::ranges::find(object, key, &base::JsonMember::key);
  return found == object.end() ? nullptr : &found->value;
}

std::optional<CaptionRgba> Colour(const base::JsonValue::Object& object,
                                  std::string_view group, Findings& findings) {
  const base::JsonValue* value = FindIn(object, "colour");
  if (value == nullptr) {
    findings.Error("caption_style.required", Join(group, "colour"),
                   "The group needs a colour.");
    return std::nullopt;
  }
  const auto* text = std::get_if<std::string>(&value->value);
  const std::optional<CaptionRgba> colour =
      text == nullptr ? std::nullopt : ParseColour(*text);
  if (!colour.has_value()) {
    findings.Error("caption_style.colour", Join(group, "colour"),
                   "A colour is written as #rrggbb or #rrggbbaa.");
  }
  return colour;
}

struct NumberRule {
  std::string_view name;
  double minimum = 0.0;
  double maximum = 0.0;
  bool required = false;
};

std::optional<double> Number(const base::JsonValue::Object& object,
                             std::string_view group, const NumberRule& rule,
                             Findings& findings) {
  const base::JsonValue* value = FindIn(object, rule.name);
  if (value == nullptr) {
    if (rule.required) {
      findings.Error("caption_style.required", Join(group, rule.name),
                     "The group needs this member.");
    }
    return std::nullopt;
  }
  const auto* number = std::get_if<base::JsonNumber>(&value->value);
  const std::optional<double> parsed =
      number == nullptr ? std::nullopt : number->AsDouble();
  if (!parsed.has_value() || !std::isfinite(*parsed) ||
      *parsed < rule.minimum || *parsed > rule.maximum) {
    findings.Error("caption_style.value", Join(group, rule.name),
                   "The member must be a number within its range, in em of "
                   "the caption font size.");
    return std::nullopt;
  }
  return parsed;
}

void CheckFormat(const base::JsonValue& root, Findings& findings) {
  const base::JsonValue* format = root.Find("format");
  const auto* number = format == nullptr
                           ? nullptr
                           : std::get_if<base::JsonNumber>(&format->value);
  if (number == nullptr || number->AsDouble() != std::optional<double>(1.0)) {
    findings.Error("caption_style.format", "/format",
                   "This player reads format 1 of the caption style format.");
  }
}

std::string ReadId(const base::JsonValue& root, Findings& findings) {
  const base::JsonValue* id = root.Find("id");
  const auto* text =
      id == nullptr ? nullptr : std::get_if<std::string>(&id->value);
  if (text == nullptr || !IsIdentifier(*text)) {
    findings.Error("caption_style.id", "/id",
                   "The identifier must be a reverse-DNS name of three to "
                   "eight lower-case labels.");
    return {};
  }
  return *text;
}

std::string ReadName(const base::JsonValue& root, Findings& findings) {
  const base::JsonValue* name = root.Find("name");
  const auto* text =
      name == nullptr ? nullptr : std::get_if<std::string>(&name->value);
  if (text == nullptr || text->empty() ||
      CountCharacters(*text) > kMaxNameCharacters) {
    findings.Error("caption_style.name", "/name",
                   "The name must be a string of 1 to 64 characters.");
    return {};
  }
  return *text;
}

std::optional<CaptionRgba> ReadText(const base::JsonValue& root,
                                    Findings& findings) {
  constexpr std::array<std::string_view, 1> kKnown = {"colour"};
  const base::JsonValue::Object* text = Group(root, "text", findings);
  if (text == nullptr) {
    return std::nullopt;
  }
  CheckGroupMembers(*text, "text", kKnown, findings);
  return Colour(*text, "text", findings);
}

std::optional<CaptionOutline> ReadOutline(const base::JsonValue& root,
                                          Findings& findings) {
  constexpr std::array<std::string_view, 2> kKnown = {"colour", "width"};
  const base::JsonValue::Object* outline = Group(root, "outline", findings);
  if (outline == nullptr) {
    return std::nullopt;
  }
  CheckGroupMembers(*outline, "outline", kKnown, findings);
  const std::optional<CaptionRgba> colour =
      Colour(*outline, "outline", findings);
  const std::optional<double> width =
      Number(*outline, "outline",
             {.name = "width",
              .minimum = 0.0,
              .maximum = kCaptionStyleMaxOutlineWidth,
              .required = true},
             findings);
  if (!colour.has_value() || !width.has_value()) {
    return std::nullopt;
  }
  return CaptionOutline{.colour = *colour, .width = *width};
}

std::optional<CaptionShadow> ReadOneShadow(
    const base::JsonValue::Object& shadow, std::string_view group,
    Findings& findings) {
  constexpr std::array<std::string_view, 6> kKnown = {
      "colour", "x", "y", "blur", "unit", "opacity"};
  CheckGroupMembers(shadow, group, kKnown, findings);
  bool in_pixels = false;
  if (const auto* unit = FindIn(shadow, "unit")) {
    const auto* name = std::get_if<std::string>(&unit->value);
    if (name == nullptr || (*name != "em" && *name != "px")) {
      findings.Error("caption_style.value", Join(group, "unit"),
                     "The shadow unit is em or px.");
    } else {
      in_pixels = *name == "px";
    }
  }
  constexpr double kPixelOffset = 32.0;
  constexpr double kPixelBlur = 64.0;
  const double max_offset =
      in_pixels ? kPixelOffset : kCaptionStyleMaxShadowOffset;
  const double max_blur = in_pixels ? kPixelBlur : kCaptionStyleMaxShadowBlur;
  const std::optional<CaptionRgba> colour = Colour(shadow, group, findings);
  const auto offset = [&](std::string_view name) {
    return Number(shadow, group,
                  {.name = name,
                   .minimum = -max_offset,
                   .maximum = max_offset,
                   .required = true},
                  findings);
  };
  const std::optional<double> x = offset("x");
  const std::optional<double> y = offset("y");
  const bool has_blur = FindIn(shadow, "blur") != nullptr;
  const std::optional<double> blur = Number(
      shadow, group,
      {.name = "blur", .minimum = 0.0, .maximum = max_blur, .required = false},
      findings);
  const auto opacity =
      Number(shadow, group,
             {.name = "opacity", .minimum = 0, .maximum = 1, .required = false},
             findings);
  if (!colour.has_value() || !x.has_value() || !y.has_value() ||
      (has_blur && !blur.has_value())) {
    return std::nullopt;
  }
  return CaptionShadow{.colour = *colour,
                       .x = *x,
                       .y = *y,
                       .blur = blur.value_or(0.0),
                       .in_pixels = in_pixels,
                       .opacity = opacity.value_or(1.0)};
}

std::vector<CaptionShadow> ReadShadows(const base::JsonValue& root,
                                       Findings& findings) {
  const base::JsonValue* value = root.Find("shadow");
  if (value == nullptr) {
    return {};
  }
  if (const auto* object = std::get_if<base::JsonValue::Object>(&value->value);
      object != nullptr) {
    std::optional<CaptionShadow> shadow =
        ReadOneShadow(*object, "shadow", findings);
    if (!shadow.has_value()) {
      return {};
    }
    return {*shadow};
  }
  const auto* list = std::get_if<base::JsonValue::Array>(&value->value);
  if (list == nullptr || list->empty() ||
      list->size() > kCaptionStyleMaxShadows) {
    findings.Error("caption_style.value", "/shadow",
                   "The member must be a shadow, or a list of one to three "
                   "shadows.");
    return {};
  }
  std::vector<CaptionShadow> shadows;
  for (std::size_t index = 0; index < list->size(); ++index) {
    const std::string group = "shadow/" + std::to_string(index);
    const auto* object =
        std::get_if<base::JsonValue::Object>(&(*list)[index].value);
    if (object == nullptr) {
      findings.Error("caption_style.value",
                     Join("shadow", std::to_string(index)),
                     "The member must be an object.");
      continue;
    }
    if (std::optional<CaptionShadow> shadow =
            ReadOneShadow(*object, group, findings)) {
      shadows.push_back(*shadow);
    }
  }
  return shadows;
}

std::optional<CaptionStyleBackground> ReadBackground(
    const base::JsonValue& root, Findings& findings) {
  constexpr std::array<std::string_view, 3> kKnown = {"colour", "padding",
                                                      "radius"};
  const base::JsonValue::Object* background =
      Group(root, "background", findings);
  if (background == nullptr) {
    return std::nullopt;
  }
  CheckGroupMembers(*background, "background", kKnown, findings);
  const std::optional<CaptionRgba> colour =
      Colour(*background, "background", findings);
  const std::optional<double> padding =
      Number(*background, "background",
             {.name = "padding",
              .minimum = 0.0,
              .maximum = kCaptionStyleMaxPadding,
              .required = false},
             findings);
  const std::optional<double> radius =
      Number(*background, "background",
             {.name = "radius",
              .minimum = 0.0,
              .maximum = kCaptionStyleMaxRadius,
              .required = false},
             findings);
  if (!colour.has_value()) {
    return std::nullopt;
  }
  return CaptionStyleBackground{
      .colour = *colour, .padding = padding, .radius = radius};
}

double Linear(std::uint8_t channel) {
  constexpr double kScale = 255.0;
  constexpr double kKnee = 0.04045;
  constexpr double kSlope = 12.92;
  constexpr double kOffset = 0.055;
  constexpr double kDivisor = 1.055;
  constexpr double kGamma = 2.4;
  const double value = static_cast<double>(channel) / kScale;
  return value <= kKnee ? value / kSlope
                        : std::pow((value + kOffset) / kDivisor, kGamma);
}

double Luminance(const CaptionRgba& colour) {
  constexpr double kRed = 0.2126;
  constexpr double kGreen = 0.7152;
  constexpr double kBlue = 0.0722;
  return (kRed * Linear(colour.red)) + (kGreen * Linear(colour.green)) +
         (kBlue * Linear(colour.blue));
}

double Contrast(const CaptionRgba& first, const CaptionRgba& second) {
  constexpr double kFlare = 0.05;
  const double a = Luminance(first);
  const double b = Luminance(second);
  return (std::max(a, b) + kFlare) / (std::min(a, b) + kFlare);
}

void CheckContrast(const CaptionStyle& style, Findings& findings) {
  if (!style.text.has_value() || !style.background.has_value() ||
      style.background->colour.alpha < kMostlyOpaque) {
    return;
  }
  if (Contrast(*style.text, style.background->colour) < kMinimumContrast) {
    findings.Warning("caption_style.contrast", "/text/colour",
                     "The text and the background differ by less than 4.5 to "
                     "1, so the captions are hard to read.");
  }
}

}

bool IsVisibleShadow(const CaptionShadow& shadow) {
  return shadow.x != 0.0 || shadow.y != 0.0 || shadow.blur > 0.0;
}

CaptionStyleParse ParseCaptionStyle(std::string_view json) {
  Findings findings;
  if (json.size() > kCaptionStyleMaxBytes) {
    findings.Error("caption_style.size", "",
                   "A caption style holds at most 65536 bytes.");
    return {.style = std::nullopt, .diagnostics = findings.Take()};
  }
  const absl::StatusOr<base::JsonValue> parsed =
      base::ParseJson(json, kJsonLimits);
  if (!parsed.ok() ||
      !std::holds_alternative<base::JsonValue::Object>(parsed->value)) {
    findings.Error("caption_style.json", "",
                   parsed.ok() ? "A caption style is a JSON object."
                               : std::string(parsed.status().message()));
    return {.style = std::nullopt, .diagnostics = findings.Take()};
  }
  const base::JsonValue& root = *parsed;
  for (const base::JsonMember& member :
       std::get<base::JsonValue::Object>(root.value)) {
    if (std::ranges::find(kMembers, member.key) == kMembers.end()) {
      findings.Error("caption_style.member", Pointer(member.key),
                     "The member is not part of the caption style format.");
    }
  }
  if (const base::JsonValue* schema = root.Find("$schema");
      schema != nullptr &&
      !std::holds_alternative<std::string>(schema->value)) {
    findings.Error("caption_style.value", "/$schema",
                   "The member must be a string.");
  }
  CheckFormat(root, findings);
  CaptionStyle style;
  style.id = ReadId(root, findings);
  style.name = ReadName(root, findings);
  style.text = ReadText(root, findings);
  const std::optional<CaptionOutline> outline = ReadOutline(root, findings);
  std::vector<CaptionShadow> shadows = ReadShadows(root, findings);
  if (outline.has_value() || !shadows.empty()) {
    style.edge =
        CaptionStyleEdge{.outline = outline, .shadows = std::move(shadows)};
  }
  style.background = ReadBackground(root, findings);
  if (findings.Failed()) {
    return {.style = std::nullopt, .diagnostics = findings.Take()};
  }
  CheckContrast(style, findings);
  return {.style = std::move(style), .diagnostics = findings.Take()};
}

}
