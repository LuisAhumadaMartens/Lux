#ifndef UMBRA_BASE_X509_CERTIFICATE_H_
#define UMBRA_BASE_X509_CERTIFICATE_H_

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace umbra::base {

struct X509Extension {
  std::span<const std::uint8_t> oid;
  bool critical = false;
  std::span<const std::uint8_t> value;
};

struct FulcioIdentity {
  std::string_view issuer;
  std::string_view workflow_trigger;
  std::string_view workflow_sha;
  std::string_view workflow_name;
  std::string_view workflow_repository;
  std::string_view workflow_ref;
  std::string_view build_signer_uri;
  std::string_view build_signer_digest;
  std::string_view runner_environment;
  std::string_view repository_uri;
  std::string_view repository_digest;
  std::string_view repository_ref;
  std::string_view repository_id;
  std::string_view owner_uri;
  std::string_view owner_id;
  std::string_view build_config_uri;
  std::string_view build_config_digest;
  std::string_view build_trigger;
  std::string_view run_invocation_uri;
  std::string_view repository_visibility;
  std::string_view deployment_environment;
  std::string_view token_subject;
};

struct SignedCertificateTimestamp {
  std::span<const std::uint8_t> log_id;
  std::uint64_t timestamp_ms = 0;
  std::span<const std::uint8_t> extensions;
  std::uint8_t hash_algorithm = 0;
  std::uint8_t signature_algorithm = 0;
  std::span<const std::uint8_t> signature;
};

struct X509Certificate {
  std::span<const std::uint8_t> tbs_certificate;
  std::span<const std::uint8_t> serial_number;
  std::span<const std::uint8_t> issuer_name;
  std::span<const std::uint8_t> subject_name;
  std::chrono::sys_seconds not_before;
  std::chrono::sys_seconds not_after;
  std::span<const std::uint8_t> subject_public_key_info;
  std::span<const std::uint8_t> signature_algorithm;
  std::span<const std::uint8_t> signature;
  std::vector<X509Extension> extensions;
  FulcioIdentity fulcio;
  std::vector<std::string_view> email_names;
  std::vector<std::string_view> uri_names;
  std::vector<std::string_view> fulcio_other_names;
  std::vector<SignedCertificateTimestamp> signed_certificate_timestamps;
};

[[nodiscard]] std::optional<X509Certificate> ReadX509Certificate(
    std::span<const std::uint8_t> encoded);

}

#endif
