#ifndef UMBRA_C_API_THEME_STORE_H_
#define UMBRA_C_API_THEME_STORE_H_

#include <memory>

#include "penumbra/interface/crypto_provider.h"
#include "umbra/c_api/c_api.h"
#include "umbra/theme/store.h"

namespace umbra::c_api::internal {

[[nodiscard]] std::unique_ptr<theme::ThemeStore> MakeDefaultThemeStore(
    const std::shared_ptr<penumbra::CryptoProvider>& crypto);

[[nodiscard]] lux_status InstallThemeStore(
    lux_handle player, std::unique_ptr<theme::ThemeStore> store);

}

#endif
