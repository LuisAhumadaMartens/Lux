#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/font_order.h"
#include "umbra/theme/font_spdx.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

constexpr size_t kMaxFamilies = 2;
constexpr size_t kMaxFaces = 4;
constexpr size_t kMaxFamilyNameLength = 64;
constexpr size_t kMaxLicenceLength = 128;
constexpr size_t kMaxRanges = 32;
constexpr size_t kMaxFeatures = 16;

bool IsHex(char value) {
  return (value >= '0' && value <= '9') || (value >= 'A' && value <= 'F');
}

bool IsRangeBound(std::string_view text) {
  return text.size() >= 4 && text.size() <= 6 &&
         std::ranges::all_of(text, IsHex);
}

bool IsUnicodeRange(std::string_view text) {
  if (!text.starts_with("U+")) {
    return false;
  }
  text.remove_prefix(2);
  const size_t dash = text.find('-');
  if (dash == std::string_view::npos) {
    return IsRangeBound(text);
  }
  const std::string_view first = text.substr(0, dash);
  const std::string_view last = text.substr(dash + 1);
  if (!IsRangeBound(first) || !IsRangeBound(last)) {
    return false;
  }
  constexpr size_t kWidth = 6;
  const auto padded = [](std::string_view bound) {
    return std::string(kWidth - bound.size(), '0').append(bound);
  };
  return padded(first) <= padded(last);
}

bool IsFeatureTag(std::string_view text) {
  return text.size() == 4 && std::ranges::all_of(text, [](char value) {
           return (value >= 'a' && value <= 'z') ||
                  (value >= '0' && value <= '9');
         });
}

size_t CountCharacters(std::string_view text) {
  return static_cast<size_t>(std::ranges::count_if(text, [](char value) {
    return (static_cast<unsigned char>(value) & 0xC0) != 0x80;
  }));
}

bool HasFontSuffix(std::string_view path) {
  return path.starts_with("fonts/") &&
         (path.ends_with(".woff2") || path.ends_with(".otf") ||
          path.ends_with(".ttf"));
}

bool HasLicenceSuffix(std::string_view path) {
  return path.starts_with("fonts/") &&
         (path.ends_with(".txt") || path.ends_with(".md"));
}

void CheckStringList(ManifestContext& context, const std::string& member,
                     const base::JsonValue* value, size_t minimum, size_t limit,
                     bool (*valid)(std::string_view), std::string_view rule,
                     std::string_view what) {
  if (value == nullptr) {
    return;
  }
  const base::JsonValue::Array* list = AsArray(value);
  if (list == nullptr || list->size() < minimum || list->size() > limit) {
    context.Error(std::string(rule), member,
                  absl::StrCat(what, " is a list of ", minimum, " to ", limit,
                               " entries"));
    return;
  }
  std::set<std::string> seen;
  for (size_t index = 0; index < list->size(); ++index) {
    const std::string* text = AsString(&(*list)[index]);
    if (text == nullptr || !valid(*text) || !seen.insert(*text).second) {
      context.Error(std::string(rule), Child(member, index),
                    absl::StrCat(what, " entries are valid and unique"));
    }
  }
}

bool CheckWeight(const base::JsonValue* value, int64_t& weight) {
  const std::optional<int64_t> number = AsInteger(value);
  if (!number.has_value() || *number < 1 || *number > 1000) {
    return false;
  }
  weight = *number;
  return true;
}

void CheckFace(ManifestContext& context, const std::string& member,
               const base::JsonValue& value) {
  const base::JsonValue::Object* face = AsObject(&value);
  if (face == nullptr) {
    context.Error("theme.manifest.type", member, "a font face is an object");
    return;
  }
  for (const base::JsonMember& entry : *face) {
    if (entry.key != "file" && entry.key != "weight" && entry.key != "style") {
      context.Error("theme.font.member", Child(member, entry.key),
                    "a font face has file, weight and style");
    }
  }
  const std::string* file = AsString(Member(*face, "file"));
  if (file == nullptr || !HasFontSuffix(*file)) {
    context.Error("theme.font.face", Child(member, "file"),
                  "a face is a .woff2, .otf or .ttf file in fonts/");
  } else if (!context.files->contains(*file)) {
    context.Error("theme.file.missing", Child(member, "file"),
                  absl::StrCat("the theme has no file ", *file));
  }
  if (const base::JsonValue* weight = Member(*face, "weight")) {
    int64_t low = 0;
    bool valid = CheckWeight(weight, low);
    if (const base::JsonValue::Array* range = AsArray(weight)) {
      int64_t high = 0;
      valid = range->size() == 2 && CheckWeight(&range->front(), low) &&
              CheckWeight(&range->back(), high) && low <= high;
    }
    if (!valid) {
      context.Error("theme.font.weight", Child(member, "weight"),
                    "a weight is 1 to 1000, or a range of two weights");
    }
  }
  if (const base::JsonValue* style = Member(*face, "style")) {
    const std::string* text = AsString(style);
    if (text == nullptr || (*text != "normal" && *text != "italic")) {
      context.Error("theme.font.style", Child(member, "style"),
                    "a face style is normal or italic");
    }
  }
}

