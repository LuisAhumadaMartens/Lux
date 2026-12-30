#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "official_bundle_support.h"
#include "penumbra/desktop/openssl_crypto_provider.h"
#include "sigstore_test_authority.h"
#include "theme_test_support.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/library.h"
#include "umbra/theme/registry.h"
#include "umbra/theme/signature_verifier.h"
#include "umbra/theme/store.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/trust_snapshot.h"

namespace umbra::theme {
namespace {

using std::chrono::seconds;
using std::chrono::sys_seconds;
using testing_support::Bundle;
using testing_support::Describe;
using testing_support::HasRule;
using testing_support::ReadOfficial;
using testing_support::SignRequest;
using testing_support::SigstoreTestAuthority;
using testing_support::Tamper;

constexpr std::string_view kClassic = "cat.lux.theme.classic";
constexpr std::string_view kDusk = "cat.example.theme.dusk";
constexpr std::string_view kAurora =
    "https://token.actions.githubusercontent.com 424242";
constexpr std::string_view kBorealis =
    "https://token.actions.githubusercontent.com 515151";
constexpr sys_seconds kIssued{seconds{1780272000}};
constexpr seconds kDay{86400};

std::optional<ThemeTrust> TrustIn(const SigstoreTestAuthority& authority) {
  TrustSnapshotRead read = ReadTrustSnapshot(authority.TrustSnapshot());
  EXPECT_TRUE(read.snapshot.has_value()) << read.problem;
  if (!read.snapshot.has_value()) {
    return std::nullopt;
  }
  return VerifyingTrust(*std::move(read.snapshot));
}

SignRequest Borealis() {
  SignRequest request;
  request.owner_id = "515151";
  request.owner_uri = "https://github.com/borealis";
  return request;
}

constexpr std::string_view kUnsigned;

struct Attempt {
  std::string_view bundle;
  std::string_view signature = kUnsigned;
  bool require_signature = false;
  bool allow_downgrade = false;
  bool allow_publisher_change = false;
  TrustPolicy trust = {};
};

class ThemeRegistrySignatureTest : public testing::Test {
 protected:
  ThemeLibrary BuiltIn() {
    if (compiled_.empty()) {
      const std::string compiled = ReadOfficial("classic.luxc");
      compiled_.assign(compiled.begin(), compiled.end());
    }
    const std::vector<EmbeddedTheme> themes = {
        EmbeddedTheme{.id = kClassic, .compiled = compiled_}};
    ThemeLibrary library;
    EXPECT_TRUE(library.AddEmbedded(themes, diagnostics_));
    return library;
  }

  bool Register(ThemeRegistry& registry, const Attempt& attempt) {
    diagnostics_.clear();
    registered_ = RegisteredTheme{};
    return registry.Register(
        RegistrationRequest{
            .bundle = attempt.bundle,
            .signature = attempt.signature,
            .expected_digest = {},
            .require_signature = attempt.require_signature,
            .allow_downgrade = attempt.allow_downgrade,
            .allow_publisher_change = attempt.allow_publisher_change,
            .trust = attempt.trust},
        diagnostics_, &registered_);
  }

  bool Register(const Attempt& attempt) { return Register(registry_, attempt); }

  [[nodiscard]] std::string Sign(std::string_view bundle,
                                 const SignRequest& request = {}) const {
    return authority_.Sign(bundle, request);
  }

  bool RegisterSigned(std::string_view version,
                      const SignRequest& request = {}) {
    const std::string bundle = Bundle(kDusk, version);
    const std::string signature = Sign(bundle, request);
    return Register({.bundle = bundle, .signature = signature});
  }

  [[nodiscard]] Publisher Listed(std::string_view id,
                                 const TrustPolicy& trust = {}) const {
    for (ThemeInfo& theme : registry_.Themes(trust)) {
      if (theme.id == id) {
        return std::move(theme.publisher);
      }
    }
    ADD_FAILURE() << id << " is not listed";
    return {};
  }

  static TrustPolicy AgedPolicy(std::int64_t max_age_days, seconds age) {
    return TrustPolicy{
        .publishers = {}, .max_age_days = max_age_days, .now = kIssued + age};
  }

