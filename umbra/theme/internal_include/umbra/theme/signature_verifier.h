#ifndef UMBRA_THEME_SIGNATURE_VERIFIER_H_
#define UMBRA_THEME_SIGNATURE_VERIFIER_H_

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

#include "penumbra/interface/crypto_provider.h"
#include "umbra/theme/trust_snapshot.h"

namespace umbra::theme {

enum class SignatureOutcome { kVerified, kUnevaluated, kBroken };

inline constexpr std::string_view kReasonIssuerUnknown = "issuer_unknown";
inline constexpr std::string_view kReasonUnsupported = "unsupported";
inline constexpr std::string_view kReasonTrustStale = "trust_stale";

struct SignatureReport {
  SignatureOutcome outcome = SignatureOutcome::kUnevaluated;
  std::string reason;
  std::string message;
  std::string identity;
  std::string publisher;
  bool official = false;
  std::chrono::sys_seconds signed_at;
};

[[nodiscard]] SignatureReport VerifyThemeSignature(
    std::string_view bundle, std::string_view signature,
    const TrustSnapshot& snapshot, penumbra::CryptoProvider& crypto);

using ThemeSignatureVerifier = SignatureReport (*)(
    std::string_view bundle, std::string_view signature,
    const TrustSnapshot& snapshot, penumbra::CryptoProvider& crypto);

struct ThemeTrust {
  TrustSnapshot snapshot;
  ThemeSignatureVerifier verify = nullptr;
};

[[nodiscard]] ThemeTrust VerifyingTrust(TrustSnapshot snapshot);
[[nodiscard]] std::optional<ThemeTrust> EmbeddedThemeTrust();

}

#endif
