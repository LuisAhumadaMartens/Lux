#include "umbra/theme/runtime_loader.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/theme/bundle.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/theme_fonts.h"

namespace umbra::theme {

std::unique_ptr<ThemeFeed> LoadThemeBundle(std::string_view bundle,
                                           const Contract& contract,
                                           Selection selection,
                                           std::vector<Diagnostic>& diagnostics,
                                           const FontSanitiser* sanitiser) {
  std::optional<ThemeFiles> files = UnpackBundle(bundle, diagnostics);
  if (!files.has_value()) {
    return nullptr;
  }
  const ThemeFiles kept = *files;
  std::unique_ptr<ThemeResolver> resolver =
      ThemeResolver::Create(*std::move(files), contract, diagnostics);
  if (resolver == nullptr) {
    return nullptr;
  }
  const ThemeFonts fonts = LoadThemeFonts(kept, sanitiser, diagnostics);
  return MakeThemeFeed(std::move(resolver), std::move(selection), diagnostics,
                       fonts);
}

}
