#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "benchmark/benchmark.h"
#include "penumbra/desktop/openssl_crypto_provider.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encryption_info.h"
#include "umbra/drm/sample_decryption.h"

namespace {

constexpr std::array<uint8_t, 16> kKey = {0x76, 0xa6, 0xc6, 0x5c, 0x5e, 0xa7,
                                          0x62, 0x04, 0x6b, 0xd7, 0x49, 0xa2,
                                          0xe6, 0x32, 0xcc, 0xbb};
constexpr uint32_t kClearLeader = 32;

std::vector<uint8_t> Sample(size_t size) {
  std::vector<uint8_t> bytes(size);
  for (size_t index = 0; index < size; ++index) {
    bytes[index] = static_cast<uint8_t>((index * 131) + 17);
  }
  return bytes;
}

penumbra::EncryptionInfo Info(
    penumbra::EncryptionScheme scheme, size_t size,
    std::optional<penumbra::EncryptionPattern> pattern) {
  const auto encrypted = static_cast<uint32_t>(size) - kClearLeader;
  return {.scheme = scheme,
          .key_id = {},
          .iv = std::vector<uint8_t>(16, 0x5a),
          .subsamples = {{.clear_bytes = kClearLeader,
                          .encrypted_bytes = encrypted}},
          .pattern = pattern};
}

void Decrypt(benchmark::State& state, const penumbra::EncryptionInfo& info) {
  penumbra::desktop::OpenSslCryptoProvider provider;
  const std::unique_ptr<penumbra::Aes128Cipher> cipher =
      provider.CreateAes128Cipher(kKey);
  if (cipher == nullptr) {
    state.SkipWithError("no AES cipher");
    return;
  }
  std::vector<uint8_t> sample = Sample(static_cast<size_t>(state.range(0)));
  for (auto _ : state) {
    static_cast<void>(_);
    if (!umbra::drm::DecryptSample(info, *cipher, sample).ok()) {
      state.SkipWithError("decryption failed");
      return;
    }
    benchmark::DoNotOptimize(sample.data());
    benchmark::ClobberMemory();
  }
  state.SetBytesProcessed(state.iterations() * state.range(0));
}

void DecryptCencSample(benchmark::State& state) {
  Decrypt(state, Info(penumbra::EncryptionScheme::kCenc,
                      static_cast<size_t>(state.range(0)), std::nullopt));
}

void DecryptCbcsPatternSample(benchmark::State& state) {
  Decrypt(state, Info(penumbra::EncryptionScheme::kCbcs,
                      static_cast<size_t>(state.range(0)),
                      penumbra::EncryptionPattern{.crypt_byte_block = 1,
                                                  .skip_byte_block = 9}));
}

void DecryptCbcsWholeSample(benchmark::State& state) {
  Decrypt(state, Info(penumbra::EncryptionScheme::kCbcs,
                      static_cast<size_t>(state.range(0)),
                      penumbra::EncryptionPattern{.crypt_byte_block = 0,
                                                  .skip_byte_block = 0}));
}

BENCHMARK(DecryptCencSample)->Arg(4096)->Arg(65536)->Arg(1048576);
BENCHMARK(DecryptCbcsPatternSample)->Arg(65536)->Arg(1048576);
BENCHMARK(DecryptCbcsWholeSample)->Arg(4096)->Arg(65536);

}
