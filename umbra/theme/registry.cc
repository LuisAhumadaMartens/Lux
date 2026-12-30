#include "umbra/theme/registry.h"

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "penumbra/interface/crypto_provider.h"
#include "umbra/base/json.h"
#include "umbra/theme/bundle.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/font_sanitiser.h"
#include "umbra/theme/library.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/semantic_version.h"
#include "umbra/theme/signature_verifier.h"
#include "umbra/theme/store.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

namespace {

constexpr std::string_view kManifest = "theme.json";
constexpr int kHoursPerDay = 24;

void Refuse(std::vector<Diagnostic>& diagnostics, std::string rule,
            std::string member, std::string message) {
  Report(diagnostics, Severity::kError, std::move(rule), std::string(kManifest),
         std::move(member), std::move(message));
}

std::string Text(const base::JsonValue::Object& object, std::string_view name) {
  const std::string* text = AsString(Member(object, name));
  return text == nullptr ? std::string() : *text;
}

bool IsSigned(const Publisher& publisher) {
  return publisher.state == PublisherState::kVerified ||
         publisher.state == PublisherState::kLuxOfficial;
}

bool IsAdmitted(const Publisher& publisher, const TrustPolicy& trust) {
  if (publisher.state != PublisherState::kVerified) {
    return publisher.state != PublisherState::kUnverified;
  }
  return trust.publishers.empty() ||
         std::ranges::find(trust.publishers, publisher.identity) !=
             trust.publishers.end();
}

}

ThemeRegistry::ThemeRegistry(ThemeLibrary embedded, Contract contract,
                             penumbra::CryptoProvider* crypto,
                             std::optional<ThemeTrust> trust)
    : embedded_(std::move(embedded)),
      contract_(std::move(contract)),
      crypto_(crypto),
      trust_(crypto == nullptr || !trust.has_value() || trust->verify == nullptr
                 ? std::nullopt
                 : std::move(trust)) {
#ifdef LUX_THEME_FONTS
  sanitiser_ = CreateOpenTypeSanitiser();
#endif
}

bool ThemeRegistry::Register(const RegistrationRequest& request,
                             std::vector<Diagnostic>& diagnostics,
                             RegisteredTheme* registered) {
  if (!DigestMatches(request, diagnostics)) {
    return false;
  }
  Entry next;
  if (!ReadPublisher(request, next.publisher, diagnostics) ||
      !MeetsRequirement(request, next.publisher, diagnostics)) {
    return false;
  }
  std::optional<ThemeFiles> files = UnpackBundle(request.bundle, diagnostics);
  if (!files.has_value()) {
    return false;
  }
  const auto found = files->find(std::string(kManifest));
  const std::string manifest =
      found == files->end() ? std::string() : found->second;
  next.resolver =
      ThemeResolver::Create(*std::move(files), contract_, diagnostics);
  if (next.resolver == nullptr) {
    return false;
  }
  const absl::StatusOr<base::JsonValue> document =
      base::ParseJson(manifest, base::JsonLimits{.max_nesting = kMaxJsonNesting,
                                                 .max_entries = kMaxTokens});
  const base::JsonValue::Object* root =
      document.ok() ? AsObject(&*document) : nullptr;
  if (root == nullptr) {
    Refuse(diagnostics, "theme.registry.manifest", "",
           "the manifest cannot be read");
    return false;
  }
  next.id = Text(*root, "id");
  next.version = Text(*root, "version");
  if (registered != nullptr) {
    *registered =
        RegisteredTheme{.id = next.id,
                        .version = next.version,
                        .publisher = Effective(next.publisher, request.trust)};
  }
  if (!MayReplace(next, request, diagnostics)) {
    return false;
  }
  next.fonts = next.resolver->LoadFonts(sanitiser_.get(), diagnostics);
  if (IsSigned(next.publisher)) {
    Highest* highest = HighestOf(next);
    if (highest == nullptr) {
      highest_.push_back(Highest{.id = next.id,
                                 .identity = next.publisher.identity,
                                 .version = next.version});
    } else if (CompareSemanticVersions(next.version, highest->version) > 0) {
      highest->version = next.version;
    }
  }
  const auto held = std::ranges::find(entries_, next.id, &Entry::id);
  if (held == entries_.end()) {
    entries_.push_back(std::move(next));
  } else {
    *held = std::move(next);
  }
  return true;
}

