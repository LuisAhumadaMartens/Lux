#include "umbra/theme/runtime_loader.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/theme/bundle.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

std::unique_ptr<ThemeFeed> LoadThemeBundle(
    std::string_view bundle, const Contract& contract, Selection selection,
    std::vector<Diagnostic>& diagnostics) {
  std::optional<ThemeFiles> files = UnpackBundle(bundle, diagnostics);
  if (!files.has_value()) {
    return nullptr;
  }
  return MakeThemeFeed(
      ThemeResolver::Create(*std::move(files), contract, diagnostics),
      std::move(selection), diagnostics);
}

}
