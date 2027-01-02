#include "umbra/theme/manifest.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "animation_spec.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

constexpr std::array<std::string_view, 33> kKnownMembers = {
    "$schema",        "format",        "id",          "name",
    "version",        "description",   "authors",     "licence",
    "requires",       "schemes",       "fit",         "sizing",
    "aspectRatio",    "captionStyle",  "tokens",      "options",
    "icons",          "routeControls", "decorations", "fonts",
    "settingsMenu",   "animations",    "filters",     "surfaces",
    "layoutDefaults", "layouts",       "settings",    "clock",
    "preview",        "statistics",    "detailed",    "reconnecting",
    "cardStyles"};

constexpr std::array<std::string_view, 10> kRequiredMembers = {
    "format",  "id",     "name",    "version",        "requires",
    "schemes", "tokens", "layouts", "layoutDefaults", "settings"};

constexpr size_t kMaxOptions = 16;
constexpr size_t kMaxOptionValues = 16;
constexpr size_t kMaxSurfaces = 16;
constexpr size_t kMaxDecorations = 32;
constexpr size_t kMaxSettings = 128;

bool IsLowerAlpha(char value) { return value >= 'a' && value <= 'z'; }

bool IsDigit(char value) { return value >= '0' && value <= '9'; }

bool IsNameTail(char value) {
  return IsLowerAlpha(value) || IsDigit(value) || value == '_';
}

std::vector<std::string_view> Split(std::string_view text, char separator) {
  std::vector<std::string_view> parts;
  size_t start = 0;
  while (true) {
    const size_t end = text.find(separator, start);
    if (end == std::string_view::npos) {
      parts.push_back(text.substr(start));
      return parts;
    }
    parts.push_back(text.substr(start, end - start));
    start = end + 1;
  }
}

bool IsThemeId(std::string_view text) {
  if (text.size() > 128) {
    return false;
  }
  const std::vector<std::string_view> segments = Split(text, '.');
  if (segments.size() < 3 || segments.size() > 8) {
    return false;
  }
  for (size_t index = 0; index < segments.size(); ++index) {
    const std::string_view segment = segments[index];
    if (segment.empty() || !IsLowerAlpha(segment.front())) {
      return false;
    }
    const bool allow_underscore = index != 0;
    if (!std::ranges::all_of(segment, [allow_underscore](char value) {
          return IsLowerAlpha(value) || IsDigit(value) ||
                 (allow_underscore && value == '_');
        })) {
      return false;
    }
  }
  return true;
}

bool IsNumericIdentifier(std::string_view text) {
  return !text.empty() && std::ranges::all_of(text, IsDigit) &&
         (text.size() == 1 || text.front() != '0');
}

bool IsSemanticVersion(std::string_view text) {
  if (text.empty() || text.size() > 64) {
    return false;
  }
  const size_t dash = text.find('-');
  const std::string_view core = text.substr(0, dash);
  const std::vector<std::string_view> numbers = Split(core, '.');
  if (numbers.size() != 3 ||
      !std::ranges::all_of(numbers, IsNumericIdentifier)) {
    return false;
  }
  if (dash == std::string_view::npos) {
    return true;
  }
  for (const std::string_view identifier : Split(text.substr(dash + 1), '.')) {
    if (identifier.empty()) {
      return false;
    }
    const bool numeric = std::ranges::all_of(identifier, IsDigit);
    if (numeric) {
      if (!IsNumericIdentifier(identifier)) {
        return false;
      }
      continue;
    }
    if (!std::ranges::all_of(identifier, [](char value) {
          return IsDigit(value) || value == '-' ||
                 (value >= 'a' && value <= 'z') ||
                 (value >= 'A' && value <= 'Z');
        })) {
      return false;
    }
  }
  return true;
}

bool IsRatioPart(std::string_view text) {
  if (text.empty() || text.size() > 5 || text.front() == '0' ||
      !std::ranges::all_of(text, IsDigit)) {
    return false;
  }
  int number = 0;
  for (const char digit : text) {
    number = (number * 10) + (digit - '0');
  }
  return number <= 10000;
}

bool IsSetting(const base::JsonValue* value) {
  if (value == nullptr) {
    return false;
  }
  if (std::holds_alternative<bool>(value->value)) {
    return true;
  }
  if (AsNumber(value).has_value()) {
    return true;
  }
  if (const std::string* text = AsString(value)) {
    return text->size() <= 256;
  }
  if (const base::JsonValue::Array* array = AsArray(value)) {
    return array->size() <= 64 &&
           std::ranges::all_of(*array, [](const base::JsonValue& item) {
             const std::string* text = AsString(&item);
             return text != nullptr && text->size() <= 64;
           });
  }
  return false;
}

bool IsOneOf(const base::JsonValue* value,
             std::initializer_list<std::string_view> allowed) {
  const std::string* text = AsString(value);
  return text != nullptr &&
         std::ranges::find(allowed, std::string_view(*text)) != allowed.end();
}

struct IntegerSetting {
  std::string_view key;
  std::int64_t largest;
  std::string_view problem;
};

