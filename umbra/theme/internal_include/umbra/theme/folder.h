#ifndef UMBRA_THEME_FOLDER_H_
#define UMBRA_THEME_FOLDER_H_

#include <filesystem>
#include <optional>
#include <vector>

#include "umbra/theme/theme_files.h"

namespace umbra::theme {

[[nodiscard]] std::optional<ThemeFiles> ReadFolder(
    const std::filesystem::path& folder, std::vector<Diagnostic>& diagnostics);

}

#endif
