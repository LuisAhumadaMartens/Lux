#include "umbra/base/x509_certificate.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <iterator>
#include <span>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"

namespace umbra::base {
namespace {

using Bytes = std::vector<std::uint8_t>;
constexpr std::string_view kWorkflow =
    "https://github.com/trailofbits/rfc8785.py/.github/workflows/"
    "release.yml@refs/tags/v0.1.2";
constexpr std::string_view kIssuer =
    "https://token.actions.githubusercontent.com";

Bytes LoadCertificate() {
  std::ifstream input(LUX_FULCIO_FIXTURE, std::ios::binary);
  return {std::istreambuf_iterator<char>(input),
          std::istreambuf_iterator<char>()};
}

TEST(X509CertificateTest, ReadsSignedCertificateAndFulcioIdentity) {
  const Bytes bytes = LoadCertificate();
  const auto cert = ReadX509Certificate(bytes);
  ASSERT_TRUE(cert);
  EXPECT_FALSE(cert->issuer_name.empty());
  EXPECT_EQ(cert->subject_name.size(), 2U);
  EXPECT_EQ(cert->serial_number.size(), 20U);
  EXPECT_EQ(cert->subject_public_key_info.size(), 91U);
  EXPECT_EQ(cert->tbs_certificate.front(), 0x30);
  EXPECT_EQ(cert->signature_algorithm.front(), 0x30);
  EXPECT_EQ(cert->signature.size(), 104U);
  EXPECT_EQ(cert->not_before.time_since_epoch(),
            std::chrono::seconds(1710888075));
  EXPECT_EQ(cert->not_after - cert->not_before, std::chrono::minutes(10));
  EXPECT_EQ(cert->fulcio.issuer, kIssuer);
  EXPECT_EQ(cert->fulcio.workflow_name, "release");
  EXPECT_EQ(cert->fulcio.repository_id, "768213997");
  EXPECT_EQ(cert->fulcio.owner_id, "2314423");
  EXPECT_EQ(cert->fulcio.build_signer_uri, kWorkflow);
  EXPECT_EQ(cert->fulcio.build_config_uri, kWorkflow);
  EXPECT_EQ(cert->fulcio.repository_ref, "refs/tags/v0.1.2");
  EXPECT_EQ(cert->fulcio.runner_environment, "github-hosted");
  EXPECT_TRUE(cert->email_names.empty());
  ASSERT_EQ(cert->uri_names.size(), 1U);
  EXPECT_EQ(cert->uri_names.front(), kWorkflow);
  ASSERT_EQ(cert->signed_certificate_timestamps.size(), 1U);
  const auto& sct = cert->signed_certificate_timestamps.front();
  EXPECT_EQ(sct.log_id.size(), 32U);
  EXPECT_EQ(sct.log_id.front(), 0xdd);
  EXPECT_EQ(sct.timestamp_ms, 1710888075966ULL);
  EXPECT_TRUE(sct.extensions.empty());
  EXPECT_EQ(sct.hash_algorithm, 4);
  EXPECT_EQ(sct.signature_algorithm, 3);
  EXPECT_EQ(sct.signature.size(), 71U);
}

TEST(X509CertificateTest, ReadsEmailSubjectAndLegacyIssuer) {
  Bytes bytes = LoadCertificate();
  constexpr std::string_view kEmail =
      "test.user@abcdefghijklmnopqrstuvwxyz.abcdefghijklmnopqrstuvwxyz."
      "abcdefghijklmnopqrst.com";
  ASSERT_EQ(kEmail.size(), kWorkflow.size());
  const auto name = std::ranges::search(bytes, kWorkflow);
  ASSERT_FALSE(name.empty());
  const auto offset = static_cast<std::size_t>(name.begin() - bytes.begin());
  ASSERT_EQ(bytes.at(offset - 2), 0x86);
  bytes.at(offset - 2) = 0x81;
  std::ranges::copy(kEmail, name.begin());
  constexpr std::array<std::uint8_t, 10> kIssuerOid{
      0x2b, 0x06, 0x01, 0x04, 0x01, 0x83, 0xbf, 0x30, 0x01, 8};
  auto modern_issuer = std::ranges::search(bytes, kIssuerOid);
  ASSERT_FALSE(modern_issuer.empty());
  modern_issuer.back() = 25;
  const auto cert = ReadX509Certificate(bytes);
  ASSERT_TRUE(cert);
  EXPECT_EQ(cert->fulcio.issuer, kIssuer);
  EXPECT_TRUE(cert->uri_names.empty());
  ASSERT_EQ(cert->email_names.size(), 1U);
  EXPECT_EQ(cert->email_names.front(), kEmail);
}

Bytes ShortSequence(std::initializer_list<Bytes> children) {
  Bytes encoded{0x30, 0};
  for (const auto& child : children) {
    encoded.insert(encoded.end(), child.begin(), child.end());
  }
  EXPECT_LT(encoded.size() - 2, 128U);
  encoded.at(1) = static_cast<std::uint8_t>(encoded.size() - 2);
  return encoded;
}

Bytes CertificateWithEmptyClaim(std::uint8_t claim) {
  const Bytes version{0xa0, 3, 2, 1, 2};
  const Bytes serial{2, 1, 1};
  const Bytes algorithm = ShortSequence({{6, 1, 42}});
  const Bytes name =
      ShortSequence({{0x31, 8, 0x30, 6, 6, 1, 42, 0x0c, 1, 'a'}});
  const Bytes time{0x17, 13,  '2', '4', '0', '1', '0', '1',
                   '0',  '0', '0', '0', '0', '0', 'Z'};
  const Bytes bits{3, 2, 0, 1};
  const Bytes extensions{0xa3, 20,    0x30, 18, 0x30, 16,   6,    10,
                         0x2b, 6,     1,    4,  1,    0x83, 0xbf, 0x30,
                         1,    claim, 4,    2,  0x0c, 0};
  const auto tbs = ShortSequence(
      {version, serial, algorithm, name, ShortSequence({time, time}), name,
       ShortSequence({algorithm, bits}), extensions});
  return ShortSequence({tbs, algorithm, bits});
}

TEST(X509CertificateTest, AcceptsEmptyOptionalFulcioClaims) {
  for (const auto claim : std::array<std::uint8_t, 5>{15, 16, 17, 22, 23}) {
    const auto bytes = CertificateWithEmptyClaim(claim);
    const auto cert = ReadX509Certificate(bytes);
    ASSERT_TRUE(cert) << static_cast<unsigned>(claim);
    EXPECT_TRUE(cert->fulcio.repository_id.empty());
    EXPECT_TRUE(cert->fulcio.owner_uri.empty());
    EXPECT_TRUE(cert->fulcio.owner_id.empty());
    EXPECT_TRUE(cert->fulcio.repository_visibility.empty());
    EXPECT_TRUE(cert->fulcio.deployment_environment.empty());
  }
  EXPECT_FALSE(ReadX509Certificate(CertificateWithEmptyClaim(8)));
}

TEST(X509CertificateTest, RejectsTruncationTrailingAndIndefiniteLength) {
  Bytes bytes = LoadCertificate();
  ASSERT_FALSE(bytes.empty());
  for (std::size_t size = 0; size < bytes.size(); ++size) {
    ASSERT_FALSE(ReadX509Certificate(std::span(bytes).first(size))) << size;
  }
  bytes.push_back(0);
  EXPECT_FALSE(ReadX509Certificate(bytes));
  bytes.at(1) = 0x80;
  EXPECT_FALSE(ReadX509Certificate(bytes));
}

TEST(X509CertificateTest, RejectsDuplicateExtensionAndConflictingIssuers) {
  Bytes bytes = LoadCertificate();
  constexpr std::array<std::uint8_t, 10> kOwnerOid{0x2b, 0x06, 0x01, 0x04, 0x01,
                                                   0x83, 0xbf, 0x30, 0x01, 17};
  const auto owner_oid = std::ranges::search(bytes, kOwnerOid);
  ASSERT_FALSE(owner_oid.empty());
  owner_oid.back() = 15;
  EXPECT_FALSE(ReadX509Certificate(bytes));
  owner_oid.back() = 17;
  const auto issuer = std::ranges::search(bytes, kIssuer);
  ASSERT_FALSE(issuer.empty());
  issuer.back() = 'x';
  EXPECT_FALSE(ReadX509Certificate(bytes));
}

TEST(X509CertificateTest, RejectsInvalidNestedIdentityAndTimestampLength) {
  Bytes bytes = LoadCertificate();
  const auto cert = ReadX509Certificate(bytes);
  ASSERT_TRUE(cert);
  const auto owner = std::ranges::search(bytes, std::string_view("2314423"));
  ASSERT_FALSE(owner.empty());
  owner.front() = 0xff;
  EXPECT_FALSE(ReadX509Certificate(bytes));
  owner.front() = '2';
  const auto& extension = cert->extensions.back();
  ASSERT_GE(extension.value.size(), 6U);
  const auto start =
      static_cast<std::size_t>(extension.value.data() - bytes.data());
  ASSERT_EQ(bytes.at(start), 0x04);
  bytes.at(start + 3) ^= 1U;
  EXPECT_FALSE(ReadX509Certificate(bytes));
}

TEST(X509CertificateTest, RejectsMismatchedSignatureAlgorithmAndInvalidDate) {
  Bytes bytes = LoadCertificate();
  const auto cert = ReadX509Certificate(bytes);
  ASSERT_TRUE(cert);
  const auto algorithm_end =
      static_cast<std::size_t>(cert->signature_algorithm.data() -
                               bytes.data()) +
      cert->signature_algorithm.size() - 1;
  bytes.at(algorithm_end) ^= 1U;
  EXPECT_FALSE(ReadX509Certificate(bytes));
  bytes.at(algorithm_end) ^= 1U;
  const auto date =
      std::ranges::search(bytes, std::string_view("240319224115Z"));
  ASSERT_FALSE(date.empty());
  date[2] = '2';
  EXPECT_FALSE(ReadX509Certificate(bytes));
}

}
}