constexpr std::array<IntegerSetting, 9> kIntegerSettings{{
    {.key = "ui.progress.rest_height_px",
     .largest = 64,
     .problem = "a progress height is an integer from 0 to 64"},
    {.key = "ui.progress.awake_height_px",
     .largest = 64,
     .problem = "a progress height is an integer from 0 to 64"},
    {.key = "ui.controls.auto_hide_touch_ms",
     .largest = std::numeric_limits<std::int64_t>::max(),
     .problem = "a hide delay is an integer of at least 0"},
    {.key = "ui.controls.auto_hide_tv_ms",
     .largest = std::numeric_limits<std::int64_t>::max(),
     .problem = "a hide delay is an integer of at least 0"},
    {.key = "ui.spinner.delay_ms",
     .largest = std::numeric_limits<std::int64_t>::max(),
     .problem = "the spinner delay is an integer of at least 0"},
    {.key = "ui.controls.touch_menu_cover_below_px",
     .largest = 4096,
     .problem = "a touch menu dimension is an integer from 0 to 4096"},
    {.key = "ui.controls.touch_menu_inset_px",
     .largest = 256,
     .problem = "a touch menu dimension is an integer from 0 to 256"},
    {.key = "ui.compact.reconnect_bar_bottom_px",
     .largest = 64,
     .problem = "a compact reconnect inset is an integer from 0 to 64"},
    {.key = "ui.spinner.size_px",
     .largest = 256,
     .problem = "the spinner size is an integer from 0 to 256"},
}};

constexpr IntegerSetting kSpacingSetting{
    .key = "ui.controls.spacing.",
    .largest = 256,
    .problem = "a control spacing is an integer from 0 to 256"};

struct NamedSetting {
  std::string_view key;
  std::array<std::string_view, 4> names;
  std::string_view problem;
};

constexpr std::array<NamedSetting, 12> kNamedSettings{{
    {.key = "ui.touch.picture_tap",
     .names = {"controls", "play_pause"},
     .problem = "what a single touch tap on the picture does expects controls, "
                "play_pause"},
    {.key = "ui.touch.play_button",
     .names = {"centre", "bar", "both"},
     .problem = "where play and pause appear after touch input expects centre, "
                "bar, both"},
    {.key = "ui.controls.main_action",
     .names = {"end", "start"},
     .problem = "where the main action appears in a pair of buttons expects "
                "end, start"},
    {.key = "ui.focus.style",
     .names = {"fill", "ring"},
     .problem = "how keyboard focus is drawn on a computer expects fill, ring"},
    {.key = "ui.controls.centre_play",
     .names = {"none", "bare", "disc", "glass"},
     .problem = "the centre play button is none, bare, disc or glass"},
    {.key = "ui.progress.ad_marks",
     .names = {"block", "dot"},
     .problem = "the ad marks are block or dot"},
    {.key = "ui.controls.glass",
     .names = {"full", "inset", "awake"},
     .problem = "the control glass is full, inset or awake"},
    {.key = "ui.time.separator",
     .names = {"slash", "bar", "dot"},
     .problem = "the time separator is slash, bar or dot"},
    {.key = "ui.controls.volume_direction",
     .names = {"sideways", "upwards"},
     .problem = "the volume direction is sideways or upwards"},
    {.key = "ui.controls.volume_side",
     .names = {"layout", "beside_play"},
     .problem = "the volume side is layout or beside_play"},
    {.key = "ui.controls.skip_feedback",
     .names = {"icon", "number", "arrow"},
     .problem = "the skip feedback is icon, number or arrow"},
    {.key = "ui.controls.quality_menu",
     .names = {"list", "bars"},
     .problem = "the quality menu is a list or bars"},
}};

constexpr std::array<std::string_view, 6> kFractionSettings{
    "ui.progress.rest_opacity",
    "ui.progress.near_opacity",
    "ui.surface.bottom_shade.height",
    "ui.surface.bottom_shade.smallest_height",
    "ui.surface.bottom_shade.rest_strength",
    "ui.surface.bottom_shade.near_strength"};

std::optional<std::string> IntegerProblem(const IntegerSetting& setting,
                                          const base::JsonValue* value) {
  const auto number = AsInteger(value);
  if (number.has_value() && *number >= 0 && *number <= setting.largest) {
    return std::nullopt;
  }
  return std::string(setting.problem);
}

std::optional<std::string> NameProblem(const NamedSetting& setting,
                                       const base::JsonValue* value) {
  const std::string* text = AsString(value);
  if (text != nullptr && !text->empty() &&
      std::ranges::find(setting.names, std::string_view(*text)) !=
          setting.names.end()) {
    return std::nullopt;
  }
  return std::string(setting.problem);
}

std::optional<std::string> ControlAppearanceSettingProblem(
    std::string_view key, const base::JsonValue* value) {
  if (key.starts_with(kSpacingSetting.key)) {
    return IntegerProblem(kSpacingSetting, value);
  }
  for (const IntegerSetting& integer : kIntegerSettings) {
    if (integer.key == key) {
      return IntegerProblem(integer, value);
    }
  }
  if (key.starts_with("ui.compact.") && !AsBool(value).has_value()) {
    return "a compact player setting is a boolean";
  }
  for (const NamedSetting& named : kNamedSettings) {
    if (named.key == key) {
      return NameProblem(named, value);
    }
  }
  if ((key == "ui.progress.show_buffered" || key == "ui.controls.shadows" ||
       key == "ui.controls.captions_button") &&
      !AsBool(value).has_value()) {
    return std::string(
        "showing the buffered range, the control shadows or the captions "
        "button is a boolean");
  }
  if (std::ranges::find(kFractionSettings, key) == kFractionSettings.end()) {
    return std::nullopt;
  }
  const auto fraction = AsNumber(value);
  if (!fraction.has_value() || *fraction < 0 || *fraction > 1) {
    return std::string(
        "an opacity, shade height or shade strength is a "
        "number from 0 to 1");
  }
  return std::nullopt;
}

