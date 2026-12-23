#include "umbra/theme/bundle.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "penumbra/interface/crypto_provider.h"
#include "umbra/base/json.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

namespace {

constexpr size_t kBundleNesting = kMaxJsonNesting + 2;

base::JsonValue Number(std::string_view literal) {
  return base::JsonValue{
      base::JsonNumber::FromLiteral(literal).value_or(base::JsonNumber())};
}

std::optional<std::string> Serialise(const ThemeFiles& files,
                                     std::vector<Diagnostic>& diagnostics) {
  base::JsonValue::Object members;
  for (const auto& [path, content] : files) {
    if (IsBinaryFile(path)) {
      members.push_back(
          {.key = path, .value = base::JsonValue{absl::Base64Escape(content)}});
    } else if (IsJsonFile(path)) {
      auto parsed = base::ParseJson(
          content, base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                    .max_entries = kMaxTokens});
      if (!parsed.ok()) {
        Report(diagnostics, Severity::kError, "theme.json.syntax", path, "",
               std::string(parsed.status().message()));
        return std::nullopt;
      }
      members.push_back({.key = path, .value = std::move(*parsed)});
    } else {
      members.push_back({.key = path, .value = base::JsonValue{content}});
    }
  }
  base::JsonValue::Object root;
  root.push_back({.key = "bundle", .value = Number("1")});
  root.push_back(
      {.key = "files", .value = base::JsonValue{std::move(members)}});
  auto text = base::SerializeCanonicalJson(base::JsonValue{std::move(root)});
  if (!text.ok()) {
    Report(diagnostics, Severity::kError, "theme.json.number", "", "",
           std::string(text.status().message()));
    return std::nullopt;
  }
  return std::move(*text);
}

void Fail(std::vector<Diagnostic>& diagnostics, std::string rule,
          std::string file, std::string message) {
  Report(diagnostics, Severity::kError, std::move(rule), std::move(file), "",
         std::move(message));
}

const base::JsonValue::Object* ReadEntries(
    std::string_view bundle, base::JsonValue& document,
    std::vector<Diagnostic>& diagnostics) {
  if (bundle.size() > kMaxBundleBytes) {
    Fail(diagnostics, "theme.bundle.size", "",
         absl::StrCat("a bundle is at most ", kMaxBundleBytes, " bytes, not ",
                      bundle.size()));
    return nullptr;
  }
  auto parsed =
      base::ParseJson(bundle, base::JsonLimits{.max_nesting = kBundleNesting,
                                               .max_entries = kMaxTokens});
  if (!parsed.ok()) {
    Fail(diagnostics,
         parsed.status().code() == absl::StatusCode::kResourceExhausted
             ? "theme.json.limit"
             : "theme.json.syntax",
         "", std::string(parsed.status().message()));
    return nullptr;
  }
  document = std::move(*parsed);
  const auto* root = std::get_if<base::JsonValue::Object>(&document.value);
  if (root == nullptr) {
    Fail(diagnostics, "theme.bundle.shape", "", "a bundle is a JSON object");
    return nullptr;
  }
  for (const auto& member : *root) {
    if (member.key != "bundle" && member.key != "files") {
      Fail(diagnostics, "theme.bundle.member", "",
           absl::StrCat("a bundle has no member \"", member.key, "\""));
      return nullptr;
    }
  }
  const base::JsonValue* version = document.Find("bundle");
  const auto* number = version == nullptr
                           ? nullptr
                           : std::get_if<base::JsonNumber>(&version->value);
  if (number == nullptr || number->AsInt64() != std::optional<int64_t>(1)) {
    Fail(diagnostics, "theme.bundle.version", "",
         "a bundle states its format as the number 1");
    return nullptr;
  }
  const base::JsonValue* members = document.Find("files");
  const auto* entries =
      members == nullptr
          ? nullptr
          : std::get_if<base::JsonValue::Object>(&members->value);
  if (entries == nullptr) {
    Fail(diagnostics, "theme.bundle.shape", "",
         "a bundle has a \"files\" object");
    return nullptr;
  }
  if (entries->size() > kMaxFiles) {
    Fail(diagnostics, "theme.limit.files", "",
         absl::StrCat("a theme has at most ", kMaxFiles, " files, not ",
                      entries->size()));
    return nullptr;
  }
  return entries;
}

