#include <memory>

#include "penumbra/interface/crypto_provider.h"
#include "umbra/c_api/theme_store.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/store.h"

namespace umbra::c_api::internal {

std::unique_ptr<theme::ThemeStore> MakeDefaultThemeStore(
    [[maybe_unused]] const std::shared_ptr<penumbra::CryptoProvider>& crypto) {
  return theme::MakeEmbeddedThemeStore(theme::EmbeddedThemes());
}

}
