#include "penumbra/desktop/openssl_crypto_provider.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"
#include "openssl/configuration.h"
#include "penumbra/interface/crypto_provider.h"

#if !defined(OPENSSL_NO_DTLS) || !defined(OPENSSL_NO_DTLS1_METHOD) || \
    !defined(OPENSSL_NO_DTLS1_2_METHOD)
#error "The desktop OpenSSL build must not enable DTLS"
#endif

namespace penumbra::desktop {
namespace {

std::vector<std::uint8_t> Hex(std::string_view value) {
  std::vector<std::uint8_t> bytes;
  while (!value.empty()) {
    const auto digit = [](char character) -> std::uint8_t {
      if (character >= '0' && character <= '9') {
        return static_cast<std::uint8_t>(character - '0');
      }
      return static_cast<std::uint8_t>(character - 'a' + 10);
    };
    bytes.push_back(
        static_cast<std::uint8_t>((digit(value[0]) << 4) | digit(value[1])));
    value.remove_prefix(2);
  }
  return bytes;
}

TEST(OpenSslCryptoProviderTest, DecryptsNistSp80038aVectorWithPadding) {
  OpenSslCryptoProvider provider;
  const std::vector<std::uint8_t> key = Hex("2b7e151628aed2a6abf7158809cf4f3c");
  const std::vector<std::uint8_t> iv = Hex("000102030405060708090a0b0c0d0e0f");
  const std::vector<std::uint8_t> ciphertext =
      Hex("7649abac8119b246cee98e9b12e9197d"
          "8964e0b149c10b7b682e6e39aaeb731c");
  const std::vector<std::uint8_t> expected =
      Hex("6bc1bee22e409f96e93d7e117393172a");
  std::unique_ptr<Aes128CbcDecryptor> decryptor =
      provider.CreateAes128CbcDecryptor(key, iv);
  ASSERT_NE(decryptor, nullptr);
  CryptoResult first =
      decryptor->Update(std::span<const std::uint8_t>(ciphertext).first(16));
  ASSERT_TRUE(first.ok);
  CryptoResult second = decryptor->Update(
      std::span<const std::uint8_t>(ciphertext).subspan(16, 16));
  ASSERT_TRUE(second.ok);
  CryptoResult final = decryptor->Finalize();
  ASSERT_TRUE(final.ok);
  std::vector<std::uint8_t> plaintext;
  plaintext.insert(plaintext.end(), first.bytes.begin(), first.bytes.end());
  plaintext.insert(plaintext.end(), second.bytes.begin(), second.bytes.end());
  plaintext.insert(plaintext.end(), final.bytes.begin(), final.bytes.end());
  EXPECT_EQ(plaintext, expected);
}

TEST(OpenSslCryptoProviderTest, RejectsInvalidPadding) {
  OpenSslCryptoProvider provider;
  const std::vector<std::uint8_t> key = Hex("2b7e151628aed2a6abf7158809cf4f3c");
  const std::vector<std::uint8_t> iv = Hex("000102030405060708090a0b0c0d0e0f");
  std::vector<std::uint8_t> ciphertext =
      Hex("7649abac8119b246cee98e9b12e9197d"
          "8964e0b149c10b7b682e6e39aaeb731d");
  std::unique_ptr<Aes128CbcDecryptor> decryptor =
      provider.CreateAes128CbcDecryptor(key, iv);
  ASSERT_NE(decryptor, nullptr);
  const CryptoResult update = decryptor->Update(ciphertext);
  ASSERT_TRUE(update.ok);
  EXPECT_FALSE(decryptor->Finalize().ok);
}

TEST(OpenSslCryptoProviderTest, RejectsInvalidKeyAndIvSizes) {
  OpenSslCryptoProvider provider;
  const std::array<std::uint8_t, 15> short_value{};
  const std::array<std::uint8_t, 16> full_value{};
  EXPECT_EQ(provider.CreateAes128CbcDecryptor(short_value, full_value),
            nullptr);
  EXPECT_EQ(provider.CreateAes128CbcDecryptor(full_value, short_value),
            nullptr);
}

constexpr std::string_view kNistKey = "2b7e151628aed2a6abf7158809cf4f3c";
constexpr std::string_view kNistPlaintext =
    "6bc1bee22e409f96e93d7e117393172a"
    "ae2d8a571e03ac9c9eb76fac45af8e51"
    "30c81c46a35ce411e5fbc1191a0a52ef"
    "f69f2445df4f9b17ad2b417be66c3710";

TEST(OpenSslCryptoProviderTest, CipherDecryptsNistSp80038aCtrVector) {
  OpenSslCryptoProvider provider;
  std::unique_ptr<Aes128Cipher> cipher =
      provider.CreateAes128Cipher(Hex(kNistKey));
  ASSERT_NE(cipher, nullptr);
  const std::vector<std::uint8_t> counter =
      Hex("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff");
  const std::vector<std::uint8_t> ciphertext =
      Hex("874d6191b620e3261bef6864990db6ce"
          "9806f66b7970fdff8617187bb9fffdff"
          "5ae4df3edbd5d35e5b4f09020db03eab"
          "1e031dda2fbe03d1792170a0f3009cee");
  std::vector<std::uint8_t> plaintext(ciphertext.size());
  ASSERT_TRUE(cipher->DecryptCtr(counter, ciphertext, plaintext));
  EXPECT_EQ(plaintext, Hex(kNistPlaintext));

  std::vector<std::uint8_t> partial(ciphertext.begin(),
                                    ciphertext.begin() + 21);
  ASSERT_TRUE(cipher->DecryptCtr(counter, partial, partial));
  const std::vector<std::uint8_t> expected = Hex(kNistPlaintext);
  EXPECT_EQ(partial,
            std::vector<std::uint8_t>(expected.begin(), expected.begin() + 21));
}

TEST(OpenSslCryptoProviderTest, CipherDecryptsNistSp80038aCbcVectorInPlace) {
  OpenSslCryptoProvider provider;
  std::unique_ptr<Aes128Cipher> cipher =
      provider.CreateAes128Cipher(Hex(kNistKey));
  ASSERT_NE(cipher, nullptr);
  const std::vector<std::uint8_t> iv = Hex("000102030405060708090a0b0c0d0e0f");
  std::vector<std::uint8_t> bytes =
      Hex("7649abac8119b246cee98e9b12e9197d"
          "5086cb9b507219ee95db113a917678b2"
          "73bed6b8e3c1743b7116e69e22229516"
          "3ff1caa1681fac09120eca307586e1a7");
  ASSERT_TRUE(cipher->DecryptCbc(iv, bytes, bytes));
  EXPECT_EQ(bytes, Hex(kNistPlaintext));

  std::vector<std::uint8_t> again = Hex("7649abac8119b246cee98e9b12e9197d");
  ASSERT_TRUE(cipher->DecryptCbc(iv, again, again));
  EXPECT_EQ(again, Hex("6bc1bee22e409f96e93d7e117393172a"));
}

TEST(OpenSslCryptoProviderTest, CipherRejectsInvalidSizes) {
  OpenSslCryptoProvider provider;
  const std::array<std::uint8_t, 15> short_value{};
  const std::array<std::uint8_t, 16> full_value{};
  EXPECT_EQ(provider.CreateAes128Cipher(short_value), nullptr);
  std::unique_ptr<Aes128Cipher> cipher =
      provider.CreateAes128Cipher(full_value);
  ASSERT_NE(cipher, nullptr);
  std::array<std::uint8_t, 17> data{};
  std::array<std::uint8_t, 16> output{};
  EXPECT_FALSE(cipher->DecryptCbc(full_value, data, data));
  EXPECT_FALSE(cipher->DecryptCtr(short_value, output, output));
  EXPECT_FALSE(cipher->DecryptCtr(full_value, data, output));
  EXPECT_TRUE(cipher->DecryptCtr(full_value, {}, {}));
}

std::vector<std::uint8_t> Text(std::string_view value) {
  return {value.begin(), value.end()};
}

TEST(OpenSslCryptoProviderTest, ComputesMd5OfTheRfc1321Vectors) {
  OpenSslCryptoProvider provider;
  const auto hash = [&provider](std::string_view input) {
    const std::vector<std::uint8_t> bytes = Text(input);
    return provider.ComputeHash(HashAlgorithm::kMd5, bytes);
  };
  const CryptoResult result = hash("");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.bytes, Hex("d41d8cd98f00b204e9800998ecf8427e"));
  EXPECT_EQ(hash("abc").bytes, Hex("900150983cd24fb0d6963f7d28e17f72"));
  EXPECT_EQ(hash("message digest").bytes,
            Hex("f96b697d7cb7938d525a2f31aaf161d0"));
  EXPECT_EQ(hash("1234567890123456789012345678901234567890123456789012345678"
                 "9012345678901234567890")
                .bytes,
            Hex("57edf4a22be3c955ac49da2e2107b67a"));
}

TEST(OpenSslCryptoProviderTest, ComputesSha256OfTheFips180Vectors) {
  OpenSslCryptoProvider provider;
  const auto hash = [&provider](std::string_view input) {
    const std::vector<std::uint8_t> bytes = Text(input);
    return provider.ComputeHash(HashAlgorithm::kSha256, bytes);
  };
  const CryptoResult result = hash("");
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.bytes,
            Hex("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b8"
                "55"));
  EXPECT_EQ(hash("abc").bytes,
            Hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015"
                "ad"));
  EXPECT_EQ(
      hash("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq").bytes,
      Hex("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06"
          "c1"));
}

TEST(OpenSslCryptoProviderTest, ProviderDefaultReportsNoHashCapability) {
  class NoHashProvider final : public CryptoProvider {
   public:
    std::unique_ptr<Aes128CbcDecryptor> CreateAes128CbcDecryptor(
        std::span<const std::uint8_t> key,
        std::span<const std::uint8_t> iv) override {
      static_cast<void>(key);
      static_cast<void>(iv);
      return nullptr;
    }
  };
  NoHashProvider provider;
  const std::vector<std::uint8_t> bytes = Text("abc");
  const CryptoResult result =
      provider.ComputeHash(HashAlgorithm::kSha256, bytes);
  EXPECT_FALSE(result.ok);
  EXPECT_TRUE(result.bytes.empty());
}

}
}
