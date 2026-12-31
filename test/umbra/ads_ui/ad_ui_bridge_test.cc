#include "umbra/ads_ui/ad_ui_bridge.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "harness.h"
#include "penumbra/interface/media_time.h"
#include "umbra/ads/ad_manager.h"
#include "umbra/ads/provider.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ads_ui {
namespace {

using ads::AdProviderEvent;
using penumbra::TimeDelta;
using ui::ControlId;

constexpr std::string_view kLanding = "https://advertiser.example/landing";

ads::Ad MakeAd(std::string id, TimeDelta skip_offset,
               std::string click_through) {
  return {.id = std::move(id),
          .duration = TimeDelta::FromSeconds(20),
          .skippable = skip_offset.is_finite(),
          .skip_offset = skip_offset,
          .played = false,
          .click_through_url = std::move(click_through)};
}

class SdkProvider final : public ads::ProviderLifecycle {
 public:
  explicit SdkProvider(bool renders_own_ui) : renders_own_ui_(renders_own_ui) {}

  [[nodiscard]] ads::ProviderCapabilities Capabilities() const override {
    return {.renders_own_ui = renders_own_ui_,
            .owns_skip_control = renders_own_ui_,
            .fires_own_beacons = true,
            .supports_preloading = false,
            .needs_content_video_element = true};
  }
  ads::ProviderResult RequestAds(const ads::AdRequest& request) override {
    static_cast<void>(request);
    return {};
  }
  ads::ProviderResult StartAd(const ads::Ad& ad) override {
    static_cast<void>(ad);
    return {};
  }
  ads::ProviderResult PauseAd() override {
    calls.emplace_back("pause");
    return {};
  }
  ads::ProviderResult ResumeAd() override {
    calls.emplace_back("resume");
    return {};
  }
  ads::ProviderResult SkipAd() override {
    calls.emplace_back("skip");
    return {};
  }
  ads::ProviderResult Resize(ads::AdSize size) override {
    static_cast<void>(size);
    return {};
  }
  void ContentProgress(penumbra::MediaTime position) override {
    static_cast<void>(position);
  }
  void ContentComplete() override {}
  void SetEventCallback(ads::AdProviderEventCallback callback) override {
    callback_ = std::move(callback);
  }
  void Destroy() override {}

  void Emit(AdProviderEvent::Type type, std::string click_through = {}) {
    AdProviderEvent event;
    event.type = type;
    event.ad_id = "sdk-ad";
    event.pod_position = 0;
    event.pod_size = 1;
    event.skip_offset = TimeDelta::FromSeconds(5);
    event.click_through_url = std::move(click_through);
    callback_(event);
  }

  std::vector<std::string> calls;

 private:
  bool renders_own_ui_;
  ads::AdProviderEventCallback callback_;
};

class AdUiBridgeTest : public testing::Test {
 protected:
  void SetUp() override { harness_.Prepare(true); }

  AdUiBridge::Options Options(bool pause_on_click = true) {
    return {.pause_on_click = pause_on_click,
            .open_click_through =
                [this](const std::string& url) { opened_.push_back(url); },
            .on_refused =
                [this](std::string_view operation,
                       const ads::ProviderResult& result) {
                  refused_.push_back(std::string(operation) + ":" +
                                     result.provider_code);
                }};
  }

  void Wire(ads::ProviderLifecycle& provider, AdUiBridge::Options options) {
    bridge_ = std::make_unique<AdUiBridge>(
        provider,
        [this](ui::EngineEvent event) {
          ++dispatched_;
          harness_.Send(ui::Input{std::move(event)});
        },
        std::move(options));
    provider.SetEventCallback([this](const AdProviderEvent& event) {
      events_.push_back(event.type);
      bridge_->OnProviderEvent(event);
    });
  }

  void DeliverHostEffects() {
    while (delivered_ < harness_.Effects().size()) {
      const ui::Effect effect = harness_.Effects()[delivered_].effect;
      ++delivered_;
      if (ui::IsHostEffect(effect)) {
        static_cast<void>(bridge_->OnHostEffect(effect));
      }
    }
  }

  void Activate(ControlId id) {
    harness_.Send(ui::Activate{.id = id});
    DeliverHostEffects();
  }

  [[nodiscard]] const ui::ControlView* Control(ControlId id) {
    snapshot_ = harness_.Snapshot();
    return ui::FindControl(snapshot_->controls.controls, id);
  }

  [[nodiscard]] ui::ModesSection Modes() { return harness_.Snapshot()->modes; }

