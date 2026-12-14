#ifndef UMBRA_DRM_SAMPLE_DECRYPTION_H_
#define UMBRA_DRM_SAMPLE_DECRYPTION_H_

#include <cstdint>
#include <span>

#include "absl/status/status.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encryption_info.h"

namespace umbra::drm {

[[nodiscard]] absl::Status DecryptSample(const penumbra::EncryptionInfo& info,
                                         penumbra::Aes128Cipher& cipher,
                                         std::span<uint8_t> sample);

void SecureZero(std::span<uint8_t> bytes);

}

#endif
