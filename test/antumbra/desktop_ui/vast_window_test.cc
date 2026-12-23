#include <SDL3/SDL_stdinc.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/substitute.h"
#include "antumbra/apps/lux-cli/task_queue.h"
#include "gpu_test_environment.h"
#include "lux/desktop_ui/desktop_window.h"
#include "lux/desktop_ui/desktop_window_access.h"
#include "umbra/player/events.h"
#include "umbra/player/play_result.h"
#include "umbra/player/player.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

std::string Creative(std::string_view origin,
                     std::string_view path = "progressive_faststart.mp4",
                     std::string_view delivery = "progressive",
                     std::string_view mime = "video/mp4",
                     std::string_view codec = "avc1.4d401e") {
  return absl::Substitute(R"xml(
<VAST version="4.3"><Ad id="ad"><InLine>
  <Error>$0error-[ERRORCODE]</Error>
  <Impression>$0started-$1-[APPBUNDLE]-[LIMITADTRACKING]</Impression>
  <Creatives><Creative><Linear skipoffset="25%">
    <Duration>00:00:02</Duration>
    <TrackingEvents>
      <Tracking event="skip">$0skip</Tracking>
      <Tracking event="pause">$0pause</Tracking>
      <Tracking event="resume">$0resume</Tracking>
      <Tracking event="complete">$0complete</Tracking>
    </TrackingEvents>
    <VideoClicks><ClickThrough>$0landing</ClickThrough></VideoClicks>
    <MediaFiles><MediaFile delivery="$2" type="$3" width="160" height="90" codec="$4">
      $0$1
    </MediaFile></MediaFiles>
  </Linear></Creative></Creatives>
</InLine></Ad></VAST>)xml",
                          origin, path, delivery, mime, codec);
}

class VastWindowConformance : public testing::Test {
 protected:
  void SetUp() override {
    const char* const origin = SDL_getenv("LUX_VAST_TEST_ORIGIN");
    ASSERT_NE(origin, nullptr);
    origin_ = origin;
    content_ = absl::StrCat(origin_, "abr_baseline_160x90.mp4");
    umbra::player::PlayerOptions options;
    options.post_task = [this](std::function<void()> task,
                               std::chrono::microseconds delay) {
      queue_.Post(std::move(task), delay);
    };
    options.runs_on_sequence = [this] {
      const bool on_sequence = queue_.RunsOnCurrentSequence();
      if (on_sequence && std::exchange(close_on_sequence_check_, false)) {
        window_.reset();
      }
      return on_sequence;
    };
    player_ = umbra::player::Player::Create(std::move(options));
    ASSERT_NE(player_, nullptr);
    ASSERT_FALSE(player_->settings().Set("decode.prefer_hardware",
                                         std::string("never")));
    ASSERT_FALSE(player_->settings().Set("ads.enabled", true));
    ASSERT_FALSE(player_->settings().Set("ads.tracking.app_bundle",
                                         std::string("lux-test")));
    ASSERT_FALSE(
        player_->settings().Set("ads.tracking.limit_ad_tracking", true));
    queue_.RunReady();
    window_ = DesktopWindow::Create(*player_);
    if (!window_ && !penumbra::desktop::testing::GpuRequired()) {
      GTEST_SKIP() << "Desktop window unavailable";
    }
    ASSERT_NE(window_, nullptr);
    player_->set_src(content_);
    player_->Play([](const auto&) {});
    ASSERT_TRUE(PumpUntil([this] { return player_->current_time() >= 0.2; }));
  }

  bool PumpUntil(const std::function<bool()>& done) {
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::seconds(10);
    do {
      queue_.RunReady();
      player_->DispatchEvents();
      const auto error = player_->error();
      if (error) {
        ADD_FAILURE() << error->message();
        return false;
      }
      if (!window_->PumpEvents()) {
        return false;
      }
      static_cast<void>(window_->RenderFrame());
      if (done()) {
        return true;
      }
    } while (Clock::now() < deadline);
    return false;
  }