  [[nodiscard]] std::size_t Count(AdProviderEvent::Type type) const {
    std::size_t count = 0;
    for (const AdProviderEvent::Type event : events_) {
      count += event == type ? 1U : 0U;
    }
    return count;
  }

  ui::Harness harness_;
  std::shared_ptr<const ui::ViewModel> snapshot_;
  std::unique_ptr<AdUiBridge> bridge_;
  std::vector<AdProviderEvent::Type> events_;
  std::vector<std::string> opened_;
  std::vector<std::string> refused_;
  std::size_t delivered_ = 0;
  std::size_t dispatched_ = 0;
};

ads::BuiltInAdProvider::RequestHandler NoBreaks() {
  return [](const ads::AdRequest&, std::vector<ads::AdBreak>&) {
    return ads::ProviderResult{};
  };
}

TEST_F(AdUiBridgeTest, SkipAndLearnMoreReachTheBuiltInProviderThroughTheUi) {
  ads::BuiltInAdProvider provider(NoBreaks());
  Wire(provider, Options());
  EXPECT_FALSE(bridge_->InAdMode());
  ASSERT_TRUE(provider
                  .StartAd(MakeAd("ad", TimeDelta::FromSeconds(5),
                                  std::string(kLanding)))
                  .ok);
  EXPECT_TRUE(bridge_->InAdMode());
  ui::ModesSection modes = Modes();
  EXPECT_TRUE(modes.ad_active);
  EXPECT_EQ(modes.ad_owner, ui::AdInputOwner::kUi);
  EXPECT_EQ(modes.ad_skip, ui::AdSkip::kWaiting);
  EXPECT_EQ(modes.ad_phase, ui::AdPhase::kLoading);
  EXPECT_EQ(modes.ad_countdown_seconds, 5);
  EXPECT_TRUE(Control(ControlId::kAdLearnMore)->enabled);
  EXPECT_TRUE(Control(ControlId::kSkipAd)->visible);
  EXPECT_FALSE(Control(ControlId::kSkipAd)->enabled);

  Activate(ControlId::kSkipAd);
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdSkip), 0U);

  provider.ReportProgress(TimeDelta::FromMilliseconds(2500));
  modes = Modes();
  EXPECT_EQ(modes.ad_phase, ui::AdPhase::kPlaying);
  EXPECT_EQ(modes.ad_countdown_seconds, 3);

  Activate(ControlId::kAdLearnMore);
  EXPECT_EQ(opened_, (std::vector<std::string>{std::string(kLanding)}));
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdClick), 1U);
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdPause), 1U);
  EXPECT_EQ(Modes().ad_phase, ui::AdPhase::kPaused);
  EXPECT_TRUE(Modes().ad_active);

  EXPECT_TRUE(bridge_->OnHostEffect(ui::AdPauseRequested{}));
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdPause), 1U);
  Activate(ControlId::kPlayPause);
  EXPECT_TRUE(bridge_->OnHostEffect(ui::AdResumeRequested{}));
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdResume), 1U);
  EXPECT_EQ(Modes().ad_phase, ui::AdPhase::kPlaying);
  provider.ReportProgress(TimeDelta::FromSeconds(5));
  modes = Modes();
  EXPECT_EQ(modes.ad_skip, ui::AdSkip::kAvailable);
  EXPECT_EQ(modes.ad_countdown_seconds, 0);
  EXPECT_TRUE(Control(ControlId::kSkipAd)->enabled);

  Activate(ControlId::kSkipAd);
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdSkip), 1U);
  Activate(ControlId::kAdLearnMore);
  EXPECT_EQ(opened_.size(), 1U);
  EXPECT_EQ(refused_, (std::vector<std::string>{"click:no_active_ad"}));

  provider.EndBreak();
  EXPECT_FALSE(bridge_->InAdMode());
  EXPECT_FALSE(Modes().ad_active);
  EXPECT_FALSE(Control(ControlId::kAdLearnMore)->visible);
}

TEST_F(AdUiBridgeTest, KeyboardOnlySkipAndLearnMoreReachTheProvider) {
  ads::BuiltInAdProvider provider(NoBreaks());
  Wire(provider, Options());
  ASSERT_TRUE(
      provider.StartAd(MakeAd("ad", TimeDelta::Zero(), std::string(kLanding)))
          .ok);
  for (int presses = 0; presses < 8 && harness_.Snapshot()->focus.target !=
                                           ControlId::kAdLearnMore;
       ++presses) {
    harness_.Send(ui::KeyboardInput{ui::FocusTraverse{.backward = false}});
  }
  ASSERT_EQ(harness_.Snapshot()->focus.target, ControlId::kAdLearnMore);
  harness_.Send(ui::KeyboardInput{ui::ActivateFocused{}});
  DeliverHostEffects();
  EXPECT_EQ(opened_, (std::vector<std::string>{std::string(kLanding)}));

  for (int presses = 0;
       presses < 8 && harness_.Snapshot()->focus.target != ControlId::kSkipAd;
       ++presses) {
    harness_.Send(ui::KeyboardInput{ui::FocusTraverse{.backward = false}});
  }
  ASSERT_EQ(harness_.Snapshot()->focus.target, ControlId::kSkipAd);
  harness_.Send(ui::KeyboardInput{ui::ActivateFocused{}});
  DeliverHostEffects();
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdSkip), 1U);
  EXPECT_TRUE(refused_.empty());
}

