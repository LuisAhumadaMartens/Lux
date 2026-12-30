#include "signature_support.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "absl/strings/str_cat.h"
#include "penumbra/interface/crypto_provider.h"
#include "umbra/base/der_reader.h"
#include "umbra/base/x509_certificate.h"
#include "umbra/theme/sigstore_bundle.h"
#include "umbra/theme/trust_snapshot.h"

namespace umbra::theme::signature {

namespace {

constexpr std::array<std::uint8_t, 7> kEcPublicKey{0x2a, 0x86, 0x48, 0xce,
                                                   0x3d, 0x02, 0x01};
constexpr std::array<std::uint8_t, 8> kPrime256{0x2a, 0x86, 0x48, 0xce,
                                                0x3d, 0x03, 0x01, 0x07};
constexpr std::array<std::uint8_t, 5> kSecp384{0x2b, 0x81, 0x04, 0x00, 0x22};
constexpr std::array<std::uint8_t, 3> kEd25519{0x2b, 0x65, 0x70};
constexpr std::array<std::uint8_t, 8> kEcdsaSha256{0x2a, 0x86, 0x48, 0xce,
                                                   0x3d, 0x04, 0x03, 0x02};
constexpr std::array<std::uint8_t, 8> kEcdsaSha384{0x2a, 0x86, 0x48, 0xce,
                                                   0x3d, 0x04, 0x03, 0x03};
constexpr std::array<std::uint8_t, 9> kSha256{0x60, 0x86, 0x48, 0x01, 0x65,
                                              0x03, 0x04, 0x02, 0x01};
constexpr std::array<std::uint8_t, 9> kSha384{0x60, 0x86, 0x48, 0x01, 0x65,
                                              0x03, 0x04, 0x02, 0x02};
constexpr std::array<std::uint8_t, 3> kExtendedKeyUsage{0x55, 0x1d, 0x25};

std::optional<base::DerElement> AlgorithmOid(Bytes algorithm_identifier) {
  base::DerReader outer(algorithm_identifier);
  const auto sequence = outer.Read(0x30);
  if (!sequence || !outer.empty()) {
    return std::nullopt;
  }
  base::DerReader fields(sequence->value);
  return fields.Read(0x06);
}

std::optional<penumbra::SignatureAlgorithm> AlgorithmFor(Curve curve,
                                                         Digest digest) {
  if (curve == Curve::kEd25519) {
    return penumbra::SignatureAlgorithm::kEd25519;
  }
  if (curve == Curve::kP256 && digest == Digest::kSha256) {
    return penumbra::SignatureAlgorithm::kEcdsaP256Sha256;
  }
  if (curve == Curve::kP384 && digest == Digest::kSha384) {
    return penumbra::SignatureAlgorithm::kEcdsaP384Sha384;
  }
  if (curve == Curve::kP384 && digest == Digest::kSha256) {
    return penumbra::SignatureAlgorithm::kEcdsaP384Sha256;
  }
  return std::nullopt;
}

}

Finding Unknown(std::string message) {
  return {.check = Check::kUnknown,
          .rule = "issuer_unknown",
          .message = std::move(message)};
}

Finding Unsupported(std::string message) {
  return {.check = Check::kUnsupported,
          .rule = "unsupported",
          .message = std::move(message)};
}

Finding Broken(std::string_view rule, std::string message) {
  return {.check = Check::kBroken,
          .rule = std::string(rule),
          .message = std::move(message)};
}

Bytes AsBytes(std::string_view text) {
  return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

bool SameBytes(Bytes left, Bytes right) {
  return std::ranges::equal(left, right);
}

Curve CurveOf(Bytes public_key_info) {
  base::DerReader outer(public_key_info);
  const auto info = outer.Read(0x30);
  if (!info || !outer.empty()) {
    return Curve::kNone;
  }
  base::DerReader fields(info->value);
  const auto algorithm = fields.Read(0x30);
  if (!algorithm) {
    return Curve::kNone;
  }
  base::DerReader parts(algorithm->value);
  const auto kind = parts.Read(0x06);
  if (!kind) {
    return Curve::kNone;
  }
  if (SameBytes(kind->value, kEd25519)) {
    return parts.empty() ? Curve::kEd25519 : Curve::kNone;
  }
  const auto curve = parts.Read(0x06);
  if (!SameBytes(kind->value, kEcPublicKey) || !curve || !parts.empty()) {
    return Curve::kNone;
  }
  if (SameBytes(curve->value, kPrime256)) {
    return Curve::kP256;
  }
  return SameBytes(curve->value, kSecp384) ? Curve::kP384 : Curve::kNone;
}

std::optional<Digest> DigestOfEcdsa(Bytes algorithm_identifier) {
  const auto oid = AlgorithmOid(algorithm_identifier);
  if (!oid) {
    return std::nullopt;
  }
  if (SameBytes(oid->value, kEcdsaSha256)) {
    return Digest::kSha256;
  }
  if (SameBytes(oid->value, kEcdsaSha384)) {
    return Digest::kSha384;
  }
  return std::nullopt;
}

std::optional<Digest> DigestOfHash(Bytes algorithm_identifier) {
  const auto oid = AlgorithmOid(algorithm_identifier);
  if (!oid) {
    return std::nullopt;
  }
  if (SameBytes(oid->value, kSha256)) {
    return Digest::kSha256;
  }
  if (SameBytes(oid->value, kSha384)) {
    return Digest::kSha384;
  }
  return std::nullopt;
}

std::optional<ByteVector> Hash(penumbra::CryptoProvider& crypto, Digest digest,
                               Bytes data) {
  penumbra::CryptoResult result = crypto.ComputeHash(
      digest == Digest::kSha256 ? penumbra::HashAlgorithm::kSha256
                                : penumbra::HashAlgorithm::kSha384,
      data);
  if (!result.ok) {
    return std::nullopt;
  }
  return std::move(result.bytes);
}

Finding VerifyWithKey(penumbra::CryptoProvider& crypto, Bytes public_key_info,
                      Digest digest, Bytes message, Bytes signature,
                      std::string_view rule, std::string_view what) {
  const std::optional<penumbra::SignatureAlgorithm> algorithm =
      AlgorithmFor(CurveOf(public_key_info), digest);
  if (!algorithm) {
    return Unsupported(absl::StrCat(
        what, " uses a key or a hash that this player does not verify"));
  }
  switch (
      crypto.VerifySignature(*algorithm, public_key_info, message, signature)) {
    case penumbra::SignatureVerdict::kValid:
      return {};
    case penumbra::SignatureVerdict::kUnsupported:
      return Unsupported(absl::StrCat(
          what, " uses an algorithm that this platform does not verify"));
    case penumbra::SignatureVerdict::kInvalidKey:
    case penumbra::SignatureVerdict::kInvalidSignature:
      break;
  }
  return Broken(rule, absl::StrCat(what, " does not verify"));
}

Finding VerifyWithLogKey(penumbra::CryptoProvider& crypto,
                         const TrustedLog& log, Bytes message, Bytes signature,
                         std::string_view rule, std::string_view what) {
  Digest digest = Digest::kSha256;
  if (log.key_details == "PKIX_ECDSA_P384_SHA_384") {
    digest = Digest::kSha384;
  } else if (log.key_details != "PKIX_ECDSA_P256_SHA_256" &&
             log.key_details != "PKIX_ED25519") {
    return Unsupported(absl::StrCat(what, " is made with a ", log.key_details,
                                    " key, which this player does not verify"));
  }
  return VerifyWithKey(crypto, log.public_key, digest, message, signature, rule,
                       what);
}

bool HasExtendedKeyUsage(const base::X509Certificate& certificate,
                         Bytes usage) {
  for (const base::X509Extension& extension : certificate.extensions) {
    if (!SameBytes(extension.oid, kExtendedKeyUsage)) {
      continue;
    }
    base::DerReader outer(extension.value);
    const auto list = outer.Read(0x30);
    if (!list || !outer.empty()) {
      return false;
    }
    base::DerReader usages(list->value);
    while (!usages.empty()) {
      const auto item = usages.Read(0x06);
      if (!item) {
        return false;
      }
      if (SameBytes(item->value, usage)) {
        return true;
      }
    }
  }
  return false;
}

bool SignedBy(penumbra::CryptoProvider& crypto,
              const base::X509Certificate& certificate,
              const base::X509Certificate& issuer) {
  const std::optional<Digest> digest =
      DigestOfEcdsa(certificate.signature_algorithm);
  return digest.has_value() &&
         SameBytes(certificate.issuer_name, issuer.subject_name) &&
         VerifyWithKey(crypto, issuer.subject_public_key_info, *digest,
                       certificate.tbs_certificate, certificate.signature, "",
                       "")
             .Passed();
}

}
