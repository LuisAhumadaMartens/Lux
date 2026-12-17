#include "penumbra/protocol/rtsp_auth.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fake_digest_hasher.h"
#include "gtest/gtest.h"

namespace penumbra::protocol {
namespace {

TEST(RtspAuthTest, ChoosesDigestOverBasic) {
  const std::vector<std::string_view> values = {
      R"(Basic realm="cam")", R"(Digest realm="cam", nonce="abc", qop="auth")"};
  const auto challenge = ChooseAuthChallenge(values);
  ASSERT_TRUE(challenge.has_value());
  EXPECT_EQ(challenge->scheme, RtspAuthScheme::kDigest);
  EXPECT_EQ(challenge->realm, "cam");
  EXPECT_EQ(challenge->nonce, "abc");
  EXPECT_TRUE(challenge->qop_auth);
}

TEST(RtspAuthTest, PrefersSha256Digest) {
  const std::vector<std::string_view> values = {
      R"(Digest realm="r", nonce="n")",
      R"(Digest realm="r", nonce="n", algorithm=SHA-256)"};
  const auto challenge = ChooseAuthChallenge(values);
  ASSERT_TRUE(challenge.has_value());
  EXPECT_EQ(challenge->algorithm, DigestAlgorithm::kSha256);
}

TEST(RtspAuthTest, IgnoresUnusableChallenges) {
  EXPECT_FALSE(ChooseAuthChallenge({"Bearer realm=\"x\""}).has_value());
  EXPECT_FALSE(ChooseAuthChallenge({"Digest realm=\"x\""}).has_value());
  EXPECT_FALSE(ChooseAuthChallenge(
                   {"Digest realm=\"x\", nonce=\"n\", algorithm=SHA-512-256"})
                   .has_value());
  EXPECT_FALSE(ChooseAuthChallenge({}).has_value());
}

TEST(RtspAuthTest, ReadsStaleAndOpaque) {
  const auto challenge =
      ChooseAuthChallenge({"Digest realm=\"r\", nonce=\"n\", opaque=\"o\", "
                           "stale=TRUE, qop=\"auth-int,auth\""});
  ASSERT_TRUE(challenge.has_value());
  EXPECT_TRUE(challenge->stale);
  EXPECT_EQ(challenge->opaque, "o");
  EXPECT_TRUE(challenge->qop_auth);
}

TEST(RtspAuthTest, BasicEncodesCredentials) {
  RtspAuthenticator authenticator(*ChooseAuthChallenge({"Basic realm=\"x\""}),
                                  RtspCredentials("Aladdin", "open sesame"), "",
                                  nullptr);
  EXPECT_TRUE(authenticator.CanAuthorize());
  EXPECT_EQ(authenticator.Authorize("DESCRIBE", "rtsp://x"),
            "Basic QWxhZGRpbjpvcGVuIHNlc2FtZQ==");
}

TEST(RtspAuthTest, Base64HandlesEveryPaddingLength) {
  EXPECT_EQ(EncodeBase64(""), "");
  EXPECT_EQ(EncodeBase64("f"), "Zg==");
  EXPECT_EQ(EncodeBase64("fo"), "Zm8=");
  EXPECT_EQ(EncodeBase64("foo"), "Zm9v");
  EXPECT_EQ(EncodeBase64("foobar"), "Zm9vYmFy");
}

class RtspDigestTest : public testing::Test {
 protected:
  static RtspAuthChallenge Challenge() {
    RtspAuthChallenge challenge;
    challenge.scheme = RtspAuthScheme::kDigest;
    challenge.realm = "r";
    challenge.nonce = "n";
    return challenge;
  }

  std::string Md5(const std::string& text) {
    return hasher_->Hex(DigestHashFunction::kMd5, text);
  }

  std::string Sha256(const std::string& text) {
    return hasher_->Hex(DigestHashFunction::kSha256, text);
  }

  std::shared_ptr<FakeDigestHasher> hasher_ =
      std::make_shared<FakeDigestHasher>();
};

TEST_F(RtspDigestTest, WithoutQopUsesTheLegacyResponse) {
  RtspAuthenticator authenticator(Challenge(), RtspCredentials("u", "p"), "c",
                                  hasher_);
  const std::string ha1 = Md5("u:r:p");
  const std::string ha2 = Md5("DESCRIBE:rtsp://h/s");
  const std::string expected = Md5(ha1 + ":n:" + ha2);
  const std::optional<std::string> header =
      authenticator.Authorize("DESCRIBE", "rtsp://h/s");
  ASSERT_TRUE(header.has_value());
  EXPECT_NE(header->find("response=\"" + expected + "\""), std::string::npos);
  EXPECT_EQ(header->find("nc="), std::string::npos);
}

TEST_F(RtspDigestTest, SessionAlgorithmsHashTheNonces) {
  RtspAuthChallenge challenge = Challenge();
  challenge.algorithm = DigestAlgorithm::kMd5Session;
  challenge.qop_auth = true;
  RtspAuthenticator authenticator(challenge, RtspCredentials("u", "p"), "c",
                                  hasher_);
  const std::string ha1 = Md5(Md5("u:r:p") + ":n:c");
  const std::string ha2 = Md5("PLAY:rtsp://h/s");
  const std::string expected = Md5(ha1 + ":n:00000001:c:auth:" + ha2);
  const std::optional<std::string> header =
      authenticator.Authorize("PLAY", "rtsp://h/s");
  ASSERT_TRUE(header.has_value());
  EXPECT_NE(header->find("response=\"" + expected + "\""), std::string::npos);
}

TEST_F(RtspDigestTest, Sha256AlgorithmsAskForSha256Digests) {
  RtspAuthChallenge challenge = Challenge();
  challenge.algorithm = DigestAlgorithm::kSha256Session;
  RtspAuthenticator authenticator(challenge, RtspCredentials("u", "p"), "c",
                                  hasher_);
  const std::string ha1 = Sha256(Sha256("u:r:p") + ":n:c");
  const std::string ha2 = Sha256("PLAY:rtsp://h/s");
  const std::string expected = Sha256(ha1 + ":n:" + ha2);
  const std::optional<std::string> header =
      authenticator.Authorize("PLAY", "rtsp://h/s");
  ASSERT_TRUE(header.has_value());
  EXPECT_NE(header->find("response=\"" + expected + "\""), std::string::npos);
  EXPECT_NE(header->find("algorithm=SHA-256-sess"), std::string::npos);
  EXPECT_EQ(expected.size(), 64U);
}

TEST_F(RtspDigestTest, EscapesQuotesInTheUserName) {
  RtspAuthenticator authenticator(Challenge(), RtspCredentials("a\"b", "p"),
                                  "c", hasher_);
  const std::optional<std::string> header =
      authenticator.Authorize("PLAY", "u");
  ASSERT_TRUE(header.has_value());
  EXPECT_NE(header->find("username=\"a\\\"b\""), std::string::npos);
}

TEST_F(RtspDigestTest, CannotAuthorizeWithoutAWorkingProvider) {
  RtspAuthenticator without(Challenge(), RtspCredentials("u", "p"), "c",
                            nullptr);
  EXPECT_FALSE(without.CanAuthorize());
  EXPECT_FALSE(without.Authorize("PLAY", "u").has_value());
  RtspAuthenticator refusing(Challenge(), RtspCredentials("u", "p"), "c",
                             std::make_shared<FakeDigestHasher>(false));
  EXPECT_FALSE(refusing.CanAuthorize());
  EXPECT_FALSE(refusing.Authorize("PLAY", "u").has_value());
}

}
}
