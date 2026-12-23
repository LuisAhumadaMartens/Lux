#include "umbra/theme/theme_files.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "umbra/base/json.h"
#include "umbra/theme/svg_icon.h"

namespace umbra::theme {

namespace {

constexpr std::string_view kManifestPath = "theme.json";
constexpr std::string_view kBaseTokensPath = "tokens/base.tokens.json";
constexpr std::string_view kLicencePath = "LICENCE";

struct Alias {
  std::string target;
};

using TokenTable = std::map<std::string, std::optional<Alias>>;

bool EndsWith(std::string_view text, std::string_view suffix) {
  return text.size() >= suffix.size() &&
         text.substr(text.size() - suffix.size()) == suffix;
}

bool StartsWith(std::string_view text, std::string_view prefix) {
  return text.starts_with(prefix);
}

bool IsFlatIn(std::string_view path, std::string_view directory) {
  return StartsWith(path, directory) &&
         path.find('/', directory.size()) == std::string_view::npos;
}

std::string Lower(std::string_view text) {
  std::string result(text);
  for (char& value : result) {
    if (value >= 'A' && value <= 'Z') {
      value = static_cast<char>(value - 'A' + 'a');
    }
  }
  return result;
}

std::string_view Extension(std::string_view path) {
  const size_t slash = path.rfind('/');
  const std::string_view name =
      slash == std::string_view::npos ? path : path.substr(slash + 1);
  const size_t dot = name.rfind('.');
  return dot == std::string_view::npos ? std::string_view()
                                       : name.substr(dot + 1);
}

bool Contains(std::initializer_list<std::string_view> list,
              std::string_view value) {
  return std::ranges::find(list, value) != list.end();
}

std::optional<std::string> SegmentRule(std::string_view path) {
  for (const std::string_view segment : absl::StrSplit(path, '/')) {
    if (segment.empty() || segment == ".") {
      return "theme.path.segment";
    }
    if (segment == "..") {
      return "theme.path.parent";
    }
  }
  return std::nullopt;
}

bool IsPathCharacter(char value) {
  return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
         (value >= '0' && value <= '9') || value == '.' || value == '_' ||
         value == '-' || value == '/';
}

std::optional<std::string> PathRule(std::string_view path) {
  if (path.empty()) {
    return "theme.path.empty";
  }
  if (path.find('\\') != std::string_view::npos) {
    return "theme.path.backslash";
  }
  if (path.front() == '/' ||
      (path.size() >= 2 && path[1] == ':' &&
       std::isalpha(static_cast<unsigned char>(path[0])) != 0)) {
    return "theme.path.absolute";
  }
  if (std::optional<std::string> rule = SegmentRule(path)) {
    return rule;
  }
  if (path != kLicencePath &&
      std::ranges::any_of(path, [](char v) { return v >= 'A' && v <= 'Z'; })) {
    return "theme.path.case";
  }
  if (path.front() == '.' || path.find("/.") != std::string_view::npos) {
    return "theme.path.hidden";
  }
  if (!std::ranges::all_of(path, IsPathCharacter)) {
    return "theme.path.character";
  }
  return std::nullopt;
}

bool IsAllowedPath(std::string_view path) {
  if (path == kManifestPath || path == kLicencePath || path == "preview.svg") {
    return true;
  }
  if (IsFlatIn(path, "tokens/")) {
    return EndsWith(path, ".tokens.json");
  }
  if (IsFlatIn(path, "icons/") || IsFlatIn(path, "decorations/")) {
    return EndsWith(path, ".svg");
  }
  if (IsFlatIn(path, "fonts/")) {
    return Contains({"woff2", "otf", "ttf", "txt"}, Extension(path));
  }
  return false;
}

std::string FileRule(std::string_view path) {
  const std::string extension = Lower(Extension(path));
  if (Contains({"png", "jpg", "jpeg", "gif", "webp", "avif", "bmp", "ico",
                "tif", "tiff", "heic", "apng"},
               extension)) {
    return "theme.file.raster";
  }
  if (Contains({"html", "htm", "xhtml", "xml", "xsl", "css"}, extension)) {
    return "theme.file.markup";
  }
  if (Contains({"js", "mjs", "cjs", "ts", "wasm", "py", "sh", "lua"},
               extension)) {
    return "theme.file.script";
  }
  if (Contains({"glsl", "wgsl", "metal", "frag", "vert", "hlsl", "spv"},
               extension)) {
    return "theme.file.shader";
  }
  return "theme.file.unknown";
}

bool LooksLikeAddress(std::string_view text) {
  static constexpr std::array<std::string_view, 11> kSchemes = {
      "data:", "javascript:", "vbscript:", "file:",  "blob:", "mailto:",
      "tel:",  "about:",      "http:",     "https:", "ftp:"};
  const std::string lower = Lower(text);
  return lower.find("://") != std::string::npos || StartsWith(lower, "//") ||
         std::ranges::any_of(kSchemes, [&lower](std::string_view scheme) {
           return StartsWith(lower, scheme);
         });
}

std::string EscapePointer(std::string_view key) {
  std::string result;
  for (const char value : key) {
    if (value == '~') {
      result.append("~0");
    } else if (value == '/') {
      result.append("~1");
    } else {
      result.push_back(value);
    }
  }
  return result;
}

class Checker {
 public:
  Checker(const ThemeFiles* files, std::vector<Diagnostic>* diagnostics)
      : files_(files), diagnostics_(diagnostics) {}

