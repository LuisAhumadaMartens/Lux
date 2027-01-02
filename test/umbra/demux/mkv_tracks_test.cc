#include "umbra/demux/mkv_tracks.h"

#include <absl/status/status.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/demux/mkv_elements.h"

namespace umbra::demux {
namespace {

constexpr std::array<std::uint8_t, 24> kAlacPrivate{
    0x00, 0x00, 0x10, 0x00, 0x00, 0x10, 0x28, 0x0A, 0x0E, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x20, 0x04, 0x00, 0x0B, 0xB8, 0x00, 0x00, 0x00, 0xBB, 0x80,
};

TEST(MkvTrackConfigTest, NormalisesRawAndWrappedAlacCodecPrivate) {
  std::vector<std::uint8_t> payload(4, 0);
  payload.insert(payload.end(), kAlacPrivate.begin(), kAlacPrivate.end());
  std::vector<std::uint8_t> atom{0, 0, 0, 36, 'a', 'l', 'a', 'c'};
  atom.insert(atom.end(), payload.begin(), payload.end());
  const std::vector<std::uint8_t> raw(kAlacPrivate.begin(), kAlacPrivate.end());

  for (const auto& private_data : {raw, payload, atom}) {
    SCOPED_TRACE(private_data.size());
    MkvTrack track;
    track.number = 2;
    track.type = kTrackTypeAudio;
    track.codec_id = "A_ALAC";
    track.codec_private = private_data;

    const auto config =
        BuildTrackConfig(track, penumbra::Rational::Of(1, 1000));

    ASSERT_TRUE(config.ok()) << config.status();
    ASSERT_TRUE(config->has_value());
    const penumbra::StreamInfo& stream = (*config)->stream;
    EXPECT_EQ(stream.codec, penumbra::CodecId::kAlac);
    EXPECT_EQ(stream.codec_string, "alac");
    EXPECT_TRUE(std::ranges::equal(stream.codec_config.span(), payload));
    const auto* audio = std::get_if<penumbra::AudioInfo>(&stream.format);
    ASSERT_NE(audio, nullptr);
    EXPECT_EQ(audio->sample_rate, 48000);
    EXPECT_EQ(audio->channel_count, 1);
    EXPECT_EQ(audio->sample_format, penumbra::SampleFormat::kS16);
  }
}

TEST(MkvTrackConfigTest, RejectsTruncatedAlacCodecPrivate) {
  MkvTrack track;
  track.number = 2;
  track.type = kTrackTypeAudio;
  track.codec_id = "A_ALAC";
  track.codec_private.assign(kAlacPrivate.begin(), kAlacPrivate.end());
  track.codec_private.pop_back();

  const auto config = BuildTrackConfig(track, penumbra::Rational::Of(1, 1000));

  EXPECT_EQ(config.status().code(), absl::StatusCode::kDataLoss);
}

TEST(MkvTrackConfigTest, ExposesAssCodecPrivateAsTextTrackConfiguration) {
  MkvTrack track;
  track.number = 4;
  track.type = kTrackTypeSubtitle;
  track.codec_id = "S_TEXT/ASS";
  track.codec_private = {'[', 'E', 'v', 'e', 'n', 't', 's', ']'};
  track.language = "jpn";

  const auto config = BuildTrackConfig(track, penumbra::Rational::Of(1, 1000));

  ASSERT_TRUE(config.ok());
  ASSERT_TRUE(config->has_value());
  EXPECT_EQ((*config)->stream.track_id, 4U);
  EXPECT_EQ((*config)->stream.codec_string, "ass");
  EXPECT_EQ((*config)->stream.language, "jpn");
  EXPECT_EQ((*config)->stream.type(), penumbra::StreamType::kText);
  EXPECT_EQ((*config)->stream.codec_config.span().size(),
            track.codec_private.size());
}

TEST(MkvTrackConfigTest, ExposesSsaSubtitleTrack) {
  MkvTrack track;
  track.number = 2;
  track.type = kTrackTypeSubtitle;
  track.codec_id = "S_TEXT/SSA";

  const auto config = BuildTrackConfig(track, penumbra::Rational::Of(1, 1000));

  ASSERT_TRUE(config.ok());
  ASSERT_TRUE(config->has_value());
  EXPECT_EQ((*config)->stream.codec_string, "ssa");
  EXPECT_TRUE(
      std::holds_alternative<penumbra::TextInfo>((*config)->stream.format));
}

TEST(MkvTrackConfigTest, ExposesSrtAndWebVttSubtitleTracks) {
  for (const auto& [codec_id, codec_string] :
       {std::pair{"S_TEXT/UTF8", "srt"},
        std::pair{"S_TEXT/WEBVTT", "webvtt"}}) {
    MkvTrack track;
    track.number = 3;
    track.type = kTrackTypeSubtitle;
    track.codec_id = codec_id;
    track.language = "en";

    const auto config =
        BuildTrackConfig(track, penumbra::Rational::Of(1, 1000));

    ASSERT_TRUE(config.ok());
    ASSERT_TRUE(config->has_value());
    EXPECT_EQ((*config)->stream.codec_string, codec_string);
    EXPECT_EQ((*config)->stream.language, "en");
    EXPECT_EQ((*config)->stream.type(), penumbra::StreamType::kText);
  }
}

TEST(MkvTrackConfigTest, ExposesWebMWebVttTracksByKind) {
  struct Case {
    const char* codec_id;
    uint64_t type;
    const char* codec_string;
  };
  for (const Case& item : {Case{.codec_id = "D_WEBVTT/SUBTITLES",
                                .type = kTrackTypeSubtitle,
                                .codec_string = "webvtt"},
                           Case{.codec_id = "D_WEBVTT/CAPTIONS",
                                .type = kTrackTypeSubtitle,
                                .codec_string = "webvtt/captions"},
                           Case{.codec_id = "D_WEBVTT/DESCRIPTIONS",
                                .type = kTrackTypeMetadata,
                                .codec_string = "webvtt/descriptions"},
                           Case{.codec_id = "D_WEBVTT/METADATA",
                                .type = kTrackTypeMetadata,
                                .codec_string = "webvtt/metadata"}}) {
    SCOPED_TRACE(item.codec_id);
    MkvTrack track;
    track.number = 5;
    track.type = item.type;
    track.codec_id = item.codec_id;

    const auto config =
        BuildTrackConfig(track, penumbra::Rational::Of(1, 1000));

    ASSERT_TRUE(config.ok());
    ASSERT_TRUE(config->has_value());
    EXPECT_EQ((*config)->stream.codec_string, item.codec_string);
    EXPECT_EQ((*config)->stream.type(), penumbra::StreamType::kText);
    EXPECT_FALSE((*config)->webvtt_block_additions);
  }
}

TEST(MkvTrackConfigTest, KeepsTheMatroskaWebVttHeaderAndReadsAdditions) {
  MkvTrack track;
  track.number = 6;
  track.type = kTrackTypeSubtitle;
  track.codec_id = "S_TEXT/WEBVTT";
  track.codec_private = {'W', 'E', 'B', 'V', 'T', 'T'};

  const auto config = BuildTrackConfig(track, penumbra::Rational::Of(1, 1000));

  ASSERT_TRUE(config.ok());
  ASSERT_TRUE(config->has_value());
  EXPECT_TRUE((*config)->webvtt_block_additions);
  EXPECT_EQ((*config)->stream.codec_config.span().size(),
            track.codec_private.size());
}

TEST(MkvTrackConfigTest, SkipsWebVttCodecsOnTheWrongTrackType) {
  for (const auto& [codec_id, type] :
       {std::pair{"D_WEBVTT/SUBTITLES", kTrackTypeAudio},
        std::pair{"D_WEBVTT/CHAPTERS", kTrackTypeSubtitle},
        std::pair{"S_TEXT/WEBVTT", kTrackTypeMetadata}}) {
    SCOPED_TRACE(codec_id);
    MkvTrack track;
    track.number = 7;
    track.type = type;
    track.codec_id = codec_id;

    const auto config =
        BuildTrackConfig(track, penumbra::Rational::Of(1, 1000));

    ASSERT_TRUE(config.ok());
    EXPECT_FALSE(config->has_value());
  }
}

}
}