std::optional<std::string> SizeSettingProblem(std::string_view key,
                                              const base::JsonValue* value) {
  if (key == "ui.size.mode" && !IsOneOf(value, {"fixed", "dynamic"})) {
    return std::string("sizing is fixed or dynamic");
  }
  if (key == "ui.size.aspect_ratio") {
    const std::string* text = AsString(value);
    if (text == nullptr || !IsAspectRatio(*text)) {
      return std::string("an aspect ratio is two integers from 1 to 10000");
    }
  } else if (key == "ui.size.dynamic.min_aspect_ratio" ||
             key == "ui.size.dynamic.max_aspect_ratio") {
    const std::string* text = AsString(value);
    if (text == nullptr || (!text->empty() && !IsAspectRatio(*text))) {
      return std::string(
          "an aspect-ratio bound is empty or two integers from 1 to 10000");
    }
  } else if (key == "ui.size.dynamic.follow_ads" &&
             !AsBool(value).has_value()) {
    return std::string("following ads is a boolean");
  }
  return std::nullopt;
}

std::optional<std::string> SettingValueProblem(std::string_view key,
                                               const base::JsonValue* value) {
  if (!IsSetting(value)) {
    return std::string(
        "a setting is a boolean, a number, a string of at most 256 "
        "characters or an array of at most 64 short strings");
  }
  if (key.starts_with("ui.size.")) {
    return SizeSettingProblem(key, value);
  }
  if (key == "text.caption_style.id") {
    const std::string* text = AsString(value);
    if (text == nullptr || !IsThemeId(*text)) {
      return std::string(
          "a caption style is a reverse-DNS identifier of three to eight "
          "lower-case labels");
    }
  }
  if (key == "ui.video.fit") {
    if (!IsOneOf(value, {"contain", "cover", "stretch"})) {
      return std::string("fit is contain, cover or stretch");
    }
  }
  if (key == "ui.video.fill.mode") {
    if (!IsOneOf(value, {"solid", "ambient"})) {
      return std::string("fill mode is solid or ambient");
    }
  }
  return ControlAppearanceSettingProblem(key, value);
}

bool ReadAnyObject(ManifestContext& context, const base::JsonValue* value,
                   const std::string& member, std::string_view what,
                   const base::JsonValue::Object*& object) {
  object = AsObject(value);
  if (object == nullptr) {
    context.Error("theme.manifest.type", member,
                  absl::StrCat(what, " must be an object"));
    return false;
  }
  return true;
}

void CheckSettingValues(ManifestContext& context, const std::string& pointer,
                        const base::JsonValue::Object& settings,
                        bool allow_members) {
  const Contract& contract = *context.contract;
  std::set<std::string> member_keys;
  for (const auto& [name, key] : contract.member_settings) {
    member_keys.insert(key);
  }
  for (const base::JsonMember& setting : settings) {
    const std::string member = Child(pointer, setting.key);
    const bool is_member = member_keys.contains(setting.key);
    if (contract.never_themeable_settings.contains(setting.key)) {
      context.Error(
          "theme.settings.key", member,
          absl::StrCat("the setting ", setting.key, " is never themeable"));
      continue;
    }
    if (is_member && !allow_members) {
      context.Error("theme.settings.member", member,
                    absl::StrCat("set ", setting.key,
                                 " with its own manifest member, not in "
                                 "settings"));
      continue;
    }
    if (!is_member && !contract.themeable_settings.contains(setting.key)) {
      context.Error(
          "theme.settings.key", member,
          absl::StrCat("the setting ", setting.key, " is not themeable"));
      continue;
    }
    if (const std::optional<std::string> problem =
            SettingValueProblem(setting.key, &setting.value)) {
      context.Error("theme.settings.value", member,
                    absl::StrCat("the value of ", setting.key, ": ", *problem));
    }
  }
}

void CheckClock(ManifestContext& context, const std::string& pointer,
                const base::JsonValue& value) {
  const base::JsonValue::Object* clock = AsObject(&value);
  if (clock == nullptr) {
    context.Error("theme.clock", pointer, "a clock must be an object");
    return;
  }
  for (const base::JsonMember& member : *clock) {
    if (member.key != "mode" && member.key != "cycle") {
      context.Error("theme.clock", Child(pointer, member.key),
                    "a clock accepts only mode and cycle");
    }
  }
  const auto is_time_mode = [](const base::JsonValue* mode) {
    return IsOneOf(mode, {"elapsed_total", "elapsed_remaining", "split_total",
                          "split_remaining", "remaining"});
  };
  if (!is_time_mode(Member(*clock, "mode"))) {
    context.Error("theme.clock", Child(pointer, "mode"),
                  "a clock requires a valid time mode");
  }
  const base::JsonValue* cycle = Member(*clock, "cycle");
  if (cycle == nullptr) {
    return;
  }
  const base::JsonValue::Array* modes = AsArray(cycle);
  std::set<std::string> seen;
  if (modes == nullptr || modes->size() > 5 ||
      !std::ranges::all_of(*modes, [&](const base::JsonValue& mode) {
        const std::string* name = AsString(&mode);
        return name != nullptr && is_time_mode(&mode) &&
               seen.insert(*name).second;
      })) {
    context.Error("theme.clock", Child(pointer, "cycle"),
                  "the cycle must list distinct time modes");
  }
}