std::optional<ThemeFiles> DecodeFiles(const base::JsonValue::Object& entries,
                                      std::vector<Diagnostic>& diagnostics) {
  ThemeFiles files;
  for (const auto& [path, content] : entries) {
    if (IsJsonFile(path)) {
      auto text = base::SerializeCanonicalJson(content);
      if (!text.ok()) {
        Fail(diagnostics, "theme.json.number", path,
             std::string(text.status().message()));
        return std::nullopt;
      }
      files.emplace(path, std::move(*text));
      continue;
    }
    const auto* text = std::get_if<std::string>(&content.value);
    if (text == nullptr) {
      Fail(diagnostics, "theme.bundle.shape", path, "this file is a string");
      return std::nullopt;
    }
    if (!IsBinaryFile(path)) {
      files.emplace(path, *text);
      continue;
    }
    std::string decoded;
    if (!absl::Base64Unescape(*text, &decoded) ||
        absl::Base64Escape(decoded) != *text) {
      Fail(diagnostics, "theme.bundle.base64", path,
           "a font is padded base64 in its canonical form");
      return std::nullopt;
    }
    files.emplace(path, std::move(decoded));
  }
  return files;
}

}

bool NormaliseSvgFiles(ThemeFiles& files,
                       std::vector<Diagnostic>& diagnostics) {
  for (auto& [path, content] : files) {
    if (!path.ends_with(".svg")) {
      continue;
    }
    const absl::StatusOr<SvgIcon> icon = ReadSvgIcon(content);
    if (!icon.ok()) {
      Fail(diagnostics, "theme.svg.invalid", path,
           std::string(icon.status().message()));
      return false;
    }
    absl::StatusOr<std::string> written = WriteSvgIcon(*icon);
    if (!written.ok()) {
      Fail(diagnostics, "theme.svg.invalid", path,
           std::string(written.status().message()));
      return false;
    }
    content = std::move(*written);
  }
  return true;
}

std::optional<std::string> PackBundle(const ThemeFiles& files,
                                      std::vector<Diagnostic>& diagnostics) {
  if (!CheckFiles(files, diagnostics)) {
    return std::nullopt;
  }
  return Serialise(files, diagnostics);
}

std::optional<ThemeFiles> UnpackBundle(std::string_view bundle,
                                       std::vector<Diagnostic>& diagnostics) {
  base::JsonValue document;
  const base::JsonValue::Object* entries =
      ReadEntries(bundle, document, diagnostics);
  if (entries == nullptr) {
    return std::nullopt;
  }
  auto files = DecodeFiles(*entries, diagnostics);
  if (!files.has_value()) {
    return std::nullopt;
  }
  if (!CheckFiles(*files, diagnostics)) {
    return std::nullopt;
  }
  const std::optional<std::string> canonical = Serialise(*files, diagnostics);
  if (!canonical.has_value()) {
    return std::nullopt;
  }
  if (*canonical != bundle) {
    Report(diagnostics, Severity::kWarning, "theme.bundle.canonical", "", "",
           "the bundle is not in the canonical form of RFC 8785, so its "
           "digest is not the digest of the theme's content");
  }
  return files;
}

absl::StatusOr<std::string> BundleDigest(penumbra::CryptoProvider& provider,
                                         std::string_view bundle) {
  const penumbra::CryptoResult result = provider.ComputeHash(
      penumbra::HashAlgorithm::kSha256,
      std::span(reinterpret_cast<const std::uint8_t*>(bundle.data()),
                bundle.size()));
  if (!result.ok || result.bytes.size() != 32) {
    return absl::UnavailableError("the port cannot compute a SHA-256 digest");
  }
  return absl::BytesToHexString(std::string_view(
      reinterpret_cast<const char*>(result.bytes.data()), result.bytes.size()));
}

}