  umbra::ui::UiDriver& Driver() {
    return internal::DesktopWindowAccess::Driver(*window_);
  }

  bool AdActive() { return Driver().TakeSnapshot()->modes.ad_active; }

  bool Play(std::string_view xml) {
    return window_->PlayVast(xml, [errors = errors_](std::string_view code) {
      errors->emplace_back(code);
    });
  }

  bool AdPaused() {
    return Driver().TakeSnapshot()->modes.ad_phase ==
           umbra::ui::AdPhase::kPaused;
  }

  void ActivatePlayPause(std::string_view label) {
    const auto snapshot = Driver().TakeSnapshot();
    const auto* control = umbra::ui::FindControl(
        snapshot->controls.controls, umbra::ui::ControlId::kPlayPause);
    ASSERT_NE(control, nullptr);
    ASSERT_TRUE(control->visible && control->enabled);
    ASSERT_EQ(control->label_key, label);
    Driver().Dispatch(
        umbra::ui::Activate{.id = umbra::ui::ControlId::kPlayPause});
  }

  void CheckPauseAndResume() {
    ASSERT_TRUE(
        PumpUntil([this] { return player_->current_ad_break_time() >= 0.2; }));
    const bool paused = player_->paused();
    const double content = player_->current_time();
    ASSERT_NO_FATAL_FAILURE(ActivatePlayPause("control.pause"));
    ASSERT_TRUE(PumpUntil([this] { return AdPaused(); }));
    EXPECT_EQ(player_->paused(), paused);
    const double held = player_->current_ad_break_time();
    const auto wait =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
    ASSERT_TRUE(
        PumpUntil([wait] { return std::chrono::steady_clock::now() >= wait; }));
    EXPECT_DOUBLE_EQ(player_->current_ad_break_time(), held);
    ASSERT_NO_FATAL_FAILURE(ActivatePlayPause("control.play"));
    ASSERT_TRUE(PumpUntil(
        [this, held] { return player_->current_ad_break_time() > held; }));
    EXPECT_EQ(player_->paused(), paused);
    EXPECT_DOUBLE_EQ(player_->current_time(), content);
  }

  void CompleteCreative(std::string_view xml) {
    const std::size_t previous_errors = errors_->size();
    ASSERT_TRUE(Play(xml));
    ASSERT_TRUE(PumpUntil([this] { return AdActive(); }));
    ASSERT_TRUE(PumpUntil([this] {
      return Driver().TakeSnapshot()->modes.ad_skip ==
             umbra::ui::AdSkip::kAvailable;
    }));
    const double held = player_->current_time();
    ASSERT_TRUE(PumpUntil([this] { return !AdActive(); }))
        << "Ad position " << player_->current_ad_break_time()
        << ", content position " << player_->current_time() << ", held at "
        << held;
    ASSERT_TRUE(PumpUntil([this, held] {
      return player_->current_time() > held + 0.1;
    })) << "Content position "
        << player_->current_time() << ", held at " << held;
    EXPECT_EQ(errors_->size(), previous_errors);
    EXPECT_EQ(errors_.use_count(), 1);
    EXPECT_EQ(player_->src(), content_);
    EXPECT_FALSE(player_->paused());
  }

  cli::TaskQueue queue_;
  std::shared_ptr<std::vector<std::string>> errors_ =
      std::make_shared<std::vector<std::string>>();
  bool close_on_sequence_check_ = false;
  std::unique_ptr<umbra::player::Player> player_;
  std::unique_ptr<DesktopWindow> window_;
  std::string content_;
  std::string origin_;
};

TEST_F(VastWindowConformance, HostCanCloseWindowWhileCheckingAdSequence) {
  close_on_sequence_check_ = true;
  EXPECT_FALSE(window_->PlayVast(Creative(origin_)));
  EXPECT_EQ(window_, nullptr);
  EXPECT_FALSE(player_->current_ad_break().has_value());
}

