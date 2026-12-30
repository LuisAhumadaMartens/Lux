#include "umbra/text/caption_avoidance.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/base/json.h"
#include "umbra/text/caption_layout.h"

namespace umbra::text {
namespace {

constexpr CaptionRect kSafe{.x = 0, .y = 0, .width = 100, .height = 100};
constexpr CaptionRect kHome{.x = 40, .y = 40, .width = 20, .height = 20};
constexpr std::array kBadge{
    CaptionRect{.x = 45, .y = 45, .width = 10, .height = 10}};

float Number(const base::JsonValue& value) {
  const auto* number = std::get_if<base::JsonNumber>(&value.value);
  EXPECT_NE(number, nullptr);
  if (number == nullptr) {
    return 0;
  }
  return static_cast<float>(number->AsDouble().value_or(0));
}

CaptionRect Rect(const base::JsonValue& value) {
  const auto* parts = std::get_if<base::JsonValue::Array>(&value.value);
  EXPECT_NE(parts, nullptr);
  if (parts == nullptr || parts->size() != 4) {
    ADD_FAILURE() << "a rectangle has four numbers";
    return {};
  }
  return {.x = Number((*parts)[0]),
          .y = Number((*parts)[1]),
          .width = Number((*parts)[2]),
          .height = Number((*parts)[3])};
}

TEST(CaptionAvoidanceTest, SharedPlacementCases) {
  std::ifstream file(LUX_CAPTION_PLACEMENT_CASES, std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(file), {}};
  const auto document = base::ParseJson(text, {});
  ASSERT_TRUE(document.ok()) << document.status();
  const auto* cases = document->Find("cases");
  ASSERT_NE(cases, nullptr);
  const auto* list = std::get_if<base::JsonValue::Array>(&cases->value);
  ASSERT_NE(list, nullptr);
  ASSERT_FALSE(list->empty());
  for (const auto& entry : *list) {
    const auto* name = entry.Find("name");
    const auto* home = entry.Find("home");
    const auto* safe = entry.Find("safe");
    const auto* occupied = entry.Find("occupied");
    const auto* expected = entry.Find("expected");
    ASSERT_TRUE(name && home && safe && occupied && expected);
    SCOPED_TRACE(std::get<std::string>(name->value));
    std::vector<CaptionRect> obstacles;
    for (const auto& obstacle :
         std::get<base::JsonValue::Array>(occupied->value)) {
      obstacles.push_back(Rect(obstacle));
    }
    const auto& point = std::get<base::JsonValue::Array>(expected->value);
    ASSERT_EQ(point.size(), 2U);
    CaptionRect placed = Rect(*home);
    placed.x = Number(point[0]);
    placed.y = Number(point[1]);
    EXPECT_EQ(AvoidCaptionUi(Rect(*home), Rect(*safe), obstacles), placed);
  }
}

TEST(CaptionAvoidanceTest, FindsClosestFeasiblePointInSmallViewports) {
  constexpr CaptionRect safe{.x = 1, .y = 2, .width = 8, .height = 9};
  constexpr CaptionRect home{.x = 4, .y = 6, .width = 3, .height = 2};
  for (int i = 0; i < 11; ++i) {
    for (int j = 0; j < 11; ++j) {
      const std::array obstacles{
          CaptionRect{
              .x = static_cast<float>(i), .y = 4, .width = 3, .height = 4},
          CaptionRect{
              .x = 3, .y = static_cast<float>(j), .width = 5, .height = 3}};
      auto best = home;
      auto score = std::tuple(std::numeric_limits<int>::max(), 0, 0);
      for (int y = 2; y <= 9; ++y) {
        for (int x = 1; x <= 6; ++x) {
          const auto left = static_cast<float>(x);
          const auto top = static_cast<float>(y);
          if (std::ranges::any_of(obstacles, [&](CaptionRect r) {
                return left < r.x + r.width && left + home.width > r.x &&
                       top < r.y + r.height && top + home.height > r.y;
              })) {
            continue;
          }
          const int dx = x - 4;
          const int dy = y - 6;
          const auto candidate = std::tuple((dx * dx) + (dy * dy), y, x);
          if (candidate < score) {
            score = candidate;
            best.x = left;
            best.y = top;
          }
        }
      }
      EXPECT_EQ(AvoidCaptionUi(home, safe, obstacles), best);
    }
  }
}

TEST(CaptionMotionTest, InterruptedReturnRestartsHoldAndRetargetsContinuously) {
  CaptionMotion motion;
  EXPECT_EQ(motion.Update(kHome, kSafe, {}, 0, false), kHome);
  EXPECT_EQ(motion.Update(kHome, kSafe, kBadge, 10, false), kHome);
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, kBadge, 77.5, false).y, 26.875F);
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, {}, 145, false).y, 25);
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, kBadge, 205, false).y, 25);
  EXPECT_FALSE(motion.Active(205));
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, {}, 210, false).y, 25);
  EXPECT_TRUE(motion.Active(309));
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, {}, 310, false).y, 25);
  const auto returning = motion.Update(kHome, kSafe, {}, 350, false);
  EXPECT_GT(returning.y, 25);
  EXPECT_LT(returning.y, kHome.y);
  EXPECT_EQ(motion.Update(kHome, kSafe, kBadge, 350, false), returning);
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, kBadge, 485, false).y, 25);
  EXPECT_FALSE(motion.Active(485));
}

