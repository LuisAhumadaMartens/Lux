#include "umbra/base/json.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>

#include "absl/status/status.h"
#include "gtest/gtest.h"

namespace umbra::base {
namespace {

JsonLimits Defaults() { return JsonLimits{}; }

std::string Canonical(const std::string& text) {
  auto parsed = ParseJson(text, Defaults());
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  auto output = SerializeCanonicalJson(*parsed);
  EXPECT_TRUE(output.ok()) << output.status();
  return output.ok() ? *output : std::string();
}

std::string Nested(size_t depth) {
  return std::string(depth, '[') + std::string(depth, ']');
}

TEST(JsonTest, ParsesEveryValueKind) {
  auto parsed = ParseJson(
      R"({"a":null,"b":true,"c":false,"d":12,"e":"x","f":[1,2],"g":{}})",
      Defaults());
  ASSERT_TRUE(parsed.ok());
  EXPECT_TRUE(std::holds_alternative<std::nullptr_t>(parsed->Find("a")->value));
  EXPECT_TRUE(std::get<bool>(parsed->Find("b")->value));
  EXPECT_FALSE(std::get<bool>(parsed->Find("c")->value));
  EXPECT_EQ(std::get<JsonNumber>(parsed->Find("d")->value).AsInt64(), 12);
  EXPECT_EQ(std::get<std::string>(parsed->Find("e")->value), "x");
  EXPECT_EQ(std::get<JsonValue::Array>(parsed->Find("f")->value).size(), 2U);
  EXPECT_EQ(parsed->Find("missing"), nullptr);
}

TEST(JsonTest, ReadsNumbersAsDoubles) {
  EXPECT_EQ(JsonNumber::FromLiteral("0.25")->AsDouble(), 0.25);
  EXPECT_EQ(JsonNumber::FromLiteral("-3")->AsDouble(), -3.0);
  EXPECT_EQ(JsonNumber::FromLiteral("1e2")->AsDouble(), 100.0);
  EXPECT_EQ(JsonNumber::FromLiteral("1e999")->AsDouble(), std::nullopt);
}

TEST(JsonTest, RejectsMalformedDocuments) {
  for (const char* text :
       {"", "{", "[1,]", R"({"a":1,})", R"({"a" 1})", "01", "1.", "-", "1e",
        R"("abc)", R"("\x")", R"("\ud800")", R"("\udc00")", "nul", "[1] 2",
        R"({"a":1,"a":2})", "\"a\tb\"", "'a'", "\xef\xbb\xbf{}"}) {
    EXPECT_FALSE(ParseJson(text, Defaults()).ok()) << text;
  }
}

TEST(JsonTest, RejectsInvalidUtf8) {
  EXPECT_FALSE(ParseJson("\"\xc3\x28\"", Defaults()).ok());
  EXPECT_FALSE(ParseJson("\"\xc0\xaf\"", Defaults()).ok());
  EXPECT_FALSE(ParseJson("\"\xed\xa0\x80\"", Defaults()).ok());
  EXPECT_TRUE(ParseJson("\"\xc3\xa9\xf0\x9f\x98\x80\"", Defaults()).ok());
  EXPECT_TRUE(IsValidUtf8("caf\xc3\xa9"));
  EXPECT_FALSE(IsValidUtf8("\xf5\x80\x80\x80"));
}

TEST(JsonTest, NestingLimitAcceptsTheLimitAndRejectsOnePast) {
  EXPECT_TRUE(ParseJson(Nested(32), Defaults()).ok());
  auto past = ParseJson(Nested(33), Defaults());
  ASSERT_FALSE(past.ok());
  EXPECT_EQ(past.status().code(), absl::StatusCode::kResourceExhausted);
}

TEST(JsonTest, EntryLimitAcceptsTheLimitAndRejectsOnePast) {
  const JsonLimits limits{.max_nesting = 32, .max_entries = 8};
  std::string array = "[0";
  std::string object = "{\"k0\":0";
  for (int index = 1; index < 8; ++index) {
    array += ",0";
    object += ",\"k" + std::to_string(index) + "\":0";
  }
  EXPECT_TRUE(ParseJson(array + "]", limits).ok());
  EXPECT_TRUE(ParseJson(object + "}", limits).ok());
  EXPECT_EQ(ParseJson(array + ",0]", limits).status().code(),
            absl::StatusCode::kResourceExhausted);
  EXPECT_EQ(ParseJson(object + ",\"k8\":0}", limits).status().code(),
            absl::StatusCode::kResourceExhausted);
}

TEST(JsonNumberTest, ReadsIntegerLiterals) {
  const auto read = [](const char* text) {
    return JsonNumber::FromLiteral(text)->AsInt64();
  };
  EXPECT_EQ(read("0"), 0);
  EXPECT_EQ(read("-0"), 0);
  EXPECT_EQ(read("30"), 30);
  EXPECT_EQ(read("-30"), -30);
  EXPECT_EQ(read("9223372036854775807"), INT64_MAX);
  EXPECT_EQ(read("-9223372036854775808"), INT64_MIN);
  EXPECT_FALSE(read("9223372036854775808").has_value());
  EXPECT_FALSE(read("-9223372036854775809").has_value());
  EXPECT_FALSE(read("30.0").has_value());
  EXPECT_FALSE(read("3e1").has_value());
  EXPECT_FALSE(read("1.5").has_value());
}

struct NumberCase {
  const char* literal;
  const char* canonical;
};

TEST(JsonNumberTest, CanonicalSpellingFollowsRfc8785) {
  for (const NumberCase& test : {
           NumberCase{.literal = "0", .canonical = "0"},
           NumberCase{.literal = "-0", .canonical = "0"},
           NumberCase{.literal = "0.0", .canonical = "0"},
           NumberCase{.literal = "1.0", .canonical = "1"},
           NumberCase{.literal = "2.50", .canonical = "2.5"},
           NumberCase{.literal = "0.662", .canonical = "0.662"},
           NumberCase{.literal = "249.8", .canonical = "249.8"},
           NumberCase{.literal = "1e2", .canonical = "100"},
           NumberCase{.literal = "1E+2", .canonical = "100"},
           NumberCase{.literal = "-1.5e3", .canonical = "-1500"},
           NumberCase{.literal = "0.000001", .canonical = "0.000001"},
           NumberCase{.literal = "0.0000001", .canonical = "1e-7"},
           NumberCase{.literal = "1e-7", .canonical = "1e-7"},
           NumberCase{.literal = "123e-9", .canonical = "1.23e-7"},
           NumberCase{.literal = "100000000000000000000",
                      .canonical = "100000000000000000000"},
           NumberCase{.literal = "1e21", .canonical = "1e+21"},
           NumberCase{.literal = "1.5e30", .canonical = "1.5e+30"},
           NumberCase{.literal = "123456789012345",
                      .canonical = "123456789012345"},
           NumberCase{.literal = "9007199254740993",
                      .canonical = "9007199254740992"},
           NumberCase{.literal = "1000000000000000128",
                      .canonical = "1000000000000000100"},
           NumberCase{.literal = "1.7976931348623157e308",
                      .canonical = "1.7976931348623157e+308"},
           NumberCase{.literal = "-4.9406564584124654e-324",
                      .canonical = "-5e-324"},
           NumberCase{.literal = "0.123456789012345",
                      .canonical = "0.123456789012345"},
       }) {
    auto canonical = JsonNumber::FromLiteral(test.literal)->Canonical();
    ASSERT_TRUE(canonical.ok()) << test.literal;
    EXPECT_EQ(*canonical, test.canonical) << test.literal;
  }
}

TEST(JsonNumberTest, RefusesNumbersOutsideTheBinary64Range) {
  EXPECT_FALSE(JsonNumber::FromLiteral("1e400")->Canonical().ok());
  EXPECT_EQ(Canonical("-1e-400"), "0");
  EXPECT_FALSE(JsonNumber::FromLiteral("1e99999999999")->Canonical().ok());
}

TEST(JsonCanonicalTest, SortsMembersAndNormalisesNumbers) {
  EXPECT_EQ(Canonical(R"({ "b": 2.0, "a": [ 1e0, 0.50 ], "c": null })"),
            R"({"a":[1,0.5],"b":2,"c":null})");
}

TEST(JsonCanonicalTest, MatchesTheRfcSample) {
  EXPECT_EQ(
      Canonical(
          R"({"numbers":[333333333.33333329,1E30,4.50,2e-3,0.000000000000000000000000001],)"
          R"("string":"\u20ac$\u000F\u000aA'\u0042\u0022\u005c\\\"\/",)"
          R"("literals":[null,true,false]})"),
      "{\"literals\":[null,true,false],\"numbers\":[333333333.3333333,1e+30,4."
      "5,0.002,1e-27],"
      "\"string\":\"\xe2\x82\xac$\\u000f\\nA'B\\\"\\\\\\\\\\\"/\"}");
}

TEST(JsonCanonicalTest, OrdersKeysByUtf16CodeUnits) {
  EXPECT_EQ(Canonical("{\"\\ufb33\":1,\"\\ud83d\\ude00\":2,\"a\":3}"),
            "{\"a\":3,\"\xf0\x9f\x98\x80\":2,\"\xef\xac\xb3\":1}");
}

TEST(JsonCanonicalTest, EscapesControlCharactersByTheirShortestForm) {
  EXPECT_EQ(Canonical("\"\\u0001\\b\\t\\n\\f\\r\\u007f\""),
            "\"\\u0001\\b\\t\\n\\f\\r\x7f\"");
}

TEST(JsonCanonicalTest, SerialisingTwiceGivesTheSameText) {
  const std::string once = Canonical(R"({"z":[3,2,{"y":1,"x":0.10}],"a":"é"})");
  EXPECT_EQ(Canonical(once), once);
}

TEST(JsonCanonicalTest, ReportsANumberItCannotSpell) {
  auto parsed = ParseJson("[1e999]", Defaults());
  ASSERT_TRUE(parsed.ok());
  EXPECT_FALSE(SerializeCanonicalJson(*parsed).ok());
}

}
}
