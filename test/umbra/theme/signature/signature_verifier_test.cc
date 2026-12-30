#include "umbra/theme/signature_verifier.h"

#include <chrono>
#include <string>
#include <string_view>
#include <utility>

#include "gtest/gtest.h"
#include "penumbra/desktop/openssl_crypto_provider.h"
#include "sigstore_test_authority.h"
#include "umbra/theme/trust_snapshot.h"

namespace umbra::theme {
namespace {

using std::chrono::seconds;
using testing_support::SignRequest;
using testing_support::SigstoreTestAuthority;
using testing_support::Tamper;

constexpr std::string_view kBundle = "the bytes of a theme bundle";
constexpr std::string_view kWorkflowIssuer =
    "https://token.actions.githubusercontent.com";

TrustSnapshot SnapshotOf(const SigstoreTestAuthority& authority) {
  TrustSnapshotRead read = ReadTrustSnapshot(authority.TrustSnapshot());
  EXPECT_TRUE(read.snapshot.has_value()) << read.problem;
  return std::move(read.snapshot).value_or(TrustSnapshot{});
}

class SignatureVerifierTest : public testing::Test {
 protected:
  SignatureReport Verify(const SignRequest& request,
                         std::string_view bundle = kBundle) {
    return VerifyThemeSignature(bundle, authority_.Sign(kBundle, request),
                                snapshot_, crypto_);
  }

  void ExpectBroken(const SignRequest& request, std::string_view reason) {
    const SignatureReport report = Verify(request);
    EXPECT_EQ(report.outcome, SignatureOutcome::kBroken) << report.message;
    EXPECT_EQ(report.reason, reason) << report.message;
    EXPECT_TRUE(report.identity.empty());
  }

  void ExpectVerified(const SignRequest& request) {
    const SignatureReport report = Verify(request);
    EXPECT_EQ(report.outcome, SignatureOutcome::kVerified)
        << report.reason << ": " << report.message;
  }