TEST_F(VastWindowConformance, SkipsAtTheOffsetAndRestoresTheContentPlayhead) {
  ASSERT_TRUE(
      player_->SetClientSideAdBreaks({{.id = "later", .content_start = 6.0}}));
  const auto scheduled = player_->ad_breaks();
  int loads = 0;
  const auto subscription =
      player_->AddEventListener<umbra::player::LoadStartEvent>(
          [&loads](const auto&) { ++loads; });
  const std::string xml = Creative(origin_);
  ASSERT_TRUE(window_->PlayVast(xml));
  EXPECT_FALSE(window_->PlayVast(xml));
  ASSERT_TRUE(PumpUntil([this] { return AdActive(); }));
  const double held = player_->current_time();
  const auto active = player_->current_ad_break();
  ASSERT_TRUE(active.has_value());
  EXPECT_EQ(active->id, "vast-preroll");
  EXPECT_NEAR(active->content_start, held, 0.04);
  EXPECT_EQ(player_->src(), content_);
  EXPECT_EQ(Driver().TakeSnapshot()->modes.ad_skip,
            umbra::ui::AdSkip::kWaiting);
  ASSERT_TRUE(PumpUntil([this] {
    return Driver().TakeSnapshot()->modes.ad_skip ==
           umbra::ui::AdSkip::kAvailable;
  }));
  EXPECT_DOUBLE_EQ(player_->current_time(), held);
  EXPECT_GE(player_->current_ad_break_time(), 0.5);
  const auto snapshot = Driver().TakeSnapshot();
  const auto* skip = umbra::ui::FindControl(snapshot->controls.controls,
                                            umbra::ui::ControlId::kSkipAd);
  ASSERT_NE(skip, nullptr);
  EXPECT_TRUE(skip->visible);
  EXPECT_TRUE(skip->enabled);
  Driver().Dispatch(umbra::ui::Activate{.id = umbra::ui::ControlId::kSkipAd});
  ASSERT_TRUE(PumpUntil([this, held] {
    return !AdActive() && player_->current_time() > held + 0.1;
  }));
  EXPECT_EQ(player_->src(), content_);
  EXPECT_FALSE(player_->paused());
  EXPECT_FALSE(player_->current_ad_break().has_value());
  EXPECT_TRUE(std::isnan(player_->current_ad_break_time()));
  EXPECT_EQ(player_->ad_breaks(), scheduled);
  EXPECT_EQ(loads, 0);
}

TEST_F(VastWindowConformance,
       QueuedSkipCannotStartAnotherCreativeOnReplacementContent) {
  const std::string ad = absl::Substitute(R"xml(<Ad id="ad"><InLine>
    <Error>$0error-[ERRORCODE]</Error>
    <Creatives><Creative><Linear skipoffset="00:00:00">
      <Duration>00:00:02</Duration>
      <TrackingEvents><Tracking event="skip">$0replaced-skip</Tracking></TrackingEvents>
      <MediaFiles><MediaFile delivery="progressive" type="video/mp4" codec="avc1.4d401e"
        width="160" height="90">$0progressive_faststart.mp4</MediaFile></MediaFiles>
    </Linear></Creative></Creatives></InLine></Ad>)xml",
                                          origin_);
  const auto pod = absl::StrCat(R"(<VAST version="4.3">)", ad, ad, "</VAST>");
  ASSERT_TRUE(Play(pod));
  ASSERT_EQ(Driver().TakeSnapshot()->modes.ad_skip,
            umbra::ui::AdSkip::kAvailable);
  Driver().Dispatch(umbra::ui::Activate{.id = umbra::ui::ControlId::kSkipAd});
  player_->set_src(content_);
  static_cast<void>(window_->RenderFrame());
  EXPECT_FALSE(player_->current_ad_break().has_value());
  EXPECT_FALSE(AdActive());
  EXPECT_EQ(*errors_, (std::vector<std::string>{"405"}));
  player_->Play([](const auto&) {});
  EXPECT_TRUE(PumpUntil([this] { return player_->current_time() > 0.1; }));
}

