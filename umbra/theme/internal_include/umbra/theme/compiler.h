#ifndef UMBRA_THEME_COMPILER_H_
#define UMBRA_THEME_COMPILER_H_

#include <optional>
#include <string>
#include <vector>

#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/theme_fonts.h"

namespace umbra::theme {

[[nodiscard]] std::optional<std::string> CompileTheme(
    const ThemeResolver& resolver, std::vector<Diagnostic>& diagnostics,
    const ThemeFonts& fonts = {});

}

#endif