  bool Run() {
    CheckLimits();
    if (!valid_) {
      return false;
    }
    for (const auto& [path, content] : *files_) {
      CheckFile(path, content);
    }
    if (!files_->contains(std::string(kManifestPath))) {
      Error("theme.manifest.missing", std::string(kManifestPath), "",
            "a theme folder needs a theme.json at its root");
    }
    if (canonical_bytes_ > kMaxTotalBytes) {
      Error("theme.limit.size", "", "",
            "the canonical files exceed the theme byte limit");
    }
    CheckTokens();
    CheckAliases();
    return valid_;
  }

 private:
  void Error(std::string rule, std::string file, std::string member,
             std::string message) {
    valid_ = false;
    Report(*diagnostics_, Severity::kError, std::move(rule), std::move(file),
           std::move(member), std::move(message));
  }

  void CheckLimits() {
    if (files_->size() > kMaxFiles) {
      Error("theme.limit.files", "", "",
            absl::StrCat("a theme has at most ", kMaxFiles, " files, not ",
                         files_->size()));
    }
    size_t total = 0;
    size_t fonts = 0;
    for (const auto& [path, content] : *files_) {
      if (IsFontFile(path)) {
        fonts += content.size();
        if (content.size() > kMaxFontFaceBytes) {
          Error("theme.limit.font", path, "",
                absl::StrCat("a font face is at most ", kMaxFontFaceBytes,
                             " bytes, not ", content.size()));
        }
      } else {
        total += content.size();
      }
    }
    if (total > kMaxTotalBytes) {
      Error("theme.limit.size", "", "",
            absl::StrCat("a theme holds at most ", kMaxTotalBytes,
                         " bytes apart from fonts, not ", total));
    }
    if (fonts > kMaxFontBytes) {
      Error("theme.limit.fonts", "", "",
            absl::StrCat("the fonts of a theme total at most ", kMaxFontBytes,
                         " bytes, not ", fonts));
    }
  }

  void CheckFile(const std::string& path, const std::string& content) {
    if (std::optional<std::string> rule = PathRule(path)) {
      Error(*rule, path, "",
            absl::StrCat("the path \"", path, "\" is not allowed"));
      return;
    }
    if (!IsAllowedPath(path)) {
      Error(FileRule(path), path, "",
            absl::StrCat("a theme folder cannot hold \"", path, "\""));
      return;
    }
    if (IsBinaryFile(path)) {
      return;
    }
    if (!base::IsValidUtf8(content) ||
        content.find('\0') != std::string::npos) {
      Error("theme.file.encoding", path, "", "the file is not UTF-8 text");
      return;
    }
    if (IsJsonFile(path)) {
      CheckJson(path, content);
    } else {
      canonical_bytes_ += content.size();
      if (EndsWith(path, ".svg")) {
        if (Contains({"icons/airplay.svg", "icons/cast.svg",
                      "decorations/airplay.svg", "decorations/cast.svg"},
                     path)) {
          Error("theme.svg.invalid", path, "",
                "this glyph belongs to the platform");
          return;
        }
        const auto icon = ReadSvgIcon(content);
        if (!icon.ok()) {
          Error(absl::IsResourceExhausted(icon.status()) ? "theme.svg.limit"
                                                         : "theme.svg.invalid",
                path, "", std::string(icon.status().message()));
        }
      }
    }
  }