void CheckFamily(ManifestContext& context, const std::string& member,
                 const base::JsonMember& entry, size_t& faces) {
  if (!IsThemeName(entry.key) || entry.key == kInheritedFontKeyword ||
      entry.key == kSystemFontKeyword) {
    context.Error("theme.font.name", member,
                  "a font key is a lower-case name other than inherit and "
                  "system");
  }
  const base::JsonValue::Object* body = AsObject(&entry.value);
  if (body == nullptr) {
    context.Error("theme.manifest.type", member, "a font must be an object");
    return;
  }
  for (const base::JsonMember& item : *body) {
    if (item.key != "family" && item.key != "licence" &&
        item.key != "licenceFile" && item.key != "unicodeRanges" &&
        item.key != "features" && item.key != "faces") {
      context.Error("theme.font.member", Child(member, item.key),
                    "a font has family, licence, licenceFile, unicodeRanges, "
                    "features and faces");
    }
  }
  const std::string* family = AsString(Member(*body, "family"));
  if (family == nullptr || family->empty() ||
      CountCharacters(*family) > kMaxFamilyNameLength) {
    context.Error("theme.font.family", Child(member, "family"),
                  absl::StrCat("a family name is 1 to ", kMaxFamilyNameLength,
                               " characters"));
  }
  const std::string* licence = AsString(Member(*body, "licence"));
  if (licence == nullptr || licence->size() > kMaxLicenceLength ||
      !IsSpdxExpression(*licence)) {
    context.Error("theme.font.licence", Child(member, "licence"),
                  "a font names its licence as an SPDX expression");
  }
  const std::string* licence_file = AsString(Member(*body, "licenceFile"));
  if (licence_file == nullptr || !HasLicenceSuffix(*licence_file)) {
    context.Error("theme.font.licence_file", Child(member, "licenceFile"),
                  "the licence text is a .txt or .md file in fonts/");
  } else {
    const auto found = context.files->find(*licence_file);
    if (found == context.files->end() || found->second.empty()) {
      context.Error("theme.font.licence_file", Child(member, "licenceFile"),
                    absl::StrCat("the licence file ", *licence_file,
                                 " is missing or empty"));
    }
  }
  CheckStringList(context, Child(member, "unicodeRanges"),
                  Member(*body, "unicodeRanges"), 1, kMaxRanges, IsUnicodeRange,
                  "theme.font.ranges", "unicodeRanges");
  CheckStringList(context, Child(member, "features"), Member(*body, "features"),
                  0, kMaxFeatures, IsFeatureTag, "theme.font.features",
                  "features");
  const base::JsonValue::Array* list = AsArray(Member(*body, "faces"));
  if (list == nullptr || list->empty()) {
    context.Error("theme.font.faces", Child(member, "faces"),
                  "a font lists at least one face");
    return;
  }
  faces += list->size();
  for (size_t index = 0; index < list->size(); ++index) {
    CheckFace(context, Child(Child(member, "faces"), index), (*list)[index]);
  }
}

}

void CheckFonts(ManifestContext& context,
                const base::JsonValue::Object& manifest) {
  const base::JsonValue* value = Member(manifest, "fonts");
  if (value == nullptr) {
    return;
  }
  const base::JsonValue::Object* fonts = AsObject(value);
  if (fonts == nullptr) {
    context.Error("theme.manifest.type", "/fonts", "fonts must be an object");
    return;
  }
  if (fonts->size() > kMaxFamilies) {
    context.Error(
        "theme.font.limit", "/fonts",
        absl::StrCat("a theme has at most ", kMaxFamilies, " font families"));
  }
  size_t faces = 0;
  for (const base::JsonMember& entry : *fonts) {
    CheckFamily(context, Child("/fonts", entry.key), entry, faces);
  }
  if (faces > kMaxFaces) {
    context.Error("theme.font.limit", "/fonts",
                  absl::StrCat("a theme has at most ", kMaxFaces,
                               " font faces in total, not ", faces));
  }
}

}
