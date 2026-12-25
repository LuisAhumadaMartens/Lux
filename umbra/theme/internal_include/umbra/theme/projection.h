#ifndef UMBRA_THEME_PROJECTION_H_
#define UMBRA_THEME_PROJECTION_H_

#include <memory>
#include <string>
#include <vector>

#include "umbra/theme/feed.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

[[nodiscard]] std::string ProjectSection(const ResolvedTheme& theme,
                                         ThemeSection section);

[[nodiscard]] SectionBodies ProjectTheme(const ResolvedTheme& theme);

[[nodiscard]] std::string ProjectThemeSettings(const ResolvedTheme& theme);

[[nodiscard]] std::unique_ptr<ThemeFeed> MakeThemeFeed(
    std::unique_ptr<ThemeResolver> resolver, Selection selection,
    std::vector<Diagnostic>& diagnostics);

}

#endif
