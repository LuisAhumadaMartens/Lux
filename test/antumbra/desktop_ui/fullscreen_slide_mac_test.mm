#include "lux/desktop_ui/fullscreen_slide_mac.h"
#include "lux/desktop_ui/input_translator.h"

#import <AppKit/AppKit.h>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

@interface LuxSlideEvent : NSEvent
@property(nonatomic, weak) NSWindow* targetWindow;
@property(nonatomic) NSEventType eventType;
@property(nonatomic) NSPoint point;
@property(nonatomic) NSTimeInterval time;
@property(nonatomic) CGFloat dx;
@property(nonatomic) CGFloat dy;
@property(nonatomic) NSEventPhase eventPhase;
@property(nonatomic) NSEventPhase eventMomentum;
@property(nonatomic) BOOL inverted;
@property(nonatomic) NSEventModifierFlags modifiers;
@end

@implementation LuxSlideEvent
- (NSWindow*)window {
  return self.targetWindow;
}
- (NSEventType)type {
  return self.eventType;
}
- (NSPoint)locationInWindow {
  return self.point;
}
- (NSTimeInterval)timestamp {
  return self.time;
}
- (CGFloat)scrollingDeltaX {
  return self.dx;
}
- (CGFloat)scrollingDeltaY {
  return self.dy;
}
- (BOOL)hasPreciseScrollingDeltas {
  return YES;
}
- (BOOL)isDirectionInvertedFromDevice {
  return self.inverted;
}
- (NSEventPhase)phase {
  return self.eventPhase;
}
- (NSEventPhase)momentumPhase {
  return self.eventMomentum;
}
- (NSEventModifierFlags)modifierFlags {
  return self.modifiers;
}
@end

namespace lux::desktop_ui {
namespace {

class FullscreenSlideMacTest : public testing::Test {
 protected:
  void SetUp() override {
    [NSApplication sharedApplication];
    window_ = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 640, 480)
                                          styleMask:NSWindowStyleMaskBorderless
                                            backing:NSBackingStoreBuffered
                                              defer:NO];
    slide_ = CreateFullscreenSlideMacForTesting(
        window_,
        [this](Point point, bool fullscreen) {
          return allowed_ && fullscreen == fullscreen_ && point.y >= 24 && point.y <= 456;
        },
        [this](const TouchWheel& wheel) {
          wheels_.push_back(wheel);
          return take_wheel_ && (wheel.finger || wheel.momentum || wheel.lift);
        },
        [this](Point point, Uint64, TouchButton button) { buttons_.emplace_back(point, button); });
  }

  bool Send(NSEventType type, double time, NSPoint point, double dy = 0, double dx = 0,
            NSEventPhase momentum = NSEventPhaseNone, NSEventPhase phase = NSEventPhaseNone) {
    LuxSlideEvent* const event = [[LuxSlideEvent alloc] init];
    event.targetWindow = window_;
    event.eventType = type;
    event.point = point;
    event.time = time;
    event.dx = dx;
    event.dy = dy;
    event.eventMomentum = momentum;
    event.eventPhase = phase;
    event.inverted = inverted_;
    event.modifiers = modifiers_;
    return HandleFullscreenSlideMacForTesting(*slide_, event);
  }

  bool MoveCursor(double time, NSPoint point) { return Send(NSEventTypeMouseMoved, time, point); }

  bool Scroll(double time, double dy, double dx = 0, NSEventPhase momentum = NSEventPhaseNone,
              NSEventPhase phase = NSEventPhaseNone) {
    return Send(NSEventTypeScrollWheel, time, NSMakePoint(300, 240), dy, dx, momentum, phase);
  }

  NSWindow* __strong window_;
  std::unique_ptr<FullscreenSlideMac> slide_;
  bool allowed_ = true;
  bool fullscreen_ = false;
  bool inverted_ = false;
  NSEventModifierFlags modifiers_ = 0;
  bool take_wheel_ = false;
  std::vector<TouchWheel> wheels_;
  std::vector<std::pair<Point, TouchButton>> buttons_;
};