bool ThemeRegistry::DigestMatches(const RegistrationRequest& request,
                                  std::vector<Diagnostic>& diagnostics) const {
  if (request.expected_digest.empty()) {
    return true;
  }
  if (crypto_ == nullptr) {
    Refuse(diagnostics, "theme.registry.digest", "",
           "a digest is expected and this player cannot compute one");
    return false;
  }
  const absl::StatusOr<std::string> digest =
      BundleDigest(*crypto_, request.bundle);
  if (!digest.ok()) {
    Refuse(diagnostics, "theme.registry.digest", "",
           std::string(digest.status().message()));
    return false;
  }
  if (!absl::EqualsIgnoreCase(*digest, request.expected_digest)) {
    Refuse(diagnostics, "theme.registry.digest", "",
           absl::StrCat("the bundle has the SHA-256 digest ", *digest,
                        ", which is not the expected one"));
    return false;
  }
  return true;
}

bool ThemeRegistry::ReadPublisher(const RegistrationRequest& request,
                                  Publisher& publisher,
                                  std::vector<Diagnostic>& diagnostics) const {
  publisher = Publisher{.state = PublisherState::kUnverified,
                        .identity = {},
                        .name = {},
                        .reason = {}};
  if (request.signature.empty()) {
    return true;
  }
  if (!trust_.has_value()) {
    publisher.reason = std::string(kReasonUnsupported);
    return true;
  }
  SignatureReport report = trust_->verify(request.bundle, request.signature,
                                          trust_->snapshot, *crypto_);
  if (report.outcome == SignatureOutcome::kBroken) {
    Refuse(diagnostics, absl::StrCat("theme.signature.", report.reason), "",
           std::move(report.message));
    return false;
  }
  if (report.outcome == SignatureOutcome::kUnevaluated) {
    publisher.reason = std::move(report.reason);
    Report(diagnostics, Severity::kWarning,
           absl::StrCat("theme.signature.", publisher.reason),
           std::string(kManifest), "", std::move(report.message));
    return true;
  }
  publisher.state = report.official ? PublisherState::kLuxOfficial
                                    : PublisherState::kVerified;
  publisher.identity = std::move(report.identity);
  publisher.name = std::move(report.publisher);
  return true;
}

Publisher ThemeRegistry::Effective(const Publisher& publisher,
                                   const TrustPolicy& trust) const {
  Publisher effective = publisher;
  if (!IsSigned(publisher) || !trust_.has_value() || trust.max_age_days <= 0) {
    return effective;
  }
  const auto age = std::chrono::floor<std::chrono::hours>(
      trust.now - trust_->snapshot.issued);
  if (age.count() / kHoursPerDay > trust.max_age_days) {
    effective.state = PublisherState::kUnverified;
    effective.reason = std::string(kReasonTrustStale);
  }
  return effective;
}

bool ThemeRegistry::MeetsRequirement(
    const RegistrationRequest& request, const Publisher& publisher,
    std::vector<Diagnostic>& diagnostics) const {
  if (!request.require_signature) {
    return true;
  }
  if (!trust_.has_value()) {
    Refuse(diagnostics, "theme.signature.unavailable", "",
           "a signature is required, and this build does not verify "
           "signatures");
  }
  const Publisher effective = Effective(publisher, request.trust);
  if (IsAdmitted(effective, request.trust)) {
    return true;
  }
  if (effective.state == PublisherState::kVerified) {
    Refuse(diagnostics, "theme.registry.signature", "",
           absl::StrCat("a signature is required and the publisher ",
                        effective.identity, " is not one that is allowed"));
    return false;
  }
  Refuse(diagnostics, "theme.registry.signature", "",
         effective.reason.empty()
             ? std::string("a signature is required and this bundle has no "
                           "verified one")
             : absl::StrCat("a signature is required and this bundle has no "
                            "verified one: ",
                            effective.reason));
  return false;
}

ThemeRegistry::Highest* ThemeRegistry::HighestOf(const Entry& entry) {
  const auto found = std::ranges::find_if(highest_, [&](const Highest& item) {
    return item.id == entry.id && item.identity == entry.publisher.identity;
  });
  return found == highest_.end() ? nullptr : &*found;
}

