#ifndef UMBRA_THEME_SIGSTORE_BUNDLE_H_
#define UMBRA_THEME_SIGSTORE_BUNDLE_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace umbra::theme {

using ByteVector = std::vector<std::uint8_t>;

inline constexpr std::size_t kMaxSigstoreBundleBytes = 262144;
inline constexpr std::size_t kMaxSigstoreLogEntries = 8;
inline constexpr std::size_t kMaxSigstoreProofHashes = 64;
inline constexpr std::size_t kMaxSigstoreTimestamps = 8;

struct SigstoreInclusionProof {
  std::int64_t log_index = 0;
  std::int64_t tree_size = 0;
  ByteVector root_hash;
  std::vector<ByteVector> hashes;
  std::string checkpoint;
};

struct SigstoreLogEntry {
  std::int64_t log_index = 0;
  ByteVector log_id;
  std::string kind;
  std::string version;
  std::int64_t integrated_time = 0;
  ByteVector signed_entry_timestamp;
  std::optional<SigstoreInclusionProof> proof;
  ByteVector body;
};

struct SigstoreBundle {
  ByteVector certificate;
  std::string digest_algorithm;
  ByteVector digest;
  ByteVector signature;
  std::vector<SigstoreLogEntry> entries;
  std::vector<ByteVector> timestamps;
};

enum class SigstoreForm { kMalformed, kUnknown, kMessageSignature };

struct SigstoreBundleRead {
  SigstoreForm form = SigstoreForm::kMalformed;
  std::string problem;
  SigstoreBundle bundle;
};

[[nodiscard]] SigstoreBundleRead ReadSigstoreBundle(std::string_view json);

[[nodiscard]] std::optional<ByteVector> DecodeBase64(std::string_view text);

}

#endif