  void CheckJson(const std::string& path, const std::string& content) {
    auto parsed = base::ParseJson(
        content, base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                  .max_entries = kMaxTokens});
    if (!parsed.ok()) {
      const bool limit =
          parsed.status().code() == absl::StatusCode::kResourceExhausted;
      Error(limit ? "theme.json.limit" : "theme.json.syntax", path, "",
            std::string(parsed.status().message()));
      return;
    }
    const auto canonical = base::SerializeCanonicalJson(*parsed);
    if (!canonical.ok()) {
      Error("theme.json.number", path, "",
            std::string(canonical.status().message()));
      return;
    }
    canonical_bytes_ += canonical->size();
    ScanAddresses(path, *parsed, "");
    if (EndsWith(path, ".tokens.json")) {
      parsed_tokens_.emplace(path, std::move(*parsed));
    }
  }

  void ScanAddresses(const std::string& path, const base::JsonValue& value,
                     const std::string& pointer) {
    if (const auto* text = std::get_if<std::string>(&value.value)) {
      if (LooksLikeAddress(*text)) {
        Error("theme.json.address", path, pointer,
              "a theme cannot hold an address");
      }
    } else if (const auto* object =
                   std::get_if<base::JsonValue::Object>(&value.value)) {
      for (const auto& [key, member] : *object) {
        if (pointer.empty() && key == "$schema") {
          const auto* schema = std::get_if<std::string>(&member.value);
          if (schema != nullptr && schema->starts_with("https://")) {
            continue;
          }
        }
        ScanAddresses(path, member,
                      absl::StrCat(pointer, "/", EscapePointer(key)));
      }
    } else if (const auto* array =
                   std::get_if<base::JsonValue::Array>(&value.value)) {
      for (size_t index = 0; index < array->size(); ++index) {
        ScanAddresses(path, (*array)[index], absl::StrCat(pointer, "/", index));
      }
    }
  }

  void Collect(const base::JsonValue::Object& object, const std::string& prefix,
               TokenTable& table, size_t& count) {
    if (const base::JsonValue* value = FindMember(object, "$value")) {
      ++count;
      std::optional<Alias> alias;
      if (const auto* text = std::get_if<std::string>(&value->value);
          text != nullptr && text->size() > 2 && text->front() == '{' &&
          text->back() == '}') {
        alias = Alias{text->substr(1, text->size() - 2)};
      }
      table[prefix] = std::move(alias);
      return;
    }
    for (const auto& [key, member] : object) {
      if (key.starts_with('$')) {
        continue;
      }
      if (const auto* child =
              std::get_if<base::JsonValue::Object>(&member.value)) {
        Collect(*child, prefix.empty() ? key : absl::StrCat(prefix, ".", key),
                table, count);
      }
    }
  }

  static const base::JsonValue* FindMember(
      const base::JsonValue::Object& object, std::string_view key) {
    const auto found = std::ranges::find_if(
        object, [key](const auto& entry) { return entry.key == key; });
    return found == object.end() ? nullptr : &found->value;
  }

  void CheckTokens() {
    size_t total = 0;
    for (const auto& [path, document] : parsed_tokens_) {
      const auto* object =
          std::get_if<base::JsonValue::Object>(&document.value);
      if (object == nullptr) {
        Error("theme.tokens.shape", path, "", "a token file is a JSON object");
        continue;
      }
      TokenTable table;
      size_t count = 0;
      Collect(*object, "", table, count);
      total += count;
      tables_.emplace(path, std::move(table));
    }
    if (total > kMaxTokens) {
      Error("theme.limit.tokens", "", "",
            absl::StrCat("a theme has at most ", kMaxTokens, " tokens, not ",
                         total));
    }
  }