void CheckSettings(ManifestContext& context,
                   const base::JsonValue::Object& manifest) {
  const base::JsonValue* value = Member(manifest, "settings");
  if (value == nullptr) {
    return;
  }
  const base::JsonValue::Object* settings = nullptr;
  if (!ReadAnyObject(context, value, "/settings", "settings", settings)) {
    return;
  }
  if (settings->size() > kMaxSettings) {
    context.Error(
        "theme.settings.limit", "/settings",
        absl::StrCat("a theme sets at most ", kMaxSettings, " settings"));
  }
  const base::JsonValue* clock = Member(manifest, "clock");
  if (clock != nullptr) {
    CheckClock(context, "/clock", *clock);
  }
  CheckSettingValues(context, "/settings", *settings, false);
  for (const auto& [key, required] : context.contract->themeable_settings) {
    if (required && Member(*settings, key) == nullptr &&
        (key != "ui.time.mode" || clock == nullptr)) {
      context.Error("theme.settings.required", Child("/settings", key),
                    absl::StrCat("the required setting ", key, " is missing"));
    }
  }
}

void CheckMembers(ManifestContext& context,
                  const base::JsonValue::Object& manifest) {
  for (const base::JsonMember& member : manifest) {
    if (std::ranges::find(kKnownMembers, std::string_view(member.key)) ==
        kKnownMembers.end()) {
      context.Error("theme.manifest.member", Child("", member.key),
                    absl::StrCat("the manifest has no member ", member.key));
    }
  }
  for (const std::string_view name : kRequiredMembers) {
    if (Member(manifest, name) == nullptr) {
      context.Error("theme.manifest.required", Child("", name),
                    absl::StrCat("the manifest needs ", name));
    }
  }
}

std::optional<int64_t> RequiredContract(
    const base::JsonValue::Object& manifest) {
  const auto* object = AsObject(Member(manifest, "requires"));
  return object == nullptr ? std::nullopt
                           : AsInteger(Member(*object, "contract"));
}

void CheckRequires(ManifestContext& context,
                   const base::JsonValue::Object& manifest) {
  if (Member(manifest, "requires") == nullptr) {
    return;
  }
  const std::optional<int64_t> required = RequiredContract(manifest);
  if (!required.has_value() || *required < 1) {
    context.Error("theme.contract.requires", "/requires/contract",
                  "requires.contract is an integer of at least 1");
  } else if (*required > context.contract->version) {
    context.Error("theme.contract.newer", "/requires/contract",
                  absl::StrCat("the theme needs contract ", *required,
                               " and this player knows contract ",
                               context.contract->version));
  }
}

bool AreSchemes(const Contract& contract, const base::JsonValue* schemes) {
  const base::JsonValue::Array* array = AsArray(schemes);
  if (array == nullptr || array->empty() || array->size() > 2) {
    return false;
  }
  std::set<std::string> seen;
  return std::ranges::all_of(*array, [&](const base::JsonValue& item) {
    const std::string* text = AsString(&item);
    return text != nullptr && contract.schemes.contains(*text) &&
           seen.insert(*text).second;
  });
}

void CheckIdentity(ManifestContext& context,
                   const base::JsonValue::Object& manifest) {
  if (const base::JsonValue* format = Member(manifest, "format")) {
    const std::optional<int64_t> number = AsInteger(format);
    if (!number.has_value() || *number != context.contract->format) {
      context.Error("theme.manifest.format", "/format",
                    absl::StrCat("this player reads format ",
                                 context.contract->format, " only"));
    }
  }
  if (const base::JsonValue* id = Member(manifest, "id")) {
    const std::string* text = AsString(id);
    if (text == nullptr || !IsThemeId(*text)) {
      context.Error("theme.manifest.id", "/id",
                    "the id is a reverse-DNS name of three to eight "
                    "lower-case segments");
    }
  }
  if (const base::JsonValue* name = Member(manifest, "name")) {
    const std::string* text = AsString(name);
    if (text == nullptr || text->empty() || text->size() > 64) {
      context.Error("theme.manifest.name", "/name",
                    "the name is a string of 1 to 64 bytes");
    }
  }
  if (const base::JsonValue* version = Member(manifest, "version")) {
    const std::string* text = AsString(version);
    if (text == nullptr || !IsSemanticVersion(*text)) {
      context.Error("theme.manifest.version", "/version",
                    "the version is a Semantic Versioning 2.0.0 version "
                    "without build metadata");
    }
  }
  CheckRequires(context, manifest);
  if (const base::JsonValue* schemes = Member(manifest, "schemes")) {
    if (!AreSchemes(*context.contract, schemes)) {
      context.Error("theme.manifest.schemes", "/schemes",
                    "schemes lists dark, light or both, each once");
    }
  }
}

void CheckMemberSettings(ManifestContext& context,
                         const base::JsonValue::Object& manifest) {
  for (const auto& [name, key] : context.contract->member_settings) {
    const base::JsonValue* value = Member(manifest, name);
    if (value == nullptr) {
      continue;
    }
    if (const std::optional<std::string> problem =
            SettingValueProblem(key, value)) {
      context.Error("theme.settings.value", Child("", name),
                    absl::StrCat("the value of ", name, ": ", *problem));
    }
  }
}

