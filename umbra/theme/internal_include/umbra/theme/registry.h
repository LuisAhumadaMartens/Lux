#ifndef UMBRA_THEME_REGISTRY_H_
#define UMBRA_THEME_REGISTRY_H_

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/interface/crypto_provider.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/library.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

struct RegistrationRequest {
  std::string_view bundle;
  std::string_view expected_digest;
  bool require_signature = false;
  bool allow_downgrade = false;
  bool allow_publisher_change = false;
};

class ThemeRegistry {
 public:
  ThemeRegistry(ThemeLibrary embedded, Contract contract,
                penumbra::CryptoProvider* crypto)
      : embedded_(std::move(embedded)),
        contract_(std::move(contract)),
        crypto_(crypto) {}

  bool Register(const RegistrationRequest& request,
                std::vector<Diagnostic>& diagnostics);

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
  std::vector<Entry> entries_;
};

}

#endif
