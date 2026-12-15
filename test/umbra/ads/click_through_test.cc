#include "umbra/ads/click_through.h"

#include <string>
#include <string_view>
#include <vector>

#include "gtest/gtest.h"

namespace umbra::ads {
namespace {

TEST(ClickThroughTest, AcceptsAbsoluteWebUrls) {
  for (const std::string_view url :
       {"https://advertiser.example", "https://advertiser.example/",
        "http://advertiser.example/landing?utm=1&x=%5B1%5D#top",
        "HTTPS://Advertiser.Example:8443/path", "https://[2001:db8::1]/offer",
        "https://xn--bcher-kva.example/"}) {
    EXPECT_TRUE(IsOpenableClickThrough(url)) << url;
  }
}

TEST(ClickThroughTest, RejectsEverySchemeButHttpAndHttps) {
  for (const std::string_view url :
       {"file:///Applications/Calculator.app", "javascript:alert(1)",
        "data:text/html,<script>alert(1)</script>", "smb://host/share",
        "ms-msdt:/id", "tel:+10000000000", "mailto:a@advertiser.example",
        "x-apple.systempreferences:com.apple.preference", "ftp://host/file",
        "//advertiser.example/", "advertiser.example", "/landing",
        "https:", "https:/advertiser.example", "httpsx://advertiser.example"}) {
    EXPECT_FALSE(IsOpenableClickThrough(url)) << url;
  }
}

TEST(ClickThroughTest, RejectsUrlsWithoutAHostOrWithCredentials) {
  for (const std::string_view url :
       {"https://", "https:///path", "https://?query", "https://#fragment",
        "https://:443/", "https://user@advertiser.example/",
        "https://bank.example@attacker.example/",
        "https://user:secret@advertiser.example/"}) {
    EXPECT_FALSE(IsOpenableClickThrough(url)) << url;
  }
}

TEST(ClickThroughTest, RejectsControlCharactersSpacesAndBackslashes) {
  using std::string_view_literals::operator""sv;
  for (const std::string_view url :
       {"https://advertiser.example/a b"sv, " https://advertiser.example/"sv,
        "https://advertiser.example/\n"sv,
        "https://advertiser.example/\tpath"sv,
        "https://advertiser.example/\0path"sv,
        "https://advertiser.example/\x7f"sv,
        "https://attacker.example\\@advertiser.example/"sv,
        "https:\\\\advertiser.example"sv, ""sv}) {
    EXPECT_FALSE(IsOpenableClickThrough(url)) << url;
  }
}

TEST(ClickThroughTest, BoundsTheLength) {
  const std::string prefix = "https://advertiser.example/";
  EXPECT_TRUE(
      IsOpenableClickThrough(prefix + std::string(8192 - prefix.size(), 'a')));
  EXPECT_FALSE(
      IsOpenableClickThrough(prefix + std::string(8193 - prefix.size(), 'a')));
}

TEST(ClickThroughTest, SelectsTheLastDeclaredUrlOnlyWhenItCanBeOpened) {
  EXPECT_EQ(SelectClickThrough({}), "");
  EXPECT_EQ(SelectClickThrough({"https://wrapper.example/"}),
            "https://wrapper.example/");
  EXPECT_EQ(SelectClickThrough(
                {"https://wrapper.example/", "https://inline.example/"}),
            "https://inline.example/");
  EXPECT_EQ(
      SelectClickThrough({"https://wrapper.example/", "javascript:alert(1)"}),
      "");
}

}
}
