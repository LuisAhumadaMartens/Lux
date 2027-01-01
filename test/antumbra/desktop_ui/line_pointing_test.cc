#include "lux/desktop_ui/line_pointing.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

#include "lux/desktop_ui/input_translator.h"
#include "lux/desktop_ui/layout.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

constexpr std::int64_t kHalf = kLineGlideUs / 2;
constexpr double kNear = 1e-9;

LineSample At(double target, std::optional<double> pointer = std::nullopt) {
  return LineSample{.target = target,
                    .value = target,
                    .rate_per_us = 0,
                    .tolerance = 1e-3,
                    .fraction_per_unit = 1,
                    .pointer = pointer,
                    .held = false,
                    .still = false};
}

TEST(LineMotionTest, TheSoftPartGrowsOutOfTheDotThenFollowsThePointer) {
  LineMotion line;
  line.Update(At(0.4), 0);
  const LineDrawing start = line.Update(At(0.4, 0.8), 1000);
  ASSERT_TRUE(start.soft.has_value());
  EXPECT_NEAR(*start.soft, 0.4, kNear);
  EXPECT_NEAR(start.solid, 0.4, kNear);
  EXPECT_TRUE(line.Active());
  EXPECT_NEAR(*line.Update(At(0.4, 0.8), 1000 + kHalf).soft, 0.75, kNear);
  EXPECT_NEAR(*line.Update(At(0.4, 0.8), 1000 + kLineGlideUs).soft, 0.8, kNear);
  EXPECT_FALSE(line.Active());
  EXPECT_NEAR(*line.Update(At(0.4, 0.9), 1001 + kLineGlideUs).soft, 0.9, kNear);
  EXPECT_FALSE(line.Active());
}

TEST(LineMotionTest, PointingBehindKeepsTheDotAndEndsSolidAtThePointer) {
  LineMotion line;
  line.Update(At(0.6), 0);
  line.Update(At(0.6, 0.2), 0);
  const LineDrawing drawn = line.Update(At(0.6, 0.2), kLineGlideUs);
  EXPECT_NEAR(drawn.dot, 0.6, kNear);
  EXPECT_NEAR(drawn.solid, 0.2, kNear);
  EXPECT_NEAR(*drawn.soft, 0.2, kNear);
}