  SigstoreTestAuthority authority_;
  TrustSnapshot snapshot_ = SnapshotOf(authority_);
  penumbra::desktop::OpenSslCryptoProvider crypto_;
};

TEST_F(SignatureVerifierTest, AWorkflowSignatureNamesTheOwnerOfTheRepository) {
  const SignRequest request;
  const SignatureReport report = Verify(request);

  ASSERT_EQ(report.outcome, SignatureOutcome::kVerified)
      << report.reason << ": " << report.message;
  EXPECT_EQ(report.identity, std::string(kWorkflowIssuer) + " 424242");
  EXPECT_EQ(report.publisher, "github.com/aurora-themes");
  EXPECT_FALSE(report.official);
  EXPECT_EQ(report.signed_at, request.signed_at + seconds{30});
  EXPECT_TRUE(report.reason.empty());
}

TEST_F(SignatureVerifierTest, TheFirstLogGivesTheTimeItTookTheEntry) {
  SignRequest request;
  request.log_version = 1;
  request.timestamp = false;
  const SignatureReport report = Verify(request);

  ASSERT_EQ(report.outcome, SignatureOutcome::kVerified)
      << report.reason << ": " << report.message;
  EXPECT_EQ(report.signed_at, request.signed_at + seconds{5});
}

TEST_F(SignatureVerifierTest, TheEarliestOfSeveralTimesIsTheSigningTime) {
  SignRequest request;
  request.log_version = 1;
  const SignatureReport report = Verify(request);

  ASSERT_EQ(report.outcome, SignatureOutcome::kVerified)
      << report.reason << ": " << report.message;
  EXPECT_EQ(report.signed_at, request.signed_at + seconds{5});
}

TEST_F(SignatureVerifierTest, APersonIsNamedByIssuerAndEmailAddress) {
  const SignatureReport report =
      Verify(SigstoreTestAuthority::Person("ada@example.test"));

  ASSERT_EQ(report.outcome, SignatureOutcome::kVerified)
      << report.reason << ": " << report.message;
  EXPECT_EQ(report.identity, "https://accounts.example.test ada@example.test");
  EXPECT_EQ(report.publisher, "ada@example.test");
  EXPECT_FALSE(report.official);
}

TEST_F(SignatureVerifierTest, AnIdentityThatCannotBeOneStringIsNotEvaluated) {
  SignRequest spaced;
  spaced.owner_id = "4242 42";
  SignRequest issuer;
  issuer.issuer = "https://token.example.test other";
  SignRequest unnamed = SigstoreTestAuthority::Person("ada@example.test");
  unnamed.email = "ada lovelace@example.test";

  for (const SignRequest& request : {spaced, issuer, unnamed}) {
    const SignatureReport report = Verify(request);
    EXPECT_EQ(report.outcome, SignatureOutcome::kUnevaluated) << report.message;
    EXPECT_EQ(report.reason, kReasonUnsupported) << report.message;
    EXPECT_TRUE(report.identity.empty());
  }
}

TEST_F(SignatureVerifierTest, TheReleaseWorkflowOnATagIsTheOfficialIdentity) {
  const SignatureReport report =
      Verify(SigstoreTestAuthority::Official("v1.2.0"));

  ASSERT_EQ(report.outcome, SignatureOutcome::kVerified)
      << report.reason << ": " << report.message;
  EXPECT_TRUE(report.official);
  EXPECT_EQ(report.identity, std::string(kWorkflowIssuer) + " 2002");
  EXPECT_EQ(report.publisher, "github.com/lux-official");
}

TEST_F(SignatureVerifierTest,
       AnyDifferenceFromTheOfficialIdentityIsAPublisher) {
  SignRequest branch = SigstoreTestAuthority::Official("v1.2.0");
  branch.ref = "refs/heads/main";
  branch.workflow_uri =
      "https://github.com/lux-official/lux/.github/workflows/"
      "release-themes.yml@refs/heads/main";
  SignRequest workflow = SigstoreTestAuthority::Official("v1.2.0");
  workflow.workflow_uri =
      "https://github.com/lux-official/lux/.github/workflows/"
      "other.yml@refs/tags/v1.2.0";
  SignRequest repository = SigstoreTestAuthority::Official("v1.2.0");
  repository.repository_id = "1002";
  SignRequest runner = SigstoreTestAuthority::Official("v1.2.0");
  runner.runner = "self-hosted";
  SignRequest pinned = SigstoreTestAuthority::Official("v1.2.0");
  pinned.workflow_uri =
      "https://github.com/lux-official/lux/.github/workflows/"
      "release-themes.yml@refs/tags/v1.1.0";
  SignRequest owner = SigstoreTestAuthority::Official("v1.2.0");
  owner.owner_id = "2003";

  for (const SignRequest& request :
       {branch, workflow, repository, runner, pinned, owner}) {
    const SignatureReport report = Verify(request);
    EXPECT_EQ(report.outcome, SignatureOutcome::kVerified)
        << report.reason << ": " << report.message;
    EXPECT_FALSE(report.official) << request.workflow_uri << " " << request.ref;
  }
}

TEST_F(SignatureVerifierTest, ABundleWithOtherBytesHasAnotherDigest) {
  const SignatureReport report =
      Verify(SignRequest{}, "the bytes of a theme bundlf");

  EXPECT_EQ(report.outcome, SignatureOutcome::kBroken);
  EXPECT_EQ(report.reason, "digest");
}

TEST_F(SignatureVerifierTest, EveryAlteredPartOfTheEvidenceIsNamed) {
  struct Case {
    Tamper tamper;
    int log_version;
    std::string_view reason;
  };
  for (const Case& altered : {Case{.tamper = Tamper::kSignature,
                                   .log_version = 2,
                                   .reason = "signature"},
                              Case{.tamper = Tamper::kProofHash,
                                   .log_version = 2,
                                   .reason = "inclusion_proof"},
                              Case{.tamper = Tamper::kProofHash,
                                   .log_version = 1,
                                   .reason = "inclusion_proof"},
                              Case{.tamper = Tamper::kCheckpointSignature,
                                   .log_version = 2,
                                   .reason = "checkpoint"},
                              Case{.tamper = Tamper::kCheckpointSignature,
                                   .log_version = 1,
                                   .reason = "checkpoint"},
                              Case{.tamper = Tamper::kEntryTimestamp,
                                   .log_version = 1,
                                   .reason = "entry_timestamp"},
                              Case{.tamper = Tamper::kTimestamp,
                                   .log_version = 2,
                                   .reason = "timestamp"},
                              Case{.tamper = Tamper::kTimestampImprint,
                                   .log_version = 2,
                                   .reason = "timestamp"},
                              Case{.tamper = Tamper::kLogBody,
                                   .log_version = 2,
                                   .reason = "log_entry"},
                              Case{.tamper = Tamper::kLogBody,
                                   .log_version = 1,
                                   .reason = "log_entry"},
                              Case{.tamper = Tamper::kCertificateTimestamp,
                                   .log_version = 2,
                                   .reason = "certificate_timestamp"}}) {
    SCOPED_TRACE(testing::Message()
                 << altered.reason << " in log " << altered.log_version);
    SignRequest request;
    request.log_version = altered.log_version;
    request.tamper = altered.tamper;
    ExpectBroken(request, altered.reason);
  }
}

TEST_F(SignatureVerifierTest, AnAuthorityOutsideTheSnapshotIsNotEvaluated) {
  const SigstoreTestAuthority stranger("stranger.test");
  for (const int log_version : {1, 2}) {
    SignRequest request;
    request.log_version = log_version;
    const SignatureReport report = VerifyThemeSignature(
        kBundle, stranger.Sign(kBundle, request), snapshot_, crypto_);

    EXPECT_EQ(report.outcome, SignatureOutcome::kUnevaluated) << report.message;
    EXPECT_EQ(report.reason, kReasonIssuerUnknown);
    EXPECT_TRUE(report.identity.empty());
  }
}

TEST_F(SignatureVerifierTest, AnAuthorityWithAKnownNameAndAnotherKeyIsUnknown) {
  const SigstoreTestAuthority renamed;
  TrustSnapshot mixed = SnapshotOf(renamed);
  mixed.certificate_authorities = snapshot_.certificate_authorities;
  SignRequest request;
  request.log_version = 1;
  const SignatureReport report = VerifyThemeSignature(
      kBundle, renamed.Sign(kBundle, request), mixed, crypto_);

  EXPECT_EQ(report.outcome, SignatureOutcome::kUnevaluated) << report.message;
  EXPECT_EQ(report.reason, kReasonIssuerUnknown);
}

TEST_F(SignatureVerifierTest, AnotherBundleFormIsNotEvaluated) {
  for (const std::string_view media_type :
       {"application/vnd.dev.sigstore.bundle.v0.4+json",
        "application/vnd.dev.sigstore.bundle+json;version=0.2"}) {
    SignRequest request;
    request.media_type = std::string(media_type);
    const SignatureReport report = Verify(request);

    EXPECT_EQ(report.outcome, SignatureOutcome::kUnevaluated) << media_type;
    EXPECT_EQ(report.reason, kReasonUnsupported) << media_type;
  }
}

TEST_F(SignatureVerifierTest, TheOlderSpellingOfTheCurrentFormIsRead) {
  SignRequest request;
  request.media_type = "application/vnd.dev.sigstore.bundle+json;version=0.3";
  ExpectVerified(request);
}

TEST_F(SignatureVerifierTest, TextThatIsNoBundleIsMalformed) {
  for (const std::string_view text :
       {"", "{", "[]", R"({"mediaType":7})",
        R"({"mediaType":"application/vnd.dev.sigstore.bundle.v0.3+json"})"}) {
    const SignatureReport report =
        VerifyThemeSignature(kBundle, text, snapshot_, crypto_);

    EXPECT_EQ(report.outcome, SignatureOutcome::kBroken) << text;
    EXPECT_EQ(report.reason, "malformed") << text;
  }
}

TEST_F(SignatureVerifierTest, ASignatureWithNoTrustedTimeIsBroken) {
  SignRequest second;
  second.timestamp = false;
  ExpectBroken(second, "signing_time");

  SignRequest first;
  first.log_version = 1;
  first.timestamp = false;
  first.entry_timestamp = false;
  ExpectBroken(first, "signing_time");
}

TEST_F(SignatureVerifierTest, TheSigningTimeMustFallInsideTheCertificate) {
  SignRequest late;
  late.timestamp_offset = std::chrono::minutes{11};
  ExpectBroken(late, "signing_time");

  SignRequest early;
  early.timestamp_offset = -seconds{1};
  ExpectBroken(early, "signing_time");

  SignRequest edge;
  edge.timestamp_offset = std::chrono::minutes{10};
  ExpectVerified(edge);
}

TEST_F(SignatureVerifierTest, AnAuthorityIsTrustedOnlyInsideItsValidity) {
  SignRequest before;
  before.signed_at = std::chrono::sys_seconds{seconds{1748779200}};
  ExpectBroken(before, "validity");

  SignRequest after;
  after.signed_at = std::chrono::sys_seconds{seconds{1900000000}};
  ExpectBroken(after, "validity");
}

TEST_F(SignatureVerifierTest, ACertificateForAnotherPurposeIsBroken) {
  SignRequest request;
  request.code_signing = false;
  ExpectBroken(request, "certificate");
}

TEST_F(SignatureVerifierTest, ATimestampMayCarryCertificatesInAnyOrder) {
  SignRequest request;
  request.embed_timestamp_certificates = true;
  ExpectVerified(request);
  request.reverse_timestamp_certificates = true;
  ExpectVerified(request);
}

TEST_F(SignatureVerifierTest, ACertificateTimestampMayCarryExtensions) {
  SignRequest request;
  request.timestamp_extensions = true;
  ExpectVerified(request);
}

TEST_F(SignatureVerifierTest, ASnapshotWithoutTheLogDoesNotEvaluate) {
  TrustSnapshot narrowed = snapshot_;
  narrowed.logs.clear();
  const SignatureReport report = VerifyThemeSignature(
      kBundle, authority_.Sign(kBundle, SignRequest{}), narrowed, crypto_);

  EXPECT_EQ(report.outcome, SignatureOutcome::kUnevaluated) << report.message;
  EXPECT_EQ(report.reason, kReasonIssuerUnknown);
}

TEST_F(SignatureVerifierTest, ATimestampAuthorityIsNotTrustedOnItsOwnWord) {
  const SigstoreTestAuthority other("other.test");
  TrustSnapshot narrowed = snapshot_;
  narrowed.timestamp_authorities = SnapshotOf(other).timestamp_authorities;
  for (const bool embedded : {false, true}) {
    SignRequest first;
    first.log_version = 1;
    first.embed_timestamp_certificates = embedded;
    const SignatureReport dated = VerifyThemeSignature(
        kBundle, authority_.Sign(kBundle, first), narrowed, crypto_);
    EXPECT_EQ(dated.outcome, SignatureOutcome::kVerified)
        << dated.reason << ": " << dated.message;
    EXPECT_EQ(dated.signed_at, first.signed_at + seconds{5});

    SignRequest second;
    second.embed_timestamp_certificates = embedded;
    const SignatureReport undated = VerifyThemeSignature(
        kBundle, authority_.Sign(kBundle, second), narrowed, crypto_);
    EXPECT_EQ(undated.outcome, SignatureOutcome::kUnevaluated)
        << undated.message;
    EXPECT_EQ(undated.reason, kReasonIssuerUnknown);
  }
  narrowed.timestamp_authorities.clear();
  const SignatureReport untimed = VerifyThemeSignature(
      kBundle, authority_.Sign(kBundle, SignRequest{}), narrowed, crypto_);
  EXPECT_EQ(untimed.outcome, SignatureOutcome::kUnevaluated) << untimed.message;
  EXPECT_EQ(untimed.reason, kReasonIssuerUnknown);
}

TEST_F(SignatureVerifierTest,
       ASnapshotWithoutTheCertificateLogDoesNotEvaluate) {
  TrustSnapshot narrowed = snapshot_;
  narrowed.certificate_logs.clear();
  const SignatureReport report = VerifyThemeSignature(
      kBundle, authority_.Sign(kBundle, SignRequest{}), narrowed, crypto_);

  EXPECT_EQ(report.outcome, SignatureOutcome::kUnevaluated) << report.message;
  EXPECT_EQ(report.reason, kReasonIssuerUnknown);
}

}
}
