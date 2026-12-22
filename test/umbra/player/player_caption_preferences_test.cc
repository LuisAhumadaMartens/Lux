#include <memory>
#include <optional>
#include <string>
#include <vector>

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

TEST_F(PlayerCaptionPreferencesTest, SystemOptInSelectsAManifestSubtitleTrack) {
  Create();
  penumbra::CaptionPreferences preferences;
  preferences.enabled = true;
  static_cast<void>(port_.SignalCaptionPreferences(preferences));
  Do([this] {
    ASSERT_FALSE(
        player_->settings().Set("text.follow_system_preference", true));
    ASSERT_FALSE(player_->settings().Set("text.auto_select",
                                         std::string("preferred_language")));
    ASSERT_FALSE(player_->settings().Set("tracks.audio.preferred_languages",
                                         std::vector<std::string>{"fr"}));
  });
  SetSrc("https://example.test/subtitles.m3u8");
  std::shared_ptr<TextTrack> english;
  std::shared_ptr<TextTrack> french;
  Do([&] {
    english = player_->AddTextTrack(TextTrackKind::kSubtitles, "English", "en");
    french = player_->AddTextTrack(TextTrackKind::kSubtitles, "French", "fr");
    internal::CeaCaptionSelection& selection =
        *resolved_text_options_.back().cea_selection;
    selection.AddManifestCandidate(english, true, false);
    selection.AddManifestCandidate(french, false, false);
  });
  EXPECT_EQ(french->mode(), TextTrackMode::kShowing);
  EXPECT_EQ(english->mode(), TextTrackMode::kDisabled);

  Do([this] {
    ASSERT_FALSE(
        player_->settings().Set("text.auto_select", std::string("none")));
  });
  EXPECT_EQ(french->mode(), TextTrackMode::kDisabled);
}

TEST_F(PlayerCaptionPreferencesTest, SubtitleTracksStayOffWithoutTheOptIn) {
  Create();
  penumbra::CaptionPreferences preferences;
  preferences.enabled = true;
  static_cast<void>(port_.SignalCaptionPreferences(preferences));
  SetSrc("https://example.test/subtitles.m3u8");
  std::shared_ptr<TextTrack> english;
  Do([&] {
    english = player_->AddTextTrack(TextTrackKind::kSubtitles, "English", "en");
    resolved_text_options_.back().cea_selection->AddManifestCandidate(
        english, true, false);
  });
  EXPECT_EQ(english->mode(), TextTrackMode::kDisabled);
}

}
}
