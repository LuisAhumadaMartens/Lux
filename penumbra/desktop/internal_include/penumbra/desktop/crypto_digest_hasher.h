#ifndef PENUMBRA_DESKTOP_CRYPTO_DIGEST_HASHER_H_
#define PENUMBRA_DESKTOP_CRYPTO_DIGEST_HASHER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "penumbra/interface/crypto_provider.h"
#include "penumbra/protocol/rtsp_auth.h"

namespace penumbra::desktop {

class CryptoDigestHasher final : public protocol::DigestHasher {
 public:
  explicit CryptoDigestHasher(std::shared_ptr<CryptoProvider> crypto)
      : crypto_(std::move(crypto)) {}

  [[nodiscard]] std::optional<std::vector<std::uint8_t>> Hash(
      protocol::DigestHashFunction function,
      std::span<const std::uint8_t> data) override {
    if (crypto_ == nullptr) {
      return std::nullopt;
    }
    CryptoResult result =
        crypto_->ComputeHash(function == protocol::DigestHashFunction::kSha256
                                 ? HashAlgorithm::kSha256
                                 : HashAlgorithm::kMd5,
                             data);
    if (!result.ok) {
      return std::nullopt;
    }
    return std::move(result.bytes);
  }

 private:
  std::shared_ptr<CryptoProvider> crypto_;
};

}

#endif