  void CheckAliases() {
    const auto base_found = tables_.find(std::string(kBaseTokensPath));
    const TokenTable* base_table =
        base_found == tables_.end() ? nullptr : &base_found->second;
    for (const auto& [path, table] : tables_) {
      const bool overlay = base_table != nullptr && &table != base_table;
      auto lookup =
          [&](const std::string& name) -> const std::optional<Alias>* {
        if (const auto found = table.find(name); found != table.end()) {
          return &found->second;
        }
        if (overlay) {
          if (const auto found = base_table->find(name);
              found != base_table->end()) {
            return &found->second;
          }
        }
        return nullptr;
      };
      for (const auto& [name, alias] : table) {
        CheckChain(path, name, lookup,
                   [&](const std::string&) { return true; });
      }
      if (overlay) {
        for (const auto& [name, alias] : *base_table) {
          if (!table.contains(name)) {
            CheckChain(path, name, lookup, [&](const std::string& visited) {
              return table.contains(visited);
            });
          }
        }
      }
    }
  }

  template <typename Lookup, typename Touches>
  void CheckChain(const std::string& path, const std::string& start,
                  const Lookup& lookup, const Touches& touches) {
    std::set<std::string> visited{start};
    const std::optional<Alias>* current = lookup(start);
    size_t hops = 0;
    bool touched = false;
    while (current != nullptr && current->has_value()) {
      const std::string next = (*current)->target;
      ++hops;
      touched = touched || touches(next);
      if (!visited.insert(next).second) {
        if (touched) {
          Error("theme.alias.cycle", path, start,
                absl::StrCat("the alias of \"", start, "\" leads back to \"",
                             next, "\""));
        }
        return;
      }
      if (hops > kMaxAliasChain) {
        if (touched) {
          Error("theme.alias.chain", path, start,
                absl::StrCat("the alias chain of \"", start,
                             "\" is longer than ", kMaxAliasChain));
        }
        return;
      }
      current = lookup(next);
    }
  }

  bool valid_ = true;
  size_t canonical_bytes_ = 0;
  const ThemeFiles* files_;
  std::vector<Diagnostic>* diagnostics_;
  std::map<std::string, base::JsonValue> parsed_tokens_;
  std::map<std::string, TokenTable> tables_;
};

}

bool HasErrors(const std::vector<Diagnostic>& diagnostics) {
  return std::ranges::any_of(diagnostics, [](const Diagnostic& diagnostic) {
    return diagnostic.severity == Severity::kError;
  });
}

void Report(std::vector<Diagnostic>& diagnostics, Severity severity,
            std::string rule, std::string file, std::string member,
            std::string message) {
  Diagnostic diagnostic{.severity = severity,
                        .rule = std::move(rule),
                        .file = std::move(file),
                        .member = std::move(member),
                        .message = std::move(message)};
  if (diagnostics.size() < kMaxDiagnostics) {
    diagnostics.push_back(std::move(diagnostic));
    return;
  }
  if (diagnostics.size() == kMaxDiagnostics) {
    diagnostics.push_back(
        Diagnostic{.severity = Severity::kWarning,
                   .rule = "theme.diagnostics.truncated",
                   .file = "",
                   .member = "",
                   .message = "further diagnostics are not listed"});
  }
  if (severity != Severity::kError) {
    return;
  }
  const auto marker = std::prev(diagnostics.end());
  const auto warning =
      std::find_if(std::make_reverse_iterator(marker), diagnostics.rend(),
                   [](const Diagnostic& listed) {
                     return listed.severity == Severity::kWarning;
                   });
  if (warning != diagnostics.rend()) {
    std::rotate(std::prev(warning.base()), warning.base(), marker);
    *std::prev(marker) = std::move(diagnostic);
  }
}

bool IsJsonFile(std::string_view path) {
  return path == kManifestPath || EndsWith(path, ".tokens.json");
}

bool IsFontFile(std::string_view path) {
  return IsFlatIn(path, "fonts/") &&
         Contains({"woff2", "otf", "ttf"}, Extension(path));
}

bool IsBinaryFile(std::string_view path) { return IsFontFile(path); }

bool CheckFiles(const ThemeFiles& files, std::vector<Diagnostic>& diagnostics) {
  return Checker(&files, &diagnostics).Run();
}

}