TEST_F(AdUiBridgeTest, ClickUsesTheCurrentPauseSetting) {
  ads::BuiltInAdProvider provider(NoBreaks());
  Wire(provider, Options(false));
  ASSERT_TRUE(
      provider
          .StartAd(MakeAd("ad", TimeDelta::Unknown(), std::string(kLanding)))
          .ok);
  provider.ReportProgress(TimeDelta::FromSeconds(1));
  Activate(ControlId::kAdLearnMore);
  EXPECT_EQ(opened_.size(), 1U);
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdPause), 0U);
  EXPECT_EQ(Modes().ad_phase, ui::AdPhase::kPlaying);
  EXPECT_EQ(Modes().ad_skip, ui::AdSkip::kNotSkippable);
  EXPECT_FALSE(Control(ControlId::kSkipAd)->visible);
  bridge_->SetPauseOnClick(true);
  Activate(ControlId::kAdLearnMore);
  EXPECT_EQ(opened_.size(), 2U);
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdPause), 1U);
}

TEST_F(AdUiBridgeTest, AClickReportedByTheHostOpensTheSameClickThrough) {
  ads::BuiltInAdProvider provider(NoBreaks());
  Wire(provider, Options());
  ASSERT_TRUE(
      provider
          .StartAd(MakeAd("ad", TimeDelta::Unknown(), std::string(kLanding)))
          .ok);
  provider.ReportClick();
  EXPECT_EQ(opened_, (std::vector<std::string>{std::string(kLanding)}));
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdPause), 1U);
}

TEST_F(AdUiBridgeTest, LearnMoreIsNotOfferedWithoutAnOpener) {
  ads::BuiltInAdProvider provider(NoBreaks());
  AdUiBridge::Options options = Options();
  options.open_click_through = nullptr;
  Wire(provider, std::move(options));
  ASSERT_TRUE(
      provider
          .StartAd(MakeAd("ad", TimeDelta::Unknown(), std::string(kLanding)))
          .ok);
  EXPECT_FALSE(Control(ControlId::kAdLearnMore)->visible);
  provider.ReportClick();
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdClick), 1U);
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdPause), 0U);
  EXPECT_TRUE(opened_.empty());
}

TEST_F(AdUiBridgeTest, LearnMoreIsNotOfferedWithoutAClickThrough) {
  ads::BuiltInAdProvider provider(NoBreaks());
  Wire(provider, Options());
  ASSERT_TRUE(
      provider.StartAd(MakeAd("ad", TimeDelta::Unknown(), std::string())).ok);
  EXPECT_FALSE(Control(ControlId::kAdLearnMore)->visible);
  harness_.Send(ui::OpenAdClickThrough{});
  DeliverHostEffects();
  provider.ReportClick();
  EXPECT_TRUE(opened_.empty());
  EXPECT_EQ(Count(AdProviderEvent::Type::kAdPause), 0U);
}

TEST_F(AdUiBridgeTest, AProviderThatRendersItsOwnUiKeepsItsOwnClickThrough) {
  SdkProvider provider(true);
  Wire(provider, Options());
  provider.Emit(AdProviderEvent::Type::kAdBreakStart);
  provider.Emit(AdProviderEvent::Type::kAdStart, std::string(kLanding));
  const ui::ModesSection modes = Modes();
  EXPECT_TRUE(modes.ad_active);
  EXPECT_EQ(modes.ad_owner, ui::AdInputOwner::kProvider);
  EXPECT_TRUE(modes.ad_provider_owns_skip);
  EXPECT_FALSE(Control(ControlId::kAdLearnMore)->visible);
  EXPECT_FALSE(Control(ControlId::kSkipAd)->visible);
  provider.Emit(AdProviderEvent::Type::kAdClick, std::string(kLanding));
  EXPECT_TRUE(opened_.empty());
  EXPECT_TRUE(provider.calls.empty());
  provider.Emit(AdProviderEvent::Type::kAllAdsCompleted);
  EXPECT_FALSE(Modes().ad_active);
}

