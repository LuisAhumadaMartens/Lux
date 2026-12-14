#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../codec/fixtures.h"
#include "absl/status/status.h"
#include "flv_builder.h"
#include "gtest/gtest.h"
#include "mp4_builder.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/demux/flv_script.h"
#include "umbra/demux/flv_streams.h"

namespace umbra::demux::test {
namespace {

using flv::AmfEcmaArray;
using flv::AmfNumber;
using flv::AmfObject;
using flv::AmfStrictArray;
using flv::AmfString;
using flv::OnMetaData;

Bytes Keyframes(const std::vector<double>& times,
                const std::vector<double>& positions) {
  return AmfObject({{"times", AmfStrictArray(times)},
                    {"filepositions", AmfStrictArray(positions)}});
}

TEST(FlvScriptTest, ReadsTheDurationTheSizeAndTheKeyframeIndex) {
  const Bytes script = OnMetaData(AmfEcmaArray(
      {{"duration", AmfNumber(12.5)},
       {"width", AmfNumber(1280)},
       {"height", AmfNumber(720)},
       {"keyframes", Keyframes({0, 2.5, 5}, {100, 2000, 4000.5})}}));
  const std::optional<FlvMetadata> metadata = ParseFlvMetadata(script);
  ASSERT_TRUE(metadata.has_value());
  EXPECT_EQ(metadata->duration_ms, 12500);
  EXPECT_EQ(metadata->width, 1280);
  EXPECT_EQ(metadata->height, 720);
  ASSERT_EQ(metadata->keyframes.size(), 3U);
  EXPECT_EQ(metadata->keyframes[1],
            (FlvKeyframeEntry{.time_ms = 2500, .file_position = 2000}));
}

TEST(FlvScriptTest, AcceptsAPlainObjectContainer) {
  const std::optional<FlvMetadata> metadata =
      ParseFlvMetadata(OnMetaData(AmfObject({{"duration", AmfNumber(3)}})));
  ASSERT_TRUE(metadata.has_value());
  EXPECT_EQ(metadata->duration_ms, 3000);
  EXPECT_FALSE(metadata->width.has_value());
  EXPECT_TRUE(metadata->keyframes.empty());
}

TEST(FlvScriptTest, IgnoresScriptDataThatIsNotOnMetaData) {
  EXPECT_FALSE(ParseFlvMetadata({}).has_value());
  EXPECT_FALSE(ParseFlvMetadata(Bytes{0, 0, 0}).has_value());
  Bytes other = AmfString("onTextData");
  const Bytes body = AmfObject({{"duration", AmfNumber(3)}});
  other.insert(other.end(), body.begin(), body.end());
  EXPECT_FALSE(ParseFlvMetadata(other).has_value());
  EXPECT_FALSE(ParseFlvMetadata(Bytes{2, 0, 10, 'o', 'n'}).has_value());
}

TEST(FlvScriptTest, DropsValuesThatAreNotUsable) {
  const double inf = std::numeric_limits<double>::infinity();
  const double nan = std::numeric_limits<double>::quiet_NaN();
  for (const double duration : {0.0, -3.0, inf, nan, 1e12}) {
    const auto metadata = ParseFlvMetadata(OnMetaData(AmfEcmaArray(
        {{"duration", AmfNumber(duration)}, {"width", AmfNumber(duration)}})));
    ASSERT_TRUE(metadata.has_value());
    EXPECT_FALSE(metadata->duration_ms.has_value()) << duration;
    EXPECT_FALSE(metadata->width.has_value()) << duration;
  }
  const auto large = ParseFlvMetadata(
      OnMetaData(AmfEcmaArray({{"width", AmfNumber(100000)}})));
  ASSERT_TRUE(large.has_value());
  EXPECT_FALSE(large->width.has_value());
}

TEST(FlvScriptTest, KeepsScalarsWhenTheRestIsMalformed) {
  Bytes script = OnMetaData(
      AmfEcmaArray({{"duration", AmfNumber(4)}, {"width", AmfNumber(320)}}));
  script.resize(script.size() - 3);
  const auto metadata = ParseFlvMetadata(script);
  ASSERT_TRUE(metadata.has_value());
  EXPECT_EQ(metadata->duration_ms, 4000);
  EXPECT_EQ(metadata->width, 320);
}

TEST(FlvScriptTest, DiscardsAnInconsistentKeyframeIndex) {
  const std::vector<std::pair<std::vector<double>, std::vector<double>>> cases =
      {{{0, 1}, {100}},
       {{1, 0}, {100, 200}},
       {{0, 1}, {200, 100}},
       {{0, 1}, {200, 200}},
       {{0, 1}, {5, 200}},
       {{-1, 1}, {100, 200}},
       {{}, {}}};
  for (const auto& [times, positions] : cases) {
    const auto metadata = ParseFlvMetadata(
        OnMetaData(AmfEcmaArray({{"duration", AmfNumber(2)},
                                 {"keyframes", Keyframes(times, positions)}})));
    ASSERT_TRUE(metadata.has_value());
    EXPECT_TRUE(metadata->keyframes.empty());
    EXPECT_EQ(metadata->duration_ms, 2000);
  }
}

TEST(FlvScriptTest, SkipsValuesItDoesNotNeed) {
  const Bytes nested =
      AmfObject({{"a", AmfObject({{"b", AmfStrictArray({1, 2, 3})}})},
                 {"s", AmfString("text")},
                 {"t", Bytes{1, 1}},
                 {"n", Bytes{5}},
                 {"u", Bytes{6}},
                 {"r", Bytes{7, 0, 1}},
                 {"d", Bytes{11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
                 {"l", Bytes{12, 0, 0, 0, 2, 'h', 'i'}},
                 {"x", Bytes{15, 0, 0, 0, 1, '<'}},
                 {"e", AmfEcmaArray({{"k", AmfNumber(1)}})},
                 {"c", Bytes{16, 0, 1, 'C', 0, 0, 9}}});
  const auto metadata = ParseFlvMetadata(OnMetaData(
      AmfEcmaArray({{"extra", nested}, {"duration", AmfNumber(1.5)}})));
  ASSERT_TRUE(metadata.has_value());
  EXPECT_EQ(metadata->duration_ms, 1500);
}

TEST(FlvScriptTest, StopsAtExcessiveNestingWithoutFailingTheFile) {
  Bytes deep = AmfNumber(1);
  for (int level = 0; level < 20; ++level) {
    deep = AmfObject({{"x", deep}});
  }
  const auto metadata = ParseFlvMetadata(
      OnMetaData(AmfEcmaArray({{"duration", AmfNumber(2)}, {"deep", deep}})));
  ASSERT_TRUE(metadata.has_value());
  EXPECT_EQ(metadata->duration_ms, 2000);
}

TEST(FlvScriptTest, RejectsArrayCountsLargerThanTheData) {
  Bytes huge = {10, 0xff, 0xff, 0xff, 0xff};
  const auto metadata = ParseFlvMetadata(
      OnMetaData(AmfEcmaArray({{"duration", AmfNumber(2)},
                               {"keyframes", AmfObject({{"times", huge}})}})));
  ASSERT_TRUE(metadata.has_value());
  EXPECT_TRUE(metadata->keyframes.empty());
  const auto skipped = ParseFlvMetadata(
      OnMetaData(AmfEcmaArray({{"junk", huge}, {"duration", AmfNumber(2)}})));
  ASSERT_TRUE(skipped.has_value());
  EXPECT_FALSE(skipped->duration_ms.has_value());
}

TEST(FlvStreamsTest, ParsesMpegAudioHeaders) {
  const auto mpeg1 = ParseFlvMp3Header(Bytes{0xff, 0xfb, 0x90, 0x64});
  ASSERT_TRUE(mpeg1.has_value());
  EXPECT_EQ(mpeg1->sample_rate, 44100);
  EXPECT_EQ(mpeg1->samples, 1152);
  EXPECT_EQ(mpeg1->channels, 2);
  const auto mpeg2 = ParseFlvMp3Header(Bytes{0xff, 0xf3, 0x90, 0xc0});
  ASSERT_TRUE(mpeg2.has_value());
  EXPECT_EQ(mpeg2->sample_rate, 22050);
  EXPECT_EQ(mpeg2->samples, 576);
  EXPECT_EQ(mpeg2->channels, 1);
  const auto mpeg25 = ParseFlvMp3Header(Bytes{0xff, 0xe3, 0x90, 0x64});
  ASSERT_TRUE(mpeg25.has_value());
  EXPECT_EQ(mpeg25->sample_rate, 11025);
}

TEST(FlvStreamsTest, RejectsInvalidMpegAudioHeaders) {
  EXPECT_FALSE(ParseFlvMp3Header(Bytes{0xff, 0xfb, 0x90}).has_value());
  EXPECT_FALSE(ParseFlvMp3Header(Bytes{0x00, 0xfb, 0x90, 0x64}).has_value());
  EXPECT_FALSE(ParseFlvMp3Header(Bytes{0xff, 0xf9, 0x90, 0x64}).has_value());
  EXPECT_FALSE(ParseFlvMp3Header(Bytes{0xff, 0xfd, 0x90, 0x64}).has_value());
  EXPECT_FALSE(ParseFlvMp3Header(Bytes{0xff, 0xfb, 0x00, 0x64}).has_value());
  EXPECT_FALSE(ParseFlvMp3Header(Bytes{0xff, 0xfb, 0xf0, 0x64}).has_value());
  EXPECT_FALSE(ParseFlvMp3Header(Bytes{0xff, 0xfb, 0x9c, 0x64}).has_value());
}

TEST(FlvStreamsTest, BuildsAnMpegAudioStream) {
  const FlvAudioStream stream = BuildFlvMp3Stream(
      2, FlvMp3Frame{.sample_rate = 48000, .samples = 1152, .channels = 1});
  EXPECT_EQ(stream.info.track_id, 2U);
  EXPECT_EQ(stream.info.codec, penumbra::CodecId::kMp3);
  EXPECT_EQ(stream.timing_rate, 48000);
  EXPECT_EQ(stream.frame_samples, 1152);
  EXPECT_EQ(std::get<penumbra::AudioInfo>(stream.info.format).channel_count, 1);
}

TEST(FlvStreamsTest, BuildsAnAacStream) {
  const auto stream = BuildFlvAacStream(2, FromHex("1190"));
  ASSERT_TRUE(stream.ok());
  EXPECT_EQ(stream->timing_rate, 48000);
  EXPECT_EQ(stream->frame_samples, 1024);
  EXPECT_EQ(stream->info.aac_framing, penumbra::AacFraming::kRaw);
  EXPECT_EQ(stream->info.codec_string, "mp4a.40.2");
  const auto sbr = BuildFlvAacStream(2, FromHex(codec::test_data::kAscAacMono));
  ASSERT_TRUE(sbr.ok());
  EXPECT_EQ(sbr->frame_samples, 1024);
  EXPECT_EQ(BuildFlvAacStream(2, Bytes{}).status().code(),
            absl::StatusCode::kDataLoss);
}

TEST(FlvStreamsTest, RefusesAnUnsupportedVideoCodec) {
  EXPECT_EQ(BuildFlvVideoStream(FlvVideoCodec::kUnsupported, 1, Bytes{1}, 0, 0)
                .status()
                .code(),
            absl::StatusCode::kUnimplemented);
}

TEST(FlvStreamsTest, UsesTheFallbackSizeWithoutAParameterSet) {
  const auto av1 = BuildFlvVideoStream(FlvVideoCodec::kAv1, 1,
                                       FromHex("81000c00"), 640, 360);
  ASSERT_TRUE(av1.ok());
  const auto& video = std::get<penumbra::VideoInfo>(av1->format);
  EXPECT_EQ(video.coded_width, 640);
  EXPECT_EQ(video.coded_height, 360);
}

std::string Binary(uint32_t value, size_t width) {
  std::string text;
  for (size_t bit = width; bit > 0; --bit) {
    text.push_back(((value >> (bit - 1)) & 1U) != 0 ? '1' : '0');
  }
  return text;
}

Bytes Pack(const std::string& bits) {
  Bytes bytes;
  for (size_t index = 0; index < bits.size(); index += 8) {
    uint8_t value = 0;
    for (size_t bit = 0; bit < 8; ++bit) {
      value = static_cast<uint8_t>(value << 1U);
      if (index + bit < bits.size() && bits[index + bit] == '1') {
        value |= 1U;
      }
    }
    bytes.push_back(value);
  }
  return bytes;
}

TEST(FlvStreamsTest, ReadsTheVp9KeyframeSize) {
  Bytes profile0 = {0x82, 0x49, 0x83, 0x42};
  Bytes size0 = Pack("0100" + Binary(1919, 16) + Binary(1079, 16));
  profile0.insert(profile0.end(), size0.begin(), size0.end());
  const auto first = ReadVp9KeyframeSize(profile0);
  ASSERT_TRUE(first.has_value());
  EXPECT_EQ(first->first, 1920);
  EXPECT_EQ(first->second, 1080);

  Bytes profile2 = {0x92, 0x49, 0x83, 0x42};
  Bytes size2 = Pack("00100" + Binary(639, 16) + Binary(359, 16));
  profile2.insert(profile2.end(), size2.begin(), size2.end());
  const auto second = ReadVp9KeyframeSize(profile2);
  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(second->first, 640);
  EXPECT_EQ(second->second, 360);

  Bytes profile1 = {0xa2, 0x49, 0x83, 0x42};
  Bytes size1 = Pack(
      "010"
      "0"
      "110" +
      Binary(255, 16) + Binary(127, 16));
  profile1.insert(profile1.end(), size1.begin(), size1.end());
  const auto third = ReadVp9KeyframeSize(profile1);
  ASSERT_TRUE(third.has_value());
  EXPECT_EQ(third->first, 256);
  EXPECT_EQ(third->second, 128);
}

TEST(FlvStreamsTest, RejectsFramesWithoutAKeyframeSize) {
  EXPECT_FALSE(ReadVp9KeyframeSize(Bytes{}).has_value());
  EXPECT_FALSE(ReadVp9KeyframeSize(Bytes{0x00, 0x49, 0x83, 0x42}).has_value());
  EXPECT_FALSE(ReadVp9KeyframeSize(Bytes{0x86, 0x00}).has_value());
  EXPECT_FALSE(ReadVp9KeyframeSize(Bytes{0x8a, 0x49, 0x83, 0x42, 0, 0, 0, 0, 0})
                   .has_value());
  EXPECT_FALSE(ReadVp9KeyframeSize(Bytes{0x82, 0x49, 0x83, 0x43, 0, 0, 0, 0, 0})
                   .has_value());
  EXPECT_FALSE(
      ReadVp9KeyframeSize(Bytes{0x82, 0x49, 0x83, 0x42, 0x40}).has_value());
}

}
}
