#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "penumbra/interface/crypto_provider.h"
#include "signature_support.h"
#include "umbra/base/der_reader.h"
#include "umbra/base/x509_certificate.h"
#include "umbra/theme/sigstore_bundle.h"
#include "umbra/theme/trust_snapshot.h"

namespace umbra::theme::signature {

namespace {

constexpr std::array<std::uint8_t, 8> kCodeSigning{0x2b, 0x06, 0x01, 0x05,
                                                   0x05, 0x07, 0x03, 0x03};
constexpr std::array<std::uint8_t, 10> kTimestampList{
    0x2b, 0x06, 0x01, 0x04, 0x01, 0xd6, 0x79, 0x02, 0x04, 0x02};
constexpr std::uint8_t kSha256Hash = 4;
constexpr std::uint8_t kEcdsaSignature = 3;
constexpr std::string_view kTimestampRule = "certificate_timestamp";

void AppendLength(ByteVector& out, std::size_t length) {
  if (length < 128) {
    out.push_back(static_cast<std::uint8_t>(length));
    return;
  }
  std::array<std::uint8_t, sizeof(std::size_t)> digits{};
  std::size_t count = 0;
  for (; length != 0; length >>= 8U) {
    digits.at(count++) = static_cast<std::uint8_t>(length & 0xffU);
  }
  out.push_back(static_cast<std::uint8_t>(0x80U | count));
  while (count != 0) {
    out.push_back(digits.at(--count));
  }
}

void AppendElement(ByteVector& out, std::uint8_t tag, Bytes value) {
  out.push_back(tag);
  AppendLength(out, value.size());
  out.insert(out.end(), value.begin(), value.end());
}

void AppendNumber(ByteVector& out, std::uint64_t value, std::size_t bytes) {
  while (bytes != 0) {
    out.push_back(static_cast<std::uint8_t>((value >> (8U * --bytes)) & 0xffU));
  }
}

std::optional<ByteVector> WithoutTimestamps(Bytes extensions) {
  base::DerReader outer(extensions);
  const auto list = outer.Read(0x30);
  if (!list || !outer.empty()) {
    return std::nullopt;
  }
  ByteVector kept;
  base::DerReader entries(list->value);
  while (!entries.empty()) {
    const auto entry = entries.Read(0x30);
    if (!entry) {
      return std::nullopt;
    }
    base::DerReader fields(entry->value);
    const auto oid = fields.Read(0x06);
    if (!oid) {
      return std::nullopt;
    }
    if (!SameBytes(oid->value, kTimestampList)) {
      kept.insert(kept.end(), entry->encoded.begin(), entry->encoded.end());
    }
  }
  ByteVector rebuilt;
  AppendElement(rebuilt, 0x30, kept);
  return rebuilt;
}

std::optional<ByteVector> PrecertificateBody(Bytes certificate_body) {
  base::DerReader outer(certificate_body);
  const auto body = outer.Read(0x30);
  if (!body || !outer.empty()) {
    return std::nullopt;
  }
  ByteVector fields;
  base::DerReader parts(body->value);
  while (!parts.empty()) {
    const auto part = parts.Read();
    if (!part) {
      return std::nullopt;
    }
    if (part->tag != 0xa3) {
      fields.insert(fields.end(), part->encoded.begin(), part->encoded.end());
      continue;
    }
    const std::optional<ByteVector> extensions = WithoutTimestamps(part->value);
    if (!extensions) {
      return std::nullopt;
    }
    AppendElement(fields, 0xa3, *extensions);
  }
  ByteVector rebuilt;
  AppendElement(rebuilt, 0x30, fields);
  return rebuilt;
}

ByteVector TimestampInput(const base::SignedCertificateTimestamp& timestamp,
                          Bytes issuer_key_hash, Bytes body) {
  ByteVector input;
  input.reserve(body.size() + timestamp.extensions.size() + 64);
  input.push_back(0);
  input.push_back(0);
  AppendNumber(input, timestamp.timestamp_ms, 8);
  AppendNumber(input, 1, 2);
  input.insert(input.end(), issuer_key_hash.begin(), issuer_key_hash.end());
  AppendNumber(input, body.size(), 3);
  input.insert(input.end(), body.begin(), body.end());
  AppendNumber(input, timestamp.extensions.size(), 2);
  input.insert(input.end(), timestamp.extensions.begin(),
               timestamp.extensions.end());
  return input;
}

bool ValidAt(const ValidityPeriod& period, std::span<const Time> times) {
  return std::ranges::all_of(times,
                             [&](Time time) { return period.Contains(time); });
}

bool ValidAt(const base::X509Certificate& certificate,
             std::span<const Time> times) {
  return std::ranges::all_of(times, [&](Time time) {
    return time >= certificate.not_before && time <= certificate.not_after;
  });
}

Finding VerifyOneTimestamp(penumbra::CryptoProvider& crypto,
                           const base::SignedCertificateTimestamp& timestamp,
                           const TrustSnapshot& snapshot, Bytes issuer_key_hash,
                           Bytes body, std::span<const Time> times) {
  const auto log = std::ranges::find_if(
      snapshot.certificate_logs, [&](const TrustedLog& candidate) {
        return SameBytes(candidate.id, timestamp.log_id);
      });
  if (log == snapshot.certificate_logs.end()) {
    return Unknown(
        "the certificate log that witnessed the certificate is not in the "
        "trust snapshot");
  }
  if (timestamp.hash_algorithm != kSha256Hash ||
      timestamp.signature_algorithm != kEcdsaSignature ||
      CurveOf(log->public_key) != Curve::kP256) {
    return Unsupported(
        "the certificate timestamp uses an algorithm that this player does "
        "not verify");
  }
  Finding finding = VerifyWithKey(
      crypto, log->public_key, Digest::kSha256,
      TimestampInput(timestamp, issuer_key_hash, body), timestamp.signature,
      kTimestampRule, "the certificate timestamp");
  if (finding.Passed() && !ValidAt(log->valid, times)) {
    return Broken("validity",
                  "the certificate log key was not valid at the signing time");
  }
  return finding;
}

Finding VerifyTimestamps(penumbra::CryptoProvider& crypto,
                         const base::X509Certificate& leaf,
                         const base::X509Certificate& issuer,
                         const TrustSnapshot& snapshot,
                         std::span<const Time> times) {
  if (leaf.signed_certificate_timestamps.empty()) {
    return Broken(kTimestampRule,
                  "the certificate carries no certificate timestamp");
  }
  const std::optional<ByteVector> body =
      PrecertificateBody(leaf.tbs_certificate);
  const std::optional<ByteVector> key_hash =
      Hash(crypto, Digest::kSha256, issuer.subject_public_key_info);
  if (!body || !key_hash) {
    return Unsupported("the certificate timestamp cannot be evaluated");
  }
  Finding weakest;
  bool verified = false;
  for (const base::SignedCertificateTimestamp& timestamp :
       leaf.signed_certificate_timestamps) {
    Finding finding = VerifyOneTimestamp(crypto, timestamp, snapshot, *key_hash,
                                         *body, times);
    if (finding.check == Check::kBroken) {
      return finding;
    }
    verified = verified || finding.Passed();
    if (!finding.Passed()) {
      weakest = std::move(finding);
    }
  }
  return verified ? Finding{} : weakest;
}

struct Chain {
  std::vector<base::X509Certificate> certificates;
};

std::optional<Chain> ReadChain(const TrustedAuthority& authority) {
  Chain chain;
  for (const ByteVector& encoded : authority.chain) {
    std::optional<base::X509Certificate> certificate =
        base::ReadX509Certificate(encoded);
    if (!certificate) {
      return std::nullopt;
    }
    chain.certificates.push_back(*std::move(certificate));
  }
  return chain;
}

std::optional<std::size_t> IssuerIn(penumbra::CryptoProvider& crypto,
                                    const Chain& chain,
                                    const base::X509Certificate& leaf) {
  for (std::size_t index = 0; index < chain.certificates.size(); ++index) {
    if (SignedBy(crypto, leaf, chain.certificates[index])) {
      return index;
    }
  }
  return std::nullopt;
}

bool ChainHolds(penumbra::CryptoProvider& crypto, const Chain& chain,
                std::size_t issuer) {
  for (std::size_t index = issuer; index + 1 < chain.certificates.size();
       ++index) {
    if (!SignedBy(crypto, chain.certificates[index],
                  chain.certificates[index + 1])) {
      return false;
    }
  }
  return true;
}

bool ChainValidAt(const Chain& chain, std::size_t issuer,
                  std::span<const Time> times) {
  return std::ranges::all_of(std::span(chain.certificates).subspan(issuer),
                             [&](const base::X509Certificate& certificate) {
                               return ValidAt(certificate, times);
                             });
}

}

Finding VerifyCertificate(penumbra::CryptoProvider& crypto,
                          const base::X509Certificate& leaf,
                          const TrustSnapshot& snapshot,
                          std::span<const Time> times) {
  constexpr std::string_view kRule = "certificate";
  if (!DigestOfEcdsa(leaf.signature_algorithm).has_value()) {
    return Unsupported(
        "the certificate is signed with an algorithm that this player does "
        "not verify");
  }
  Finding result = Unknown(
      "the authority that issued the certificate is not in the trust "
      "snapshot");
  for (const TrustedAuthority& authority : snapshot.certificate_authorities) {
    const std::optional<Chain> chain = ReadChain(authority);
    const std::optional<std::size_t> issuer =
        chain.has_value() ? IssuerIn(crypto, *chain, leaf) : std::nullopt;
    if (!issuer) {
      continue;
    }
    if (!ChainHolds(crypto, *chain, *issuer)) {
      return Broken(kRule,
                    "the certificate chain of the authority does not verify");
    }
    if (!ValidAt(leaf, times)) {
      return Broken("signing_time",
                    "the signing time is outside the life of the certificate");
    }
    if (!HasExtendedKeyUsage(leaf, kCodeSigning)) {
      return Broken(kRule, "the certificate is not one for signing code");
    }
    if (!ValidAt(authority.valid, times) ||
        !ChainValidAt(*chain, *issuer, times)) {
      result = Broken("validity",
                      "the certificate authority was not valid at the "
                      "signing time");
      continue;
    }
    return VerifyTimestamps(crypto, leaf, chain->certificates[*issuer],
                            snapshot, times);
  }
  return result;
}

}