TEST_F(AdUiBridgeTest, AnUnopenableClickThroughIsNeitherOfferedNorOpened) {
  for (const std::string_view url :
       {"javascript:alert(1)", "file:///Applications/Calculator.app",
        "ms-msdt:/id", "https://bank.example@attacker.example/"}) {
    SdkProvider provider(false);
    Wire(provider, Options());
    provider.Emit(AdProviderEvent::Type::kAdStart, std::string(url));
    EXPECT_TRUE(Modes().ad_active) << url;
    EXPECT_FALSE(Control(ControlId::kAdLearnMore)->visible) << url;
    provider.Emit(AdProviderEvent::Type::kAdClick, std::string(url));
    EXPECT_TRUE(opened_.empty()) << url;
    EXPECT_TRUE(provider.calls.empty()) << url;
    bridge_->LeaveAdMode();
  }
}

TEST_F(AdUiBridgeTest, AProviderWithoutAClickOperationReportsTheRefusal) {
  SdkProvider provider(false);
  Wire(provider, Options());
  provider.Emit(AdProviderEvent::Type::kAdStart, std::string(kLanding));
  EXPECT_TRUE(Control(ControlId::kAdLearnMore)->enabled);
  Activate(ControlId::kAdLearnMore);
  EXPECT_TRUE(opened_.empty());
  EXPECT_EQ(refused_, (std::vector<std::string>{"click:click_unsupported"}));
  provider.Emit(AdProviderEvent::Type::kAdSkippableStateChange);
  EXPECT_EQ(Modes().ad_skip, ui::AdSkip::kWaiting);
}

TEST_F(AdUiBridgeTest, EachAdInAPodReplacesThePositionSkipAndClickThrough) {
  ads::BuiltInAdProvider provider(
      [](const ads::AdRequest&, std::vector<ads::AdBreak>& breaks) {
        ads::AdBreak ad_break;
        ad_break.id = "pre";
        ad_break.pod.ads = {
            MakeAd("first", TimeDelta::FromSeconds(5), std::string(kLanding)),
            MakeAd("second", TimeDelta::Unknown(), std::string())};
        ad_break.pod.size = 2;
        breaks.push_back(std::move(ad_break));
        return ads::ProviderResult{};
      });
  Wire(provider, Options());
  ASSERT_TRUE(provider.RequestAds({}).ok);
  ASSERT_TRUE(provider.StartAd(provider.Breaks()[0].pod.ads[0]).ok);
  ui::ModesSection modes = Modes();
  EXPECT_EQ(modes.ad_pod_index, 1U);
  EXPECT_EQ(modes.ad_pod_size, 2U);
  EXPECT_TRUE(Control(ControlId::kAdLearnMore)->visible);
  provider.ReportProgress(TimeDelta::FromSeconds(6));
  EXPECT_EQ(Modes().ad_skip, ui::AdSkip::kAvailable);
  provider.CompleteAd();
  EXPECT_TRUE(Modes().ad_active);

  ASSERT_TRUE(provider.StartAd(provider.Breaks()[0].pod.ads[1]).ok);
  modes = Modes();
  EXPECT_EQ(modes.ad_pod_index, 2U);
  EXPECT_EQ(modes.ad_pod_size, 2U);
  EXPECT_EQ(modes.ad_skip, ui::AdSkip::kNotSkippable);
  EXPECT_EQ(modes.ad_phase, ui::AdPhase::kLoading);
  EXPECT_FALSE(Control(ControlId::kAdLearnMore)->visible);
  provider.ReportClick();
  EXPECT_TRUE(opened_.empty());
}

TEST_F(AdUiBridgeTest, AnAdErrorOrAnAbandonedBreakLeavesAdModeOnce) {
  ads::BuiltInAdProvider provider(NoBreaks());
  Wire(provider, Options());
  ASSERT_TRUE(
      provider
          .StartAd(MakeAd("ad", TimeDelta::Unknown(), std::string(kLanding)))
          .ok);
  provider.ReportError("402");
  EXPECT_FALSE(bridge_->InAdMode());
  EXPECT_FALSE(Modes().ad_active);
  provider.ReportProgress(TimeDelta::FromSeconds(1));
  provider.ReportClick();
  EXPECT_FALSE(Modes().ad_active);
  EXPECT_TRUE(opened_.empty());

  ASSERT_TRUE(
      provider
          .StartAd(MakeAd("next", TimeDelta::Unknown(), std::string(kLanding)))
          .ok);
  EXPECT_TRUE(Modes().ad_active);
  bridge_->LeaveAdMode();
  EXPECT_FALSE(Modes().ad_active);
  const std::size_t dispatched = dispatched_;
  bridge_->LeaveAdMode();
  EXPECT_FALSE(bridge_->InAdMode());
  EXPECT_EQ(dispatched_, dispatched);
}

