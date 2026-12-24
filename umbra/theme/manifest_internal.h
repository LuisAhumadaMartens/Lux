#ifndef UMBRA_THEME_MANIFEST_INTERNAL_H_
#define UMBRA_THEME_MANIFEST_INTERNAL_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

inline constexpr std::string_view kManifestFile = "theme.json";

struct ManifestContext {
  const ThemeFiles* files;
  const Contract* contract;
  std::vector<Diagnostic>* diagnostics;
  std::set<std::string> filter_names;
  std::set<std::string> surface_names;
  std::set<std::string> decoration_names;
  bool official;
  size_t errors;

  void Error(std::string rule, std::string member, std::string message) {
    ErrorIn(std::string(kManifestFile), std::move(rule), std::move(member),
            std::move(message));
  }

  void ErrorIn(std::string file, std::string rule, std::string member,
               std::string message) {
    ++errors;
    Report(*diagnostics, Severity::kError, std::move(rule), std::move(file),
           std::move(member), std::move(message));
  }

  void Warning(std::string rule, std::string member,
               std::string message) const {
    Report(*diagnostics, Severity::kWarning, std::move(rule),
           std::string(kManifestFile), std::move(member), std::move(message));
  }
};

[[nodiscard]] bool IsThemeName(std::string_view text);
[[nodiscard]] bool IsTokenReference(std::string_view text);
[[nodiscard]] bool IsAspectRatio(std::string_view text);

void CheckTokenSources(ManifestContext& context,
                       const base::JsonValue::Object& manifest);
void CheckLayouts(ManifestContext& context,
                  const base::JsonValue::Object& manifest);
void CheckFilters(ManifestContext& context,
                  const base::JsonValue::Object& manifest);
void CheckOptions(ManifestContext& context,
                  const base::JsonValue::Object& manifest);
void CheckFonts(ManifestContext& context,
                const base::JsonValue::Object& manifest);

[[nodiscard]] bool CheckColour(const base::JsonValue& value);

[[nodiscard]] std::optional<std::string> TokenValueProblem(
    std::string_view path, std::string_view type, const base::JsonValue* value,
    int64_t max_duration_ms, const std::set<std::string>& font_keys);

}

#endif
