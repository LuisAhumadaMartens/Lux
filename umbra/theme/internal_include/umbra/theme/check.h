#ifndef UMBRA_THEME_CHECK_H_
#define UMBRA_THEME_CHECK_H_

#include <vector>

#include "umbra/base/json.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

void ApplyStrictness(bool strict, std::vector<Diagnostic>& diagnostics);

[[nodiscard]] bool CheckTheme(const ThemeFiles& files, bool strict,
                              std::vector<Diagnostic>& diagnostics);

[[nodiscard]] base::JsonValue::Array DiagnosticsJson(
    const std::vector<Diagnostic>& diagnostics);

}

#endif