bool ThemeRegistry::MayReplace(const Entry& next,
                               const RegistrationRequest& request,
                               std::vector<Diagnostic>& diagnostics) const {
  const auto highest = std::ranges::find_if(highest_, [&](const Highest& item) {
    return IsSigned(next.publisher) && item.id == next.id &&
           item.identity == next.publisher.identity;
  });
  if (highest != highest_.end() && !request.allow_downgrade &&
      CompareSemanticVersions(next.version, highest->version) < 0) {
    Refuse(diagnostics, "theme.registry.version", "/version",
           absl::StrCat("version ", next.version, " is lower than version ",
                        highest->version,
                        ", the highest verified for this publisher"));
    return false;
  }
  const Entry* held = Find(next.id);
  if (held != nullptr && IsSigned(held->publisher) &&
      held->publisher.identity != next.publisher.identity &&
      !request.allow_publisher_change) {
    Refuse(diagnostics, "theme.registry.publisher", "/id",
           absl::StrCat("the theme ", next.id, " is held by the publisher ",
                        held->publisher.identity,
                        ", and this bundle is not signed by it"));
    return false;
  }
  if (held == nullptr) {
    if (IsEmbedded(next.id) && !request.allow_publisher_change) {
      Refuse(diagnostics, "theme.registry.publisher", "/id",
             absl::StrCat("the build embeds the theme ", next.id,
                          ", so replacing it changes its publisher"));
      return false;
    }
    return true;
  }
  if (!request.allow_downgrade &&
      CompareSemanticVersions(next.version, held->version) < 0) {
    Refuse(diagnostics, "theme.registry.version", "/version",
           absl::StrCat("version ", next.version, " is lower than version ",
                        held->version, ", which is registered"));
    return false;
  }
  return true;
}

const ThemeRegistry::Entry* ThemeRegistry::Find(std::string_view id) const {
  const auto found = std::ranges::find(entries_, id, &Entry::id);
  return found == entries_.end() ? nullptr : &*found;
}

bool ThemeRegistry::Holds(std::string_view id) const {
  return Find(id) != nullptr;
}

bool ThemeRegistry::IsEmbedded(std::string_view id) const {
  const std::vector<ThemeInfo> themes = embedded_.Themes();
  return std::ranges::find(themes, id, &ThemeInfo::id) != themes.end();
}

bool ThemeRegistry::Admits(std::string_view id,
                           const TrustPolicy& trust) const {
  const Entry* entry = Find(id);
  return entry != nullptr &&
         IsAdmitted(Effective(entry->publisher, trust), trust);
}

std::vector<ThemeInfo> ThemeRegistry::Themes(const TrustPolicy& trust) const {
  std::vector<ThemeInfo> themes = embedded_.Themes();
  for (const Entry& entry : entries_) {
    Publisher publisher = Effective(entry.publisher, trust);
    const auto shadowed = std::ranges::find(themes, entry.id, &ThemeInfo::id);
    if (shadowed == themes.end()) {
      themes.push_back(
          ThemeInfo{.id = entry.id, .publisher = std::move(publisher)});
    } else {
      shadowed->publisher = std::move(publisher);
    }
  }
  return themes;
}

std::string ThemeRegistry::DefaultId() const {
  if (!embedded_.DefaultId().empty() || entries_.empty()) {
    return std::string(embedded_.DefaultId());
  }
  return entries_.front().id;
}

std::unique_ptr<ThemeFeed> ThemeRegistry::Open(
    std::string_view id, std::span<const std::string> options, Palette palette,
    std::vector<Diagnostic>& diagnostics) const {
  const std::string wanted = id.empty() ? DefaultId() : std::string(id);
  if (const Entry* entry = Find(wanted)) {
    Selection selection;
    selection.options.assign(options.begin(), options.end());
    selection.palette = palette;
    return MakeThemeFeed(std::make_unique<ThemeResolver>(*entry->resolver),
                         std::move(selection), diagnostics, entry->fonts);
  }
  if (!IsEmbedded(wanted)) {
    Refuse(diagnostics, "theme.registry.unknown", "/id",
           absl::StrCat("no theme is registered with the identifier ", wanted));
    return nullptr;
  }
  return embedded_.Open(wanted, options, palette, diagnostics);
}

}