TEST(CaptionMotionTest, AnyMoveThatNoCollisionForcesWaitsForTheHold) {
  constexpr CaptionRect menu{.x = 30, .y = 20, .width = 40, .height = 35};
  constexpr CaptionRect beside{.x = 10, .y = 35, .width = 20, .height = 20};
  constexpr CaptionRect above{.x = 40, .y = 35, .width = 20, .height = 20};
  std::array bar{CaptionRect{.x = 0, .y = 55, .width = 100, .height = 45}};
  const std::array both{bar[0], menu};
  CaptionMotion motion;
  EXPECT_EQ(motion.Update(kHome, kSafe, both, 0, false), beside);
  EXPECT_EQ(motion.Update(kHome, kSafe, bar, 10, false), beside);
  EXPECT_TRUE(motion.Active(10));
  EXPECT_EQ(motion.Update(kHome, kSafe, both, 60, false), beside);
  EXPECT_FALSE(motion.Active(60));
  EXPECT_EQ(motion.Update(kHome, kSafe, bar, 70, false), beside);
  EXPECT_EQ(motion.Update(kHome, kSafe, bar, 169, false), beside);
  EXPECT_EQ(motion.Target(kHome, kSafe), beside);
  EXPECT_EQ(motion.Update(kHome, kSafe, bar, 170, false), beside);
  EXPECT_EQ(motion.Target(kHome, kSafe), above);
  bar[0].y = 58;
  motion.Update(kHome, kSafe, bar, 180, false);
  EXPECT_FLOAT_EQ(motion.Target(kHome, kSafe).y, 38);
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, bar, 315, false).y, 38);
  EXPECT_FALSE(motion.Active(315));
  bar[0].y = 60;
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, bar, 410, false).y, 38);
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, bar, 509, false).y, 38);
  motion.Update(kHome, kSafe, bar, 510, false);
  EXPECT_EQ(motion.Target(kHome, kSafe), kHome);
  EXPECT_EQ(motion.Update(kHome, kSafe, bar, 645, false), kHome);
}

TEST(CaptionMotionTest, DeadZoneHoldsOnlyWhileTheOldTargetIsClear) {
  CaptionMotion motion;
  std::array obstacles{
      CaptionRect{.x = 0, .y = 48, .width = 100, .height = 52}};
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, obstacles, 0, true).y, 28);
  obstacles[0].y += 0.75F;
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, obstacles, 10, true).y, 28);
  obstacles[0].y -= 1;
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, obstacles, 20, true).y, 27.75F);
  EXPECT_FALSE(motion.Active(20));
  EXPECT_FLOAT_EQ(motion.Update(kHome, kSafe, {}, 30, true).y, 27.75F);
  EXPECT_EQ(motion.Update(kHome, kSafe, {}, 130, true), kHome);
}

}
}
