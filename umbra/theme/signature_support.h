#ifndef UMBRA_THEME_SIGNATURE_SUPPORT_H_
#define UMBRA_THEME_SIGNATURE_SUPPORT_H_

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/crypto_provider.h"
#include "umbra/base/x509_certificate.h"
#include "umbra/theme/sigstore_bundle.h"
#include "umbra/theme/trust_snapshot.h"

namespace umbra::theme::signature {

using Bytes = std::span<const std::uint8_t>;
using Time = std::chrono::sys_seconds;

enum class Check { kOk, kUnknown, kUnsupported, kBroken };

struct Finding {
  Check check = Check::kOk;
  std::string rule;
  std::string message;

  [[nodiscard]] bool Passed() const { return check == Check::kOk; }
};

[[nodiscard]] Finding Unknown(std::string message);
[[nodiscard]] Finding Unsupported(std::string message);
[[nodiscard]] Finding Broken(std::string_view rule, std::string message);

enum class Curve { kNone, kP256, kP384, kEd25519 };
enum class Digest { kSha256, kSha384 };

[[nodiscard]] Bytes AsBytes(std::string_view text);
[[nodiscard]] bool SameBytes(Bytes left, Bytes right);
[[nodiscard]] Curve CurveOf(Bytes public_key_info);
[[nodiscard]] std::optional<Digest> DigestOfEcdsa(Bytes algorithm_identifier);
[[nodiscard]] std::optional<Digest> DigestOfHash(Bytes algorithm_identifier);
[[nodiscard]] std::optional<ByteVector> Hash(penumbra::CryptoProvider& crypto,
                                             Digest digest, Bytes data);
[[nodiscard]] Finding VerifyWithKey(penumbra::CryptoProvider& crypto,
                                    Bytes public_key_info, Digest digest,
                                    Bytes message, Bytes signature,
                                    std::string_view rule,
                                    std::string_view what);
[[nodiscard]] Finding VerifyWithLogKey(penumbra::CryptoProvider& crypto,
                                       const TrustedLog& log, Bytes message,
                                       Bytes signature, std::string_view rule,
                                       std::string_view what);
[[nodiscard]] bool HasExtendedKeyUsage(const base::X509Certificate& certificate,
                                       Bytes usage);
[[nodiscard]] bool SignedBy(penumbra::CryptoProvider& crypto,
                            const base::X509Certificate& certificate,
                            const base::X509Certificate& issuer);

[[nodiscard]] Finding CheckLogEntryRecords(const SigstoreLogEntry& entry,
                                           const SigstoreBundle& bundle,
                                           Bytes artefact_digest);
[[nodiscard]] Finding VerifyLogEntry(penumbra::CryptoProvider& crypto,
                                     const SigstoreLogEntry& entry,
                                     const TrustedLog& log,
                                     std::optional<Time>& integrated);

[[nodiscard]] Finding VerifyCertificate(penumbra::CryptoProvider& crypto,
                                        const base::X509Certificate& leaf,
                                        const TrustSnapshot& snapshot,
                                        std::span<const Time> times);

[[nodiscard]] Finding VerifyTimestamp(penumbra::CryptoProvider& crypto,
                                      Bytes token, Bytes signature,
                                      const TrustSnapshot& snapshot,
                                      Time& time);

}

#endif
