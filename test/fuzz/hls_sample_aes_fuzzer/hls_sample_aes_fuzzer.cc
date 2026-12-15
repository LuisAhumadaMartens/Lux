#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "fuzz_target.h"
#include "penumbra/interface/crypto_provider.h"
#include "umbra/drm/hls_sample_aes.h"

namespace {

class XorCipher final : public penumbra::Aes128Cipher {
 public:
  bool DecryptCtr(std::span<const std::uint8_t> counter,
                  std::span<const std::uint8_t> input,
                  std::span<std::uint8_t> output) override {
    return Apply(counter, input, output);
  }

  bool DecryptCbc(std::span<const std::uint8_t> iv,
                  std::span<const std::uint8_t> input,
                  std::span<std::uint8_t> output) override {
    return input.size() % 16 == 0 && Apply(iv, input, output);
  }

 private:
  static bool Apply(std::span<const std::uint8_t> iv,
                    std::span<const std::uint8_t> input,
                    std::span<std::uint8_t> output) {
    if (iv.size() != 16 || input.size() != output.size()) {
      return false;
    }
    for (std::size_t index = 0; index < input.size(); ++index) {
      output[index] = input[index] ^ iv[index % 16];
    }
    return true;
  }
};

constexpr std::array<umbra::drm::HlsSampleAesCodec, 4> kCodecs = {
    umbra::drm::HlsSampleAesCodec::kH264, umbra::drm::HlsSampleAesCodec::kAac,
    umbra::drm::HlsSampleAesCodec::kAc3, umbra::drm::HlsSampleAesCodec::kEac3};

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  std::span<const std::uint8_t> input(data, size);
  if (input.empty()) {
    return 0;
  }
  const std::uint8_t selector = input.front();
  input = input.subspan(1);
  const std::size_t iv_size = (selector & 0x80U) == 0 ? 16 : selector & 0x1fU;
  if (input.size() < iv_size) {
    return 0;
  }
  const std::span<const std::uint8_t> iv = input.first(iv_size);
  XorCipher cipher;
  static_cast<void>(
      umbra::drm::DecryptHlsSampleAes(kCodecs.at(selector % kCodecs.size()),
                                      cipher, iv, input.subspan(iv_size)));
  return 0;
}