TEST_F(FullscreenSlideMacTest, NativeWheelPreservesContactMotionAndLiftBeforeSdl) {
  take_wheel_ = true;
  inverted_ = true;
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_TRUE(Scroll(1.02, -18, 9, NSEventPhaseNone, NSEventPhaseBegan));
  EXPECT_TRUE(Scroll(1.03, 0, 0, NSEventPhaseNone, NSEventPhaseEnded));
  EXPECT_TRUE(Scroll(1.04, -80, 24, NSEventPhaseBegan));
  ASSERT_EQ(wheels_.size(), 3U);
  EXPECT_EQ(wheels_[0].position.x, 300);
  EXPECT_EQ(wheels_[0].position.y, 240);
  EXPECT_EQ(wheels_[0].motion.x, 9);
  EXPECT_EQ(wheels_[0].motion.y, -18);
  EXPECT_TRUE(wheels_[0].finger);
  EXPECT_TRUE(wheels_[1].lift);
  EXPECT_TRUE(wheels_[2].momentum);
  EXPECT_FALSE(slide_->TakeCompletion());
}

TEST_F(FullscreenSlideMacTest, ControlWheelDoesNotBecomeADragOrASlide) {
  take_wheel_ = true;
  MoveCursor(1, NSMakePoint(10, 10));
  modifiers_ = NSEventModifierFlagControl;
  EXPECT_TRUE(Scroll(1.02, 80));
  EXPECT_TRUE(Scroll(1.03, 80, 0, NSEventPhaseBegan));
  EXPECT_TRUE(wheels_.empty());
  EXPECT_FALSE(slide_->TakeCompletion());
}

TEST_F(FullscreenSlideMacTest, ADetachedMouseTapUsesTheNativeContact) {
  const NSPoint contact = NSMakePoint(310, 190);
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_TRUE(Send(NSEventTypeLeftMouseDown, 1.02, contact));
  EXPECT_TRUE(Send(NSEventTypeLeftMouseUp, 1.04, contact));
  EXPECT_TRUE(Send(NSEventTypeRightMouseDown, 1.06, contact));
  ASSERT_EQ(buttons_.size(), 3U);
  EXPECT_EQ(buttons_[0].first.x, 310);
  EXPECT_EQ(buttons_[0].second, TouchButton::kDown);
  EXPECT_EQ(buttons_[1].second, TouchButton::kUp);
  EXPECT_EQ(buttons_[2].second, TouchButton::kContextMenu);
  MoveCursor(1.08, contact);
  EXPECT_FALSE(Send(NSEventTypeLeftMouseDown, 1.082, contact));
}

TEST_F(FullscreenSlideMacTest, PhysicalSlideDirectionDoesNotDependOnScrollPreference) {
  for (const bool inverted : {false, true}) {
    inverted_ = inverted;
    const double up = inverted ? -80 : 80;
    slide_->Cancel();
    fullscreen_ = false;
    MoveCursor(1, NSMakePoint(10, 10));
    EXPECT_TRUE(Scroll(1.02, up));
    EXPECT_TRUE(Scroll(1.03, 0, 0, NSEventPhaseBegan));
    const auto enter = slide_->TakeCompletion();
    ASSERT_TRUE(enter);
    EXPECT_FALSE(enter->fullscreen);

    slide_->Cancel();
    fullscreen_ = true;
    MoveCursor(2, NSMakePoint(10, 10));
    EXPECT_TRUE(Scroll(2.02, -up));
    EXPECT_TRUE(Scroll(2.03, 0, 0, NSEventPhaseBegan));
    const auto leave = slide_->TakeCompletion();
    ASSERT_TRUE(leave);
    EXPECT_TRUE(leave->fullscreen);

    slide_->Cancel();
    fullscreen_ = false;
    MoveCursor(3, NSMakePoint(10, 10));
    EXPECT_FALSE(Scroll(3.02, -up));
    EXPECT_FALSE(slide_->TakeCompletion());

    slide_->Cancel();
    fullscreen_ = true;
    MoveCursor(4, NSMakePoint(10, 10));
    EXPECT_FALSE(Scroll(4.02, up));
    EXPECT_FALSE(slide_->TakeCompletion());
  }
}

