#include "umbra/theme/theme_fonts.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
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
  std::string licence_file;
  bool reversed_range = false;
  std::vector<CodepointRange> ranges;
  std::vector<std::string> features;
  std::vector<DeclaredFace> faces;
};

std::optional<uint32_t> ParseHexBound(std::string_view text) {
  if (text.empty() || text.size() > 6) {
    return std::nullopt;
  }
  uint32_t value = 0;
  for (const char digit : text) {
    uint32_t nibble = 0;
    if (digit >= '0' && digit <= '9') {
      nibble = static_cast<uint32_t>(digit - '0');
    } else if (digit >= 'A' && digit <= 'F') {
      nibble = static_cast<uint32_t>(digit - 'A' + 10);
    } else {
      return std::nullopt;
    }
    value = (value * 16) + nibble;
  }
  return value;
}

std::optional<CodepointRange> ParseRange(std::string_view text) {
  if (!text.starts_with("U+")) {
    return std::nullopt;
  }
  text.remove_prefix(2);
  const size_t dash = text.find('-');
  const std::optional<uint32_t> first = ParseHexBound(text.substr(0, dash));
  const std::optional<uint32_t> last =
      dash == std::string_view::npos ? first
                                     : ParseHexBound(text.substr(dash + 1));
  if (!first.has_value() || !last.has_value() || *first > *last) {
    return std::nullopt;
  }
  return CodepointRange{.first = *first, .last = *last};
}

void ReadStringList(const base::JsonValue* value,
                    const std::function<void(const std::string&)>& visit) {
  const base::JsonValue::Array* list = AsArray(value);
  if (list == nullptr) {
    return;
  }
  for (const base::JsonValue& item : *list) {
    if (const std::string* text = AsString(&item)) {
      visit(*text);
    }
  }
}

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
  DeclaredFamily declared{.key = entry.key,
                          .family = *family,
                          .licence = {},
                          .licence_file = {},
                          .reversed_range = false,
                          .ranges = {},
                          .features = {},
                          .faces = {}};
  if (const std::string* licence = AsString(Member(*body, "licence"))) {
    declared.licence = *licence;
  }
  if (const std::string* file = AsString(Member(*body, "licenceFile"))) {
    declared.licence_file = *file;
  }
  ReadStringList(Member(*body, "unicodeRanges"), [&](const std::string& text) {
    if (std::optional<CodepointRange> range = ParseRange(text)) {
      declared.ranges.push_back(*range);
    } else {
      declared.reversed_range = true;
    }
  });
  ReadStringList(Member(*body, "features"), [&](const std::string& text) {
    declared.features.push_back(text);
  });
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

std::vector<CodepointRange> DefaultSubsetRanges() {
  return {CodepointRange{.first = 0x0000, .last = 0x007F},
          CodepointRange{.first = 0x0080, .last = 0x00FF},
          CodepointRange{.first = 0x2000, .last = 0x206F}};
}

