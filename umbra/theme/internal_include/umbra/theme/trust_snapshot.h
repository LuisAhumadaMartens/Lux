#ifndef UMBRA_THEME_TRUST_SNAPSHOT_H_
#define UMBRA_THEME_TRUST_SNAPSHOT_H_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/sigstore_bundle.h"

namespace umbra::theme {

inline constexpr std::size_t kMaxTrustSnapshotBytes = 1048576;
inline constexpr std::string_view kTrustSnapshotMediaType =
    "application/vnd.cat.lux.trust-snapshot.v1+json";

struct ValidityPeriod {
  std::chrono::sys_seconds start;
  std::optional<std::chrono::sys_seconds> end;

  [[nodiscard]] bool Contains(std::chrono::sys_seconds time) const {
    return time >= start && (!end.has_value() || time <= *end);
  }
};

struct TrustedLog {
  ByteVector id;
  ByteVector public_key;
  std::string key_details;
  ValidityPeriod valid;
};

struct TrustedAuthority {
  std::vector<ByteVector> chain;
  ValidityPeriod valid;
};

struct OfficialIdentity {
  std::string issuer;
  std::string workflow;
  std::string repository_id;
  std::string owner_id;
  std::string runner_environment;
  std::vector<std::string> theme_refs;
};

struct TrustSnapshot {
  std::int64_t sequence = 0;
  std::chrono::sys_seconds issued;
  OfficialIdentity official;
  std::vector<TrustedLog> logs;
  std::vector<TrustedLog> certificate_logs;
  std::vector<TrustedAuthority> certificate_authorities;
  std::vector<TrustedAuthority> timestamp_authorities;
};

struct TrustSnapshotRead {
  std::optional<TrustSnapshot> snapshot;
  std::string problem;
};

[[nodiscard]] TrustSnapshotRead ReadTrustSnapshot(std::string_view json);

[[nodiscard]] std::optional<std::chrono::sys_seconds> ReadTrustTime(
    std::string_view text);

[[nodiscard]] std::string_view EmbeddedTrustSnapshotJson();

}

#endif
