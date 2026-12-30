#include "penumbra/desktop/openssl_crypto_provider.h"

#include <openssl/bio.h>
#include <openssl/core_names.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/types.h>
#include <openssl/x509.h>

#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string_view>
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

struct PublicKeyDeleter {
  void operator()(EVP_PKEY* key) const { EVP_PKEY_free(key); }
};

struct DigestContextDeleter {
  void operator()(EVP_MD_CTX* context) const { EVP_MD_CTX_free(context); }
};

struct MemoryBioDeleter {
  void operator()(BIO* bio) const { BIO_free(bio); }
};

using MemoryBio = std::unique_ptr<BIO, MemoryBioDeleter>;
using PublicKey = std::unique_ptr<EVP_PKEY, PublicKeyDeleter>;
using DigestContext = std::unique_ptr<EVP_MD_CTX, DigestContextDeleter>;

constexpr size_t kEd25519SignatureSize = 64;

PublicKey ParsePublicKey(std::span<const std::uint8_t> encoded) {
  if (encoded.empty() || encoded.size() > static_cast<size_t>(INT_MAX)) {
    return nullptr;
  }
  const MemoryBio bio(
      BIO_new_mem_buf(encoded.data(), static_cast<int>(encoded.size())));
  if (bio == nullptr) {
    return nullptr;
  }
  PublicKey key(d2i_PUBKEY_bio(bio.get(), nullptr));
  if (key == nullptr || BIO_ctrl_pending(bio.get()) != 0) {
    return nullptr;
  }
  return key;
}

bool HasNamedCurve(const EVP_PKEY* key, std::string_view first,
                   std::string_view second) {
  if (EVP_PKEY_is_a(key, "EC") != 1) {
    return false;
  }
  std::array<char, 64> name{};
  size_t name_size = 0;
  if (EVP_PKEY_get_utf8_string_param(key, OSSL_PKEY_PARAM_GROUP_NAME,
                                     name.data(), name.size(),
                                     &name_size) != 1) {
    return false;
  }
  const std::string_view actual(name.data(), name_size);
  return actual == first || actual == second;
}

bool KeyMatchesAlgorithm(const EVP_PKEY* key, SignatureAlgorithm algorithm) {
  switch (algorithm) {
    case SignatureAlgorithm::kEcdsaP256Sha256:
      return HasNamedCurve(key, "prime256v1", "P-256");
    case SignatureAlgorithm::kEcdsaP384Sha384:
    case SignatureAlgorithm::kEcdsaP384Sha256:
      return HasNamedCurve(key, "secp384r1", "P-384");
    case SignatureAlgorithm::kEd25519:
      return EVP_PKEY_is_a(key, "ED25519") == 1;
  }
  return false;
}

int RunVerification(EVP_MD_CTX* context, EVP_PKEY* key, const EVP_MD* digest,
                    const std::uint8_t* message_data,
                    std::span<const std::uint8_t> message,
                    std::span<const std::uint8_t> signature) {
  if (EVP_DigestVerifyInit(context, nullptr, digest, nullptr, key) != 1) {
    return -1;
  }
  if (digest == nullptr) {
    return EVP_DigestVerify(context, signature.data(), signature.size(),
                            message_data, message.size());
  }
  if (EVP_DigestVerifyUpdate(context, message_data, message.size()) != 1) {
    return -1;
  }
  return EVP_DigestVerifyFinal(context, signature.data(), signature.size());
}

}

SignatureVerdict OpenSslCryptoProvider::VerifySignature(
    SignatureAlgorithm algorithm, std::span<const std::uint8_t> public_key,
    std::span<const std::uint8_t> message,
    std::span<const std::uint8_t> signature) {
  const EVP_MD* digest = nullptr;
  switch (algorithm) {
    case SignatureAlgorithm::kEcdsaP256Sha256:
    case SignatureAlgorithm::kEcdsaP384Sha256:
      digest = EVP_sha256();
      break;
    case SignatureAlgorithm::kEcdsaP384Sha384:
      digest = EVP_sha384();
      break;
    case SignatureAlgorithm::kEd25519:
      break;
  }
  const bool is_ed25519 = algorithm == SignatureAlgorithm::kEd25519;
  if (!is_ed25519 && digest == nullptr) {
    return SignatureVerdict::kUnsupported;
  }
  const PublicKey key = ParsePublicKey(public_key);
  if (key == nullptr || !KeyMatchesAlgorithm(key.get(), algorithm)) {
    ERR_clear_error();
    return SignatureVerdict::kInvalidKey;
  }
  if (message.size() > static_cast<size_t>(INT_MAX) || signature.empty() ||
      (is_ed25519 && signature.size() != kEd25519SignatureSize)) {
    return SignatureVerdict::kInvalidSignature;
  }
  const DigestContext context(EVP_MD_CTX_new());
  if (context == nullptr) {
    ERR_clear_error();
    return SignatureVerdict::kInvalidSignature;
  }
  constexpr std::uint8_t kEmpty = 0;
  const std::uint8_t* message_data = message.empty() ? &kEmpty : message.data();
  const int result = RunVerification(context.get(), key.get(), digest,
                                     message_data, message, signature);
  ERR_clear_error();
  return result == 1 ? SignatureVerdict::kValid
                     : SignatureVerdict::kInvalidSignature;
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
    case HashAlgorithm::kSha384:
      digest = EVP_sha384();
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
