#include <algorithm>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "penumbra/interface/crypto_provider.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/library.h"
#include "umbra/theme/registry.h"
#include "umbra/theme/signature_verifier.h"
#include "umbra/theme/store.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

namespace {

ThemeLibrary BuiltIn(std::span<const EmbeddedTheme> themes,
                     std::vector<Diagnostic>& problems, bool& usable) {
  ThemeLibrary library;
  usable = library.AddEmbedded(themes, problems);
  return library;
}

class RuntimeThemeStore final : public ThemeStore {
 public:
  RuntimeThemeStore(std::span<const EmbeddedTheme> built_in,
                    std::shared_ptr<penumbra::CryptoProvider> crypto,
                    std::optional<ThemeTrust> trust)
      : crypto_(std::move(crypto)),
        built_in_(BuiltIn(built_in, problems_, usable_)),
        registry_(built_in_, EmbeddedContract(), crypto_.get(),
                  std::move(trust)) {}

  [[nodiscard]] bool Registers() const override { return true; }

  bool Register(const RegistrationRequest& request, RegisteredTheme& registered,
                std::vector<Diagnostic>& diagnostics) override {
    return registry_.Register(request, diagnostics, &registered);
  }

  [[nodiscard]] std::string Resolve(
      const ThemeSelection& selection) const override {
    if (!selection.id.empty()) {
      return std::string(selection.id);
    }
    return selection.require_signature ? std::string(built_in_.DefaultId())
                                       : registry_.DefaultId();
  }

  [[nodiscard]] bool NeedsSignature(const TrustPolicy& trust,
                                    std::string_view id) const override {
    return registry_.Holds(id) && !registry_.Admits(id, trust);
  }

  [[nodiscard]] std::vector<ThemeInfo> Themes(
      const TrustPolicy& trust) const override {
    return registry_.Themes(trust);
  }

  [[nodiscard]] std::unique_ptr<ThemeFeed> Open(
      const ThemeSelection& selection,
      std::vector<Diagnostic>& diagnostics) const override {
    if (!usable_) {
      diagnostics.insert(diagnostics.end(), problems_.begin(), problems_.end());
      return nullptr;
    }
    if (!selection.require_signature) {
      return registry_.Open(selection.id, selection.options, selection.palette,
                            diagnostics);
    }
    const std::string wanted = Resolve(selection);
    if (!registry_.VerifiesSignatures()) {
      Report(diagnostics, Severity::kError, "theme.signature.unavailable", "",
             "",
             "a signature is required, and this build does not verify "
             "signatures, so only the themes of the build load");
    }
    if (registry_.Admits(wanted, selection.trust)) {
      return registry_.Open(wanted, selection.options, selection.palette,
                            diagnostics);
    }
    if (registry_.Holds(wanted) && !IsBuiltIn(wanted)) {
      Report(diagnostics, Severity::kError, "theme.registry.signature",
             "theme.json", "/id",
             absl::StrCat("a signature is required and the theme ", wanted,
                          " has no verified one"));
      return nullptr;
    }
    return built_in_.Open(wanted, selection.options, selection.palette,
                          diagnostics);
  }

 private:
  [[nodiscard]] bool IsBuiltIn(std::string_view id) const {
    const std::vector<ThemeInfo> themes = built_in_.Themes();
    return std::ranges::find(themes, id, &ThemeInfo::id) != themes.end();
  }

  std::shared_ptr<penumbra::CryptoProvider> crypto_;
  std::vector<Diagnostic> problems_;
  bool usable_ = false;
  ThemeLibrary built_in_;
  ThemeRegistry registry_;
};

}

std::unique_ptr<ThemeStore> MakeRuntimeThemeStore(
    std::span<const EmbeddedTheme> built_in,
    std::shared_ptr<penumbra::CryptoProvider> crypto,
    std::optional<ThemeTrust> trust) {
  return std::make_unique<RuntimeThemeStore>(built_in, std::move(crypto),
                                             std::move(trust));
}

std::unique_ptr<ThemeStore> MakeRuntimeThemeStore(
    std::span<const EmbeddedTheme> built_in,
    std::shared_ptr<penumbra::CryptoProvider> crypto) {
#ifdef LUX_THEME_SIGNATURES
  return MakeRuntimeThemeStore(built_in, std::move(crypto),
                               EmbeddedThemeTrust());
#else
  return MakeRuntimeThemeStore(built_in, std::move(crypto), std::nullopt);
#endif
}

}
