#include "umbra/theme/theme_fonts.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

struct DeclaredFace {
  std::string file;
  int32_t weight_low = 400;
  int32_t weight_high = 400;
  bool italic = false;
};

struct DeclaredFamily {
  std::string key;
  std::string family;
  std::string licence;
  std::vector<DeclaredFace> faces;
};

std::optional<DeclaredFace> ReadDeclaredFace(const base::JsonValue& item) {
  const base::JsonValue::Object* face = AsObject(&item);
  const std::string* file =
      face == nullptr ? nullptr : AsString(Member(*face, "file"));
  if (file == nullptr) {
    return std::nullopt;
  }
  DeclaredFace result{
      .file = *file, .weight_low = 400, .weight_high = 400, .italic = false};
  if (const base::JsonValue* weight = Member(*face, "weight")) {
    const base::JsonValue::Array* range = AsArray(weight);
    if (range != nullptr && range->size() == 2) {
      result.weight_low =
          static_cast<int32_t>(AsInteger(&range->front()).value_or(400));
      result.weight_high =
          static_cast<int32_t>(AsInteger(&range->back()).value_or(400));
    } else if (range == nullptr) {
      result.weight_low = static_cast<int32_t>(AsInteger(weight).value_or(400));
      result.weight_high = result.weight_low;
    }
  }
  if (const std::string* style = AsString(Member(*face, "style"))) {
    result.italic = *style == "italic";
  }
  return result;
}

std::optional<DeclaredFamily> ReadDeclaredFamily(
    const base::JsonMember& entry) {
  const base::JsonValue::Object* body = AsObject(&entry.value);
  const base::JsonValue::Array* faces =
      body == nullptr ? nullptr : AsArray(Member(*body, "faces"));
  const std::string* family =
      body == nullptr ? nullptr : AsString(Member(*body, "family"));
  if (faces == nullptr || family == nullptr) {
    return std::nullopt;
  }
  DeclaredFamily declared{
      .key = entry.key, .family = *family, .licence = {}, .faces = {}};
  if (const std::string* licence = AsString(Member(*body, "licence"))) {
    declared.licence = *licence;
  }
  for (const base::JsonValue& item : *faces) {
    if (std::optional<DeclaredFace> face = ReadDeclaredFace(item)) {
      declared.faces.push_back(std::move(*face));
    }
  }
  return declared;
}

std::vector<DeclaredFamily> ReadDeclaredFonts(const ThemeFiles& files) {
  std::vector<DeclaredFamily> families;
  const auto found = files.find(std::string(kManifestFile));
  if (found == files.end()) {
    return families;
  }
  const absl::StatusOr<base::JsonValue> parsed = base::ParseJson(
      found->second, base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                      .max_entries = kMaxTokens});
  if (!parsed.ok()) {
    return families;
  }
  const base::JsonValue::Object* manifest = AsObject(&*parsed);
  const base::JsonValue::Object* fonts =
      manifest == nullptr ? nullptr : AsObject(Member(*manifest, "fonts"));
  if (fonts == nullptr) {
    return families;
  }
  for (const base::JsonMember& entry : *fonts) {
    if (std::optional<DeclaredFamily> declared = ReadDeclaredFamily(entry)) {
      families.push_back(std::move(*declared));
    }
  }
  return families;
}

}

std::set<std::string> ThemeFonts::Keys() const {
  std::set<std::string> keys;
  for (const ThemeFontFamily& family : families) {
    keys.insert(family.key);
  }
  return keys;
}

ThemeFonts LoadThemeFonts(const ThemeFiles& files,
                          const FontSanitiser* sanitiser,
                          std::vector<Diagnostic>& diagnostics) {
  ThemeFonts result;
  for (const DeclaredFamily& declared : ReadDeclaredFonts(files)) {
    const std::string member = Child("/fonts", declared.key);
    if (sanitiser == nullptr) {
      Report(diagnostics, Severity::kWarning,
             std::string(kFontSanitiserUnavailable), std::string(kManifestFile),
             member,
             absl::StrCat("this build has no font sanitiser, so the font ",
                          declared.key, " is skipped"));
      continue;
    }
    ThemeFontFamily family{.key = declared.key,
                           .family = declared.family,
                           .licence = declared.licence,
                           .faces = {}};
    bool accepted = true;
    for (const DeclaredFace& face : declared.faces) {
      const auto stored = files.find(face.file);
      if (stored == files.end()) {
        accepted = false;
        Report(diagnostics, Severity::kWarning, "theme.file.missing", face.file,
               member, absl::StrCat("the theme has no file ", face.file));
        break;
      }
      FontOutcome outcome =
          sanitiser->Sanitise(stored->second, FontMode::kRuntime);
      if (!outcome.ok) {
        accepted = false;
        Report(diagnostics, Severity::kWarning, outcome.rule, face.file, member,
               absl::StrCat("the font ", declared.key,
                            " is dropped: ", outcome.message));
        break;
      }
      family.faces.push_back(ThemeFontFace{.file = face.file,
                                           .weight_low = face.weight_low,
                                           .weight_high = face.weight_high,
                                           .italic = face.italic,
                                           .bytes = std::move(outcome.bytes)});
    }
    if (accepted) {
      result.families.push_back(std::move(family));
    }
  }
  return result;
}

bool RewriteThemeFonts(ThemeFiles& files, const FontSanitiser& sanitiser,
                       FontMode mode, const Woff2Encoder& encoder,
                       std::vector<Diagnostic>& diagnostics) {
  bool ok = true;
  std::set<std::string> done;
  for (const DeclaredFamily& declared : ReadDeclaredFonts(files)) {
    const std::string member = Child("/fonts", declared.key);
    for (const DeclaredFace& face : declared.faces) {
      const auto stored = files.find(face.file);
      if (stored == files.end() || !done.insert(face.file).second) {
        continue;
      }
      FontOutcome outcome = sanitiser.Sanitise(stored->second, mode);
      if (!outcome.ok) {
        ok = false;
        Report(diagnostics, Severity::kError, outcome.rule, face.file, member,
               std::move(outcome.message));
        continue;
      }
      if (face.file.ends_with(".woff2")) {
        std::optional<std::string> encoded =
            encoder ? encoder(outcome.bytes) : std::nullopt;
        if (!encoded.has_value()) {
          ok = false;
          Report(diagnostics, Severity::kError, "theme.font.encode", face.file,
                 member, "the face could not be written as WOFF2");
          continue;
        }
        outcome.bytes = std::move(*encoded);
      }
      if (outcome.bytes.size() > kMaxFontFaceBytes) {
        ok = false;
        Report(diagnostics, Severity::kError, "theme.font.size", face.file,
               member,
               absl::StrCat("the rewritten face is ", outcome.bytes.size(),
                            " bytes, over the limit of ", kMaxFontFaceBytes));
        continue;
      }
      stored->second = std::move(outcome.bytes);
    }
  }
  return ok;
}

}