TEST_F(FullscreenSlideMacTest, StationaryCursorLeavesTrackpadScrollAlone) {
  EXPECT_FALSE(MoveCursor(1, NSMakePoint(300, 240)));
  EXPECT_FALSE(Scroll(1.02, 80));
  EXPECT_FALSE(Scroll(1.03, 0, 0, NSEventPhaseBegan));
  EXPECT_FALSE(slide_->TakeCompletion());
}

TEST_F(FullscreenSlideMacTest, RequiresASettledAndDisplacedCursor) {
  MoveCursor(1, NSMakePoint(297, 240));
  EXPECT_FALSE(Scroll(1.02, 80));
  MoveCursor(2, NSMakePoint(10, 10));
  EXPECT_FALSE(Scroll(2.007, 80));
  EXPECT_TRUE(Scroll(2.009, 80));
}

TEST_F(FullscreenSlideMacTest, DisplacedCursorArmsAndFinishesBeforeMomentum) {
  EXPECT_FALSE(MoveCursor(1, NSMakePoint(10, 10)));
  EXPECT_TRUE(Scroll(1.02, 30));
  EXPECT_TRUE(Scroll(1.03, 42));
  EXPECT_TRUE(Scroll(1.04, 1000, 0, NSEventPhaseBegan));
  const auto completion = slide_->TakeCompletion();
  ASSERT_TRUE(completion);
  EXPECT_FALSE(completion->fullscreen);
  EXPECT_TRUE(Scroll(1.05, 100, 0, NSEventPhaseChanged));
  EXPECT_TRUE(Scroll(1.06, 0, 0, NSEventPhaseEnded));
  EXPECT_FALSE(Scroll(1.07, 0, 0, NSEventPhaseChanged));
}

TEST_F(FullscreenSlideMacTest, HysteresisAndIdleLeaveFullscreen) {
  fullscreen_ = true;
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_TRUE(Scroll(1.02, -80));
  EXPECT_TRUE(Scroll(1.03, 28));
  TickFullscreenSlideMacForTesting(*slide_, 1.450);
  EXPECT_FALSE(slide_->TakeCompletion());
  EXPECT_TRUE(Scroll(2, -80));
  TickFullscreenSlideMacForTesting(*slide_, 2.419);
  EXPECT_FALSE(slide_->TakeCompletion());
  TickFullscreenSlideMacForTesting(*slide_, 2.421);
  const auto completion = slide_->TakeCompletion();
  ASSERT_TRUE(completion);
  EXPECT_TRUE(completion->fullscreen);
  EXPECT_FALSE(Scroll(2.5, -20, 0, NSEventPhaseChanged));
}

TEST_F(FullscreenSlideMacTest, MomentumCannotArmTheGesture) {
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_TRUE(Scroll(1.02, 40));
  EXPECT_TRUE(Scroll(1.03, 100, 0, NSEventPhaseBegan));
  EXPECT_FALSE(slide_->TakeCompletion());
}

TEST_F(FullscreenSlideMacTest, UnmarkedGlideCannotArmTheSlideOrStartAnother) {
  MoveCursor(1, NSMakePoint(10, 10));
  const std::array<double, 11> deltas = {20, 10, 9, 8.1, 7.29, 6.56, 5.9, 5.31, 4.78, 4.3, 3.87};
  double time = 1.02;
  for (const double delta : deltas) {
    EXPECT_TRUE(Scroll(time, delta));
    time += 0.016;
  }
  TickFullscreenSlideMacForTesting(*slide_, time + 0.5);
  EXPECT_FALSE(slide_->TakeCompletion());
}