TEST_F(AdUiBridgeTest, SdkAcknowledgesBandRequestsBeforeTheControlChanges) {
  SdkProvider provider(true);
  Wire(provider, Options());
  provider.Emit(AdProviderEvent::Type::kAdStart);
  Activate(ControlId::kPlayPause);
  EXPECT_EQ(provider.calls, (std::vector<std::string>{"pause"}));
  EXPECT_EQ(Control(ControlId::kPlayPause)->label_key, "control.pause");
  provider.Emit(AdProviderEvent::Type::kAdPause);
  provider.Emit(AdProviderEvent::Type::kAdProgress);
  EXPECT_EQ(Control(ControlId::kPlayPause)->label_key, "control.play");
  Activate(ControlId::kPlayPause);
  EXPECT_EQ(provider.calls, (std::vector<std::string>{"pause", "resume"}));
  provider.Emit(AdProviderEvent::Type::kAdResume);
  EXPECT_EQ(Control(ControlId::kPlayPause)->label_key, "control.pause");
}

TEST_F(AdUiBridgeTest, RefusedRequestsAreReportedAndOtherEffectsAreLeft) {
  ads::BuiltInAdProvider provider(NoBreaks());
  Wire(provider, Options());
  EXPECT_FALSE(bridge_->OnHostEffect(ui::BackToApp{}));
  EXPECT_FALSE(bridge_->OnHostEffect(ui::MenuChoice{.item_id = "quality"}));
  EXPECT_TRUE(bridge_->OnHostEffect(ui::SkipAdRequested{}));
  EXPECT_TRUE(bridge_->OnHostEffect(ui::AdClickThroughRequested{}));
  ASSERT_TRUE(
      provider.StartAd(MakeAd("ad", TimeDelta::FromSeconds(5), std::string()))
          .ok);
  EXPECT_TRUE(bridge_->OnHostEffect(ui::SkipAdRequested{}));
  EXPECT_TRUE(bridge_->OnHostEffect(ui::AdClickThroughRequested{}));
  EXPECT_EQ(refused_, (std::vector<std::string>{
                          "skip:no_active_ad", "click:no_active_ad",
                          "skip:not_skippable", "click:no_click_through"}));
  EXPECT_TRUE(opened_.empty());
}

TEST_F(AdUiBridgeTest, CountdownRoundsUpAndStopsAtZero) {
  ads::BuiltInAdProvider provider(NoBreaks());
  Wire(provider, Options());
  ASSERT_TRUE(provider
                  .StartAd(MakeAd("ad", TimeDelta::FromMilliseconds(4200),
                                  std::string()))
                  .ok);
  EXPECT_EQ(Modes().ad_countdown_seconds, 5);
  provider.ReportProgress(TimeDelta::FromMilliseconds(200));
  EXPECT_EQ(Modes().ad_countdown_seconds, 4);
  provider.ReportProgress(TimeDelta::FromMilliseconds(3201));
  EXPECT_EQ(Modes().ad_countdown_seconds, 1);
  provider.ReportProgress(TimeDelta::FromMilliseconds(4200));
  EXPECT_EQ(Modes().ad_countdown_seconds, 0);
  EXPECT_EQ(Modes().ad_skip, ui::AdSkip::kAvailable);
  provider.ReportProgress(TimeDelta::FromSeconds(9));
  EXPECT_EQ(Modes().ad_countdown_seconds, 0);
}

TEST_F(AdUiBridgeTest, TheViewModelCarriesTheAdPositionAndDuration) {
  ads::BuiltInAdProvider provider(NoBreaks());
  Wire(provider, Options());
  ASSERT_TRUE(provider
                  .StartAd(MakeAd("ad", TimeDelta::FromSeconds(5),
                                  std::string(kLanding)))
                  .ok);
  provider.ReportProgress(TimeDelta::FromSeconds(2));
  const std::optional<ui::AdPlayback> ad = harness_.Snapshot()->seek_bar.ad;
  ASSERT_TRUE(ad.has_value());
  EXPECT_EQ(ad->playhead.position_us, 2'000'000);
  EXPECT_TRUE(ad->duration_us.has_value());
  bridge_->LeaveAdMode();
  EXPECT_FALSE(harness_.Snapshot()->seek_bar.ad.has_value());
}

}
}
