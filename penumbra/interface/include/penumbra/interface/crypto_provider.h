#ifndef PENUMBRA_INTERFACE_CRYPTO_PROVIDER_H_
#define PENUMBRA_INTERFACE_CRYPTO_PROVIDER_H_

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace penumbra {

struct CryptoResult {
  std::vector<std::uint8_t> bytes;
  bool ok = false;
};

enum class HashAlgorithm {
  kMd5,
  kSha256,
  kSha384,
};

enum class SignatureAlgorithm {
  kEcdsaP256Sha256,
  kEcdsaP384Sha384,
  kEd25519,
  kEcdsaP384Sha256,
};

enum class SignatureVerdict {
  kValid,
  kInvalidSignature,
  kInvalidKey,
  kUnsupported,
};

class Aes128CbcDecryptor {
 public:
  virtual ~Aes128CbcDecryptor() = default;
  virtual CryptoResult Update(std::span<const std::uint8_t> ciphertext) = 0;
  virtual CryptoResult Finalize() = 0;
};

class Aes128Cipher {
 public:
  virtual ~Aes128Cipher() = default;
  virtual bool DecryptCtr(std::span<const std::uint8_t> counter,
                          std::span<const std::uint8_t> input,
                          std::span<std::uint8_t> output) = 0;
  virtual bool DecryptCbc(std::span<const std::uint8_t> iv,
                          std::span<const std::uint8_t> input,
                          std::span<std::uint8_t> output) = 0;
};

class CryptoProvider {
 public:
  virtual ~CryptoProvider() = default;
  virtual std::unique_ptr<Aes128CbcDecryptor> CreateAes128CbcDecryptor(
      std::span<const std::uint8_t> key, std::span<const std::uint8_t> iv) = 0;
  virtual std::unique_ptr<Aes128Cipher> CreateAes128Cipher(
      std::span<const std::uint8_t> key) {
    static_cast<void>(key);
    return nullptr;
  }
  virtual CryptoResult ComputeHash(HashAlgorithm algorithm,
                                   std::span<const std::uint8_t> data) {
    static_cast<void>(algorithm);
    static_cast<void>(data);
    return {};
  }
  virtual SignatureVerdict VerifySignature(
      SignatureAlgorithm algorithm, std::span<const std::uint8_t> public_key,
      std::span<const std::uint8_t> message,
      std::span<const std::uint8_t> signature) {
    static_cast<void>(algorithm);
    static_cast<void>(public_key);
    static_cast<void>(message);
    static_cast<void>(signature);
    return SignatureVerdict::kUnsupported;
  }
};

}

#endif