  std::vector<std::uint8_t> compiled_;
  std::vector<Diagnostic> diagnostics_;
  RegisteredTheme registered_;
  SigstoreTestAuthority authority_;
  penumbra::desktop::OpenSslCryptoProvider crypto_;
  ThemeRegistry registry_{BuiltIn(), EmbeddedContract(), &crypto_,
                          TrustIn(authority_)};
};

TEST_F(ThemeRegistrySignatureTest, AVerifiedBundleNamesItsPublisher) {
  ASSERT_TRUE(RegisterSigned("1.0.0")) << Describe(diagnostics_);

  EXPECT_EQ(registered_.id, kDusk);
  EXPECT_EQ(registered_.publisher.state, PublisherState::kVerified);
  EXPECT_EQ(registered_.publisher.name, "github.com/aurora-themes");
  EXPECT_EQ(registered_.publisher.identity, kAurora);
  EXPECT_TRUE(registered_.publisher.reason.empty());
  const Publisher listed = Listed(kDusk);
  EXPECT_EQ(listed.state, PublisherState::kVerified);
  EXPECT_EQ(listed.name, "github.com/aurora-themes");
  EXPECT_EQ(listed.identity, kAurora);
  EXPECT_EQ(Listed(kClassic).state, PublisherState::kEmbedded);
}

TEST_F(ThemeRegistrySignatureTest, APersonIsListedByEmailAddress) {
  ASSERT_TRUE(RegisterSigned("1.0.0",
                             SigstoreTestAuthority::Person("ada@example.test")))
      << Describe(diagnostics_);

  EXPECT_EQ(registered_.publisher.state, PublisherState::kVerified);
  EXPECT_EQ(registered_.publisher.name, "ada@example.test");
  EXPECT_EQ(registered_.publisher.identity,
            "https://accounts.example.test ada@example.test");
}

TEST_F(ThemeRegistrySignatureTest, TheOfficialIdentityIsLuxOfficial) {
  ASSERT_TRUE(
      RegisterSigned("1.0.0", SigstoreTestAuthority::Official("v1.0.0")))
      << Describe(diagnostics_);

  EXPECT_EQ(registered_.publisher.state, PublisherState::kLuxOfficial);
  EXPECT_EQ(Listed(kDusk).state, PublisherState::kLuxOfficial);
  EXPECT_EQ(PublisherStateName(Listed(kDusk).state), "lux_official");
}

TEST_F(ThemeRegistrySignatureTest, AFlippedByteOfTheBundleFailsTheDigest) {
  const std::string bundle = Bundle(kDusk, "1.0.0");
  const std::string signature = Sign(bundle);
  for (const std::size_t position :
       {std::size_t{0}, bundle.size() / 2, bundle.size() - 1}) {
    std::string altered = bundle;
    altered[position] = static_cast<char>(altered[position] ^ 0x01);

    EXPECT_FALSE(Register({.bundle = altered, .signature = signature}));
    EXPECT_TRUE(HasRule(diagnostics_, "theme.signature.digest"))
        << Describe(diagnostics_);
    EXPECT_FALSE(registry_.Holds(kDusk));
  }
  EXPECT_TRUE(Register({.bundle = bundle, .signature = signature}))
      << Describe(diagnostics_);
}

TEST_F(ThemeRegistrySignatureTest, AFlippedByteOfTheEvidenceIsNamed) {
  struct Case {
    Tamper tamper;
    std::string rule;
  };
  const std::string bundle = Bundle(kDusk, "1.0.0");
  for (const Case& altered :
       {Case{.tamper = Tamper::kSignature, .rule = "theme.signature.signature"},
        Case{.tamper = Tamper::kProofHash,
             .rule = "theme.signature.inclusion_proof"},
        Case{.tamper = Tamper::kCheckpointSignature,
             .rule = "theme.signature.checkpoint"},
        Case{.tamper = Tamper::kTimestamp, .rule = "theme.signature.timestamp"},
        Case{.tamper = Tamper::kCertificateTimestamp,
             .rule = "theme.signature.certificate_timestamp"}}) {
    SignRequest request;
    request.tamper = altered.tamper;
    const std::string signature = Sign(bundle, request);

    EXPECT_FALSE(Register({.bundle = bundle, .signature = signature}));
    EXPECT_TRUE(HasRule(diagnostics_, altered.rule)) << Describe(diagnostics_);
    EXPECT_FALSE(registry_.Holds(kDusk));
  }
}

TEST_F(ThemeRegistrySignatureTest,
       ABrokenSignatureFailsEvenWhenNoneIsRequired) {
  const std::string bundle = Bundle(kDusk, "1.0.0");

  EXPECT_FALSE(Register({.bundle = bundle, .signature = "{"}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.signature.malformed"))
      << Describe(diagnostics_);
  EXPECT_TRUE(Register({.bundle = bundle})) << Describe(diagnostics_);
  EXPECT_EQ(registered_.publisher.state, PublisherState::kUnverified);
  EXPECT_TRUE(registered_.publisher.reason.empty());
}

TEST_F(ThemeRegistrySignatureTest,
       AnAuthorityOutsideTheSnapshotLoadsUnverified) {
  const SigstoreTestAuthority stranger("stranger.test");
  const std::string bundle = Bundle(kDusk, "1.0.0");
  const std::string signature = stranger.Sign(bundle, SignRequest{});

  ASSERT_TRUE(Register({.bundle = bundle, .signature = signature}))
      << Describe(diagnostics_);
  EXPECT_EQ(registered_.publisher.state, PublisherState::kUnverified);
  EXPECT_EQ(registered_.publisher.reason, kReasonIssuerUnknown);
  EXPECT_TRUE(registered_.publisher.identity.empty());
  EXPECT_TRUE(registered_.publisher.name.empty());
  EXPECT_TRUE(HasRule(diagnostics_, "theme.signature.issuer_unknown",
                      Severity::kWarning))
      << Describe(diagnostics_);
  EXPECT_EQ(Listed(kDusk).reason, kReasonIssuerUnknown);

  EXPECT_FALSE(Register(
      {.bundle = bundle, .signature = signature, .require_signature = true}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.signature"))
      << Describe(diagnostics_);
}

TEST_F(ThemeRegistrySignatureTest, AnotherBundleFormLoadsUnverified) {
  SignRequest request;
  request.media_type = "application/vnd.dev.sigstore.bundle.v0.4+json";
  ASSERT_TRUE(RegisterSigned("1.0.0", request)) << Describe(diagnostics_);

  EXPECT_EQ(registered_.publisher.state, PublisherState::kUnverified);
  EXPECT_EQ(registered_.publisher.reason, kReasonUnsupported);
  EXPECT_TRUE(
      HasRule(diagnostics_, "theme.signature.unsupported", Severity::kWarning))
      << Describe(diagnostics_);
}

TEST_F(ThemeRegistrySignatureTest, ALowerVersionNeedsAnExplicitDowngrade) {
  ASSERT_TRUE(RegisterSigned("2.0.0")) << Describe(diagnostics_);
  const std::string lower = Bundle(kDusk, "1.0.0");
  const std::string signature = Sign(lower);

  EXPECT_FALSE(Register({.bundle = lower, .signature = signature}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.version"))
      << Describe(diagnostics_);
  EXPECT_EQ(registered_.version, "1.0.0");

  EXPECT_TRUE(Register(
      {.bundle = lower, .signature = signature, .allow_downgrade = true}))
      << Describe(diagnostics_);
  EXPECT_EQ(registered_.publisher.state, PublisherState::kVerified);

  EXPECT_FALSE(RegisterSigned("1.5.0"));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.version"))
      << Describe(diagnostics_);
  EXPECT_TRUE(RegisterSigned("2.0.0")) << Describe(diagnostics_);
  EXPECT_TRUE(RegisterSigned("2.0.1")) << Describe(diagnostics_);
}

TEST_F(ThemeRegistrySignatureTest, TheHighestVersionIsKeptPerPublisher) {
  ASSERT_TRUE(RegisterSigned("2.0.0")) << Describe(diagnostics_);
  const std::string other = Bundle(kDusk, "3.0.0");
  const std::string other_signature = Sign(other, Borealis());
  ASSERT_TRUE(Register({.bundle = other,
                        .signature = other_signature,
                        .allow_publisher_change = true}))
      << Describe(diagnostics_);
  EXPECT_EQ(Listed(kDusk).identity, kBorealis);

  const std::string returning = Bundle(kDusk, "1.0.0");
  const std::string signature = Sign(returning);
  EXPECT_FALSE(Register({.bundle = returning,
                         .signature = signature,
                         .allow_publisher_change = true}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.version"))
      << Describe(diagnostics_);
  EXPECT_TRUE(Register({.bundle = returning,
                        .signature = signature,
                        .allow_downgrade = true,
                        .allow_publisher_change = true}))
      << Describe(diagnostics_);
  EXPECT_EQ(Listed(kDusk).identity, kAurora);
}

TEST_F(ThemeRegistrySignatureTest, AnUnsignedBundleCannotTakeAVerifiedTheme) {
  ASSERT_TRUE(RegisterSigned("1.0.0")) << Describe(diagnostics_);
  const std::string unsigned_bundle = Bundle(kDusk, "2.0.0");

  EXPECT_FALSE(Register({.bundle = unsigned_bundle}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.publisher"))
      << Describe(diagnostics_);
  EXPECT_EQ(Listed(kDusk).state, PublisherState::kVerified);

  EXPECT_TRUE(
      Register({.bundle = unsigned_bundle, .allow_publisher_change = true}))
      << Describe(diagnostics_);
  EXPECT_EQ(Listed(kDusk).state, PublisherState::kUnverified);
  EXPECT_TRUE(Listed(kDusk).identity.empty());
}

TEST_F(ThemeRegistrySignatureTest, AnotherPublisherCannotTakeAVerifiedTheme) {
  ASSERT_TRUE(RegisterSigned("1.0.0")) << Describe(diagnostics_);
  const std::string bundle = Bundle(kDusk, "2.0.0");
  const std::string signature = Sign(bundle, Borealis());

  EXPECT_FALSE(Register({.bundle = bundle, .signature = signature}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.publisher"))
      << Describe(diagnostics_);
  EXPECT_EQ(Listed(kDusk).identity, kAurora);

  EXPECT_TRUE(Register({.bundle = bundle,
                        .signature = signature,
                        .allow_publisher_change = true}))
      << Describe(diagnostics_);
  EXPECT_EQ(Listed(kDusk).identity, kBorealis);
  EXPECT_EQ(Listed(kDusk).name, "github.com/borealis");
}

TEST_F(ThemeRegistrySignatureTest, AVerifiedBundleTakesAnUnverifiedTheme) {
  const std::string bundle = Bundle(kDusk, "1.0.0");
  ASSERT_TRUE(Register({.bundle = bundle})) << Describe(diagnostics_);
  ASSERT_EQ(Listed(kDusk).state, PublisherState::kUnverified);

  const std::string signature = Sign(bundle);
  EXPECT_TRUE(Register({.bundle = bundle, .signature = signature}))
      << Describe(diagnostics_);
  EXPECT_EQ(Listed(kDusk).state, PublisherState::kVerified);
}

TEST_F(ThemeRegistrySignatureTest, ASnapshotOlderThanTheLimitIsTrustStale) {
  const TrustPolicy stale = AgedPolicy(1, 2 * kDay);
  const std::string bundle = Bundle(kDusk, "1.0.0");
  const std::string signature = Sign(bundle);
  ASSERT_TRUE(
      Register({.bundle = bundle, .signature = signature, .trust = stale}))
      << Describe(diagnostics_);

  EXPECT_EQ(registered_.publisher.state, PublisherState::kUnverified);
  EXPECT_EQ(registered_.publisher.reason, kReasonTrustStale);
  EXPECT_EQ(registered_.publisher.identity, kAurora);
  EXPECT_EQ(Listed(kDusk, stale).state, PublisherState::kUnverified);
  EXPECT_EQ(Listed(kDusk, stale).reason, kReasonTrustStale);
  EXPECT_FALSE(registry_.Admits(kDusk, stale));

  const TrustPolicy fresh = AgedPolicy(1, 2 * kDay - seconds{1});
  EXPECT_EQ(Listed(kDusk, fresh).state, PublisherState::kVerified);
  EXPECT_TRUE(Listed(kDusk, fresh).reason.empty());
  EXPECT_TRUE(registry_.Admits(kDusk, fresh));
  const TrustPolicy unlimited = AgedPolicy(0, 4000 * kDay);
  EXPECT_EQ(Listed(kDusk, unlimited).state, PublisherState::kVerified);
  EXPECT_EQ(Listed(kClassic, stale).state, PublisherState::kEmbedded);
}

TEST_F(ThemeRegistrySignatureTest, AStaleSnapshotKeepsTheRulesOfThePublisher) {
  const TrustPolicy stale = AgedPolicy(1, 3 * kDay);
  ASSERT_TRUE(RegisterSigned("2.0.0")) << Describe(diagnostics_);

  const std::string unsigned_bundle = Bundle(kDusk, "3.0.0");
  EXPECT_FALSE(Register({.bundle = unsigned_bundle, .trust = stale}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.publisher"))
      << Describe(diagnostics_);
  const std::string lower = Bundle(kDusk, "1.0.0");
  const std::string signature = Sign(lower);
  EXPECT_FALSE(
      Register({.bundle = lower, .signature = signature, .trust = stale}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.version"))
      << Describe(diagnostics_);
}

TEST_F(ThemeRegistrySignatureTest, ARequiredSignatureAdmitsVerifiedPublishers) {
  const std::string bundle = Bundle(kDusk, "1.0.0");
  const std::string signature = Sign(bundle);

  EXPECT_FALSE(Register({.bundle = bundle, .require_signature = true}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.signature"))
      << Describe(diagnostics_);
  EXPECT_FALSE(Register({.bundle = bundle,
                         .signature = signature,
                         .require_signature = true,
                         .trust = AgedPolicy(1, 2 * kDay)}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.signature"))
      << Describe(diagnostics_);
  EXPECT_FALSE(registry_.Holds(kDusk));

  EXPECT_TRUE(Register(
      {.bundle = bundle, .signature = signature, .require_signature = true}))
      << Describe(diagnostics_);
  EXPECT_TRUE(registry_.Admits(kDusk, {}));
  EXPECT_FALSE(registry_.Admits(kClassic, {}));
}

TEST_F(ThemeRegistrySignatureTest, TheAllowedPublishersNarrowVerifiedThemes) {
  const std::vector<std::string> others = {std::string(kBorealis)};
  const std::vector<std::string> both = {std::string(kBorealis),
                                         std::string(kAurora)};
  const TrustPolicy narrowed{
      .publishers = others, .max_age_days = 0, .now = {}};
  const TrustPolicy widened{.publishers = both, .max_age_days = 0, .now = {}};
  const std::string bundle = Bundle(kDusk, "1.0.0");
  const std::string signature = Sign(bundle);

  EXPECT_FALSE(Register({.bundle = bundle,
                         .signature = signature,
                         .require_signature = true,
                         .trust = narrowed}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.signature"))
      << Describe(diagnostics_);
  EXPECT_TRUE(Register({.bundle = bundle,
                        .signature = signature,
                        .require_signature = true,
                        .trust = widened}))
      << Describe(diagnostics_);
  EXPECT_TRUE(registry_.Admits(kDusk, widened));
  EXPECT_FALSE(registry_.Admits(kDusk, narrowed));
  EXPECT_EQ(Listed(kDusk, narrowed).state, PublisherState::kVerified);

  const std::string official = Bundle("cat.example.theme.dawn", "1.0.0");
  const std::string official_signature =
      Sign(official, SigstoreTestAuthority::Official("v2.0.0"));
  EXPECT_TRUE(Register({.bundle = official,
                        .signature = official_signature,
                        .require_signature = true,
                        .trust = narrowed}))
      << Describe(diagnostics_);
  EXPECT_TRUE(registry_.Admits("cat.example.theme.dawn", narrowed));
}

TEST_F(ThemeRegistrySignatureTest, ARequirementWithoutVerificationIsAnError) {
  ThemeRegistry plain(BuiltIn(), EmbeddedContract(), &crypto_);
  const std::string bundle = Bundle(kDusk, "1.0.0");
  const std::string signature = Sign(bundle);
  EXPECT_FALSE(plain.VerifiesSignatures());

  EXPECT_FALSE(Register(
      plain,
      {.bundle = bundle, .signature = signature, .require_signature = true}));
  EXPECT_TRUE(HasRule(diagnostics_, "theme.signature.unavailable"))
      << Describe(diagnostics_);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.signature"))
      << Describe(diagnostics_);
  EXPECT_FALSE(plain.Holds(kDusk));

  EXPECT_TRUE(Register(plain, {.bundle = bundle, .signature = signature}))
      << Describe(diagnostics_);
  EXPECT_EQ(registered_.publisher.state, PublisherState::kUnverified);
  EXPECT_EQ(registered_.publisher.reason, kReasonUnsupported);
  EXPECT_FALSE(plain.Admits(kDusk, {}));
}

TEST_F(ThemeRegistrySignatureTest, TheTrustOfTheBuildVerifiesWithItsSnapshot) {
  std::optional<ThemeTrust> trust = EmbeddedThemeTrust();
  ASSERT_TRUE(trust.has_value());
  EXPECT_NE(trust->verify, nullptr);
  ThemeRegistry registry(BuiltIn(), EmbeddedContract(), &crypto_,
                         std::move(trust));
  EXPECT_TRUE(registry.VerifiesSignatures());
  const std::string bundle = Bundle(kDusk, "1.0.0");
  const std::string signature = Sign(bundle);

  ASSERT_TRUE(Register(registry, {.bundle = bundle, .signature = signature}))
      << Describe(diagnostics_);
  EXPECT_EQ(registered_.publisher.state, PublisherState::kUnverified);
  EXPECT_EQ(registered_.publisher.reason, kReasonIssuerUnknown);
}

TEST_F(ThemeRegistrySignatureTest, ATrustWithoutAVerifierOrAProviderIsUnused) {
  std::optional<ThemeTrust> unverifying = TrustIn(authority_);
  ASSERT_TRUE(unverifying.has_value());
  unverifying->verify = nullptr;
  const ThemeRegistry without_verifier(BuiltIn(), EmbeddedContract(), &crypto_,
                                       std::move(unverifying));
  EXPECT_FALSE(without_verifier.VerifiesSignatures());

  const ThemeRegistry without_provider(BuiltIn(), EmbeddedContract(), nullptr,
                                       TrustIn(authority_));
  EXPECT_FALSE(without_provider.VerifiesSignatures());
}

class ThemeStoreSignatureTest : public testing::Test {
 protected:
  ThemeStoreSignatureTest() {
    const std::string classic = ReadOfficial("classic.luxc");
    classic_.assign(classic.begin(), classic.end());
    built_in_ = {EmbeddedTheme{.id = kClassic, .compiled = classic_}};
  }

  [[nodiscard]] std::unique_ptr<ThemeStore> Store(bool verifying = true) const {
    return MakeRuntimeThemeStore(
        built_in_, std::make_shared<penumbra::desktop::OpenSslCryptoProvider>(),
        verifying ? TrustIn(authority_) : std::nullopt);
  }

  bool Register(ThemeStore& store, std::string_view bundle,
                std::string_view signature) {
    diagnostics_.clear();
    return store.Register(RegistrationRequest{.bundle = bundle,
                                              .signature = signature,
                                              .expected_digest = {},
                                              .require_signature = false,
                                              .allow_downgrade = false,
                                              .allow_publisher_change = false,
                                              .trust = {}},
                          registered_, diagnostics_);
  }

  static ThemeSelection Required(std::string_view id,
                                 const TrustPolicy& trust = {}) {
    return ThemeSelection{.id = id,
                          .options = {},
                          .palette = Palette::kSrgb,
                          .require_signature = true,
                          .trust = trust};
  }

  std::vector<std::uint8_t> classic_;
  std::vector<EmbeddedTheme> built_in_;
  std::vector<Diagnostic> diagnostics_;
  RegisteredTheme registered_;
  SigstoreTestAuthority authority_;
};

TEST_F(ThemeStoreSignatureTest, ARequiredSignatureOpensAVerifiedTheme) {
  const std::unique_ptr<ThemeStore> store = Store();
  const std::string bundle = Bundle(kDusk, "1.0.0");
  ASSERT_TRUE(Register(*store, bundle, authority_.Sign(bundle, SignRequest{})))
      << Describe(diagnostics_);
  EXPECT_EQ(registered_.publisher.state, PublisherState::kVerified);

  EXPECT_FALSE(store->NeedsSignature({}, kDusk));
  diagnostics_.clear();
  EXPECT_NE(store->Open(Required(kDusk), diagnostics_), nullptr)
      << Describe(diagnostics_);
  EXPECT_TRUE(diagnostics_.empty()) << Describe(diagnostics_);
  const std::vector<ThemeInfo> themes = store->Themes({});
  ASSERT_EQ(themes.size(), 2U);
  EXPECT_EQ(themes[1].publisher.name, "github.com/aurora-themes");
}

TEST_F(ThemeStoreSignatureTest,
       ARequiredSignatureRefusesWhatThePolicyExcludes) {
  const std::unique_ptr<ThemeStore> store = Store();
  const std::string bundle = Bundle(kDusk, "1.0.0");
  ASSERT_TRUE(Register(*store, bundle, authority_.Sign(bundle, SignRequest{})))
      << Describe(diagnostics_);
  const std::vector<std::string> others = {std::string(kBorealis)};
  const TrustPolicy narrowed{
      .publishers = others, .max_age_days = 0, .now = {}};
  const TrustPolicy stale{
      .publishers = {}, .max_age_days = 1, .now = kIssued + 2 * kDay};

  for (const TrustPolicy& policy : {narrowed, stale}) {
    EXPECT_TRUE(store->NeedsSignature(policy, kDusk));
    diagnostics_.clear();
    EXPECT_EQ(store->Open(Required(kDusk, policy), diagnostics_), nullptr);
    EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.signature"))
        << Describe(diagnostics_);
  }
  diagnostics_.clear();
  EXPECT_NE(store->Open(Required(kClassic, stale), diagnostics_), nullptr)
      << Describe(diagnostics_);
}

TEST_F(ThemeStoreSignatureTest,
       ANarrowedPolicyReplacesTheThemeThatWasAttachedUnderTheOldOne) {
  const std::vector<std::string> others = {std::string(kBorealis)};
  const TrustPolicy narrowed{
      .publishers = others, .max_age_days = 0, .now = {}};
  const TrustPolicy stale{
      .publishers = {}, .max_age_days = 1, .now = kIssued + 2 * kDay};

  for (const TrustPolicy& policy : {narrowed, stale}) {
    const std::unique_ptr<ThemeStore> store = Store();
    const std::string bundle = Bundle(kDusk, "1.0.0");
    ASSERT_TRUE(
        Register(*store, bundle, authority_.Sign(bundle, SignRequest{})))
        << Describe(diagnostics_);
    std::string attached;
    const auto attach = [&](const ThemeSelection& selection) {
      if (store->Open(selection, diagnostics_) == nullptr) {
        return false;
      }
      attached = store->Resolve(selection);
      return true;
    };
    std::string id;
    diagnostics_.clear();
    ASSERT_TRUE(SelectUnderSignaturePolicy(*store, Required(kDusk), attached,
                                           id, attach))
        << Describe(diagnostics_);
    ASSERT_EQ(attached, kDusk);

    EXPECT_TRUE(SelectUnderSignaturePolicy(*store, Required(kDusk, policy),
                                           attached, id, attach));
    EXPECT_EQ(attached, kClassic);
    EXPECT_EQ(id, kClassic);
    EXPECT_TRUE(HasRule(diagnostics_, "theme.registry.signature"))
        << Describe(diagnostics_);
  }
}

TEST_F(ThemeStoreSignatureTest,
       APolicyThatStillAdmitsTheAttachedThemeKeepsItWhenAnotherIsRefused) {
  const std::unique_ptr<ThemeStore> store = Store();
  const std::string signed_bundle = Bundle(kDusk, "1.0.0");
  ASSERT_TRUE(Register(*store, signed_bundle,
                       authority_.Sign(signed_bundle, SignRequest{})))
      << Describe(diagnostics_);
  constexpr std::string_view kDawn = "cat.example.theme.dawn";
  ASSERT_TRUE(Register(*store, Bundle(kDawn, "1.0.0"), {}))
      << Describe(diagnostics_);
  int attempts = 0;
  const auto attach = [&](const ThemeSelection& selection) {
    ++attempts;
    return store->Open(selection, diagnostics_) != nullptr;
  };
  std::string id;

  EXPECT_FALSE(
      SelectUnderSignaturePolicy(*store, Required(kDawn), kDusk, id, attach));
  EXPECT_EQ(attempts, 1);
  EXPECT_EQ(id, kDawn);
}

TEST_F(ThemeStoreSignatureTest, ARequirementWithoutVerificationIsReported) {
  const std::unique_ptr<ThemeStore> store = Store(false);
  const std::string bundle = Bundle(kDusk, "1.0.0");
  ASSERT_TRUE(Register(*store, bundle, authority_.Sign(bundle, SignRequest{})))
      << Describe(diagnostics_);
  EXPECT_EQ(registered_.publisher.reason, kReasonUnsupported);

  diagnostics_.clear();
  EXPECT_EQ(store->Open(Required(kDusk), diagnostics_), nullptr);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.signature.unavailable"))
      << Describe(diagnostics_);
  diagnostics_.clear();
  EXPECT_NE(store->Open(Required(kClassic), diagnostics_), nullptr);
  EXPECT_TRUE(HasRule(diagnostics_, "theme.signature.unavailable"))
      << Describe(diagnostics_);
}

}
}