TEST(LineMotionTest, LeavingSlidesTheSoftPartBackIntoTheDot) {
  LineMotion line;
  line.Update(At(0.4), 0);
  line.Update(At(0.4, 0.8), 0);
  line.Update(At(0.4, 0.8), kLineGlideUs);
  EXPECT_NEAR(*line.Update(At(0.4), 200'000).soft, 0.8, kNear);
  EXPECT_NEAR(*line.Update(At(0.4), 200'000 + kHalf).soft, 0.45, kNear);
  EXPECT_FALSE(line.Update(At(0.4), 200'000 + kLineGlideUs).soft.has_value());
  EXPECT_FALSE(line.Active());
}

TEST(LineMotionTest, ASecondStepHalfwayStartsFromTheDrawnDot) {
  LineMotion line;
  line.Update(At(0.2), 0);
  EXPECT_NEAR(line.Update(At(0.6), 1000).dot, 0.2, kNear);
  const double middle = line.Update(At(0.6), 1000 + kHalf).dot;
  EXPECT_NEAR(middle, 0.55, kNear);
  EXPECT_NEAR(line.Update(At(0.8), 1000 + kHalf).dot, middle, kNear);
  EXPECT_NEAR(line.Update(At(0.8), 1000 + kHalf + kLineGlideUs).dot, 0.8,
              kNear);
  EXPECT_FALSE(line.Active());
}

TEST(LineMotionTest, PlaybackDoesNotGlideAndASkipWhilePlayingDoes) {
  LineMotion line;
  const auto playing = [&](std::int64_t now_us, double seconds) {
    return line.Update(LineSample{.target = seconds / 100,
                                  .value = seconds * 1e6,
                                  .rate_per_us = 1,
                                  .tolerance = kSeekJumpUs,
                                  .fraction_per_unit = 1e-8,
                                  .pointer = std::nullopt,
                                  .held = false,
                                  .still = false},
                       now_us);
  };
  playing(0, 10);
  EXPECT_NEAR(playing(16'000, 10.016).dot, 0.10016, kNear);
  EXPECT_FALSE(line.Active());
  EXPECT_NEAR(playing(32'000, 15.032).dot, 0.10032, kNear);
  EXPECT_TRUE(line.Active());
}

TEST(LineMotionTest, AHeldLineStaysUnderThePointerAfterLanding) {
  LineMotion line;
  line.Update(At(0.1), 0);
  LineSample held = At(0.5);
  held.held = true;
  EXPECT_NEAR(line.Update(held, 1000).dot, 0.1, kNear);
  EXPECT_NEAR(line.Update(held, 1000 + kLineGlideUs).dot, 0.5, kNear);
  held.target = held.value = 0.9;
  EXPECT_NEAR(line.Update(held, 2000 + kLineGlideUs).dot, 0.9, kNear);
  EXPECT_FALSE(line.Active());
  EXPECT_NEAR(line.Update(At(0.9), 3000 + kLineGlideUs).dot, 0.9, kNear);
}

TEST(LineMotionTest, MovingDuringTheLandingGlideFollowsTheHeldValueAtOnce) {
  LineMotion line;
  line.Update(At(0.1), 0);
  LineSample held = At(0.5);
  held.held = true;
  EXPECT_NEAR(line.Update(held, 1000).dot, 0.1, kNear);
  EXPECT_NEAR(line.Update(held, 1000 + kHalf).dot, 0.45, kNear);
  held.target = held.value = 0.7;
  EXPECT_NEAR(line.Update(held, 1001 + kHalf).dot, 0.7, kNear);
  EXPECT_FALSE(line.Active());
  held.target = held.value = 0.8;
  EXPECT_NEAR(line.Update(held, 1002 + kHalf).dot, 0.8, kNear);
}

TEST(LineMotionTest, AStillLineNeverGlides) {
  LineMotion line;
  line.Update(At(0.2), 0);
  LineSample still = At(0.7, 0.9);
  still.still = true;
  const LineDrawing drawn = line.Update(still, 1000);
  EXPECT_NEAR(drawn.dot, 0.7, kNear);
  EXPECT_NEAR(*drawn.soft, 0.9, kNear);
  EXPECT_FALSE(line.Active());
}

class DragEndTest : public ::testing::Test {
 protected:
  DragEndTest() {
    ControlLayout seek;
    seek.id = umbra::ui::ControlId::kSeekBar;
    seek.hit = Rect{100.0F, 300.0F, 200.0F, 40.0F};
    seek.track = Rect{100.0F, 318.0F, 200.0F, 4.0F};
    seek.slider = true;
    layout_.viewport = Size{640.0F, 360.0F};
    layout_.controls = {seek};
  }

  std::vector<umbra::ui::Input> Send(const SDL_Event& event) {
    return translator_.Translate(event, layout_, true);
  }

  void Press() {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.which = 1;
    event.button.x = 150.0F;
    event.button.y = 320.0F;
    Send(event);
    ASSERT_TRUE(translator_.Dragging());
  }

  static SDL_Event Motion(SDL_MouseID which, SDL_MouseButtonFlags held) {
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.which = which;
    event.motion.state = held;
    event.motion.x = 250.0F;
    event.motion.y = 320.0F;
    return event;
  }

  static bool EndsTheScrub(const std::vector<umbra::ui::Input>& inputs) {
    if (inputs.empty()) {
      return false;
    }
    const auto* intent = std::get_if<umbra::ui::Intent>(&inputs.front());
    return intent != nullptr &&
           std::holds_alternative<umbra::ui::ScrubEnd>(*intent);
  }

  Layout layout_;
  InputTranslator translator_;
};

TEST_F(DragEndTest, AMoveWithoutTheButtonEndsTheDragAndChangesNothing) {
  Press();
  const auto ended = Send(Motion(1, 0));
  EXPECT_TRUE(EndsTheScrub(ended));
  EXPECT_EQ(ended.size(), 1U);
  EXPECT_FALSE(translator_.Dragging());
}

TEST_F(DragEndTest, AHeldButtonOrAnotherPointerDoesNotEndTheDrag) {
  Press();
  EXPECT_FALSE(EndsTheScrub(Send(Motion(1, SDL_BUTTON_LMASK))));
  EXPECT_TRUE(Send(Motion(2, 0)).empty());
  EXPECT_TRUE(translator_.Dragging());
}

TEST_F(DragEndTest, ARightClickAndALostWindowEndTheDrag) {
  Press();
  SDL_Event right{};
  right.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
  right.button.button = SDL_BUTTON_RIGHT;
  right.button.which = 1;
  EXPECT_TRUE(EndsTheScrub(Send(right)));
  EXPECT_FALSE(translator_.Dragging());
  constexpr std::array kLost = {SDL_EVENT_WINDOW_FOCUS_LOST,
                                SDL_EVENT_WINDOW_HIDDEN,
                                SDL_EVENT_WINDOW_MINIMIZED};
  for (const SDL_EventType type : kLost) {
    Press();
    SDL_Event event{};
    event.type = type;
    EXPECT_TRUE(EndsTheScrub(Send(event))) << type;
    EXPECT_FALSE(translator_.Dragging()) << type;
  }
}

TEST_F(DragEndTest, VolumeKeepsTheLastLevelWhenAnInterruptionEndsTheDrag) {
  layout_.controls.front().id = umbra::ui::ControlId::kVolume;
  layout_.volume_available = true;
  constexpr std::array kLost = {
      SDL_EVENT_WINDOW_FOCUS_LOST, SDL_EVENT_WINDOW_HIDDEN,
      SDL_EVENT_WINDOW_MINIMIZED, SDL_EVENT_MOUSE_REMOVED};
  for (const SDL_EventType type : kLost) {
    Press();
    EXPECT_TRUE(Send(Motion(2, 0)).empty());
    EXPECT_TRUE(translator_.Dragging());
    SDL_Event event{};
    event.type = type;
    if (type == SDL_EVENT_MOUSE_REMOVED) {
      event.mdevice.which = 1;
    }
    const auto inputs = Send(event);
    for (const auto& input : inputs) {
      const auto* intent = std::get_if<umbra::ui::Intent>(&input);
      EXPECT_TRUE(intent == nullptr ||
                  !std::holds_alternative<umbra::ui::SetVolume>(*intent));
    }
    EXPECT_FALSE(translator_.Dragging()) << type;
  }
  for (const bool right_click : {false, true}) {
    Press();
    SDL_Event event = Motion(1, 0);
    if (right_click) {
      event = {};
      event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
      event.button.button = SDL_BUTTON_RIGHT;
      event.button.which = 1;
    }
    const auto inputs = Send(event);
    for (const auto& input : inputs) {
      const auto* intent = std::get_if<umbra::ui::Intent>(&input);
      EXPECT_TRUE(intent == nullptr ||
                  !std::holds_alternative<umbra::ui::SetVolume>(*intent));
    }
    EXPECT_FALSE(translator_.Dragging());
  }
}

}
}