void CheckFileReference(ManifestContext& context, const std::string& member,
                        const base::JsonValue* value, std::string_view suffix) {
  const std::string* path = AsString(value);
  if (path == nullptr || !path->ends_with(suffix)) {
    context.Error("theme.file.reference", member,
                  absl::StrCat("expected a path ending in ", suffix));
    return;
  }
  if (!context.files->contains(*path)) {
    context.Error("theme.file.missing", member,
                  absl::StrCat("the theme has no file ", *path));
  }
}

void CheckIcons(ManifestContext& context,
                const base::JsonValue::Object& manifest) {
  const Contract& contract = *context.contract;
  const base::JsonValue* value = Member(manifest, "icons");
  const base::JsonValue::Object* icons = AsObject(value);
  const int64_t required_contract = RequiredContract(manifest).value_or(1);
  if (value != nullptr && icons == nullptr) {
    context.Error("theme.manifest.type", "/icons", "icons must be an object");
  }
  std::set<std::string> present;
  if (icons != nullptr) {
    for (const base::JsonMember& icon : *icons) {
      const std::string member = Child("/icons", icon.key);
      if (contract.route_icons.contains(icon.key)) {
        context.Error("theme.icon.route", member,
                      absl::StrCat("the platform draws ", icon.key));
        continue;
      }
      if (!contract.replaceable_icons.contains(icon.key)) {
        context.Error("theme.icon.unknown", member,
                      absl::StrCat("the contract has no icon ", icon.key));
        continue;
      }
      const auto introduction = contract.icon_introduction.find(icon.key);
      if (introduction != contract.icon_introduction.end() &&
          introduction->second > required_contract) {
        context.Error(
            "theme.contract.requires", member,
            absl::StrCat("this icon needs contract ", introduction->second));
        continue;
      }
      present.insert(icon.key);
      CheckFileReference(context, member, &icon.value, ".svg");
    }
  }
  for (const std::string& name : contract.replaceable_icons) {
    const auto introduction = contract.icon_introduction.find(name);
    if (present.contains(name) ||
        (introduction != contract.icon_introduction.end() &&
         introduction->second > required_contract)) {
      continue;
    }
    if (context.official) {
      context.Error("theme.icon.required", Child("/icons", name),
                    absl::StrCat("an official theme provides ", name));
    } else {
      context.Warning("theme.icon.omitted", Child("/icons", name),
                      absl::StrCat("the theme omits ", name,
                                   "; the embedded artwork draws it"));
    }
  }
}

void CheckClockContract(ManifestContext& context,
                        const base::JsonValue::Object& manifest) {
  if (RequiredContract(manifest).value_or(1) >= 2) {
    return;
  }
  if (Member(manifest, "clock") != nullptr) {
    context.Error("theme.contract.requires", "/clock",
                  "a clock needs contract 2");
  }
  const auto* options = AsObject(Member(manifest, "options"));
  if (options == nullptr) {
    return;
  }
  for (const auto& option : *options) {
    const auto* body = AsObject(&option.value);
    if (body != nullptr && Member(*body, "clock") != nullptr) {
      context.Error("theme.contract.requires",
                    Child(Child("/options", option.key), "clock"),
                    "a clock option needs contract 2");
    }
  }
}

void CheckReconnect(ManifestContext& context,
                    const base::JsonValue::Object& manifest) {
  const base::JsonValue* reconnecting = Member(manifest, "reconnecting");
  if (reconnecting == nullptr) {
    return;
  }
  const std::string* style = AsString(reconnecting);
  if (style == nullptr || (*style != "plain" && *style != "settingsMenu")) {
    context.Error("theme.reconnecting", "/reconnecting",
                  "reconnecting is plain or settingsMenu");
  }
  if (RequiredContract(manifest).value_or(1) < 2) {
    context.Error("theme.contract.requires", "/reconnecting",
                  "reconnecting presentation needs contract 2");
  }
}

void CheckCardStyles(ManifestContext& context,
                     const base::JsonValue::Object& manifest) {
  const base::JsonValue* cards = Member(manifest, "cardStyles");
  if (cards == nullptr) {
    return;
  }
  if (RequiredContract(manifest).value_or(1) < 3) {
    context.Error("theme.contract.requires", "/cardStyles",
                  "card styles need contract 3");
  }
  const auto* members = AsObject(cards);
  if (members == nullptr) {
    context.Error("theme.card.style", "/cardStyles", "cardStyles is an object");
    return;
  }
  for (const auto& [name, value] : *members) {
    const std::string* style = AsString(&value);
    if (!context.contract->card_styles.contains(name)) {
      context.Error("theme.card.style", Child("/cardStyles", name),
                    "unknown playback card");
    } else if (style == nullptr ||
               !context.contract->settings_menu_styles.contains(*style)) {
      context.Error("theme.card.style", Child("/cardStyles", name),
                    "a card style is panel, list, sheet or drawer");
    }
  }
}

void CheckDetailed(ManifestContext& context,
                   const base::JsonValue::Object& manifest) {
  const base::JsonValue* detailed = Member(manifest, "detailed");
  if (detailed == nullptr) {
    return;
  }
  if (!AsBool(detailed).has_value()) {
    context.Error("theme.detailed", "/detailed", "detailed is true or false");
  }
  if (RequiredContract(manifest).value_or(1) < 2) {
    context.Error("theme.contract.requires", "/detailed",
                  "technical details need contract 2");
  }
}