TEST_F(FullscreenSlideMacTest, UnmarkedGlideKeepsDistanceAlreadyArmedAtLift) {
  MoveCursor(1, NSMakePoint(10, 10));
  const std::array<double, 10> deltas = {80, 10, 9, 8.1, 7.29, 6.56, 5.9, 5.31, 4.78, 4.3};
  double time = 1.02;
  for (const double delta : deltas) {
    EXPECT_TRUE(Scroll(time, delta));
    time += 0.016;
  }
  const auto completion = slide_->TakeCompletion();
  ASSERT_TRUE(completion);
  EXPECT_FALSE(completion->fullscreen);
}

TEST_F(FullscreenSlideMacTest, UnmarkedGlideRestoresArmingHysteresisAtLift) {
  for (const bool disarm : {false, true}) {
    slide_->Cancel();
    MoveCursor(1, NSMakePoint(10, 10));
    EXPECT_TRUE(Scroll(1.02, 80));
    EXPECT_TRUE(Scroll(1.04, disarm ? -28 : -20));
    const double sign = disarm ? 1 : -1;
    const double scale = disarm ? 5 : 2;
    const std::array<double, 9> decay = {1,      .9,      .81,      .729,     .6561,
                                         .59049, .531441, .4782969, .43046721};
    double time = 1.06;
    for (const double delta : decay) {
      EXPECT_TRUE(Scroll(time, sign * scale * delta));
      time += 0.016;
    }
    EXPECT_EQ(slide_->TakeCompletion().has_value(), !disarm);
  }
}

TEST_F(FullscreenSlideMacTest, UnmarkedGlideCanBeDetectedAfterDecayHistoryWraps) {
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_TRUE(Scroll(1.02, 80));
  double time = 1.04;
  double delta = 40;
  EXPECT_TRUE(Scroll(time, delta));
  for (int i = 0; i < 14; ++i) {
    time += 0.016;
    delta *= i % 2 == 0 ? 0.75 : 0.98;
    EXPECT_TRUE(Scroll(time, delta));
  }
  EXPECT_FALSE(slide_->TakeCompletion());
  for (int i = 0; i < 13; ++i) {
    time += 0.016;
    delta *= 0.9;
    EXPECT_TRUE(Scroll(time, delta));
  }
  EXPECT_TRUE(slide_->TakeCompletion());
}

TEST_F(FullscreenSlideMacTest, MarkedContactDecayIsNotMistakenForGlide) {
  MoveCursor(1, NSMakePoint(10, 10));
  const std::array<double, 10> deltas = {20, 10, 9, 8.1, 7.29, 6.56, 5.9, 5.31, 4.78, 4.3};
  double time = 1.02;
  for (const double delta : deltas) {
    EXPECT_TRUE(Scroll(time, delta, 0, NSEventPhaseNone, NSEventPhaseChanged));
    time += 0.016;
  }
  EXPECT_TRUE(Scroll(time, 0, 0, NSEventPhaseBegan));
  EXPECT_TRUE(slide_->TakeCompletion());
}

TEST_F(FullscreenSlideMacTest, ArmingRequiresSeventyTwoPointsBeforeMomentum) {
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_TRUE(Scroll(1.02, 13));
  EXPECT_TRUE(Scroll(1.03, 0, 0, NSEventPhaseBegan));
  EXPECT_FALSE(slide_->TakeCompletion());
  EXPECT_TRUE(Scroll(2, 71));
  EXPECT_TRUE(Scroll(2.01, 1));
  EXPECT_TRUE(Scroll(2.02, 0, 0, NSEventPhaseBegan));
  EXPECT_TRUE(slide_->TakeCompletion());
}

