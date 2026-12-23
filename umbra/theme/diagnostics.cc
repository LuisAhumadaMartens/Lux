#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "umbra/theme/theme_files.h"

namespace umbra::theme {

bool HasErrors(const std::vector<Diagnostic>& diagnostics) {
  return std::ranges::any_of(diagnostics, [](const Diagnostic& diagnostic) {
    return diagnostic.severity == Severity::kError;
  });
}

void Report(std::vector<Diagnostic>& diagnostics, Severity severity,
            std::string rule, std::string file, std::string member,
            std::string message) {
  if (diagnostics.size() == kMaxDiagnostics) {
    diagnostics.push_back(
        Diagnostic{.severity = Severity::kWarning,
                   .rule = "theme.diagnostics.truncated",
                   .file = "",
                   .member = "",
                   .message = "further diagnostics are not listed"});
    return;
  }
  if (diagnostics.size() > kMaxDiagnostics) {
    return;
  }
  diagnostics.push_back(Diagnostic{.severity = severity,
                                   .rule = std::move(rule),
                                   .file = std::move(file),
                                   .member = std::move(member),
                                   .message = std::move(message)});
}

}
