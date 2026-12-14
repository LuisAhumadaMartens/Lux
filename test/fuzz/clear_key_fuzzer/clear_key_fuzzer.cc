#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "fuzz_target.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encryption_info.h"
#include "umbra/drm/clear_key.h"
#include "umbra/drm/drm.h"
#include "umbra/drm/sample_decryption.h"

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

class Input {
 public:
  explicit Input(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

  std::uint8_t Byte() {
    if (bytes_.empty()) {
      return 0;
    }
    const std::uint8_t value = bytes_.front();
    bytes_ = bytes_.subspan(1);
    return value;
  }

  std::uint32_t Size() {
    const std::uint32_t high = Byte();
    return (high << 8U) | Byte();
  }

  [[nodiscard]] std::span<const std::uint8_t> Rest() const { return bytes_; }

 private:
  std::span<const std::uint8_t> bytes_;
};

void FuzzSample(Input& input) {
  penumbra::EncryptionInfo info;
  const std::uint8_t flags = input.Byte();
  info.scheme = (flags & 1U) == 0 ? penumbra::EncryptionScheme::kCenc
                                  : penumbra::EncryptionScheme::kCbcs;
  info.iv.resize((flags & 2U) == 0 ? 8 : 16);
  for (std::uint8_t& byte : info.iv) {
    byte = input.Byte();
  }
  if ((flags & 4U) != 0) {
    info.pattern = penumbra::EncryptionPattern{
        .crypt_byte_block = static_cast<std::uint8_t>(input.Byte() % 16),
        .skip_byte_block = static_cast<std::uint8_t>(input.Byte() % 16)};
  }
  const std::size_t subsamples = input.Byte() % 8;
  for (std::size_t index = 0; index < subsamples; ++index) {
    const std::uint32_t clear = input.Size();
    info.subsamples.push_back(
        {.clear_bytes = clear, .encrypted_bytes = input.Size()});
  }
  std::vector<std::uint8_t> sample(input.Rest().begin(), input.Rest().end());
  XorCipher cipher;
  static_cast<void>(umbra::drm::DecryptSample(info, cipher, sample));
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  Input input(std::span<const std::uint8_t>(data, size));
  switch (input.Byte() % 4) {
    case 0:
      static_cast<void>(umbra::drm::ClearKeyIdsFromInitData(
          umbra::drm::InitDataType::kKeyIds, input.Rest()));
      break;
    case 1:
      static_cast<void>(umbra::drm::ClearKeyIdsFromInitData(
          umbra::drm::InitDataType::kCenc, input.Rest()));
      break;
    case 2:
      static_cast<void>(umbra::drm::ParseClearKeyLicense(input.Rest()));
      break;
    default:
      FuzzSample(input);
      break;
  }
  return 0;
}