TEST_F(FullscreenSlideMacTest, PictureFollowsNormalMotionAndReturnsSmoothly) {
  slide_->SetMotionEnabled(true);
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_TRUE(Scroll(1.02, 40));
  EXPECT_FLOAT_EQ(slide_->PictureOffset(), 0.0F);
  TickFullscreenSlideMacForTesting(*slide_, 1.036);
  const float first = slide_->PictureOffset();
  EXPECT_LT(first, -10);
  EXPECT_TRUE(Scroll(1.04, 32));
  EXPECT_FLOAT_EQ(slide_->PictureOffset(), first);
  TickFullscreenSlideMacForTesting(*slide_, 1.049);
  EXPECT_LT(slide_->PictureOffset(), first);
  EXPECT_TRUE(slide_->IsAnimating());
  EXPECT_TRUE(Scroll(1.05, -21));

  TickFullscreenSlideMacForTesting(*slide_, 1.470);
  EXPECT_FALSE(slide_->TakeCompletion());
  for (int frame = 1; frame <= 24; ++frame) {
    TickFullscreenSlideMacForTesting(*slide_, 1.470 + (frame / 60.0));
  }
  EXPECT_LT(std::abs(slide_->PictureOffset()), 2.0F);
  for (int frame = 25; frame <= 40; ++frame) {
    TickFullscreenSlideMacForTesting(*slide_, 1.470 + (frame / 60.0));
  }
  EXPECT_FLOAT_EQ(slide_->PictureOffset(), 0.0F);
  EXPECT_FALSE(slide_->IsAnimating());
}

TEST_F(FullscreenSlideMacTest, ACompletedSlideKeepsTheSpringOnRelease) {
  slide_->SetMotionEnabled(true);
  MoveCursor(1, NSMakePoint(10, 10));
  ASSERT_TRUE(Scroll(1.020, 80));
  TickFullscreenSlideMacForTesting(*slide_, 1.036);
  const float held = slide_->PictureOffset();
  ASSERT_LT(held, 0.0F);
  ASSERT_TRUE(Scroll(1.040, 0, 0, NSEventPhaseBegan));
  EXPECT_TRUE(slide_->TakeCompletion());
  EXPECT_FALSE(slide_->IsTracking());
  EXPECT_FLOAT_EQ(slide_->PictureOffset(), held);
  TickFullscreenSlideMacForTesting(*slide_, 1.052);
  EXPECT_GT(slide_->PictureOffset(), held);
  EXPECT_LT(slide_->PictureOffset(), 0.0F);
}

TEST_F(FullscreenSlideMacTest, ReducedMotionKeepsPictureStillButCompletes) {
  slide_->SetMotionEnabled(false);
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_TRUE(Scroll(1.02, 80));
  EXPECT_FLOAT_EQ(slide_->PictureOffset(), 0.0F);
  EXPECT_FLOAT_EQ(slide_->ChromeOpacity(), 1.0F);
  EXPECT_TRUE(Scroll(1.03, 0, 0, NSEventPhaseBegan));
  EXPECT_TRUE(slide_->TakeCompletion());
  EXPECT_FLOAT_EQ(slide_->PictureOffset(), 0.0F);
  EXPECT_FLOAT_EQ(slide_->ChromeOpacity(), 1.0F);
}

