#include "penumbra/protocol/rtsp_auth.h"

#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/protocol/digest_hash.h"

namespace penumbra::protocol {
namespace {

TEST(DigestHashTest, Md5MatchesRfc1321Vectors) {
  EXPECT_EQ(Md5Hex(""), "d41d8cd98f00b204e9800998ecf8427e");
  EXPECT_EQ(Md5Hex("abc"), "900150983cd24fb0d6963f7d28e17f72");
  EXPECT_EQ(Md5Hex("message digest"), "f96b697d7cb7938d525a2f31aaf161d0");
  EXPECT_EQ(Md5Hex("1234567890123456789012345678901234567890123456789012345678"
                   "9012345678901234567890"),
            "57edf4a22be3c955ac49da2e2107b67a");
}

TEST(DigestHashTest, Sha256MatchesFips180Vectors) {
  EXPECT_EQ(Sha256Hex(""),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  EXPECT_EQ(Sha256Hex("abc"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EXPECT_EQ(
      Sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
      "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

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
                                  RtspCredentials("Aladdin", "open sesame"),
                                  "");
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

TEST(RtspAuthTest, DigestMatchesRfc2617Example) {
  RtspAuthChallenge challenge;
  challenge.scheme = RtspAuthScheme::kDigest;
  challenge.realm = "testrealm@host.com";
  challenge.nonce = "dcd98b7102dd2f0e8b11d0f600bfb0c093";
  challenge.opaque = "5ccc069c403ebaf9f0171e9517f40e41";
  challenge.qop_auth = true;
  RtspAuthenticator authenticator(
      challenge, RtspCredentials("Mufasa", "Circle Of Life"), "0a4f113b");
  const std::string header = authenticator.Authorize("GET", "/dir/index.html");
  EXPECT_NE(header.find("response=\"6629fae49393a05397450978507c4ef1\""),
            std::string::npos)
      << header;
  EXPECT_NE(header.find("nc=00000001"), std::string::npos);
  EXPECT_NE(header.find("cnonce=\"0a4f113b\""), std::string::npos);
  EXPECT_NE(header.find("opaque=\"5ccc069c403ebaf9f0171e9517f40e41\""),
            std::string::npos);
  EXPECT_NE(
      authenticator.Authorize("GET", "/dir/index.html").find("nc=00000002"),
      std::string::npos);
}

TEST(RtspAuthTest, DigestMatchesRfc7616Sha256Example) {
  RtspAuthChallenge challenge;
  challenge.scheme = RtspAuthScheme::kDigest;
  challenge.realm = "http-auth@example.org";
  challenge.nonce = "7ypf/xlj9XXwfDPEoM4URrv/xwf94BcCAzFZH4GiTo0v";
  challenge.algorithm = DigestAlgorithm::kSha256;
  challenge.qop_auth = true;
  RtspAuthenticator authenticator(
      challenge, RtspCredentials("Mufasa", "Circle of Life"),
      "f2/wE4q74E6zIJEtWaHKaf5wv/H5QzzpXusqGemxURZJ");
  const std::string header = authenticator.Authorize("GET", "/dir/index.html");
  EXPECT_NE(header.find("response="
                        "\"753927fa0e85d155564e2e272a28d1802ca10daf4496794697cf"
                        "8db5856cb6c1\""),
            std::string::npos)
      << header;
  EXPECT_NE(header.find("algorithm=SHA-256"), std::string::npos);
}

TEST(RtspAuthTest, DigestWithoutQopUsesTheLegacyResponse) {
  RtspAuthChallenge challenge;
  challenge.scheme = RtspAuthScheme::kDigest;
  challenge.realm = "r";
  challenge.nonce = "n";
  RtspAuthenticator authenticator(challenge, RtspCredentials("u", "p"), "c");
  const std::string ha1 = Md5Hex("u:r:p");
  const std::string ha2 = Md5Hex("DESCRIBE:rtsp://h/s");
  const std::string expected = Md5Hex(ha1 + ":n:" + ha2);
  const std::string header = authenticator.Authorize("DESCRIBE", "rtsp://h/s");
  EXPECT_NE(header.find("response=\"" + expected + "\""), std::string::npos);
  EXPECT_EQ(header.find("nc="), std::string::npos);
}

TEST(RtspAuthTest, SessionAlgorithmsHashTheNonces) {
  RtspAuthChallenge challenge;
  challenge.scheme = RtspAuthScheme::kDigest;
  challenge.realm = "r";
  challenge.nonce = "n";
  challenge.algorithm = DigestAlgorithm::kMd5Session;
  challenge.qop_auth = true;
  RtspAuthenticator authenticator(challenge, RtspCredentials("u", "p"), "c");
  const std::string ha1 = Md5Hex(Md5Hex("u:r:p") + ":n:c");
  const std::string ha2 = Md5Hex("PLAY:rtsp://h/s");
  const std::string expected = Md5Hex(ha1 + ":n:00000001:c:auth:" + ha2);
  EXPECT_NE(authenticator.Authorize("PLAY", "rtsp://h/s")
                .find("response=\"" + expected + "\""),
            std::string::npos);
}

TEST(RtspAuthTest, EscapesQuotesInTheUserName) {
  RtspAuthChallenge challenge;
  challenge.scheme = RtspAuthScheme::kDigest;
  challenge.realm = "r";
  challenge.nonce = "n";
  RtspAuthenticator authenticator(challenge, RtspCredentials("a\"b", "p"), "c");
  EXPECT_NE(authenticator.Authorize("PLAY", "u").find("username=\"a\\\"b\""),
            std::string::npos);
}

}
}
