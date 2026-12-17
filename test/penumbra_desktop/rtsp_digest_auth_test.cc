#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/desktop/crypto_digest_hasher.h"
#include "penumbra/desktop/openssl_crypto_provider.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/protocol/rtsp_auth.h"

namespace penumbra::protocol {
namespace {

std::shared_ptr<DigestHasher> Hasher() {
  return std::make_shared<desktop::CryptoDigestHasher>(
      std::make_shared<desktop::OpenSslCryptoProvider>());
}

TEST(RtspDigestOpenSslTest, MatchesTheRfc2617Example) {
  RtspAuthChallenge challenge;
  challenge.scheme = RtspAuthScheme::kDigest;
  challenge.realm = "testrealm@host.com";
  challenge.nonce = "dcd98b7102dd2f0e8b11d0f600bfb0c093";
  challenge.opaque = "5ccc069c403ebaf9f0171e9517f40e41";
  challenge.qop_auth = true;
  RtspAuthenticator authenticator(challenge,
                                  RtspCredentials("Mufasa", "Circle Of Life"),
                                  "0a4f113b", Hasher());
  ASSERT_TRUE(authenticator.CanAuthorize());
  const std::optional<std::string> header =
      authenticator.Authorize("GET", "/dir/index.html");
  ASSERT_TRUE(header.has_value());
  EXPECT_NE(header->find("response=\"6629fae49393a05397450978507c4ef1\""),
            std::string::npos)
      << *header;
  EXPECT_NE(header->find("nc=00000001"), std::string::npos);
  EXPECT_NE(header->find("cnonce=\"0a4f113b\""), std::string::npos);
  EXPECT_NE(header->find("opaque=\"5ccc069c403ebaf9f0171e9517f40e41\""),
            std::string::npos);
  const std::optional<std::string> second =
      authenticator.Authorize("GET", "/dir/index.html");
  ASSERT_TRUE(second.has_value());
  EXPECT_NE(second->find("nc=00000002"), std::string::npos);
}

TEST(RtspDigestOpenSslTest, MatchesTheRfc7616Sha256Example) {
  RtspAuthChallenge challenge;
  challenge.scheme = RtspAuthScheme::kDigest;
  challenge.realm = "http-auth@example.org";
  challenge.nonce = "7ypf/xlj9XXwfDPEoM4URrv/xwf94BcCAzFZH4GiTo0v";
  challenge.algorithm = DigestAlgorithm::kSha256;
  challenge.qop_auth = true;
  RtspAuthenticator authenticator(
      challenge, RtspCredentials("Mufasa", "Circle of Life"),
      "f2/wE4q74E6zIJEtWaHKaf5wv/H5QzzpXusqGemxURZJ", Hasher());
  const std::optional<std::string> header =
      authenticator.Authorize("GET", "/dir/index.html");
  ASSERT_TRUE(header.has_value());
  EXPECT_NE(header->find("response="
                         "\"753927fa0e85d155564e2e272a28d1802ca10daf4496794697c"
                         "f8db5856cb6c1\""),
            std::string::npos)
      << *header;
  EXPECT_NE(header->find("algorithm=SHA-256"), std::string::npos);
}

TEST(RtspDigestOpenSslTest, ReportsNoHashWithoutAProvider) {
  desktop::CryptoDigestHasher hasher(nullptr);
  const std::array<std::uint8_t, 1> data{};
  EXPECT_FALSE(hasher.Hash(DigestHashFunction::kMd5, data).has_value());
}

TEST(RtspDigestOpenSslTest, ReportsNoHashFromAProviderWithoutTheCapability) {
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
  desktop::CryptoDigestHasher hasher(std::make_shared<NoHashProvider>());
  const std::array<std::uint8_t, 1> data{};
  EXPECT_FALSE(hasher.Hash(DigestHashFunction::kSha256, data).has_value());
}

TEST(RtspDigestOpenSslTest, HashesThroughTheOpenSslProvider) {
  const std::array<std::uint8_t, 3> data = {'a', 'b', 'c'};
  const std::optional<std::vector<std::uint8_t>> digest =
      Hasher()->Hash(DigestHashFunction::kMd5, data);
  ASSERT_TRUE(digest.has_value());
  EXPECT_EQ(digest->size(), 16U);
  EXPECT_EQ(digest->front(), 0x90);
}

}
}
