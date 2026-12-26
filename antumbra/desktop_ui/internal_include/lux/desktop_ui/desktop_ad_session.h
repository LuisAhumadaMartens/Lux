#ifndef LUX_DESKTOP_UI_DESKTOP_AD_SESSION_H_
#define LUX_DESKTOP_UI_DESKTOP_AD_SESSION_H_

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/port.h"
#include "umbra/ads/ad_manager.h"
#include "umbra/ads/beacon_dispatcher.h"
#include "umbra/ads/media_file_selector.h"
#include "umbra/ads/provider.h"
#include "umbra/ads/vast_tracking.h"
#include "umbra/ads_ui/ad_ui_bridge.h"
#include "umbra/player/events.h"
#include "umbra/player/linear_ad_playback.h"
#include "umbra/ui/driver.h"

namespace lux::desktop_ui {

std::shared_ptr<umbra::ads::BeaconDispatcher> CreateDesktopAdBeacons(
    umbra::player::Player& player, penumbra::Port& port);

class DesktopAdSession final : private umbra::ads::ContentController,
                               private umbra::ads::AdProvider {
 public:
  DesktopAdSession(umbra::player::Player& player, penumbra::Port& port,
                   umbra::ui::UiDriver& driver, int width, int height,
                   std::shared_ptr<umbra::ads::BeaconDispatcher> beacons,
                   std::function<void(const std::string&)> open_click_through);
  DesktopAdSession(const DesktopAdSession&) = delete;
  DesktopAdSession& operator=(const DesktopAdSession&) = delete;
  ~DesktopAdSession() override;

  bool Play(std::string_view response,
            std::function<void(std::string_view)> on_error);
  [[nodiscard]] bool Done() const;
  void Tick();
  bool OnHostEffect(const umbra::ui::Effect& effect);
  void Resume();
  void Resize(int width, int height);
  [[nodiscard]] std::optional<umbra::player::internal::LinearAdPlayback>
  Playback() const;

 private:
  struct Creative {
    const umbra::ads::VastAd* ad;
    const umbra::ads::VastCreative* creative;
  };
  umbra::ads::ProviderResult Prepare(const umbra::ads::AdBreak& entry) override;
  umbra::ads::ProviderResult Start(const umbra::ads::Ad& ad) override;
  umbra::ads::ProviderResult StartScheduledAd(const umbra::ads::AdBreak& entry,
                                              std::size_t index) override;
  umbra::ads::ProviderProgress Advance(penumbra::MediaTime now) override;
  std::optional<umbra::ads::ProviderMediaProgress> AdvanceMedia(
      penumbra::MediaTime now) override;
  umbra::ads::ProviderMediaProgress PollMedia(penumbra::MediaTime now);
  void BeginContent() override;
  bool PlayNow(umbra::ads::VastDocument parsed, std::string_view response);
  bool ScheduleBreaks(std::string_view response);
  [[nodiscard]] umbra::ads::VastParserOptions ParserLimits() const;
  [[nodiscard]] bool ScheduleCurrent() const;
  void FollowContent();
  void PublishMarkers();
  void TrackBreak(std::string_view url);
  [[nodiscard]] umbra::ads::TrackingMacroContext CurrentMacros() const;
  [[nodiscard]] umbra::ads::ContentSnapshot Snapshot() const override;
  void PauseContent() override;
  void SeekContent(penumbra::MediaTime position) override;
  void ResumeContent(const umbra::ads::ContentSnapshot& snapshot) override;
  void DispatchEnded() override;
  void OnProviderEvent(const umbra::ads::AdProviderEvent& event);
  void Track(const umbra::ads::AdProviderEvent& event);
  void DeliverError();

  umbra::player::Player& player_;
  penumbra::Port& port_;
  umbra::ui::UiDriver& driver_;
  std::weak_ptr<void> player_lifetime_;
  umbra::ads::MediaFileSelectionOptions selection_;
  umbra::ads::TrackingMacroContext macros_;
  std::shared_ptr<umbra::ads::BeaconDispatcher> beacons_;
  umbra::ads::VastDocument document_;
  std::vector<Creative> creatives_;
  std::optional<Creative> active_;
  std::optional<umbra::ads::VastTrackingSession> tracking_;
  umbra::ads::BuiltInAdProvider provider_;
  umbra::ads_ui::AdUiBridge bridge_;
  umbra::ads::AdManager manager_;
  std::function<void(std::string_view)> on_error_;
  std::string error_;
  std::string break_error_;
  std::vector<std::string> scheduled_ids_;
  std::vector<umbra::ui::AdTimelineMarker> markers_;
  umbra::player::Subscription seek_listener_;
  penumbra::MediaTime content_position_ = penumbra::MediaTime::Zero();
  bool content_started_ = false;
  bool content_sought_ = false;
  penumbra::TimeDelta last_position_ = penumbra::TimeDelta::Unknown();
  bool owns_playback_ = false;
  bool start_tracked_ = false;
  bool skipped_ = false;
  bool resumed_ = false;
  bool provider_paused_ = false;
};

}

#endif
