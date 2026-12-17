#include "penumbra/desktop/openssl_crypto_provider.h"

#include <openssl/evp.h>

#include <climits>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "penumbra/interface/crypto_provider.h"

namespace penumbra::desktop {
namespace {

class OpenSslAes128CbcDecryptor final : public Aes128CbcDecryptor {
 public:
  OpenSslAes128CbcDecryptor(const OpenSslAes128CbcDecryptor&) = delete;
  OpenSslAes128CbcDecryptor& operator=(const OpenSslAes128CbcDecryptor&) =
      delete;
  OpenSslAes128CbcDecryptor(OpenSslAes128CbcDecryptor&&) = delete;
  OpenSslAes128CbcDecryptor& operator=(OpenSslAes128CbcDecryptor&&) = delete;

  explicit OpenSslAes128CbcDecryptor(EVP_CIPHER_CTX* context)
      : context_(context) {}

  ~OpenSslAes128CbcDecryptor() override { EVP_CIPHER_CTX_free(context_); }

  CryptoResult Update(std::span<const std::uint8_t> ciphertext) override {
    if (finished_ || ciphertext.size() > static_cast<size_t>(INT_MAX)) {
      return {};
    }
    std::vector<std::uint8_t> output(ciphertext.size() + EVP_MAX_BLOCK_LENGTH);
    int output_size = 0;
    if (EVP_DecryptUpdate(context_, output.data(), &output_size,
                          ciphertext.data(),
                          static_cast<int>(ciphertext.size())) != 1) {
      finished_ = true;
      return {};
    }
    output.resize(static_cast<size_t>(output_size));
    return CryptoResult{.bytes = std::move(output), .ok = true};
  }

  CryptoResult Finalize() override {
    if (finished_) {
      return {};
    }
    finished_ = true;
    std::vector<std::uint8_t> output(EVP_MAX_BLOCK_LENGTH);
    int output_size = 0;
    if (EVP_DecryptFinal_ex(context_, output.data(), &output_size) != 1) {
      return {};
    }
    output.resize(static_cast<size_t>(output_size));
    return CryptoResult{.bytes = std::move(output), .ok = true};
  }

 private:
  EVP_CIPHER_CTX* context_ = nullptr;
  bool finished_ = false;
};

constexpr size_t kAesBlockSize = 16;

class OpenSslAes128Cipher final : public Aes128Cipher {
 public:
  OpenSslAes128Cipher(EVP_CIPHER_CTX* ctr, EVP_CIPHER_CTX* cbc)
      : ctr_(ctr), cbc_(cbc) {}
  OpenSslAes128Cipher(const OpenSslAes128Cipher&) = delete;
  OpenSslAes128Cipher& operator=(const OpenSslAes128Cipher&) = delete;
  OpenSslAes128Cipher(OpenSslAes128Cipher&&) = delete;
  OpenSslAes128Cipher& operator=(OpenSslAes128Cipher&&) = delete;

  ~OpenSslAes128Cipher() override {
    EVP_CIPHER_CTX_free(ctr_);
    EVP_CIPHER_CTX_free(cbc_);
  }

  bool DecryptCtr(std::span<const std::uint8_t> counter,
                  std::span<const std::uint8_t> input,
                  std::span<std::uint8_t> output) override {
    return Run(ctr_, counter, input, output);
  }

  bool DecryptCbc(std::span<const std::uint8_t> iv,
                  std::span<const std::uint8_t> input,
                  std::span<std::uint8_t> output) override {
    if (input.size() % kAesBlockSize != 0) {
      return false;
    }
    return Run(cbc_, iv, input, output);
  }

 private:
  static bool Run(EVP_CIPHER_CTX* context, std::span<const std::uint8_t> iv,
                  std::span<const std::uint8_t> input,
                  std::span<std::uint8_t> output) {
    if (iv.size() != kAesBlockSize || output.size() != input.size() ||
        input.size() > static_cast<size_t>(INT_MAX)) {
      return false;
    }
    if (input.empty()) {
      return true;
    }
    if (EVP_DecryptInit_ex(context, nullptr, nullptr, nullptr, iv.data()) !=
        1) {
      return false;
    }
    int written = 0;
    if (EVP_DecryptUpdate(context, output.data(), &written, input.data(),
                          static_cast<int>(input.size())) != 1) {
      return false;
    }
    return static_cast<size_t>(written) == input.size();
  }

  EVP_CIPHER_CTX* ctr_ = nullptr;
  EVP_CIPHER_CTX* cbc_ = nullptr;
};

EVP_CIPHER_CTX* NewKeyedContext(const EVP_CIPHER* cipher,
                                std::span<const std::uint8_t> key) {
  EVP_CIPHER_CTX* context = EVP_CIPHER_CTX_new();
  if (context == nullptr) {
    return nullptr;
  }
  if (EVP_DecryptInit_ex(context, cipher, nullptr, key.data(), nullptr) != 1 ||
      EVP_CIPHER_CTX_set_padding(context, 0) != 1) {
    EVP_CIPHER_CTX_free(context);
    return nullptr;
  }
  return context;
}

}

std::unique_ptr<Aes128CbcDecryptor>
OpenSslCryptoProvider::CreateAes128CbcDecryptor(
    std::span<const std::uint8_t> key, std::span<const std::uint8_t> iv) {
  if (key.size() != 16 || iv.size() != 16) {
    return nullptr;
  }
  EVP_CIPHER_CTX* context = EVP_CIPHER_CTX_new();
  if (context == nullptr) {
    return nullptr;
  }
  if (EVP_DecryptInit_ex(context, EVP_aes_128_cbc(), nullptr, key.data(),
                         iv.data()) != 1) {
    EVP_CIPHER_CTX_free(context);
    return nullptr;
  }
  return std::make_unique<OpenSslAes128CbcDecryptor>(context);
}

std::unique_ptr<Aes128Cipher> OpenSslCryptoProvider::CreateAes128Cipher(
    std::span<const std::uint8_t> key) {
  if (key.size() != kAesBlockSize) {
    return nullptr;
  }
  EVP_CIPHER_CTX* ctr = NewKeyedContext(EVP_aes_128_ctr(), key);
  EVP_CIPHER_CTX* cbc = NewKeyedContext(EVP_aes_128_cbc(), key);
  if (ctr == nullptr || cbc == nullptr) {
    EVP_CIPHER_CTX_free(ctr);
    EVP_CIPHER_CTX_free(cbc);
    return nullptr;
  }
  return std::make_unique<OpenSslAes128Cipher>(ctr, cbc);
}

CryptoResult OpenSslCryptoProvider::ComputeHash(
    HashAlgorithm algorithm, std::span<const std::uint8_t> data) {
  const EVP_MD* digest = nullptr;
  switch (algorithm) {
    case HashAlgorithm::kMd5:
      digest = EVP_md5();
      break;
    case HashAlgorithm::kSha256:
      digest = EVP_sha256();
      break;
  }
  if (digest == nullptr) {
    return {};
  }
  std::vector<std::uint8_t> output(EVP_MAX_MD_SIZE);
  unsigned int output_size = 0;
  if (EVP_Digest(data.data(), data.size(), output.data(), &output_size, digest,
                 nullptr) != 1) {
    return {};
  }
  output.resize(output_size);
  return CryptoResult{.bytes = std::move(output), .ok = true};
}

}
