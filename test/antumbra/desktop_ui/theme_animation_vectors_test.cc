#include "theme_animation_vectors.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "absl/status/statusor.h"
#include "lux/desktop_ui/theme_animator.h"
#include "umbra/base/json.h"
#include "umbra/theme/animation.h"
#include "umbra/theme/section_decode.h"
#include "umbra/ui/animation.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

using umbra::base::JsonValue;
using umbra::theme::AnimationMap;
using umbra::theme::AnimationProperty;
using umbra::theme::ResolvedAnimation;
using umbra::theme::ResolvedTrack;

constexpr std::int64_t kMicrosPerMilli = 1000;

double Number(const JsonValue& value) {
  return std::get<umbra::base::JsonNumber>(value.value).AsDouble().value();
}

double Number(const JsonValue& object, std::string_view key) {
  return Number(*object.Find(key));
}

const std::string& Text(const JsonValue& object, std::string_view key) {
  return std::get<std::string>(object.Find(key)->value);
}

bool Flag(const JsonValue& object, std::string_view key) {
  return std::get<bool>(object.Find(key)->value);
}

const JsonValue::Array& Items(const JsonValue& object, std::string_view key) {
  return std::get<JsonValue::Array>(object.Find(key)->value);
}

class ThemeAnimationVectorsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    absl::StatusOr<testing::AnimationVectors> read =
        testing::ReadAnimationVectors();
    ASSERT_TRUE(read.ok()) << read.status();
    vectors_ = *std::move(read);
    absl::StatusOr<AnimationMap> full =
        umbra::theme::DecodeAnimationsSection(vectors_.full_section);
    ASSERT_TRUE(full.ok()) << full.status();
    full_ = *std::move(full);
    absl::StatusOr<AnimationMap> reduced =
        umbra::theme::DecodeAnimationsSection(vectors_.reduced_section);
    ASSERT_TRUE(reduced.ok()) << reduced.status();
    reduced_ = *std::move(reduced);
  }

  testing::AnimationVectors vectors_;
  AnimationMap full_;
  AnimationMap reduced_;
};

TEST_F(ThemeAnimationVectorsTest, TheSamplerMatchesEveryReferenceValue) {
  const double tolerance = Number(vectors_.document, "tolerance");
  for (const JsonValue& sample : Items(vectors_.document, "samples")) {
    const std::string& slot = Text(sample, "slot");
    const auto index = static_cast<std::size_t>(Number(sample, "index"));
    const auto elapsed_ms =
        static_cast<std::int64_t>(Number(sample, "elapsed_ms"));
    const bool backwards = Flag(sample, "backwards");
    const AnimationMap& animations =
        Text(sample, "context") == "full" ? full_ : reduced_;
    const ResolvedAnimation& animation = animations.at(slot);
    const ResolvedTrack& track =
        animation.tracks.at(static_cast<std::size_t>(Number(sample, "track")));
    SCOPED_TRACE(Text(sample, "context") + " " + slot + " " +
                 Text(sample, "property") + " item " + std::to_string(index) +
                 " at " + std::to_string(elapsed_ms) + " ms" +
                 (backwards ? " backwards" : ""));
    EXPECT_EQ(umbra::theme::PropertyName(track.property),
              Text(sample, "property"));

    const double position =
        TrackPosition(animation, track.stagger_ms, index,
                      elapsed_ms * kMicrosPerMilli, backwards);
    EXPECT_NEAR(position, Number(sample, "position"), tolerance);
    const TrackValue value = SampleTrack(track, position);
    if (sample.Find("from") != nullptr) {
      EXPECT_EQ(value.from, Text(sample, "from"));
      EXPECT_EQ(value.to, Text(sample, "to"));
      EXPECT_NEAR(value.mix, Number(sample, "mix"), tolerance);
    } else if (sample.Find("colour") != nullptr) {
      const JsonValue::Array& colour = Items(sample, "colour");
      EXPECT_NEAR(value.colour.red, Number(colour.at(0)), tolerance);
      EXPECT_NEAR(value.colour.green, Number(colour.at(1)), tolerance);
      EXPECT_NEAR(value.colour.blue, Number(colour.at(2)), tolerance);
      EXPECT_NEAR(value.colour.alpha, Number(colour.at(3)), tolerance);
    } else {
      const JsonValue::Array& numbers = Items(sample, "numbers");
      EXPECT_NEAR(value.numbers[0], Number(numbers.at(0)), tolerance);
      EXPECT_NEAR(value.numbers[1], Number(numbers.at(1)), tolerance);
    }
  }
}

TEST_F(ThemeAnimationVectorsTest, CoversEverySlotAndPrimitive) {
  std::set<std::string> slots;
  std::set<std::string> properties;
  for (const JsonValue& sample : Items(vectors_.document, "samples")) {
    slots.insert(Text(sample, "slot"));
    properties.insert(Text(sample, "property"));
  }
  for (std::size_t index = 0; index < umbra::ui::kAnimationSlotCount; ++index) {
    const std::string slot(umbra::ui::AnimationSlotName(
        static_cast<umbra::ui::AnimationSlot>(index)));
    EXPECT_TRUE(slots.contains(slot)) << slot;
    EXPECT_TRUE(full_.contains(slot)) << slot;
  }
  for (int index = 0; index <= static_cast<int>(AnimationProperty::kStopOffset);
       ++index) {
    const std::string property(
        umbra::theme::PropertyName(static_cast<AnimationProperty>(index)));
    EXPECT_TRUE(properties.contains(property)) << property;
  }
}

}
}