TEST_F(VastWindowConformance,
       CompletesTheCreativeAndRecoversFromUnsupportedMedia) {
  ASSERT_TRUE(Play(Creative(origin_, "unsupported.mp4", "progressive",
                            "video/mp4", "unknown")));
  ASSERT_EQ(*errors_, (std::vector<std::string>{"403"}));
  EXPECT_EQ(errors_.use_count(), 1);
  const double recovered = player_->current_time();
  ASSERT_TRUE(PumpUntil([this, recovered] {
    return !AdActive() && player_->current_time() > recovered + 0.1;
  }));
  CompleteCreative(Creative(origin_));
}

TEST_F(VastWindowConformance, PlaysEachCreativeOfAPodBeforeTheContent) {
  const std::string single = Creative(origin_);
  const std::size_t begin = single.find("<Ad ");
  const std::size_t end = single.find("</Ad>") + 5;
  ASSERT_NE(begin, std::string::npos);
  const std::string ad = single.substr(begin, end - begin);
  const std::string pod =
      absl::StrCat(single.substr(0, end), ad, single.substr(end));
  ASSERT_TRUE(Play(pod));
  ASSERT_TRUE(PumpUntil([this] { return AdActive(); }));
  const double content = player_->current_time();
  EXPECT_EQ(Driver().TakeSnapshot()->modes.ad_pod_size, 2U);
  ASSERT_TRUE(PumpUntil([this] {
    const auto snapshot = Driver().TakeSnapshot();
    return snapshot->modes.ad_active && snapshot->modes.ad_pod_index == 2U &&
           snapshot->modes.ad_phase == umbra::ui::AdPhase::kPlaying;
  }));
  const double first = player_->current_ad_break_time();
  EXPECT_GE(first, 1.5);
  EXPECT_DOUBLE_EQ(player_->current_time(), content);
  ASSERT_TRUE(PumpUntil(
      [this, first] { return player_->current_ad_break_time() > first; }));
  ASSERT_TRUE(PumpUntil([this, content] {
    return !AdActive() && player_->current_time() > content + 0.1;
  }));
  EXPECT_TRUE(errors_->empty());
  EXPECT_FALSE(player_->paused());
  EXPECT_FALSE(player_->current_ad_break().has_value());
}

TEST_F(VastWindowConformance, PauseControlHoldsTheCreativeUntilPlay) {
  ASSERT_TRUE(Play(Creative(origin_)));
  ASSERT_NO_FATAL_FAILURE(CheckPauseAndResume());
  const double content = player_->current_time();
  ASSERT_TRUE(PumpUntil([this, content] {
    return !AdActive() && player_->current_time() > content + 0.1;
  }));
  EXPECT_TRUE(errors_->empty());
}

TEST_F(VastWindowConformance, PreRollControlsLeaveNewContentPaused) {
  player_->Load();
  ASSERT_TRUE(player_->paused());
  ASSERT_TRUE(Play(Creative(origin_)));
  ASSERT_NO_FATAL_FAILURE(CheckPauseAndResume());
  ASSERT_TRUE(PumpUntil([this] { return !AdActive(); }));
  EXPECT_TRUE(player_->paused());
  EXPECT_DOUBLE_EQ(player_->current_time(), 0);
}

TEST_F(VastWindowConformance, BandPausePreservesAPendingContentPlayRequest) {
  player_->Load();
  ASSERT_TRUE(Play(Creative(origin_)));
  const auto results =
      std::make_shared<std::vector<umbra::player::PlayResultCode>>();
  player_->Play([results](const umbra::player::PlayResult& result) {
    results->push_back(result.code);
  });
  ASSERT_NO_FATAL_FAILURE(CheckPauseAndResume());
  EXPECT_TRUE(results->empty());
  ASSERT_TRUE(
      PumpUntil([this, &results] { return !AdActive() && !results->empty(); }));
  EXPECT_EQ(*results, (std::vector{umbra::player::PlayResultCode::kOk}));
}