void CheckStatistics(ManifestContext& context,
                     const base::JsonValue::Object& manifest) {
  const base::JsonValue* statistics = Member(manifest, "statistics");
  if (statistics == nullptr) {
    return;
  }
  const auto* members = AsObject(statistics);
  if (members == nullptr) {
    context.Error("theme.statistics", "/statistics",
                  "the statistics of a theme are an object");
    return;
  }
  for (const auto& [name, value] : *members) {
    if (name == "surface") {
      const std::string* surface = AsString(&value);
      if (surface == nullptr ||
          !context.contract->statistics_surfaces.contains(*surface)) {
        context.Error("theme.statistics", "/statistics/surface",
                      "the statistics surface is bare, box, glass or corner");
      }
    } else if (name == "inSettings") {
      if (!AsBool(&value).has_value()) {
        context.Error("theme.statistics", "/statistics/inSettings",
                      "inSettings is true or false");
      }
    } else {
      context.Error("theme.statistics", Child("/statistics", name),
                    "unknown statistics member");
    }
  }
  if (RequiredContract(manifest).value_or(1) < 2) {
    context.Error("theme.contract.requires", "/statistics",
                  "a statistics look needs contract 2");
  }
}

void CheckMenu(ManifestContext& context,
               const base::JsonValue::Object& manifest) {
  const int64_t required_contract = RequiredContract(manifest).value_or(1);
  if (const base::JsonValue* menu = Member(manifest, "settingsMenu")) {
    const std::string* style = AsString(menu);
    if (style == nullptr ||
        !context.contract->settings_menu_styles.contains(*style)) {
      context.Error("theme.menu.style", "/settingsMenu",
                    "the settings menu style is panel, list, sheet or drawer");
    } else if (required_contract < 2) {
      context.Error("theme.contract.requires", "/settingsMenu",
                    "a settings menu style needs contract 2");
    }
  }
  if (required_contract >= 2) {
    return;
  }
  const auto* animations = AsObject(Member(manifest, "animations"));
  if (animations == nullptr) {
    return;
  }
  for (const auto& animation : *animations) {
    if (animation.key.starts_with("menu.")) {
      context.Error("theme.contract.requires",
                    Child("/animations", animation.key),
                    "menu animations need contract 2");
    }
  }
}

void CheckDecorations(ManifestContext& context,
                      const base::JsonValue::Object& manifest) {
  const base::JsonValue* decorations = Member(manifest, "decorations");
  if (decorations == nullptr) {
    return;
  }
  const base::JsonValue::Object* object = nullptr;
  if (!ReadAnyObject(context, decorations, "/decorations", "decorations",
                     object)) {
    return;
  }
  if (object->size() > kMaxDecorations) {
    context.Error(
        "theme.decoration.limit", "/decorations",
        absl::StrCat("a theme has at most ", kMaxDecorations, " decorations"));
  }
  for (const base::JsonMember& decoration : *object) {
    const std::string member = Child("/decorations", decoration.key);
    if (!IsThemeName(decoration.key) ||
        context.contract->route_icons.contains(decoration.key)) {
      context.Error("theme.decoration.name", member,
                    "a decoration name is a lower-case name that is not a "
                    "route identifier");
    }
    context.decoration_names.insert(decoration.key);
    CheckFileReference(context, member, &decoration.value, ".svg");
  }
}

void CheckRouteStyle(ManifestContext& context, const std::string& member,
                     const base::JsonValue& value) {
  const base::JsonValue::Object* style = AsObject(&value);
  if (style == nullptr) {
    context.Error("theme.manifest.type", member,
                  "a route style must be an object");
    return;
  }
  for (const base::JsonMember& property : *style) {
    const std::string* reference = AsString(&property.value);
    if (!context.contract->route_properties.contains(property.key) ||
        reference == nullptr || !IsTokenReference(*reference)) {
      context.Error("theme.route.property", Child(member, property.key),
                    "a route style sets tint, activeTint or size to a token "
                    "reference");
    }
  }
}

void CheckRouteControls(ManifestContext& context,
                        const base::JsonValue::Object& manifest) {
  const base::JsonValue* routes = Member(manifest, "routeControls");
  if (routes == nullptr) {
    return;
  }
  const base::JsonValue::Object* object = nullptr;
  if (!ReadAnyObject(context, routes, "/routeControls", "routeControls",
                     object)) {
    return;
  }
  for (const base::JsonMember& route : *object) {
    const std::string member = Child("/routeControls", route.key);
    if (!context.contract->route_icons.contains(route.key)) {
      context.Error("theme.route.unknown", member,
                    absl::StrCat(route.key, " is not a route control"));
      continue;
    }
    CheckRouteStyle(context, member, route.value);
  }
}

void CheckAssets(ManifestContext& context,
                 const base::JsonValue::Object& manifest) {
  CheckDecorations(context, manifest);
  if (const base::JsonValue* preview = Member(manifest, "preview")) {
    CheckFileReference(context, "/preview", preview, ".svg");
  }
  CheckRouteControls(context, manifest);
}

