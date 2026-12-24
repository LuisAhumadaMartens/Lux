#include "umbra/theme/check.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

namespace {

constexpr std::string_view kContrastWarning = "theme.contrast.warning";
constexpr std::string_view kTruncated = "theme.diagnostics.truncated";

void Add(base::JsonValue::Object& object, std::string name, std::string text) {
  object.emplace_back(std::move(name), base::JsonValue{std::move(text)});
}

}

void ApplyStrictness(bool strict, std::vector<Diagnostic>& diagnostics) {
  if (!strict) {
    return;
  }
  for (Diagnostic& diagnostic : diagnostics) {
    if (diagnostic.severity == Severity::kWarning &&
        diagnostic.rule != kContrastWarning && diagnostic.rule != kTruncated) {
      diagnostic.severity = Severity::kError;
    }
  }
}

bool CheckTheme(const ThemeFiles& files, bool strict,
                std::vector<Diagnostic>& diagnostics) {
  const bool accepted =
      ThemeResolver::Create(files, EmbeddedContract(), diagnostics) != nullptr;
  ApplyStrictness(strict, diagnostics);
  return accepted && !HasErrors(diagnostics);
}

base::JsonValue::Array DiagnosticsJson(
    const std::vector<Diagnostic>& diagnostics) {
  base::JsonValue::Array array;
  for (const Diagnostic& diagnostic : diagnostics) {
    base::JsonValue::Object entry;
    Add(entry, "severity",
        diagnostic.severity == Severity::kError ? "error" : "warning");
    Add(entry, "rule", diagnostic.rule);
    Add(entry, "file", diagnostic.file);
    Add(entry, "member", diagnostic.member);
    Add(entry, "message", diagnostic.message);
    array.push_back(base::JsonValue{std::move(entry)});
  }
  return array;
}

}