TEST_F(VastWindowConformance, PostRollControlsLeaveEndedContentAtTheEnd) {
  player_->set_src(origin_ + "progressive_faststart.mp4");
  player_->Play({});
  ASSERT_TRUE(PumpUntil([this] { return player_->ended(); }));
  ASSERT_TRUE(Play(Creative(origin_)));
  ASSERT_NO_FATAL_FAILURE(CheckPauseAndResume());
  ASSERT_TRUE(PumpUntil([this] { return !AdActive(); }));
  EXPECT_TRUE(player_->ended());
  EXPECT_TRUE(player_->paused());
}

TEST_F(VastWindowConformance, ClickThroughPauseResumesOnTheFirstActivation) {
  std::string opened;
  ASSERT_TRUE(internal::DesktopWindowAccess::PlayVast(
      *window_, Creative(origin_),
      [&opened](const std::string& url) { opened = url; }));
  ASSERT_TRUE(
      PumpUntil([this] { return player_->current_ad_break_time() >= 0.2; }));
  Driver().Dispatch(
      umbra::ui::Activate{.id = umbra::ui::ControlId::kAdLearnMore});
  ASSERT_TRUE(PumpUntil([this] { return AdPaused(); }));
  EXPECT_EQ(opened, origin_ + "landing");
  EXPECT_FALSE(player_->paused());
  const double held = player_->current_ad_break_time();
  ASSERT_NO_FATAL_FAILURE(ActivatePlayPause("control.play"));
  ASSERT_TRUE(PumpUntil(
      [this, held] { return player_->current_ad_break_time() > held; }));
  EXPECT_FALSE(player_->paused());
  ASSERT_TRUE(PumpUntil([this] { return !AdActive(); }));
}

TEST_F(VastWindowConformance, ClosingTheWindowDuringACreativeResumesContent) {
  ASSERT_TRUE(Play(Creative(origin_)));
  ASSERT_TRUE(PumpUntil([this] { return AdActive(); }));
  ASSERT_TRUE(
      PumpUntil([this] { return player_->current_ad_break_time() >= 0.2; }));
  const double held = player_->current_time();
  window_.reset();
  EXPECT_FALSE(player_->current_ad_break().has_value());
  EXPECT_TRUE(errors_->empty());
  EXPECT_EQ(errors_.use_count(), 1);
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (player_->current_time() <= held + 0.1 &&
         std::chrono::steady_clock::now() < deadline) {
    queue_.RunReady();
    player_->DispatchEvents();
  }
  EXPECT_GT(player_->current_time(), held + 0.1);
  EXPECT_EQ(player_->src(), content_);
  EXPECT_FALSE(player_->paused());
  if (const auto error = player_->error()) {
    ADD_FAILURE() << error->message();
  }
}

TEST_F(VastWindowConformance, MissingMediaReturns401AndResumesContent) {
  ASSERT_TRUE(Play(Creative(origin_, "missing.mp4")));
  ASSERT_TRUE(PumpUntil([this] { return !errors_->empty(); }));
  ASSERT_EQ(*errors_, (std::vector<std::string>{"401"}));
  EXPECT_EQ(errors_.use_count(), 1);
  const double recovered = player_->current_time();
  EXPECT_TRUE(PumpUntil([this, recovered] {
    return !AdActive() && player_->current_time() > recovered + 0.1;
  }));
  EXPECT_EQ(player_->src(), content_);
}

TEST_F(VastWindowConformance,
       PlaysHlsAndDashCreativesThroughTheAdaptivePipeline) {
  ASSERT_NO_FATAL_FAILURE(CompleteCreative(
      Creative(origin_, "hls-fmp4.m3u8", "streaming",
               "application/vnd.apple.mpegurl", "avc1.4d400b")));
  ASSERT_NO_FATAL_FAILURE(
      CompleteCreative(Creative(origin_, "dash.mpd", "streaming",
                                "application/dash+xml", "avc1.4d400b")));
}

}
}