void CheckSurface(ManifestContext& context, const std::string& member,
                  const base::JsonValue& value) {
  const base::JsonValue::Object* surface = AsObject(&value);
  if (surface == nullptr) {
    context.Error("theme.manifest.type", member, "a surface must be an object");
    return;
  }
  const std::string* kind = AsString(Member(*surface, "kind"));
  if (kind == nullptr || (*kind != "none" && *kind != "solid" &&
                          *kind != "scrim" && *kind != "glass")) {
    context.Error("theme.surface.kind", Child(member, "kind"),
                  "a surface is none, solid, scrim or glass");
    return;
  }
  const auto require_colour = [&](std::string_view name) {
    const base::JsonValue* colour = Member(*surface, name);
    if (colour == nullptr || !CheckColour(*colour)) {
      context.Error(
          "theme.surface.colour", Child(member, name),
          absl::StrCat("a ", *kind, " surface needs a colour ", name));
    }
  };
  if (*kind == "solid" || *kind == "scrim") {
    require_colour("color");
  } else if (*kind == "glass") {
    require_colour("tint");
    require_colour("fallback");
    const std::string* filter = AsString(Member(*surface, "filter"));
    if (filter == nullptr || !context.filter_names.contains(*filter)) {
      context.Error("theme.surface.filter", Child(member, "filter"),
                    "a glass surface names a filter stack the theme defines");
    }
  }
  if (const base::JsonValue* decoration = Member(*surface, "decoration")) {
    const std::string* name = AsString(decoration);
    if (name == nullptr || !context.decoration_names.contains(*name)) {
      context.Error("theme.surface.decoration", Child(member, "decoration"),
                    "a surface names a decoration the theme defines");
    }
  }
}

void CheckSurfaces(ManifestContext& context,
                   const base::JsonValue::Object& manifest) {
  const base::JsonValue* value = Member(manifest, "surfaces");
  if (value == nullptr) {
    return;
  }
  const base::JsonValue::Object* surfaces = nullptr;
  if (!ReadAnyObject(context, value, "/surfaces", "surfaces", surfaces)) {
    return;
  }
  if (surfaces->size() > kMaxSurfaces) {
    context.Error(
        "theme.surface.limit", "/surfaces",
        absl::StrCat("a theme has at most ", kMaxSurfaces, " surfaces"));
  }
  for (const base::JsonMember& surface : *surfaces) {
    const std::string member = Child("/surfaces", surface.key);
    if (!IsThemeName(surface.key)) {
      context.Error("theme.surface.name", member,
                    "a surface name is a lower-case name");
    }
    CheckSurface(context, member, surface.value);
  }
}

void CollectNames(const base::JsonValue::Object& manifest,
                  std::string_view section, std::set<std::string>& names) {
  if (const base::JsonValue::Object* object =
          AsObject(Member(manifest, section))) {
    for (const base::JsonMember& member : *object) {
      names.insert(member.key);
    }
  }
}

bool ReadOptionValues(const base::JsonValue::Object& body,
                      std::set<std::string>& values) {
  const base::JsonValue::Array* declared = AsArray(Member(body, "values"));
  if (declared == nullptr || declared->size() < 2 ||
      declared->size() > kMaxOptionValues) {
    return false;
  }
  return std::ranges::all_of(*declared, [&values](const base::JsonValue& item) {
    const std::string* text = AsString(&item);
    return text != nullptr && IsThemeName(*text) && values.insert(*text).second;
  });
}

void CheckOverlays(ManifestContext& context, const std::string& option,
                   const std::string& member, std::string_view section,
                   const base::JsonValue& overlays,
                   const std::set<std::string>* values) {
  const std::string overlay_member = Child(member, section);
  const base::JsonValue::Object* overlay_object = AsObject(&overlays);
  if (overlay_object == nullptr) {
    context.Error("theme.manifest.type", overlay_member,
                  absl::StrCat(section, " must be an object"));
    return;
  }
  for (const base::JsonMember& overlay : *overlay_object) {
    const std::string overlay_pointer = Child(overlay_member, overlay.key);
    if (values != nullptr && !values->contains(overlay.key)) {
      context.Error(
          "theme.option.overlay", overlay_pointer,
          absl::StrCat(overlay.key, " is not a declared value of ", option));
    }
    if (section == "clock") {
      CheckClock(context, overlay_pointer, overlay.value);
    }
    if (section != "settings") {
      continue;
    }
    const base::JsonValue::Object* settings = AsObject(&overlay.value);
    if (settings == nullptr) {
      context.Error("theme.manifest.type", overlay_pointer,
                    "an option overlay must be an object");
      continue;
    }
    CheckSettingValues(context, overlay_pointer, *settings, true);
  }
}

void CheckOption(ManifestContext& context, const std::string& name,
                 const base::JsonValue& value) {
  const std::string member = Child("/options", name);
  if (!IsThemeName(name)) {
    context.Error("theme.option.name", member,
                  "an option name is a lower-case name");
  }
  const base::JsonValue::Object* body = AsObject(&value);
  if (body == nullptr) {
    context.Error("theme.manifest.type", member, "an option must be an object");
    return;
  }
  std::set<std::string> values;
  const bool values_valid = ReadOptionValues(*body, values);
  if (!values_valid) {
    context.Error("theme.option.values", Child(member, "values"),
                  "an option declares two to sixteen distinct values");
    values.clear();
  }
  const std::string* initial = AsString(Member(*body, "default"));
  if (initial == nullptr || (values_valid && !values.contains(*initial))) {
    context.Error("theme.option.default", Child(member, "default"),
                  "the default of an option is one of its values");
  }
  for (const std::string_view section : {"tokens", "settings", "clock"}) {
    if (const base::JsonValue* overlays = Member(*body, section)) {
      CheckOverlays(context, name, member, section, *overlays,
                    values_valid ? &values : nullptr);
    }
  }
}

}

