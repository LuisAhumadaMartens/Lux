#include <memory>
#include <optional>

#include "gtest/gtest.h"
#include "penumbra/interface/port_types.h"
#include "player_fixture.h"
#include "umbra/player/player.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_routing.h"

namespace umbra::player {
namespace {

class PlayerCaptionPreferencesTest : public test::PlayerFixture {};

TEST_F(PlayerCaptionPreferencesTest,
       SystemCaptionOptInUsesThePreferenceAtEachLoad) {
  Create();
  const auto set_system_preference = [this](std::optional<bool> enabled) {
    penumbra::CaptionPreferences preferences;
    preferences.enabled = enabled;
    static_cast<void>(port_.SignalCaptionPreferences(preferences));
  };
  const auto add_default_caption = [this] {
    std::shared_ptr<TextTrack> track;
    Do([&] {
      track = player_->AddTextTrack(TextTrackKind::kCaptions, "CC1", "");
      internal::CeaCaptionSelection& selection =
          *resolved_text_options_.back().cea_selection;
      selection.AddCandidate(false, 1, track);
    });
    return track;
  };

  set_system_preference(true);
  SetSrc("https://example.test/default.m3u8");
  const auto default_track = add_default_caption();
  EXPECT_EQ(default_track->mode(), TextTrackMode::kDisabled);

  Do([this] {
    ASSERT_FALSE(
        player_->settings().Set("text.follow_system_preference", true));
  });
  EXPECT_EQ(default_track->mode(), TextTrackMode::kDisabled);

  SetSrc("https://example.test/opted-in.m3u8");
  const auto opted_in_track = add_default_caption();
  EXPECT_EQ(opted_in_track->mode(), TextTrackMode::kShowing);
  Do([this] {
    ASSERT_FALSE(player_->settings().SetUser("text.enabled", false));
  });
  EXPECT_EQ(opted_in_track->mode(), TextTrackMode::kDisabled);
  Do([this] { ASSERT_FALSE(player_->settings().ResetUser("text.enabled")); });

  set_system_preference(false);
  SetSrc("https://example.test/system-off.m3u8");
  EXPECT_EQ(add_default_caption()->mode(), TextTrackMode::kDisabled);

  set_system_preference(std::nullopt);
  SetSrc("https://example.test/system-unavailable.m3u8");
  EXPECT_EQ(add_default_caption()->mode(), TextTrackMode::kDisabled);
}

}
}
