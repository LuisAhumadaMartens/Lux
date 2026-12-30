#ifndef TEST_UMBRA_THEME_SIGNATURE_SIGSTORE_TEST_AUTHORITY_H_
#define TEST_UMBRA_THEME_SIGNATURE_SIGSTORE_TEST_AUTHORITY_H_

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace umbra::theme::testing_support {

enum class Tamper : std::uint8_t {
  kNone,
  kSignature,
  kProofHash,
  kCheckpointSignature,
  kEntryTimestamp,
  kTimestamp,
  kTimestampImprint,
  kLogBody,
  kCertificateTimestamp,
};

struct SignRequest {
  std::string issuer = "https://token.actions.githubusercontent.com";
  std::string owner_id = "424242";
  std::string owner_uri = "https://github.com/aurora-themes";
  std::string repository_id = "777000";
  std::string workflow_uri =
      "https://github.com/aurora-themes/themes/.github/workflows/"
      "sign.yml@refs/tags/v1.0.0";
  std::string ref = "refs/tags/v1.0.0";
  std::string runner = "github-hosted";
  std::string email;
  std::chrono::sys_seconds signed_at{std::chrono::seconds{1780315200}};
  std::chrono::seconds timestamp_offset{30};
  int log_version = 2;
  bool timestamp = true;
  bool entry_timestamp = true;
  bool embed_timestamp_certificates = false;
  bool reverse_timestamp_certificates = false;
  bool timestamp_extensions = false;
  bool code_signing = true;
  std::string media_type = "application/vnd.dev.sigstore.bundle.v0.3+json";
  Tamper tamper = Tamper::kNone;
};

class SigstoreTestAuthority {
 public:
  explicit SigstoreTestAuthority(std::string_view organisation = "lux.test");
  SigstoreTestAuthority(const SigstoreTestAuthority&) = delete;
  SigstoreTestAuthority& operator=(const SigstoreTestAuthority&) = delete;
  ~SigstoreTestAuthority();

  [[nodiscard]] static SignRequest Official(std::string_view tag);
  [[nodiscard]] static SignRequest Person(std::string_view email);

  [[nodiscard]] std::string TrustSnapshot(
      std::int64_t sequence = 1,
      std::string_view issued_at = "2026-06-01T00:00:00Z") const;

  [[nodiscard]] std::string Sign(std::string_view bundle,
                                 const SignRequest& request) const;

 private:
  struct Keys;
  std::unique_ptr<Keys> keys_;
};

}

#endif
