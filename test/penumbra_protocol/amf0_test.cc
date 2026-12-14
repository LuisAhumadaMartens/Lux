#include "penumbra/protocol/amf0.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"

namespace penumbra::protocol {
namespace {

std::vector<uint8_t> Encode(const Amf0Value& value) {
  std::vector<uint8_t> out;
  EXPECT_TRUE(WriteAmf0Value(value, out));
  return out;
}

TEST(Amf0Test, EncodesScalarsToTheDocumentedBytes) {
  EXPECT_EQ(Encode(Amf0Value::Number(1.0)),
            (std::vector<uint8_t>{0x00, 0x3F, 0xF0, 0, 0, 0, 0, 0, 0}));
  EXPECT_EQ(Encode(Amf0Value::Boolean(true)), (std::vector<uint8_t>{0x01, 1}));
  EXPECT_EQ(Encode(Amf0Value::String("abc")),
            (std::vector<uint8_t>{0x02, 0, 3, 'a', 'b', 'c'}));
  EXPECT_EQ(Encode(Amf0Value::Null()), (std::vector<uint8_t>{0x05}));
}

TEST(Amf0Test, EncodesObjectsWithTheEndMarker) {
  const Amf0Value object =
      Amf0Value::Object({{.name = "a", .value = Amf0Value::Number(2.0)}});
  EXPECT_EQ(Encode(object),
            (std::vector<uint8_t>{0x03, 0, 1, 'a', 0x00, 0x40, 0, 0, 0, 0, 0, 0,
                                  0, 0, 0, 0x09}));
}

TEST(Amf0Test, EncodesLongStringsWithAFourByteLength) {
  const std::string text(70000, 'x');
  const std::vector<uint8_t> out = Encode(Amf0Value::String(text));
  ASSERT_EQ(out.size(), 5 + text.size());
  EXPECT_EQ(out[0], 0x0C);
  EXPECT_EQ(out[3], 0x11);
  std::span<const uint8_t> view(out);
  const auto decoded = ReadAmf0Value(view);
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded->text, text);
  EXPECT_TRUE(view.empty());
}

TEST(Amf0Test, RoundTripsNestedValues) {
  const Amf0Value value = Amf0Value::Object(
      {{.name = "list",
        .value = Amf0Value::StrictArray({Amf0Value::String("av01"),
                                         Amf0Value::Number(-3.5),
                                         Amf0Value::Boolean(false)})},
       {.name = "inner",
        .value = Amf0Value::Object(
            {{.name = "code", .value = Amf0Value::String("ok")}})},
       {.name = "empty", .value = Amf0Value::Null()}});
  const std::vector<uint8_t> bytes = Encode(value);
  std::span<const uint8_t> view(bytes);
  const auto decoded = ReadAmf0Value(view);
  ASSERT_TRUE(decoded.has_value());
  EXPECT_TRUE(view.empty());
  ASSERT_EQ(decoded->properties.size(), 3U);
  const Amf0Value* list = decoded->Find("list");
  ASSERT_NE(list, nullptr);
  ASSERT_EQ(list->elements.size(), 3U);
  EXPECT_EQ(list->elements[0].text, "av01");
  EXPECT_DOUBLE_EQ(list->elements[1].number, -3.5);
  EXPECT_FALSE(list->elements[2].boolean);
  EXPECT_EQ(decoded->Find("inner")->FindString("code"), "ok");
  EXPECT_EQ(decoded->FindString("missing"), std::nullopt);
  EXPECT_EQ(decoded->FindString("list"), std::nullopt);
  EXPECT_EQ(decoded->Find("missing"), nullptr);
}

TEST(Amf0Test, ReadsEcmaArraysAndDates) {
  std::vector<uint8_t> bytes = {0x08, 0, 0, 0, 1, 0, 1, 'w', 0x00, 0x40,
                                0x59, 0, 0, 0, 0, 0, 0, 0,   0,    9};
  std::span<const uint8_t> view(bytes);
  auto array = ReadAmf0Value(view);
  ASSERT_TRUE(array.has_value());
  EXPECT_EQ(array->type, Amf0Value::Type::kEcmaArray);
  EXPECT_DOUBLE_EQ(array->Find("w")->number, 100.0);
  EXPECT_EQ(array->properties.size(), 1U);

  std::vector<uint8_t> date = {0x0B, 0x40, 0x59, 0, 0, 0, 0, 0, 0, 0, 0};
  std::span<const uint8_t> date_view(date);
  const auto parsed = ReadAmf0Value(date_view);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->type, Amf0Value::Type::kDate);
  EXPECT_DOUBLE_EQ(parsed->number, 100.0);
}