ThemeFonts StoredThemeFonts(const ThemeFiles& files) {
  ThemeFonts result;
  for (const DeclaredFamily& declared : ReadDeclaredFonts(files)) {
    ThemeFontFamily family{.key = declared.key,
                           .family = declared.family,
                           .licence = declared.licence,
                           .faces = {}};
    for (const DeclaredFace& face : declared.faces) {
      if (const auto stored = files.find(face.file); stored != files.end()) {
        family.faces.push_back(ThemeFontFace{.file = face.file,
                                             .weight_low = face.weight_low,
                                             .weight_high = face.weight_high,
                                             .italic = face.italic,
                                             .bytes = stored->second});
      }
    }
    result.families.push_back(std::move(family));
  }
  return result;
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

namespace {

FontSubsetRequest RequestFor(const ThemeFiles& files,
                             const DeclaredFamily& declared) {
  FontSubsetRequest request{
      .ranges = declared.ranges, .features = {}, .licence_text = {}};
  if (const auto licence = files.find(declared.licence_file);
      licence != files.end()) {
    request.licence_text = licence->second;
  }
  if (request.ranges.empty()) {
    request.ranges = DefaultSubsetRanges();
  }
  std::set<std::string> features(declared.features.begin(),
                                 declared.features.end());
  features.insert(std::string(kAlwaysKeptFeature));
  request.features.assign(features.begin(), features.end());
  return request;
}

void Widen(FontSubsetRequest& request, const FontSubsetRequest& other) {
  for (const CodepointRange& range : other.ranges) {
    if (std::ranges::none_of(request.ranges, [&](const CodepointRange& known) {
          return known.first == range.first && known.last == range.last;
        })) {
      request.ranges.push_back(range);
    }
  }
  std::set<std::string> features(request.features.begin(),
                                 request.features.end());
  features.insert(other.features.begin(), other.features.end());
  request.features.assign(features.begin(), features.end());
  if (request.licence_text.find(other.licence_text) == std::string::npos) {
    absl::StrAppend(&request.licence_text,
                    request.licence_text.empty() ? "" : "\n",
                    other.licence_text);
  }
}

std::map<std::string, FontSubsetRequest> RequestsByFile(
    const ThemeFiles& files, const std::vector<DeclaredFamily>& families) {
  std::map<std::string, FontSubsetRequest> requests;
  for (const DeclaredFamily& declared : families) {
    const FontSubsetRequest request = RequestFor(files, declared);
    for (const DeclaredFace& face : declared.faces) {
      Widen(requests[face.file], request);
    }
  }
  return requests;
}

bool SubsetFace(const FontSanitiser& sanitiser, FontMode mode,
                const Woff2Encoder& encoder, const FontSubsetter& subsetter,
                const FontSubsetRequest& request, const DeclaredFace& face,
                const std::string& member, FontOutcome& outcome,
                std::vector<Diagnostic>& diagnostics) {
  FontSubsetOutcome subset = subsetter(outcome.bytes, request);
  if (!subset.ok) {
    Report(diagnostics, Severity::kError, "theme.font.subset", face.file,
           member, std::move(subset.message));
    return false;
  }
  for (const std::string& name : subset.reserved_names) {
    Report(diagnostics, Severity::kWarning, "theme.font.reserved_name",
           face.file, member,
           absl::StrCat("the font declares the reserved font name ", name,
                        " and its subset still carries it; subsetting is a "
                        "modification, so rename the font before packing"));
  }
  if (face.file.ends_with(".woff2")) {
    std::optional<std::string> encoded =
        encoder ? encoder(subset.bytes) : std::nullopt;
    if (!encoded.has_value()) {
      Report(diagnostics, Severity::kError, "theme.font.encode", face.file,
             member, "the face could not be written as WOFF2");
      return false;
    }
    subset.bytes = std::move(*encoded);
  }
  FontOutcome checked = sanitiser.Sanitise(subset.bytes, mode);
  if (!checked.ok) {
    Report(diagnostics, Severity::kError, checked.rule, face.file, member,
           std::move(checked.message));
    return false;
  }
  outcome = std::move(checked);
  return true;
}

bool StoreFace(const Woff2Encoder& encoder, const DeclaredFace& face,
               const std::string& member, FontOutcome& outcome,
               std::vector<Diagnostic>& diagnostics) {
  if (face.file.ends_with(".woff2")) {
    std::optional<std::string> encoded =
        encoder ? encoder(outcome.bytes) : std::nullopt;
    if (!encoded.has_value()) {
      Report(diagnostics, Severity::kError, "theme.font.encode", face.file,
             member, "the face could not be written as WOFF2");
      return false;
    }
    outcome.bytes = std::move(*encoded);
  }
  if (outcome.bytes.size() > kMaxFontFaceBytes) {
    Report(diagnostics, Severity::kError, "theme.font.size", face.file, member,
           absl::StrCat("the rewritten face is ", outcome.bytes.size(),
                        " bytes, over the limit of ", kMaxFontFaceBytes));
    return false;
  }
  return true;
}

}

bool RewriteThemeFonts(ThemeFiles& files, const FontSanitiser& sanitiser,
                       FontMode mode, const Woff2Encoder& encoder,
                       const FontSubsetter& subsetter,
                       std::vector<Diagnostic>& diagnostics) {
  bool ok = true;
  std::set<std::string> done;
  const std::vector<DeclaredFamily> families = ReadDeclaredFonts(files);
  const std::map<std::string, FontSubsetRequest> requests =
      RequestsByFile(files, families);
  for (const DeclaredFamily& declared : families) {
    const std::string member = Child("/fonts", declared.key);
    if (mode == FontMode::kPack && subsetter && declared.reversed_range) {
      ok = false;
      Report(diagnostics, Severity::kError, "theme.font.ranges", "theme.json",
             Child(member, "unicodeRanges"), "a range ends before it starts");
      continue;
    }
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
      if ((mode == FontMode::kPack && subsetter &&
           !SubsetFace(sanitiser, mode, encoder, subsetter,
                       requests.at(face.file), face, member, outcome,
                       diagnostics)) ||
          !StoreFace(encoder, face, member, outcome, diagnostics)) {
        ok = false;
        continue;
      }
      stored->second = std::move(outcome.bytes);
    }
  }
  return ok;
}

}
