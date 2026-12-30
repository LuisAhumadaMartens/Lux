#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/library.h"
#include "umbra/theme/store.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

namespace {

class EmbeddedThemeStore final : public ThemeStore {
 public:
  explicit EmbeddedThemeStore(std::span<const EmbeddedTheme> built_in)
      : usable_(library_.AddEmbedded(built_in, problems_)) {}

  [[nodiscard]] bool Registers() const override { return false; }

  bool Register([[maybe_unused]] const RegistrationRequest& request,
                [[maybe_unused]] RegisteredTheme& registered,
                std::vector<Diagnostic>& diagnostics) override {
    Report(diagnostics, Severity::kError, "theme.registry.unavailable", "", "",
           "this build has no runtime theme loader");
    return false;
  }

  [[nodiscard]] std::string Resolve(
      const ThemeSelection& selection) const override {
    return std::string(selection.id.empty() ? library_.DefaultId()
                                            : selection.id);
  }

  [[nodiscard]] bool NeedsSignature(
      [[maybe_unused]] const TrustPolicy& trust,
      [[maybe_unused]] std::string_view id) const override {
    return false;
  }

  [[nodiscard]] std::vector<ThemeInfo> Themes(
      [[maybe_unused]] const TrustPolicy& trust) const override {
    return library_.Themes();
  }

  [[nodiscard]] std::unique_ptr<ThemeFeed> Open(
      const ThemeSelection& selection,
      std::vector<Diagnostic>& diagnostics) const override {
    if (!usable_) {
      diagnostics.insert(diagnostics.end(), problems_.begin(), problems_.end());
      return nullptr;
    }
    if (selection.require_signature) {
      ReportSignaturesUnavailable(diagnostics);
    }
    return library_.Open(selection.id, selection.options, selection.palette,
                         diagnostics);
  }

 private:
  ThemeLibrary library_;
  std::vector<Diagnostic> problems_;
  bool usable_;
};

}

void ReportSignaturesUnavailable(std::vector<Diagnostic>& diagnostics) {
  Report(diagnostics, Severity::kError, "theme.signature.unavailable", "", "",
         "a signature is required, and this build does not verify signatures, "
         "so only the themes of the build load");
}

std::unique_ptr<ThemeStore> MakeEmbeddedThemeStore(
    std::span<const EmbeddedTheme> built_in) {
  return std::make_unique<EmbeddedThemeStore>(built_in);
}

}
