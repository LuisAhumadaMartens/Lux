#include "umbra/drm/license_wrapping.h"

#include <cstdint>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace umbra::drm {
namespace {

std::vector<uint8_t> Bytes(const std::string& text) {
  return {text.begin(), text.end()};
}

TEST(LicenseHeadersTest, ParsesNameValueEntriesAndSkipsInvalidOnes) {
  const std::vector<std::string> entries = {"Authorization: Bearer token",
                                            "X-Empty:",
                                            "no colon here",
                                            ": missing name",
                                            "Bad Name: value",
                                            "X-Split: a\r\nInjected: b",
                                            "  X-Padded  :  spaced value  "};
  const auto headers = ParseLicenseHeaders(entries);
  ASSERT_EQ(headers.size(), 3U);
  EXPECT_EQ(headers[0].name, "Authorization");
  EXPECT_EQ(headers[0].value, "Bearer token");
  EXPECT_EQ(headers[1].name, "X-Empty");
  EXPECT_EQ(headers[1].value, "");
  EXPECT_EQ(headers[2].name, "X-Padded");
  EXPECT_EQ(headers[2].value, "spaced value");
}

TEST(LicenseBodyTest, EmptyTemplatePostsTheRawChallenge) {
  EXPECT_EQ(BuildLicenseBody("", Bytes("raw")), "raw");
}

TEST(LicenseBodyTest, SubstitutesBothEncodingsOfTheChallenge) {
  const std::vector<uint8_t> challenge = {0xfb, 0xff, 0xfe, 0x01};
  EXPECT_EQ(BuildLicenseBody("{\"c\":\"{challenge_base64}\"}", challenge),
            "{\"c\":\"+//+AQ==\"}");
  EXPECT_EQ(BuildLicenseBody("c={challenge_base64url}&d={challenge_base64url}",
                             challenge),
            "c=-__-AQ&d=-__-AQ");
}

TEST(LicenseBodyTest, ChallengeTextIsNotReinterpretedAsAToken) {
  EXPECT_EQ(
      BuildLicenseBody("[{challenge_base64}]", Bytes("{challenge_base64}")),
      "[e2NoYWxsZW5nZV9iYXNlNjR9]");
}

TEST(LicenseResponseTest, EmptyPathReturnsTheBodyUnchanged) {
  const auto license = UnwrapLicenseResponse("", Bytes("opaque"));
  ASSERT_TRUE(license.ok());
  EXPECT_EQ(*license, Bytes("opaque"));
}

TEST(LicenseResponseTest, ReadsNestedObjectsAndArrays) {
  const std::string json =
      R"( {"skip": [1, {"a": "x"}, null], "data": {"items":
         [{"license": "wrong"}, {"license": "bGljZW5zZQ=="}], "z": true}} )";
  const auto license =
      UnwrapLicenseResponse("data.items.1.license", Bytes(json));
  ASSERT_TRUE(license.ok());
  EXPECT_EQ(*license, Bytes("license"));
}

TEST(LicenseResponseTest, AcceptsUrlSafeBase64AndEscapedSlashes) {
  const auto license =
      UnwrapLicenseResponse("license", Bytes(R"({"license":"-__-AQ"})"));
  ASSERT_TRUE(license.ok());
  EXPECT_EQ(*license, (std::vector<uint8_t>{0xfb, 0xff, 0xfe, 0x01}));
  const auto escaped =
      UnwrapLicenseResponse("license", Bytes(R"({"license":"+\/\/+AQ=="})"));
  ASSERT_TRUE(escaped.ok());
  EXPECT_EQ(*escaped, (std::vector<uint8_t>{0xfb, 0xff, 0xfe, 0x01}));
}

TEST(LicenseResponseTest, ToleratesAByteOrderMark) {
  const auto license =
      UnwrapLicenseResponse("l", Bytes("\xef\xbb\xbf{\"l\":\"bGljZW5zZQ==\"}"));
  ASSERT_TRUE(license.ok());
  EXPECT_EQ(*license, Bytes("license"));
}

