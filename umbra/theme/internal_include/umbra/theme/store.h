#ifndef UMBRA_THEME_STORE_H_
#define UMBRA_THEME_STORE_H_

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/crypto_provider.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

struct RegistrationRequest {
  std::string_view bundle;
  std::string_view expected_digest;
  bool require_signature = false;
  bool allow_downgrade = false;
  bool allow_publisher_change = false;
};

struct RegisteredTheme {
  std::string id;
  std::string version;
};

struct ThemeSelection {
  std::string_view id;
  std::span<const std::string> options;
  Palette palette = Palette::kSrgb;
  bool require_signature = false;
};

class ThemeStore {
 public:
  ThemeStore() = default;
  ThemeStore(const ThemeStore&) = delete;
  ThemeStore& operator=(const ThemeStore&) = delete;
  virtual ~ThemeStore() = default;

  [[nodiscard]] virtual bool Registers() const = 0;

  virtual bool Register(const RegistrationRequest& request,
                        RegisteredTheme& registered,
                        std::vector<Diagnostic>& diagnostics) = 0;

  [[nodiscard]] virtual std::string Resolve(
      const ThemeSelection& selection) const = 0;

  [[nodiscard]] virtual bool NeedsSignature(std::string_view id) const = 0;

  [[nodiscard]] virtual std::unique_ptr<ThemeFeed> Open(
      const ThemeSelection& selection,
      std::vector<Diagnostic>& diagnostics) const = 0;
};

template <typename Attach>
bool SelectUnderSignaturePolicy(const ThemeStore& store,
                                ThemeSelection selection,
                                bool& draws_unverified, std::string& id,
                                Attach attach) {
  id = store.Resolve(selection);
  bool applied = attach(selection);
  if (!applied && selection.require_signature && draws_unverified) {
    selection.id = {};
    id = store.Resolve(selection);
    applied = attach(selection);
    if (!applied && !selection.options.empty()) {
      selection.options = {};
      applied = attach(selection);
    }
  }
  if (applied) {
    draws_unverified = !selection.require_signature && store.NeedsSignature(id);
  }
  return applied;
}

[[nodiscard]] std::unique_ptr<ThemeStore> MakeEmbeddedThemeStore(
    std::span<const EmbeddedTheme> built_in);

[[nodiscard]] std::unique_ptr<ThemeStore> MakeRuntimeThemeStore(
    std::span<const EmbeddedTheme> built_in,
    std::shared_ptr<penumbra::CryptoProvider> crypto);

}

#endif
