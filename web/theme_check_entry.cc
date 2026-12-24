#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "umbra/base/json.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/check.h"
#include "umbra/theme/folder.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/theme_fonts.h"

namespace {

namespace theme = umbra::theme;
namespace base = umbra::base;

std::optional<theme::ThemeFiles> Load(
    const std::filesystem::path& input,
    std::vector<theme::Diagnostic>& diagnostics) {
  std::error_code error;
  if (std::filesystem::is_directory(input, error)) {
    return theme::ReadFolder(input, diagnostics);
  }
  const std::uintmax_t size = std::filesystem::file_size(input, error);
  if (error) {
    theme::Report(diagnostics, theme::Severity::kError, "theme.input.missing",
                  "", "", "there is no theme folder or bundle to check");
    return std::nullopt;
  }
  if (size > theme::kMaxBundleBytes) {
    theme::Report(diagnostics, theme::Severity::kError, "theme.bundle.size", "",
                  "", "the bundle is larger than a theme bundle may be");
    return std::nullopt;
  }
  std::string bytes(static_cast<size_t>(size), '\0');
  std::ifstream stream(input, std::ios::binary);
  stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!stream) {
    theme::Report(diagnostics, theme::Severity::kError, "theme.input.read", "",
                  "", "the bundle cannot be read");
    return std::nullopt;
  }
  return theme::UnpackBundle(bytes, diagnostics);
}

std::string Check(const std::filesystem::path& input, bool strict) {
  std::vector<theme::Diagnostic> diagnostics;
  const std::optional<theme::ThemeFiles> files = Load(input, diagnostics);
  bool accepted = false;
  if (files.has_value()) {
    accepted = theme::CheckTheme(*files, strict, diagnostics);
    if (accepted) {
      static_cast<void>(theme::LoadThemeFonts(*files, nullptr, diagnostics));
    }
  }
  base::JsonValue::Object document;
  document.push_back(
      {.key = "diagnostics",
       .value = base::JsonValue{theme::DiagnosticsJson(diagnostics)}});
  document.push_back({.key = "ok", .value = base::JsonValue{accepted}});
  auto text =
      base::SerializeCanonicalJson(base::JsonValue{std::move(document)});
  return text.ok() ? *std::move(text) : std::string();
}

}

extern "C" const char* lux_theme_check(const char* path, int strict) {
  static std::string result;
  result = Check(path, strict != 0);
  return result.c_str();
}
