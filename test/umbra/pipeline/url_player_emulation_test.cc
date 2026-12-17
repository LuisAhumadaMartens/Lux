#include "umbra/pipeline/url_player_emulation.h"

#include <algorithm>
#include <cstddef>
#include <set>
#include <string_view>
#include <utility>

#include "gtest/gtest.h"
#include "penumbra/interface/url_player_types.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/pipeline/url_player_emulation_table.h"

namespace umbra::pipeline {
namespace {

penumbra::UrlPlayerCapabilities Bare() {
  penumbra::UrlPlayerCapabilities capabilities;
  capabilities.supported = true;
  capabilities.protocols.hls = true;
  capabilities.minimum_rate = 0.5;
  capabilities.maximum_rate = 2.0;
  capabilities.max_players = 1;
  return capabilities;
}

penumbra::UrlPlayerCapabilities With(UrlPlayerFeature feature) {
  penumbra::UrlPlayerCapabilities capabilities = Bare();
  penumbra::UrlPlayerFeatures& features = capabilities.features;
  switch (feature) {
    case UrlPlayerFeature::kNone:
      break;
    case UrlPlayerFeature::kExternalPlayback:
      features.external_playback = true;
      break;
    case UrlPlayerFeature::kInterstitials:
      features.interstitials = true;
      break;
    case UrlPlayerFeature::kAudioSelection:
      features.audio_selection = true;
      break;
    case UrlPlayerFeature::kTextSelection:
      features.text_selection = true;
      break;
    case UrlPlayerFeature::kVideoCeiling:
      features.video_ceiling = true;
      break;
    case UrlPlayerFeature::kPitchControl:
      features.pitch_control = true;
      break;
    case UrlPlayerFeature::kFastSeek:
      features.fast_seek = true;
      break;
    case UrlPlayerFeature::kWallClock:
      features.wall_clock = true;
      break;
  }
  return capabilities;
}

void ExpectGap(const base::ErrorDetail& detail, const UrlPlayerGapRow& row) {
  EXPECT_EQ(detail.code, base::ErrorCode::kUrlPlayerApiGap);
  EXPECT_EQ(detail.category, base::ErrorCategory::kPlayer);
  EXPECT_EQ(detail.severity, base::ErrorSeverity::kDegraded);
  EXPECT_FALSE(detail.retryable);
  EXPECT_EQ(detail.context.at("gap"), row.id);
  EXPECT_EQ(detail.context.at("member"), row.member);
}

const UrlPlayerMemberRow* FindMember(const UrlPlayerGapRow& row) {
  for (const UrlPlayerMemberRow& candidate : kUrlPlayerMembers) {
    if (candidate.kind == row.kind && candidate.name == row.member) {
      return &candidate;
    }
  }
  return nullptr;
}

TEST(UrlPlayerEmulationTest, EveryGapBelongsToAMemberOfTheTable) {
  std::set<std::string_view> identifiers;
  for (const UrlPlayerGapRow& row : kUrlPlayerGaps) {
    EXPECT_TRUE(identifiers.insert(row.id).second) << row.id;
    EXPECT_EQ(&UrlPlayerGapInfo(row.gap), &row);
    const UrlPlayerMemberRow* const member = FindMember(row);
    ASSERT_NE(member, nullptr) << row.id;
    EXPECT_EQ(member->support == UrlPlayerSupport::kGap,
              row.rule == UrlPlayerGapRule::kAlways)
        << row.id;
    EXPECT_EQ(row.feature != UrlPlayerFeature::kNone,
              row.rule == UrlPlayerGapRule::kWithoutFeature)
        << row.id;
    ExpectGap(UrlPlayerGapDetail(row.gap), row);
  }
  for (const UrlPlayerMemberRow& member : kUrlPlayerMembers) {
    if (member.support != UrlPlayerSupport::kGap) {
      continue;
    }
    EXPECT_TRUE(std::ranges::any_of(kUrlPlayerGaps,
                                    [&member](const UrlPlayerGapRow& row) {
                                      return row.kind == member.kind &&
                                             row.member == member.name &&
                                             row.rule ==
                                                 UrlPlayerGapRule::kAlways;
                                    }))
        << member.name;
  }
}

TEST(UrlPlayerEmulationTest, AnUnconditionalGapIsAGapOnEveryPort) {
  size_t checked = 0;
  for (const UrlPlayerGapRow& row : kUrlPlayerGaps) {
    if (row.rule != UrlPlayerGapRule::kAlways) {
      continue;
    }
    ++checked;
    penumbra::UrlPlayerCapabilities full = Bare();
    full.features = {.external_playback = true,
                     .interstitials = true,
                     .audio_selection = true,
                     .text_selection = true,
                     .video_ceiling = true,
                     .pitch_control = true,
                     .fast_seek = true,
                     .wall_clock = true};
    for (const auto& capabilities : {Bare(), full}) {
      const auto detail = CheckUrlPlayerGap(row.gap, capabilities);
      ASSERT_TRUE(detail.has_value()) << row.id;
      ExpectGap(*detail, row);
    }
  }
  EXPECT_GT(checked, 0U);
  const auto manual =
      CheckUrlPlayerGap(UrlPlayerGap::kSelectVideoTrack, Bare());
  ASSERT_TRUE(manual.has_value());
  EXPECT_EQ(manual->context.at("member"), "SelectVideoTrack");
}

TEST(UrlPlayerEmulationTest, AFeatureGapFollowsTheDeclaredFeature) {
  size_t checked = 0;
  for (const UrlPlayerGapRow& row : kUrlPlayerGaps) {
    if (row.rule != UrlPlayerGapRule::kWithoutFeature) {
      continue;
    }
    ++checked;
    const auto without = CheckUrlPlayerGap(row.gap, Bare());
    ASSERT_TRUE(without.has_value()) << row.id;
    ExpectGap(*without, row);
    EXPECT_FALSE(CheckUrlPlayerGap(row.gap, With(row.feature)).has_value())
        << row.id;
    EXPECT_FALSE(UrlPlayerHasFeature(Bare().features, row.feature));
    EXPECT_TRUE(UrlPlayerHasFeature(With(row.feature).features, row.feature));
  }
  EXPECT_EQ(checked, 3U);
  EXPECT_TRUE(CheckUrlPlayerGap(UrlPlayerGap::kSelectAudioTrack, Bare()));
  EXPECT_TRUE(CheckUrlPlayerGap(UrlPlayerGap::kSelectTextTrack, Bare()));
  EXPECT_TRUE(CheckUrlPlayerGap(UrlPlayerGap::kPreservesPitchOff, Bare()));
  EXPECT_TRUE(UrlPlayerHasFeature({}, UrlPlayerFeature::kNone));
}

TEST(UrlPlayerEmulationTest, ARateGapFollowsTheDeclaredRange) {
  const penumbra::UrlPlayerCapabilities capabilities = Bare();
  for (const double rate : {0.0, 0.5, 1.0, 2.0}) {
    EXPECT_FALSE(CheckUrlPlayerRate(rate, capabilities).has_value()) << rate;
  }
  for (const double rate : {0.25, 2.5, 16.0}) {
    const auto detail = CheckUrlPlayerRate(rate, capabilities);
    ASSERT_TRUE(detail.has_value()) << rate;
    ExpectGap(*detail, UrlPlayerGapInfo(UrlPlayerGap::kPlaybackRateRange));
    EXPECT_EQ(detail->context.at("minimum_rate"), "0.5");
    EXPECT_EQ(detail->context.at("maximum_rate"), "2");
  }
  EXPECT_FALSE(
      CheckUrlPlayerGap(UrlPlayerGap::kPlaybackRateRange, capabilities));
}

TEST(UrlPlayerEmulationTest, UnhonouredSettingsAreGapsByPrefix) {
  for (const std::string_view key :
       {"abr.max_height", "buffer.forward_goal_ms", "decode.hardware",
        "hls.anything", "live.target_latency_ms", "network.http.user_agent",
        "playback.seek.fast_mode_snap", "playback.sync.audio_offset_ms",
        "streaming.failover.enabled"}) {
    EXPECT_FALSE(UrlPlayerHonoursSetting(key)) << key;
    const auto detail = CheckUrlPlayerSetting(key);
    ASSERT_TRUE(detail.has_value()) << key;
    ExpectGap(*detail, UrlPlayerGapInfo(UrlPlayerGap::kUnhonouredSetting));
    EXPECT_EQ(detail->context.at("setting"), key);
  }
  for (const std::string_view key :
       {"playback.path", "playback.seek.default_mode",
        "playback.seek.fast_mode_snap_other", "playback.preserves_pitch",
        "playback.rate.max", "text.font_scale", "ui.pip.enabled",
        "tracks.audio.preferred_languages", "abr", "liveness.flag"}) {
    EXPECT_TRUE(UrlPlayerHonoursSetting(key)) << key;
    EXPECT_FALSE(CheckUrlPlayerSetting(key).has_value()) << key;
  }
  EXPECT_FALSE(
      CheckUrlPlayerGap(UrlPlayerGap::kUnhonouredSetting, Bare()).has_value());
  EXPECT_TRUE(std::ranges::is_sorted(kUrlPlayerUnhonouredSettings));
}

}
}
