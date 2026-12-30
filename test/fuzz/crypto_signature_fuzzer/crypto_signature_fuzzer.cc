#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "fuzz_target.h"
#include "penumbra/desktop/openssl_crypto_provider.h"
#include "penumbra/interface/crypto_provider.h"

namespace {

constexpr std::array<penumbra::SignatureAlgorithm, 4> kAlgorithms = {
    penumbra::SignatureAlgorithm::kEcdsaP256Sha256,
    penumbra::SignatureAlgorithm::kEcdsaP384Sha384,
    penumbra::SignatureAlgorithm::kEd25519,
    penumbra::SignatureAlgorithm::kEcdsaP384Sha256};

std::span<const std::uint8_t> Take(std::span<const std::uint8_t>& input,
                                   std::size_t count) {
  const std::size_t size = count < input.size() ? count : input.size();
  const std::span<const std::uint8_t> taken = input.first(size);
  input = input.subspan(size);
  return taken;
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  std::span<const std::uint8_t> input(data, size);
  if (input.size() < 3) {
    return 0;
  }
  const penumbra::SignatureAlgorithm algorithm =
      kAlgorithms.at(input[0] % kAlgorithms.size());
  const std::size_t key_size = input[1];
  const std::size_t signature_size = input[2];
  input = input.subspan(3);
  const std::span<const std::uint8_t> key = Take(input, key_size);
  const std::span<const std::uint8_t> signature = Take(input, signature_size);
  penumbra::desktop::OpenSslCryptoProvider provider;
  static_cast<void>(provider.VerifySignature(algorithm, key, input, signature));
  return 0;
}
