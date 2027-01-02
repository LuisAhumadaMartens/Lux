#ifndef UMBRA_THEME_REGISTRY_H_
#define UMBRA_THEME_REGISTRY_H_

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/crypto_provider.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/library.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/store.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/theme_fonts.h"

namespace umbra::theme {

class ThemeRegistry {
 public:
  ThemeRegistry(ThemeLibrary embedded, Contract contract,
                penumbra::CryptoProvider* crypto);

  bool Register(const RegistrationRequest& request,
                std::vector<Diagnostic>& diagnostics,
                RegisteredTheme* registered = nullptr);

  [[nodiscard]] bool Holds(std::string_view id) const;

  [[nodiscard]] std::vector<ThemeInfo> Themes() const;

  [[nodiscard]] std::string DefaultId() const;

  [[nodiscard]] std::unique_ptr<ThemeFeed> Open(
      std::string_view id, std::span<const std::string> options,
      Palette palette, std::vector<Diagnostic>& diagnostics) const;

 private:
  struct Entry {
    std::string id;
    std::string version;
    std::unique_ptr<ThemeResolver> resolver;
    ThemeFonts fonts;
  };

  [[nodiscard]] bool DigestMatches(const RegistrationRequest& request,
                                   std::vector<Diagnostic>& diagnostics) const;
  [[nodiscard]] const Entry* Find(std::string_view id) const;
  [[nodiscard]] bool IsEmbedded(std::string_view id) const;
  [[nodiscard]] bool MayReplace(const Entry& next,
                                const RegistrationRequest& request,
                                std::vector<Diagnostic>& diagnostics) const;

  ThemeLibrary embedded_;
  Contract contract_;
  penumbra::CryptoProvider* crypto_;
  std::unique_ptr<FontSanitiser> sanitiser_;
  std::vector<Entry> entries_;
};

}

#endif
