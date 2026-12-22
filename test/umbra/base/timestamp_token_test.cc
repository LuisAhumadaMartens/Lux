#include "umbra/base/timestamp_token.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <vector>

#include "gtest/gtest.h"

namespace umbra::base {
namespace {

std::vector<std::uint8_t> ReadResponse() {
  std::ifstream input(LUX_TIMESTAMP_FIXTURE, std::ios::binary);
  return {std::istreambuf_iterator<char>(input),
          std::istreambuf_iterator<char>()};
}

TEST(TimestampTokenTest, ReadsSigstoreResponseAndStandaloneContentInfo) {
  const auto response = ReadResponse();
  const auto token = ReadTimestampToken(response);
  ASSERT_TRUE(token);
  constexpr std::array<std::uint8_t, 32> kImprint{
      0x6d, 0xdf, 0x31, 0x60, 0x9e, 0x2a, 0x6c, 0x81, 0x4f, 0x82, 0x66,
      0xaa, 0xb7, 0x52, 0x04, 0xb7, 0xa1, 0xf5, 0xe9, 0x6d, 0x1b, 0xc0,
      0x7d, 0xde, 0x6f, 0xf3, 0x9a, 0xdd, 0x84, 0x08, 0xcd, 0xa2};
  EXPECT_TRUE(std::ranges::equal(token->message_imprint, kImprint));
  EXPECT_EQ(token->generation_time, "20250612120220Z");
  EXPECT_EQ(token->signed_message_digest.size(), 32U);
  EXPECT_EQ(token->signature.size(), 104U);
  EXPECT_EQ(token->certificate_set_contents.size(), 531U);
  ASSERT_FALSE(token->signed_attributes_implicit_der.empty());
  EXPECT_EQ(token->signed_attributes_implicit_der.front(), 0xa0);
  const auto standalone = ReadTimestampToken(token->content_info_der);
  ASSERT_TRUE(standalone);
  EXPECT_EQ(standalone->tst_info_der.data(), token->tst_info_der.data());
  EXPECT_EQ(standalone->signature.data(), token->signature.data());
}

TEST(TimestampTokenTest, RejectsTruncationTrailingBytesAndFailureStatus) {
  auto response = ReadResponse();
  ASSERT_TRUE(ReadTimestampToken(response));
  for (std::size_t length = 0; length < response.size(); ++length) {
    EXPECT_FALSE(ReadTimestampToken(std::span(response).first(length)))
        << length;
  }
  response.push_back(0);
  EXPECT_FALSE(ReadTimestampToken(response));
  response.pop_back();
  constexpr std::array<std::uint8_t, 5> kGranted{0x30, 0x03, 0x02, 0x01, 0x00};
  const auto status = std::ranges::search(response, kGranted);
  ASSERT_FALSE(status.empty());
  status.back() = 0x01;
  EXPECT_TRUE(ReadTimestampToken(response));
  status.back() = 0x02;
  EXPECT_FALSE(ReadTimestampToken(response));
}

TEST(TimestampTokenTest, RequiresTimestampContentTypeInEnvelopeAndAttributes) {
  auto response = ReadResponse();
  constexpr std::array<std::uint8_t, 13> kTstInfo{0x06, 0x0b, 0x2a, 0x86, 0x48,
                                                  0x86, 0xf7, 0x0d, 0x01, 0x09,
                                                  0x10, 0x01, 0x04};
  const auto envelope = std::ranges::search(response, kTstInfo);
  ASSERT_FALSE(envelope.empty());
  envelope.back() = 0x05;
  EXPECT_FALSE(ReadTimestampToken(response));
  envelope.back() = kTstInfo.back();
  const auto attribute = std::search(envelope.end(), response.end(),
                                     kTstInfo.begin(), kTstInfo.end());
  ASSERT_NE(attribute, response.end());
  *(attribute + kTstInfo.size() - 1) = 0x05;
  EXPECT_FALSE(ReadTimestampToken(response));
}

TEST(TimestampTokenTest, RequiresTheSignersDigestInTheDeclaredAlgorithms) {
  auto response = ReadResponse();
  constexpr std::array<std::uint8_t, 11> kSha256{
      0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01};
  const auto declared_digest = std::ranges::search(response, kSha256);
  ASSERT_FALSE(declared_digest.empty());
  declared_digest.back() = 0x02;
  EXPECT_FALSE(ReadTimestampToken(response));
}

TEST(TimestampTokenTest, RequiresAnX509SequenceInTheCertificateSet) {
  auto response = ReadResponse();
  const auto token = ReadTimestampToken(response);
  ASSERT_TRUE(token);
  ASSERT_FALSE(token->certificate_set_contents.empty());
  const auto offset = static_cast<std::size_t>(
      token->certificate_set_contents.data() - response.data());
  response.at(offset) = 0xa1;
  EXPECT_FALSE(ReadTimestampToken(response));
}

TEST(TimestampTokenTest, AcceptsOnlyNoncriticalTimestampExtensions) {
  auto response = ReadResponse();
  const auto token = ReadTimestampToken(response);
  ASSERT_TRUE(token);
  constexpr std::size_t kTsaFieldSize = 52;
  ASSERT_GE(token->tst_info_der.size(), kTsaFieldSize);
  const auto tsa = token->tst_info_der.last(kTsaFieldSize);
  ASSERT_EQ(tsa.front(), 0xa0);
  ASSERT_EQ(tsa[1], kTsaFieldSize - 2);
  const auto offset = static_cast<std::size_t>(tsa.data() - response.data());
  auto extension = std::span(response).subspan(offset, kTsaFieldSize);
  constexpr std::array<std::uint8_t, 12> kNoncritical{
      0xa1, 0x32, 0x30, 0x30, 0x06, 0x03, 0x2a, 0x03, 0x04, 0x04, 0x29, 0x04};
  std::ranges::copy(kNoncritical, extension.begin());
  extension[12] = 0x27;
  EXPECT_TRUE(ReadTimestampToken(response));
  constexpr std::array<std::uint8_t, 7> kCriticalValue{0x01, 0x01, 0xff, 0x04,
                                                       0x26, 0x04, 0x24};
  std::ranges::copy(kCriticalValue, extension.subspan(9).begin());
  EXPECT_FALSE(ReadTimestampToken(response));
}

TEST(TimestampTokenTest, ValidatesDerInsideTheEncapsulatedOctetString) {
  auto response = ReadResponse();
  const auto token = ReadTimestampToken(response);
  ASSERT_TRUE(token);
  ASSERT_GT(token->tst_info_der.size(), 3U);
  const auto offset =
      static_cast<std::size_t>(token->tst_info_der.data() - response.data());
  ASSERT_EQ(response.at(offset + 1), 0x81);
  response.at(offset + 1) = 0x80;
  EXPECT_FALSE(ReadTimestampToken(response));
  response.at(offset + 1) = 0x81;
  ++response.at(offset + 2);
  EXPECT_FALSE(ReadTimestampToken(response));
}

}
}
