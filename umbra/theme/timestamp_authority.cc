#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "penumbra/interface/crypto_provider.h"
#include "signature_support.h"
#include "umbra/base/der_reader.h"
#include "umbra/base/timestamp_token.h"
#include "umbra/base/x509_certificate.h"
#include "umbra/theme/sigstore_bundle.h"
#include "umbra/theme/trust_snapshot.h"

namespace umbra::theme::signature {

namespace {

constexpr std::string_view kRule = "timestamp";
constexpr std::array<std::uint8_t, 8> kTimeStamping{0x2b, 0x06, 0x01, 0x05,
                                                    0x05, 0x07, 0x03, 0x08};
constexpr std::array<std::uint8_t, 3> kSubjectKeyIdentifier{0x55, 0x1d, 0x0e};
constexpr std::size_t kMaxEmbeddedCertificates = 8;

struct Signer {
  std::vector<base::X509Certificate> path;
};

bool IsNamedBy(const base::X509Certificate& certificate, Bytes identifier) {
  base::DerReader outer(identifier);
  const auto element = outer.Read();
  if (!element || !outer.empty()) {
    return false;
  }
  if (element->tag == 0x80) {
    for (const base::X509Extension& extension : certificate.extensions) {
      if (!SameBytes(extension.oid, kSubjectKeyIdentifier)) {
        continue;
      }
      base::DerReader value(extension.value);
      const auto key = value.Read(0x04);
      return key && value.empty() && SameBytes(key->value, element->value);
    }
    return false;
  }
  base::DerReader fields(element->value);
  const auto issuer = fields.Read(0x30);
  const auto serial = fields.Read(0x02);
  return issuer && serial &&
         SameBytes(issuer->encoded, certificate.issuer_name) &&
         SameBytes(serial->value, certificate.serial_number);
}

std::vector<base::X509Certificate> EmbeddedCertificates(
    const base::TimestampToken& token) {
  std::vector<base::X509Certificate> certificates;
  base::DerReader reader(token.certificate_set_contents);
  while (!reader.empty() && certificates.size() < kMaxEmbeddedCertificates) {
    const auto element = reader.Read(0x30);
    if (!element) {
      break;
    }
    if (auto certificate = base::ReadX509Certificate(element->encoded)) {
      certificates.push_back(*std::move(certificate));
    }
  }
  return certificates;
}

std::optional<Signer> FindSigner(
    penumbra::CryptoProvider& crypto, const base::TimestampToken& token,
    const std::vector<base::X509Certificate>& pinned,
    const std::vector<base::X509Certificate>& embedded) {
  for (std::size_t index = 0; index < pinned.size(); ++index) {
    if (IsNamedBy(pinned[index], token.signer_identifier_der)) {
      return Signer{
          .path = {pinned.begin() + static_cast<std::ptrdiff_t>(index),
                   pinned.end()}};
    }
  }
  for (const base::X509Certificate& candidate : embedded) {
    if (!IsNamedBy(candidate, token.signer_identifier_der)) {
      continue;
    }
    for (std::size_t index = 0; index < pinned.size(); ++index) {
      if (!SignedBy(crypto, candidate, pinned[index])) {
        continue;
      }
      Signer signer{.path = {candidate}};
      signer.path.insert(signer.path.end(),
                         pinned.begin() + static_cast<std::ptrdiff_t>(index),
                         pinned.end());
      return signer;
    }
  }
  return std::nullopt;
}

std::optional<Time> ReadGenerationTime(std::string_view text) {
  if (text.size() < 15 || text.back() != 'Z') {
    return std::nullopt;
  }
  const std::string_view whole = text.substr(0, 14);
  const std::string rewritten = absl::StrCat(
      whole.substr(0, 4), "-", whole.substr(4, 2), "-", whole.substr(6, 2), "T",
      whole.substr(8, 2), ":", whole.substr(10, 2), ":", whole.substr(12, 2),
      text.substr(14));
  return ReadTrustTime(rewritten);
}

Finding VerifyTokenSignature(penumbra::CryptoProvider& crypto,
                             const base::TimestampToken& token,
                             const base::X509Certificate& signer) {
  const std::optional<Digest> content =
      DigestOfHash(token.signer_digest_algorithm_der);
  const std::optional<Digest> signed_with =
      DigestOfEcdsa(token.signature_algorithm_der);
  if (!content || !signed_with || *content != *signed_with) {
    return Unsupported(
        "the timestamp is signed with an algorithm that this player does not "
        "verify");
  }
  const std::optional<ByteVector> digest =
      Hash(crypto, *content, token.tst_info_der);
  if (!digest) {
    return Unsupported("this platform cannot compute the timestamp digest");
  }
  if (!SameBytes(*digest, token.signed_message_digest)) {
    return Broken(kRule, "the timestamp does not sign its own content");
  }
  ByteVector attributes(token.signed_attributes_implicit_der.begin(),
                        token.signed_attributes_implicit_der.end());
  if (attributes.empty()) {
    return Broken(kRule, "the timestamp has no signed attributes");
  }
  attributes.front() = 0x31;
  return VerifyWithKey(crypto, signer.subject_public_key_info, *signed_with,
                       attributes, token.signature, kRule,
                       "the signature of the timestamp authority");
}

Finding CheckImprint(penumbra::CryptoProvider& crypto,
                     const base::TimestampToken& token, Bytes signature) {
  const std::optional<Digest> algorithm =
      DigestOfHash(token.imprint_algorithm_der);
  if (!algorithm) {
    return Unsupported(
        "the timestamp covers a hash that this player does not compute");
  }
  const std::optional<ByteVector> imprint = Hash(crypto, *algorithm, signature);
  if (!imprint) {
    return Unsupported("this platform cannot compute the timestamp imprint");
  }
  if (!SameBytes(*imprint, token.message_imprint)) {
    return Broken(kRule, "the timestamp is for another signature");
  }
  return {};
}

std::optional<std::vector<base::X509Certificate>> ReadPinned(
    const TrustedAuthority& authority) {
  std::vector<base::X509Certificate> certificates;
  for (const ByteVector& encoded : authority.chain) {
    auto certificate = base::ReadX509Certificate(encoded);
    if (!certificate) {
      return std::nullopt;
    }
    certificates.push_back(*std::move(certificate));
  }
  return certificates;
}

bool PathHolds(penumbra::CryptoProvider& crypto, const Signer& signer,
               Time time) {
  for (std::size_t index = 0; index < signer.path.size(); ++index) {
    const base::X509Certificate& certificate = signer.path[index];
    if (time < certificate.not_before || time > certificate.not_after ||
        (index + 1 < signer.path.size() &&
         !SignedBy(crypto, certificate, signer.path[index + 1]))) {
      return false;
    }
  }
  return true;
}

}

Finding VerifyTimestamp(penumbra::CryptoProvider& crypto, Bytes token_bytes,
                        Bytes signature, const TrustSnapshot& snapshot,
                        Time& time) {
  const std::optional<base::TimestampToken> token =
      base::ReadTimestampToken(token_bytes);
  const std::optional<Time> generated =
      token.has_value() ? ReadGenerationTime(token->generation_time)
                        : std::nullopt;
  if (!generated) {
    return Broken(kRule, "the timestamp cannot be read");
  }
  if (Finding imprint = CheckImprint(crypto, *token, signature);
      !imprint.Passed()) {
    return imprint;
  }
  const std::vector<base::X509Certificate> embedded =
      EmbeddedCertificates(*token);
  Finding result =
      Unknown("the timestamp authority is not in the trust snapshot");
  for (const TrustedAuthority& authority : snapshot.timestamp_authorities) {
    const auto pinned = ReadPinned(authority);
    const std::optional<Signer> signer =
        pinned.has_value() ? FindSigner(crypto, *token, *pinned, embedded)
                           : std::nullopt;
    if (!signer) {
      continue;
    }
    Finding finding =
        VerifyTokenSignature(crypto, *token, signer->path.front());
    if (!finding.Passed()) {
      return finding;
    }
    if (!HasExtendedKeyUsage(signer->path.front(), kTimeStamping)) {
      return Broken(kRule,
                    "the timestamp is signed by a certificate that is not "
                    "one for timestamps");
    }
    if (!authority.valid.Contains(*generated) ||
        !PathHolds(crypto, *signer, *generated)) {
      result = Broken("validity",
                      "the timestamp authority was not valid at the time it "
                      "gives");
      continue;
    }
    time = *generated;
    return {};
  }
  return result;
}

}
