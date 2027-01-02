#ifndef UMBRA_THEME_RUNTIME_LOADER_H_
#define UMBRA_THEME_RUNTIME_LOADER_H_

#include <memory>
#include <string_view>
#include <vector>

#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

[[nodiscard]] std::unique_ptr<ThemeFeed> LoadThemeBundle(
    std::string_view bundle, const Contract& contract, Selection selection,
    std::vector<Diagnostic>& diagnostics,
    const FontSanitiser* sanitiser = nullptr);

}

#endif