TEST_F(FullscreenSlideMacTest, ChromeFadesWhileSlidingAndReturnsWithThePicture) {
  slide_->SetMotionEnabled(true);
  for (const bool fullscreen : {false, true}) {
    fullscreen_ = fullscreen;
    slide_->Cancel();
    const double start = fullscreen ? 3.0 : 1.0;
    const double direction = fullscreen ? -1 : 1;
    MoveCursor(start, NSMakePoint(10, 10));
    ASSERT_TRUE(Scroll(start + 0.020, direction * 10));
    EXPECT_FLOAT_EQ(slide_->ChromeOpacity(), 1.0F);
    ASSERT_TRUE(Scroll(start + 0.030, direction * 40));
    EXPECT_FLOAT_EQ(slide_->ChromeOpacity(), 1.0F);
    TickFullscreenSlideMacForTesting(*slide_, start + 0.090);
    EXPECT_GT(slide_->ChromeOpacity(), 0.0F);
    EXPECT_LT(slide_->ChromeOpacity(), 1.0F);
    TickFullscreenSlideMacForTesting(*slide_, start + 0.150);
    EXPECT_FLOAT_EQ(slide_->ChromeOpacity(), 0.0F);

    ASSERT_TRUE(Scroll(start + 0.160, 0, 0, NSEventPhaseBegan));
    EXPECT_FALSE(slide_->TakeCompletion());
    double now = start + 0.160;
    for (int frame = 0; frame < 60 && slide_->PictureOffset() != 0; ++frame) {
      EXPECT_FLOAT_EQ(slide_->ChromeOpacity(), 0.0F);
      now += 1.0 / 60;
      TickFullscreenSlideMacForTesting(*slide_, now);
    }
    ASSERT_FLOAT_EQ(slide_->PictureOffset(), 0.0F);
    EXPECT_TRUE(slide_->IsAnimating());
    TickFullscreenSlideMacForTesting(*slide_, now + 0.060);
    EXPECT_GT(slide_->ChromeOpacity(), 0.0F);
    EXPECT_LT(slide_->ChromeOpacity(), 1.0F);
    TickFullscreenSlideMacForTesting(*slide_, now + 0.120);
    EXPECT_FLOAT_EQ(slide_->ChromeOpacity(), 1.0F);
    EXPECT_FALSE(slide_->IsAnimating());
  }
}

TEST_F(FullscreenSlideMacTest, CompletingTheSlideRestoresChromeAfterTheOffsetResets) {
  slide_->SetMotionEnabled(true);
  MoveCursor(1, NSMakePoint(10, 10));
  ASSERT_TRUE(Scroll(1.020, 80));
  TickFullscreenSlideMacForTesting(*slide_, 1.140);
  ASSERT_TRUE(Scroll(1.150, 0, 0, NSEventPhaseBegan));
  ASSERT_TRUE(slide_->TakeCompletion());
  slide_->Cancel();
  EXPECT_FLOAT_EQ(slide_->PictureOffset(), 0.0F);
  EXPECT_FLOAT_EQ(slide_->ChromeOpacity(), 0.0F);
  EXPECT_TRUE(slide_->IsAnimating());
  TickFullscreenSlideMacForTesting(*slide_, 1.160);
  TickFullscreenSlideMacForTesting(*slide_, 1.280);
  EXPECT_FLOAT_EQ(slide_->ChromeOpacity(), 1.0F);
  EXPECT_FALSE(slide_->IsAnimating());
}

TEST_F(FullscreenSlideMacTest, HorizontalMotionRejectsTheSlide) {
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_FALSE(Scroll(1.02, 15, 8));
  EXPECT_FALSE(Scroll(1.03, 100));
  EXPECT_FALSE(slide_->TakeCompletion());
}

TEST_F(FullscreenSlideMacTest, FrameEdgeAndIneligibleRegionsAreLeftAlone) {
  fullscreen_ = true;
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_FALSE(Send(NSEventTypeScrollWheel, 1.02, NSMakePoint(300, 470), -80));
  allowed_ = false;
  EXPECT_FALSE(Scroll(1.03, -80));
}

TEST_F(FullscreenSlideMacTest, DirectionEligibilityAndCancellationAreRespected) {
  MoveCursor(1, NSMakePoint(10, 10));
  EXPECT_FALSE(Scroll(1.02, -20));
  EXPECT_FALSE(Scroll(1.03, 80));
  EXPECT_FALSE(slide_->TakeCompletion());
  EXPECT_TRUE(Scroll(2, 80));
  allowed_ = false;
  EXPECT_FALSE(Scroll(2.01, 0, 0, NSEventPhaseBegan));
  EXPECT_FALSE(slide_->TakeCompletion());
  allowed_ = true;
  MoveCursor(2.5, NSMakePoint(10, 10));
  EXPECT_TRUE(Scroll(3, 80));
  slide_->Cancel();
  TickFullscreenSlideMacForTesting(*slide_, 4);
  EXPECT_FALSE(slide_->TakeCompletion());
}

}
}