TEST(Amf0Test, ToleratesAnEcmaArrayWithoutAnEndMarker) {
  std::vector<uint8_t> bytes = {0x08, 0, 0, 0, 1, 0, 1, 'w', 0x05, 0, 0};
  std::span<const uint8_t> view(bytes);
  const auto array = ReadAmf0Value(view);
  ASSERT_TRUE(array.has_value());
  EXPECT_EQ(array->properties.size(), 1U);
}

TEST(Amf0Test, RejectsTruncatedAndUnknownInput) {
  for (const std::vector<uint8_t>& bytes : std::vector<std::vector<uint8_t>>{
           {},
           {0x00, 0x3F},
           {0x01},
           {0x02, 0x00, 0x05, 'a'},
           {0x0C, 0, 0, 0, 9, 'a'},
           {0x03, 0, 1, 'a'},
           {0x03, 0, 1, 'a', 0x00},
           {0x0A, 0, 0, 0, 5},
           {0x0B, 0, 0},
           {0x07, 0, 0},
           {0x09},
           {0x11},
       }) {
    std::span<const uint8_t> view(bytes);
    EXPECT_FALSE(ReadAmf0Value(view).has_value());
    EXPECT_EQ(view.size(), bytes.size());
  }
}

TEST(Amf0Test, RejectsExcessiveNesting) {
  std::vector<uint8_t> deep;
  for (int i = 0; i < 40; ++i) {
    deep.insert(deep.end(), {0x03, 0, 1, 'a'});
  }
  deep.push_back(0x05);
  std::span<const uint8_t> view(deep);
  EXPECT_FALSE(ReadAmf0Value(view).has_value());

  Amf0Value nested = Amf0Value::Null();
  for (int i = 0; i < 40; ++i) {
    nested = Amf0Value::Object({{.name = "a", .value = std::move(nested)}});
  }
  std::vector<uint8_t> out;
  EXPECT_FALSE(WriteAmf0Value(nested, out));
  EXPECT_TRUE(out.empty());
}

TEST(Amf0Test, BoundsStrictArrayCountsByTheRemainingInput) {
  const std::vector<uint8_t> bytes = {0x0A, 0xFF, 0xFF, 0xFF, 0xFF, 0x05};
  std::span<const uint8_t> view(bytes);
  EXPECT_FALSE(ReadAmf0Value(view).has_value());
}

TEST(Amf0Test, ReadsAValueSequence) {
  std::vector<uint8_t> bytes;
  WriteAmf0Value(Amf0Value::String("_result"), bytes);
  WriteAmf0Value(Amf0Value::Number(1.0), bytes);
  WriteAmf0Value(Amf0Value::Null(), bytes);
  bool complete = false;
  std::vector<Amf0Value> values = ReadAmf0Values(bytes, &complete);
  EXPECT_TRUE(complete);
  ASSERT_EQ(values.size(), 3U);
  EXPECT_EQ(values[0].text, "_result");

  bytes.push_back(0x02);
  values = ReadAmf0Values(bytes, &complete);
  EXPECT_FALSE(complete);
  EXPECT_EQ(values.size(), 3U);
  EXPECT_EQ(ReadAmf0Values(bytes).size(), 3U);
}

}
}
