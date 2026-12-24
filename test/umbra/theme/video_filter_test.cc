#include "penumbra/interface/video_filter.h"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>

#include "gtest/gtest.h"
#include "penumbra/interface/port_types.h"
#include "umbra/base/json.h"

namespace umbra::theme {
namespace {

double Number(const base::JsonValue& value) {
  const auto* number = std::get_if<base::JsonNumber>(&value.value);
  EXPECT_NE(number, nullptr);
  return number == nullptr ? 0.0 : number->AsDouble().value_or(0.0);
}

const base::JsonValue& Field(const base::JsonValue& value,
                             std::string_view key) {
  static const base::JsonValue kMissing;
  const base::JsonValue* found = value.Find(key);
  EXPECT_NE(found, nullptr) << key;
  return found == nullptr ? kMissing : *found;
}

const base::JsonValue::Array& Items(const base::JsonValue& value) {
  static const base::JsonValue::Array kMissing;
  const auto* array = std::get_if<base::JsonValue::Array>(&value.value);
  EXPECT_NE(array, nullptr);
  return array == nullptr ? kMissing : *array;
}

penumbra::VideoFilterKind Kind(const base::JsonValue& value) {
  using enum penumbra::VideoFilterKind;
  static const std::map<std::string, penumbra::VideoFilterKind> kKinds = {
      {"brightness", kBrightness},
      {"contrast", kContrast},
      {"saturate", kSaturate},
      {"tint", kTint},
      {"opacity", kOpacity},
      {"vignette", kVignette},
      {"noise", kNoise}};
  return kKinds.at(std::get<std::string>(value.value));
}

uint8_t Channel(const base::JsonValue& value) {
  return static_cast<uint8_t>(Number(value));
}

penumbra::VideoFilterStack Stack(const base::JsonValue& value) {
  penumbra::VideoFilterStack stack;
  for (const base::JsonValue& item : Items(value)) {
    penumbra::VideoFilterOperation& operation =
        stack.operations.at(stack.operation_count++);
    operation.kind = Kind(Field(item, "op"));
    operation.amount = static_cast<float>(Number(Field(item, "amount")));
    if (const base::JsonValue* colour = item.Find("color")) {
      const base::JsonValue::Array& parts = Items(*colour);
      operation.colour = {.red = Channel(parts.at(0)),
                          .green = Channel(parts.at(1)),
                          .blue = Channel(parts.at(2)),
                          .alpha = Channel(parts.at(3))};
    }
  }
  return stack;
}

TEST(VideoFilterTest, MatchesEverySharedVector) {
  const std::ifstream file(LUX_FILTER_VECTORS);
  std::stringstream text;
  text << file.rdbuf();
  const auto parsed = base::ParseJson(text.str(), base::JsonLimits{});
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  const double tolerance = Number(Field(*parsed, "tolerance"));
  ASSERT_FALSE(Items(Field(*parsed, "cases")).empty());
  for (const base::JsonValue& item : Items(Field(*parsed, "cases"))) {
    SCOPED_TRACE(std::get<std::string>(Field(item, "name").value));
    const base::JsonValue::Array& input = Items(Field(item, "input"));
    const base::JsonValue::Array& position = Items(Field(item, "position"));
    const base::JsonValue::Array& size = Items(Field(item, "size"));
    const base::JsonValue::Array& expected = Items(Field(item, "expected"));
    const auto unit = [](const base::JsonValue& value) {
      return static_cast<float>(Number(value) / 255.0);
    };
    const auto whole = [](const base::JsonValue& value) {
      return static_cast<uint32_t>(Number(value));
    };
    const penumbra::VideoFilterPixel result =
        penumbra::ApplyVideoFilter(Stack(Field(item, "stack")),
                                   {.red = unit(input.at(0)),
                                    .green = unit(input.at(1)),
                                    .blue = unit(input.at(2)),
                                    .alpha = unit(input.at(3))},
                                   {.x = whole(position.at(0)),
                                    .y = whole(position.at(1)),
                                    .width = whole(size.at(0)),
                                    .height = whole(size.at(1))});
    EXPECT_NEAR(result.red * 255.0F, Number(expected.at(0)), tolerance);
    EXPECT_NEAR(result.green * 255.0F, Number(expected.at(1)), tolerance);
    EXPECT_NEAR(result.blue * 255.0F, Number(expected.at(2)), tolerance);
    EXPECT_NEAR(result.alpha * 255.0F, Number(expected.at(3)), tolerance);
  }
}

TEST(VideoFilterTest, NeverReadsPastTheFixedOperationList) {
  penumbra::VideoFilterStack stack;
  stack.operation_count = 200;
  const penumbra::VideoFilterPixel result = penumbra::ApplyVideoFilter(
      stack, {.red = 0.25F, .green = 0.5F, .blue = 0.75F, .alpha = 1.0F}, {});
  EXPECT_FLOAT_EQ(result.red, 0.25F);
  EXPECT_FLOAT_EQ(result.blue, 0.75F);
}

}
}
