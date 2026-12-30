#ifndef UMBRA_THEME_TEST_PUBLISHER_STORE_H_
#define UMBRA_THEME_TEST_PUBLISHER_STORE_H_

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/theme/feed.h"
#include "umbra/theme/library.h"
#include "umbra/theme/store.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme::testing_support {

inline constexpr std::string_view kStorePublisher = "https://issuer.example 7";
inline constexpr std::string_view kOtherStorePublisher =
    "https://issuer.example 8";

class PublisherStore final : public ThemeStore {
 public:
  PublisherStore(std::unique_ptr<ThemeStore> inner, std::string_view verified)
      : inner_(std::move(inner)), verified_(verified) {}

  [[nodiscard]] bool Registers() const override { return inner_->Registers(); }

  bool Register(const RegistrationRequest& request, RegisteredTheme& registered,
                std::vector<Diagnostic>& diagnostics) override {
    return inner_->Register(request, registered, diagnostics);
  }

  [[nodiscard]] std::string Resolve(
      const ThemeSelection& selection) const override {
    return inner_->Resolve(selection);
  }

  [[nodiscard]] bool NeedsSignature(const TrustPolicy& trust,
                                    std::string_view id) const override {
    return id == verified_ ? !Admits(trust) : inner_->NeedsSignature(trust, id);
  }

  [[nodiscard]] std::vector<ThemeInfo> Themes(
      const TrustPolicy& trust) const override {
    return inner_->Themes(trust);
  }

  [[nodiscard]] std::unique_ptr<ThemeFeed> Open(
      const ThemeSelection& selection,
      std::vector<Diagnostic>& diagnostics) const override {
    if (!selection.require_signature || selection.id != verified_) {
      return inner_->Open(selection, diagnostics);
    }
    if (!Admits(selection.trust)) {
      Report(diagnostics, Severity::kError, "theme.registry.signature",
             "theme.json", "/id", "the policy does not admit the publisher");
      return nullptr;
    }
    ThemeSelection admitted = selection;
    admitted.require_signature = false;
    return inner_->Open(admitted, diagnostics);
  }

 private:
  [[nodiscard]] static bool Admits(const TrustPolicy& trust) {
    const bool listed = trust.publishers.empty() ||
                        std::ranges::find(trust.publishers, kStorePublisher) !=
                            trust.publishers.end();
    const bool fresh = trust.max_age_days <= 0 ||
                       trust.now.time_since_epoch() / std::chrono::hours(24) <=
                           trust.max_age_days;
    return listed && fresh;
  }

  std::unique_ptr<ThemeStore> inner_;
  std::string verified_;
};

}

#endif