TEST(LicenseResponseTest, RejectsResponsesThatDoNotMatchThePath) {
  const std::vector<std::string> bodies = {
      "",
      "not json",
      R"({"other":"bGljZW5zZQ=="})",
      R"({"license":5})",
      R"({"license":"!!not base64!!"})",
      R"({"license":""})",
      R"({"license":"bGljZW5z)",
      R"({"license":"\ud800"})",
      R"([1,2])",
      R"({"a":{"b":"bGljZW5zZQ=="}})",
      R"({"license" "x"})",
  };
  for (const std::string& body : bodies) {
    const auto license = UnwrapLicenseResponse("license", Bytes(body));
    EXPECT_FALSE(license.ok()) << body;
  }
}

TEST(LicenseResponseTest, RejectsUnusablePathsAndRunawayNesting) {
  EXPECT_FALSE(UnwrapLicenseResponse("...", Bytes("{}")).ok());
  EXPECT_FALSE(
      UnwrapLicenseResponse("a.b.c.d.e.f.g.h.i.j.k.l.m.n.o.p.q", Bytes("{}"))
          .ok());
  std::string deep;
  for (int i = 0; i < 200; ++i) {
    deep += "[";
  }
  EXPECT_FALSE(UnwrapLicenseResponse("a", Bytes(deep)).ok());
  const std::string skipped =
      R"({"skip":)" + deep + R"(,"license":"bGljZW5zZQ=="})";
  EXPECT_FALSE(UnwrapLicenseResponse("license", Bytes(skipped)).ok());
}

TEST(LicenseResponseTest, ArrayIndexMustBeNumeric) {
  EXPECT_FALSE(UnwrapLicenseResponse("x", Bytes(R"(["bGljZW5zZQ=="])")).ok());
  EXPECT_FALSE(UnwrapLicenseResponse("5", Bytes(R"(["bGljZW5zZQ=="])")).ok());
  const auto license = UnwrapLicenseResponse("0", Bytes(R"(["bGljZW5zZQ=="])"));
  ASSERT_TRUE(license.ok());
  EXPECT_EQ(*license, Bytes("license"));
}

TEST(LicenseJsonTest, OnlyWholeDocumentsAreComplete) {
  EXPECT_TRUE(IsCompleteJson(Bytes(R"({"a":[1,"b",{"c":null}]})")));
  EXPECT_TRUE(IsCompleteJson(Bytes("\xef\xbb\xbf [true] \n")));
  EXPECT_FALSE(IsCompleteJson(Bytes(R"({"a":[1,"b")")));
  EXPECT_FALSE(IsCompleteJson(Bytes(R"({"a":1}})")));
  EXPECT_FALSE(IsCompleteJson(Bytes(R"({"a":1} {"b":2})")));
  EXPECT_FALSE(IsCompleteJson(Bytes("")));
}

TEST(LicenseJsonTest, LiteralsMustBeJsonLiterals) {
  EXPECT_TRUE(IsCompleteJson(
      Bytes(R"({"a":-1.5e+3,"b":true,"c":false,"d":null,"e":0})")));
  for (const std::string bad :
       {"bogus", "01", "1.", "-", "1e", "+1", "True", "nul", ".5"}) {
    EXPECT_FALSE(IsCompleteJson(Bytes(R"({"a":)" + bad + "}"))) << bad;
  }
}

TEST(LicenseJsonTest, ArraysAreFoundByPath) {
  EXPECT_TRUE(IsJsonArrayAt("keys", Bytes(R"({"keys": [1]})")));
  EXPECT_TRUE(IsJsonArrayAt("a.b", Bytes(R"({"a":{"b":[]}})")));
  EXPECT_FALSE(IsJsonArrayAt("keys", Bytes(R"({"keys":{"0":1}})")));
  EXPECT_FALSE(IsJsonArrayAt("keys", Bytes(R"({"other":[]})")));
  EXPECT_FALSE(IsJsonArrayAt("", Bytes("[]")));
}

}
}
