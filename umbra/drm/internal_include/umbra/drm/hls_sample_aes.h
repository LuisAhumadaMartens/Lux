#ifndef UMBRA_DRM_HLS_SAMPLE_AES_H_
#define UMBRA_DRM_HLS_SAMPLE_AES_H_

#include <cstdint>
#include <span>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/crypto_provider.h"

namespace umbra::drm {

enum class HlsSampleAesCodec : uint8_t {
  kH264,
  kAac,
  kAc3,
  kEac3,
};

[[nodiscard]] absl::StatusOr<std::vector<uint8_t>> DecryptHlsSampleAes(
    HlsSampleAesCodec codec, penumbra::Aes128Cipher& cipher,
    std::span<const uint8_t> iv, std::span<const uint8_t> payload);

}

#endif
