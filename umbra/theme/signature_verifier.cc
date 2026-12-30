#include "umbra/theme/signature_verifier.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "penumbra/interface/crypto_provider.h"
#include "signature_support.h"
#include "umbra/base/x509_certificate.h"
#include "umbra/theme/sigstore_bundle.h"
#include "umbra/theme/trust_snapshot.h"

namespace umbra::theme {

namespace {

using signature::Bytes;
using signature::Check;
using signature::Finding;
using signature::Time;

constexpr std::string_view kGitHubHost = "https://github.com/";

struct Evidence {
  std::vector<Time> times;
  std::vector<const TrustedLog*> logs;
  Finding weakest;

  bool Take(Finding finding) {
    if (finding.check == Check::kBroken) {
      weakest = std::move(finding);
      return false;
    }
    if (!finding.Passed() && weakest.Passed()) {
      weakest = std::move(finding);
    }
    return true;
  }
};

SignatureReport Refuse(const Finding& finding) {
  SignatureReport report;
  report.outcome = finding.check == Check::kBroken
                       ? SignatureOutcome::kBroken
                       : SignatureOutcome::kUnevaluated;
  report.reason = finding.rule;
  report.message = finding.message;
  return report;
}

std::optional<signature::Digest> DigestNamed(std::string_view algorithm) {
  if (algorithm == "SHA2_256") {
    return signature::Digest::kSha256;
  }
  if (algorithm == "SHA2_384") {
    return signature::Digest::kSha384;
  }
  return std::nullopt;
}

Finding CheckSignature(penumbra::CryptoProvider& crypto, Bytes bundle,
                       const SigstoreBundle& signed_with,
                       const base::X509Certificate& leaf,
                       ByteVector& artefact_digest) {
  const std::optional<signature::Digest> digest =
      DigestNamed(signed_with.digest_algorithm);
  if (!digest) {
    return signature::Unsupported(
        absl::StrCat("the signature is over a ", signed_with.digest_algorithm,
                     " digest, which this player does not compute"));
  }
  std::optional<ByteVector> computed = signature::Hash(crypto, *digest, bundle);
  if (!computed) {
    return signature::Unsupported(
        "this platform cannot compute the digest of the bundle");
  }
  if (!signature::SameBytes(*computed, signed_with.digest)) {
    return signature::Broken(
        "digest", "the signature is over another digest than the bundle has");
  }
  artefact_digest = *std::move(computed);
  return signature::VerifyWithKey(crypto, leaf.subject_public_key_info, *digest,
                                  bundle, signed_with.signature, "signature",
                                  "the signature over the bundle");
}

bool GatherLogEvidence(penumbra::CryptoProvider& crypto,
                       const SigstoreBundle& signed_with,
                       const TrustSnapshot& snapshot, Bytes artefact_digest,
                       Evidence& evidence) {
  for (const SigstoreLogEntry& entry : signed_with.entries) {
    Finding records =
        signature::CheckLogEntryRecords(entry, signed_with, artefact_digest);
    const bool recorded = records.Passed();
    if (!evidence.Take(std::move(records))) {
      return false;
    }
    if (!recorded) {
      continue;
    }
    const auto log =
        std::ranges::find_if(snapshot.logs, [&](const TrustedLog& candidate) {
          return signature::SameBytes(candidate.id, entry.log_id);
        });
    if (log == snapshot.logs.end()) {
      evidence.Take(signature::Unknown(
          "the transparency log of the entry is not in the trust snapshot"));
      continue;
    }
    std::optional<Time> integrated;
    Finding finding =
        signature::VerifyLogEntry(crypto, entry, *log, integrated);
    const bool included = finding.Passed();
    if (!evidence.Take(std::move(finding))) {
      return false;
    }
    if (!included) {
      continue;
    }
    evidence.logs.push_back(&*log);
    if (integrated.has_value()) {
      evidence.times.push_back(*integrated);
    }
  }
  return true;
}

bool GatherTimestamps(penumbra::CryptoProvider& crypto,
                      const SigstoreBundle& signed_with,
                      const TrustSnapshot& snapshot, Evidence& evidence) {
  for (const ByteVector& token : signed_with.timestamps) {
    Time time;
    Finding finding = signature::VerifyTimestamp(
        crypto, token, signed_with.signature, snapshot, time);
    const bool usable = finding.Passed();
    if (!evidence.Take(std::move(finding))) {
      return false;
    }
    if (usable) {
      evidence.times.push_back(time);
    }
  }
  return true;
}

Finding CheckLogValidity(const Evidence& evidence) {
  for (const TrustedLog* log : evidence.logs) {
    for (const Time time : evidence.times) {
      if (!log->valid.Contains(time)) {
        return signature::Broken(
            "validity",
            "the transparency log key was not valid at the signing time");
      }
    }
  }
  return {};
}

std::string_view WorkflowPath(std::string_view uri) {
  if (!uri.starts_with(kGitHubHost)) {
    return {};
  }
  uri.remove_prefix(kGitHubHost.size());
  for (int segment = 0; segment < 2; ++segment) {
    const std::size_t slash = uri.find('/');
    if (slash == std::string_view::npos) {
      return {};
    }
    uri.remove_prefix(slash + 1);
  }
  return uri.substr(0, uri.rfind('@'));
}

bool MatchesRef(std::string_view pattern, std::string_view ref) {
  if (pattern.ends_with('*')) {
    pattern.remove_suffix(1);
    return ref.size() > pattern.size() && ref.starts_with(pattern);
  }
  return ref == pattern;
}

bool IsOfficial(const base::FulcioIdentity& fulcio,
                const OfficialIdentity& official) {
  return fulcio.issuer == official.issuer &&
         fulcio.owner_id == official.owner_id &&
         fulcio.repository_id == official.repository_id &&
         fulcio.runner_environment == official.runner_environment &&
         !fulcio.build_signer_uri.empty() &&
         fulcio.build_signer_uri == fulcio.build_config_uri &&
         WorkflowPath(fulcio.build_signer_uri) == official.workflow &&
         fulcio.build_signer_uri.ends_with(
             absl::StrCat("@", fulcio.repository_ref)) &&
         std::ranges::any_of(
             official.theme_refs, [&](const std::string& pattern) {
               return MatchesRef(pattern, fulcio.repository_ref);
             });
}

Finding ReadIdentity(const base::X509Certificate& leaf,
                     const TrustSnapshot& snapshot, SignatureReport& report) {
  const base::FulcioIdentity& fulcio = leaf.fulcio;
  if (fulcio.issuer.empty() ||
      fulcio.issuer.find(' ') != std::string_view::npos) {
    return signature::Unsupported(
        "the certificate does not say who issued the identity token");
  }
  if (fulcio.owner_id.find(' ') != std::string_view::npos) {
    return signature::Unsupported(
        "the certificate names a repository owner that cannot be an "
        "identifier");
  }
  if (!fulcio.owner_id.empty()) {
    report.identity = absl::StrCat(fulcio.issuer, " ", fulcio.owner_id);
    const std::size_t scheme = fulcio.owner_uri.find("://");
    report.publisher = scheme == std::string_view::npos
                           ? report.identity
                           : std::string(fulcio.owner_uri.substr(scheme + 3));
    report.official = IsOfficial(fulcio, snapshot.official);
    return {};
  }
  if (leaf.email_names.size() == 1 &&
      leaf.email_names.front().find(' ') == std::string_view::npos) {
    report.identity =
        absl::StrCat(fulcio.issuer, " ", leaf.email_names.front());
    report.publisher = std::string(leaf.email_names.front());
    return {};
  }
  return signature::Unsupported(
      "the certificate names neither a repository owner nor an email address");
}

}

SignatureReport VerifyThemeSignature(std::string_view bundle,
                                     std::string_view signature_file,
                                     const TrustSnapshot& snapshot,
                                     penumbra::CryptoProvider& crypto) {
  const SigstoreBundleRead read = ReadSigstoreBundle(signature_file);
  if (read.form == SigstoreForm::kMalformed) {
    return Refuse(signature::Broken(
        "malformed",
        absl::StrCat("the signature cannot be read: ", read.problem)));
  }
  if (read.form == SigstoreForm::kUnknown) {
    return Refuse(signature::Unsupported(read.problem));
  }
  const SigstoreBundle& signed_with = read.bundle;
  const std::optional<base::X509Certificate> leaf =
      base::ReadX509Certificate(signed_with.certificate);
  if (!leaf) {
    return Refuse(signature::Broken("malformed",
                                    "the signing certificate cannot be read"));
  }
  Evidence evidence;
  ByteVector artefact_digest;
  if (!evidence.Take(CheckSignature(crypto, signature::AsBytes(bundle),
                                    signed_with, *leaf, artefact_digest)) ||
      !evidence.weakest.Passed()) {
    return Refuse(evidence.weakest);
  }
  if (!GatherLogEvidence(crypto, signed_with, snapshot, artefact_digest,
                         evidence) ||
      !GatherTimestamps(crypto, signed_with, snapshot, evidence)) {
    return Refuse(evidence.weakest);
  }
  if (!evidence.weakest.Passed() &&
      (evidence.times.empty() || evidence.logs.empty())) {
    return Refuse(evidence.weakest);
  }
  if (evidence.logs.empty()) {
    return Refuse(signature::Broken("log_entry",
                                    "the signature is in no transparency log"));
  }
  if (evidence.times.empty()) {
    return Refuse(signature::Broken(
        "signing_time",
        "the signature carries no evidence of when it was made"));
  }
  SignatureReport report;
  Finding required = CheckLogValidity(evidence);
  if (required.Passed()) {
    required =
        signature::VerifyCertificate(crypto, *leaf, snapshot, evidence.times);
  }
  if (required.Passed()) {
    required = ReadIdentity(*leaf, snapshot, report);
  }
  if (!required.Passed()) {
    return Refuse(required);
  }
  report.outcome = SignatureOutcome::kVerified;
  report.signed_at = *std::ranges::min_element(evidence.times);
  return report;
}

ThemeTrust VerifyingTrust(TrustSnapshot snapshot) {
  return ThemeTrust{.snapshot = std::move(snapshot),
                    .verify = &VerifyThemeSignature};
}

std::optional<ThemeTrust> EmbeddedThemeTrust() {
  TrustSnapshotRead read = ReadTrustSnapshot(EmbeddedTrustSnapshotJson());
  if (!read.snapshot.has_value()) {
    return std::nullopt;
  }
  return VerifyingTrust(*std::move(read.snapshot));
}

}
