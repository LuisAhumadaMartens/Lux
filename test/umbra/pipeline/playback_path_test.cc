#include "umbra/pipeline/playback_path.h"

#include <variant>

#include "gtest/gtest.h"
#include "penumbra/interface/url_player_types.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/source/source_type.h"

namespace umbra::pipeline {
namespace {

using settings::PlaybackPath;
using source::SourceType;

penumbra::UrlPlayerCapabilities UrlPlayer(bool external_playback = true,
                                          bool interstitials = false) {
  penumbra::UrlPlayerCapabilities capabilities;
  capabilities.supported = true;
  capabilities.protocols.hls = true;
  capabilities.features.external_playback = external_playback;
  capabilities.features.interstitials = interstitials;
  capabilities.max_players = 1;
  return capabilities;
}

PlaybackPathRequest Request(PlaybackPath preference, SourceType type,
                            penumbra::UrlPlayerCapabilities capabilities,
                            PlaybackPathNeeds needs = {}) {
  return {.preference = preference,
          .source_type = type,
          .capabilities = capabilities,
          .needs = needs};
}

PlaybackPathDecision Decision(const PlaybackPathResult& result) {
  const auto* decision = std::get_if<PlaybackPathDecision>(&result);
  EXPECT_NE(decision, nullptr);
  return decision == nullptr ? PlaybackPathDecision{} : *decision;
}

TEST(PlaybackPathTest, AutoUsesThePipelineWhenNothingNeedsTheUrlPlayer) {
  for (const SourceType type : {SourceType::kHls, SourceType::kDash}) {
    EXPECT_EQ(Decision(SelectPlaybackPath(
                  Request(PlaybackPath::kAuto, type, UrlPlayer()))),
              (PlaybackPathDecision{PlaybackPathChoice::kPipeline,
                                    PlaybackPathReason::kDefault}));
  }
}

TEST(PlaybackPathTest, AutoSelectsTheUrlPlayerForExternalPlaybackOfHls) {
  EXPECT_EQ(Decision(SelectPlaybackPath(
                Request(PlaybackPath::kAuto, SourceType::kHls, UrlPlayer(),
                        {.external_playback = true, .interstitials = false}))),
            (PlaybackPathDecision{PlaybackPathChoice::kUrlPlayer,
                                  PlaybackPathReason::kExternalPlayback}));
}

TEST(PlaybackPathTest, AutoSelectsTheUrlPlayerForInterstitialsWhenDeclared) {
  const PlaybackPathNeeds needs{.external_playback = false,
                                .interstitials = true};
  EXPECT_EQ(Decision(SelectPlaybackPath(Request(
                PlaybackPath::kAuto, SourceType::kHls, UrlPlayer(), needs))),
            (PlaybackPathDecision{PlaybackPathChoice::kPipeline,
                                  PlaybackPathReason::kNoUrlPlayer}));
  EXPECT_EQ(
      Decision(SelectPlaybackPath(Request(PlaybackPath::kAuto, SourceType::kHls,
                                          UrlPlayer(true, true), needs))),
      (PlaybackPathDecision{PlaybackPathChoice::kUrlPlayer,
                            PlaybackPathReason::kInterstitials}));
}

TEST(PlaybackPathTest, InterstitialsDoNotSelectTheUrlPlayerForDash) {
  EXPECT_EQ(Decision(SelectPlaybackPath(Request(
                PlaybackPath::kAuto, SourceType::kDash, UrlPlayer(true, true),
                {.external_playback = false, .interstitials = true}))),
            (PlaybackPathDecision{PlaybackPathChoice::kPipeline,
                                  PlaybackPathReason::kUnsupportedSource}));
}

TEST(PlaybackPathTest, ExternalPlaybackIsTheReasonWhenBothNeedsAreServed) {
  EXPECT_EQ(Decision(SelectPlaybackPath(Request(
                PlaybackPath::kAuto, SourceType::kHls, UrlPlayer(true, true),
                {.external_playback = true, .interstitials = true}))),
            (PlaybackPathDecision{PlaybackPathChoice::kUrlPlayer,
                                  PlaybackPathReason::kExternalPlayback}));
  EXPECT_EQ(Decision(SelectPlaybackPath(Request(
                PlaybackPath::kAuto, SourceType::kHls, UrlPlayer(false, true),
                {.external_playback = true, .interstitials = true}))),
            (PlaybackPathDecision{PlaybackPathChoice::kUrlPlayer,
                                  PlaybackPathReason::kInterstitials}));
}

TEST(PlaybackPathTest, AutoKeepsThePipelineWhenThePortHasNoUrlPlayer) {
  const PlaybackPathNeeds needs{.external_playback = true,
                                .interstitials = false};
  EXPECT_EQ(Decision(SelectPlaybackPath(
                Request(PlaybackPath::kAuto, SourceType::kHls, {}, needs))),
            (PlaybackPathDecision{PlaybackPathChoice::kPipeline,
                                  PlaybackPathReason::kNoUrlPlayer}));
  EXPECT_EQ(
      Decision(SelectPlaybackPath(Request(PlaybackPath::kAuto, SourceType::kHls,
                                          UrlPlayer(false), needs))),
      (PlaybackPathDecision{PlaybackPathChoice::kPipeline,
                            PlaybackPathReason::kNoUrlPlayer}));
}

TEST(PlaybackPathTest, AutoKeepsThePipelineForASourceThatIsNotHls) {
  const PlaybackPathNeeds needs{.external_playback = true,
                                .interstitials = false};
  for (const SourceType type :
       {SourceType::kDash, SourceType::kMp4, SourceType::kMpegTs}) {
    EXPECT_EQ(Decision(SelectPlaybackPath(
                  Request(PlaybackPath::kAuto, type, UrlPlayer(), needs))),
              (PlaybackPathDecision{PlaybackPathChoice::kPipeline,
                                    PlaybackPathReason::kUnsupportedSource}));
  }
  penumbra::UrlPlayerCapabilities no_hls = UrlPlayer();
  no_hls.protocols.hls = false;
  EXPECT_EQ(Decision(SelectPlaybackPath(
                Request(PlaybackPath::kAuto, SourceType::kHls, no_hls, needs))),
            (PlaybackPathDecision{PlaybackPathChoice::kPipeline,
                                  PlaybackPathReason::kUnsupportedSource}));
}

TEST(PlaybackPathTest, ARequestedPipelineIgnoresEveryNeed) {
  EXPECT_EQ(Decision(SelectPlaybackPath(
                Request(PlaybackPath::kPipeline, SourceType::kHls, UrlPlayer(),
                        {.external_playback = true, .interstitials = true}))),
            (PlaybackPathDecision{PlaybackPathChoice::kPipeline,
                                  PlaybackPathReason::kRequested}));
}

TEST(PlaybackPathTest, ARequestedUrlPlayerPlaysHlsWithoutANeed) {
  EXPECT_EQ(Decision(SelectPlaybackPath(Request(
                PlaybackPath::kAvplayer, SourceType::kHls, UrlPlayer(false)))),
            (PlaybackPathDecision{PlaybackPathChoice::kUrlPlayer,
                                  PlaybackPathReason::kRequested}));
}

TEST(PlaybackPathTest, ARequestedUrlPlayerFailsVisiblyWhenItCannotPlay) {
  const auto missing = SelectPlaybackPath(
      Request(PlaybackPath::kAvplayer, SourceType::kHls, {}));
  const auto* no_player = std::get_if<base::ErrorDetail>(&missing);
  ASSERT_NE(no_player, nullptr);
  EXPECT_EQ(no_player->code, base::ErrorCode::kPlaybackPathUnavailable);
  EXPECT_EQ(no_player->severity, base::ErrorSeverity::kFatal);
  EXPECT_EQ(no_player->context.at("path"), "url_player");
  EXPECT_EQ(no_player->context.at("reason"), "no_url_player");

  const auto dash = SelectPlaybackPath(
      Request(PlaybackPath::kAvplayer, SourceType::kDash, UrlPlayer()));
  const auto* unsupported = std::get_if<base::ErrorDetail>(&dash);
  ASSERT_NE(unsupported, nullptr);
  EXPECT_EQ(unsupported->code, base::ErrorCode::kPlaybackPathUnavailable);
  EXPECT_EQ(unsupported->context.at("reason"), "unsupported_source");
}

TEST(PlaybackPathTest, NamesAreStable) {
  EXPECT_EQ(PlaybackPathName(PlaybackPathChoice::kPipeline), "pipeline");
  EXPECT_EQ(PlaybackPathName(PlaybackPathChoice::kUrlPlayer), "url_player");
  EXPECT_EQ(PlaybackPathReasonName(PlaybackPathReason::kDefault), "default");
  EXPECT_EQ(PlaybackPathReasonName(PlaybackPathReason::kRequested),
            "requested");
  EXPECT_EQ(PlaybackPathReasonName(PlaybackPathReason::kExternalPlayback),
            "external_playback");
  EXPECT_EQ(PlaybackPathReasonName(PlaybackPathReason::kInterstitials),
            "interstitials");
  EXPECT_EQ(PlaybackPathReasonName(PlaybackPathReason::kNoUrlPlayer),
            "no_url_player");
  EXPECT_EQ(PlaybackPathReasonName(PlaybackPathReason::kUnsupportedSource),
            "unsupported_source");
}

TEST(ClassifyPlaybackSourceTest, AHintWinsOverTheExtension) {
  EXPECT_EQ(ClassifyPlaybackSource("https://h.test/a.mpd", "hls"),
            SourceType::kHls);
  EXPECT_EQ(ClassifyPlaybackSource("https://h.test/a", "dash"),
            SourceType::kDash);
}

TEST(ClassifyPlaybackSourceTest, ManifestExtensionsAreRecognisedWithoutAHint) {
  EXPECT_EQ(ClassifyPlaybackSource("https://h.test/v/master.m3u8?t=1", ""),
            SourceType::kHls);
  EXPECT_EQ(ClassifyPlaybackSource("https://h.test/v/LIST.M3U", "auto"),
            SourceType::kHls);
  EXPECT_EQ(ClassifyPlaybackSource("https://h.test/v/manifest.mpd", ""),
            SourceType::kDash);
}

TEST(ClassifyPlaybackSourceTest, OtherSourcesAreUnclassified) {
  EXPECT_FALSE(ClassifyPlaybackSource("https://h.test/v/movie.mp4", ""));
  EXPECT_FALSE(ClassifyPlaybackSource("https://h.test/v/stream", ""));
  EXPECT_FALSE(ClassifyPlaybackSource("", ""));
}

}
}