bool IsThemeName(std::string_view text) {
  return !text.empty() && text.size() <= 32 && IsLowerAlpha(text.front()) &&
         std::ranges::all_of(text, IsNameTail);
}

bool IsTokenReference(std::string_view text) {
  if (text.size() < 5 || text.front() != '{' || text.back() != '}') {
    return false;
  }
  const std::vector<std::string_view> segments =
      Split(text.substr(1, text.size() - 2), '.');
  if (segments.size() < 2 || segments.front().empty() ||
      !IsLowerAlpha(segments.front().front())) {
    return false;
  }
  return std::ranges::all_of(segments, [](std::string_view segment) {
    return !segment.empty() && std::ranges::all_of(segment, IsNameTail);
  });
}

bool IsAspectRatio(std::string_view text) {
  const size_t colon = text.find(':');
  return colon != std::string_view::npos &&
         IsRatioPart(text.substr(0, colon)) &&
         IsRatioPart(text.substr(colon + 1));
}

bool CheckColour(const base::JsonValue& value) {
  if (const std::string* text = AsString(&value)) {
    return IsTokenReference(*text);
  }
  const base::JsonValue::Object* object = AsObject(&value);
  if (object == nullptr) {
    return false;
  }
  const base::JsonValue::Array* components =
      AsArray(Member(*object, "components"));
  if (components == nullptr || components->size() != 3 ||
      !std::ranges::all_of(*components, [](const base::JsonValue& item) {
        return AsNumber(&item).has_value();
      })) {
    return false;
  }
  if (!IsOneOf(Member(*object, "colorSpace"),
               {"oklch", "srgb", "display-p3"})) {
    return false;
  }
  if (const base::JsonValue* alpha = Member(*object, "alpha")) {
    const std::optional<double> number = AsNumber(alpha);
    return number.has_value() && *number >= 0 && *number <= 1;
  }
  return true;
}

void CheckOptions(ManifestContext& context,
                  const base::JsonValue::Object& manifest) {
  const base::JsonValue* value = Member(manifest, "options");
  if (value == nullptr) {
    return;
  }
  const base::JsonValue::Object* options = nullptr;
  if (!ReadAnyObject(context, value, "/options", "options", options)) {
    return;
  }
  if (options->size() > kMaxOptions) {
    context.Error(
        "theme.option.limit", "/options",
        absl::StrCat("a theme has at most ", kMaxOptions, " options"));
  }
  for (const base::JsonMember& option : *options) {
    CheckOption(context, option.key, option.value);
  }
}

bool ValidateTheme(const ThemeFiles& files, const Contract& contract,
                   const ValidationOptions& options,
                   std::vector<Diagnostic>& diagnostics) {
  ManifestContext context{.files = &files,
                          .contract = &contract,
                          .diagnostics = &diagnostics,
                          .filter_names = {},
                          .surface_names = {},
                          .decoration_names = {},
                          .official = options.official,
                          .errors = 0};
  const auto found = files.find(std::string(kManifestFile));
  if (found == files.end()) {
    context.Error("theme.manifest.missing", "",
                  "a theme folder needs a theme.json at its root");
    return false;
  }
  absl::StatusOr<base::JsonValue> parsed = base::ParseJson(
      found->second, base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                      .max_entries = kMaxTokens});
  if (!parsed.ok()) {
    context.Error("theme.manifest.json", "",
                  std::string(parsed.status().message()));
    return false;
  }
  const base::JsonValue::Object* manifest = AsObject(&*parsed);
  if (manifest == nullptr) {
    context.Error("theme.manifest.type", "", "theme.json must be an object");
    return false;
  }
  CollectNames(*manifest, "filters", context.filter_names);
  CollectNames(*manifest, "surfaces", context.surface_names);
  CollectNames(*manifest, "decorations", context.decoration_names);
  CheckMembers(context, *manifest);
  CheckIdentity(context, *manifest);
  CheckMemberSettings(context, *manifest);
  CheckSettings(context, *manifest);
  CheckOptions(context, *manifest);
  CheckTokenSources(context, *manifest);
  CheckIcons(context, *manifest);
  CheckAssets(context, *manifest);
  CheckFonts(context, *manifest);
  CheckSurfaces(context, *manifest);
  CheckFilters(context, *manifest);
  CheckLayouts(context, *manifest);
  CheckMenu(context, *manifest);
  CheckStatistics(context, *manifest);
  CheckCardStyles(context, *manifest);
  CheckDetailed(context, *manifest);
  CheckReconnect(context, *manifest);
  CheckClockContract(context, *manifest);
  CheckAnimationAssets(context, *manifest, ReadAnimations(context, *manifest));
  return context.errors == 0;
}

bool ValidateTheme(const ThemeFiles& files, const Contract& contract,
                   std::vector<Diagnostic>& diagnostics) {
  return ValidateTheme(files, contract, ValidationOptions{.official = false},
                       diagnostics);
}

bool ValidateTheme(const ThemeFiles& files,
                   std::vector<Diagnostic>& diagnostics) {
  return ValidateTheme(files, EmbeddedContract(), diagnostics);
}

}
