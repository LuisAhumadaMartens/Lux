#include "penumbra/android/audio_codec_input.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::android {
namespace {

using Bytes = std::vector<uint8_t>;

StreamInfo Audio(CodecId codec, const Bytes& config = {}) {
  StreamInfo info;
  info.track_id = 1;
  info.codec = codec;
  info.codec_config = SharedBytes::Copy(config);
  info.format = AudioInfo{.sample_rate = 48'000,
                          .channel_count = 2,
                          .channel_mask = 0,
                          .sample_format = SampleFormat::kF32};
  return info;
}

Bytes Join(std::string_view prefix, const Bytes& rest) {
  Bytes joined(prefix.begin(), prefix.end());
  joined.insert(joined.end(), rest.begin(), rest.end());
  return joined;
}

const Bytes& StreamInfoBlock() {
  static const Bytes* const block =
      new Bytes{0x10, 0x00, 0x10, 0x00, 0, 0, 0, 0, 0, 0, 0x0A, 0xC4,
                0x42, 0xF0, 0,    0,    0, 0, 0, 0, 0, 0, 0,    0,
                0,    0,    0,    0,    0, 0, 0, 0, 0, 0};
  return *block;
}

Bytes OpusHead() {
  return Join("OpusHead", {1, 2, 0x38, 0x01, 0x80, 0xBB, 0, 0, 0, 0, 0});
}

Bytes Delay() { return {0xA0, 0x2E, 0x63, 0, 0, 0, 0, 0}; }

Bytes PreRoll() { return {0x00, 0xB4, 0xC4, 0x04, 0, 0, 0, 0}; }

Bytes AlacRecord() {
  return {0x00, 0x00, 0x10, 0x00, 0x00, 0x10, 0x28, 0x0A,
          0x0E, 0x02, 0x00, 0x00, 0x00, 0x00, 0x40, 0x04,
          0x00, 0x17, 0x70, 0x00, 0x00, 0x00, 0xBB, 0x80};
}

TEST(AudioCodecInputTest, AlacPassesTheSpecificConfigWithoutTheBoxHeader) {
  Bytes box = {0, 0, 0, 0};
  const Bytes record = AlacRecord();
  box.insert(box.end(), record.begin(), record.end());
  const auto setup = DescribeAudioInput(Audio(CodecId::kAlac, box));
  ASSERT_TRUE(setup.ok()) << setup.status();
  EXPECT_EQ(setup->mime, "audio/alac");
  EXPECT_EQ(setup->codec_specific_data, std::vector<Bytes>{record});
}

TEST(AudioCodecInputTest, ADamagedAlacConfigIsRefused) {
  EXPECT_FALSE(
      DescribeAudioInput(Audio(CodecId::kAlac, {0, 0, 0, 0, 1, 2})).ok());
  EXPECT_FALSE(DescribeAudioInput(Audio(CodecId::kAlac)).ok());
}

TEST(AudioCodecInputTest, PcmCarriesItsFormatAndSpeakers) {
  StreamInfo info = Audio(CodecId::kPcm);
  auto& audio = std::get<AudioInfo>(info.format);
  audio.sample_format = SampleFormat::kS16;
  audio.channel_mask = 0x3;
  const auto setup = DescribeAudioInput(info);
  ASSERT_TRUE(setup.ok()) << setup.status();
  EXPECT_EQ(setup->mime, "audio/raw");
  EXPECT_EQ(setup->sample_format, SampleFormat::kS16);
  EXPECT_EQ(setup->channel_mask, 0xCU);
}

TEST(AudioCodecInputTest, RawAacPassesTheAudioSpecificConfig) {
  StreamInfo info = Audio(CodecId::kAac, {0x11, 0x90});
  info.aac_framing = AacFraming::kRaw;
  const auto setup = DescribeAudioInput(info);
  ASSERT_TRUE(setup.ok()) << setup.status();
  EXPECT_EQ(setup->mime, "audio/mp4a-latm");
  EXPECT_FALSE(setup->adts);
  EXPECT_EQ(setup->sample_rate, 48'000);
  EXPECT_EQ(setup->channel_count, 2);
  EXPECT_EQ(setup->codec_specific_data,
            std::vector<Bytes>{Bytes({0x11, 0x90})});
}

TEST(AudioCodecInputTest, AdtsAacIsMarkedAndNeedsNoConfig) {
  StreamInfo info = Audio(CodecId::kAac);
  info.aac_framing = AacFraming::kAdts;
  const auto setup = DescribeAudioInput(info);
  ASSERT_TRUE(setup.ok()) << setup.status();
  EXPECT_TRUE(setup->adts);
  EXPECT_TRUE(setup->codec_specific_data.empty());
}

TEST(AudioCodecInputTest, RawAacWithoutAConfigIsCorrupt) {
  EXPECT_EQ(DescribeAudioInput(Audio(CodecId::kAac)).status().code(),
            absl::StatusCode::kDataLoss);
}

TEST(AudioCodecInputTest, OpusHeadCarriesTheDelayAndPreRoll) {
  const auto setup = DescribeAudioInput(Audio(CodecId::kOpus, OpusHead()));
  ASSERT_TRUE(setup.ok()) << setup.status();
  EXPECT_EQ(setup->mime, "audio/opus");
  EXPECT_EQ(setup->codec_specific_data,
            (std::vector<Bytes>{OpusHead(), Delay(), PreRoll()}));
}

TEST(AudioCodecInputTest, OpusSpecificBoxIsRewrittenAsAnOpusHead) {
  const Bytes box = {0, 2, 0x01, 0x38, 0, 0, 0xBB, 0x80, 0, 0, 0};
  const auto setup = DescribeAudioInput(Audio(CodecId::kOpus, box));
  ASSERT_TRUE(setup.ok()) << setup.status();
  EXPECT_EQ(setup->codec_specific_data,
            (std::vector<Bytes>{OpusHead(), Delay(), PreRoll()}));
}

TEST(AudioCodecInputTest, FlacGetsAStreamMarkerFromEitherForm) {
  Bytes marker = Join("fLaC", {0x80, 0, 0, 34});
  marker.insert(marker.end(), StreamInfoBlock().begin(),
                StreamInfoBlock().end());
  Bytes box = {0, 0, 0, 0, 0x80, 0, 0, 34};
  box.insert(box.end(), StreamInfoBlock().begin(), StreamInfoBlock().end());
  Bytes header = Join("fLaC", {0x00, 0, 0, 34});
  header.insert(header.end(), StreamInfoBlock().begin(),
                StreamInfoBlock().end());
  header.insert(header.end(), {0x84, 0, 0, 4, 0, 0, 0, 0});
  for (const Bytes& config : {StreamInfoBlock(), box, header}) {
    const auto setup = DescribeAudioInput(Audio(CodecId::kFlac, config));
    ASSERT_TRUE(setup.ok()) << setup.status();
    EXPECT_EQ(setup->mime, "audio/flac");
    EXPECT_EQ(setup->codec_specific_data, std::vector<Bytes>{marker});
  }
}

TEST(AudioCodecInputTest, TruncatedConfigurationsFail) {
  EXPECT_FALSE(DescribeAudioInput(Audio(CodecId::kOpus, {1, 2, 3})).ok());
  EXPECT_FALSE(DescribeAudioInput(Audio(CodecId::kFlac, {1, 2, 3})).ok());
}

TEST(AudioCodecInputTest, FrameCodecsNeedNoConfiguration) {
  const std::vector<std::pair<CodecId, std::string_view>> cases = {
      {CodecId::kMp3, "audio/mpeg"},
      {CodecId::kAc3, "audio/ac3"},
      {CodecId::kEac3, "audio/eac3"}};
  for (const auto& [codec, mime] : cases) {
    const auto setup = DescribeAudioInput(Audio(codec));
    ASSERT_TRUE(setup.ok()) << setup.status();
    EXPECT_EQ(setup->mime, mime);
    EXPECT_TRUE(setup->codec_specific_data.empty());
  }
}

TEST(AudioCodecInputTest, RejectsOtherStreams) {
  EXPECT_EQ(DescribeAudioInput(Audio(CodecId::kVorbis)).status().code(),
            absl::StatusCode::kUnimplemented);
  StreamInfo video = Audio(CodecId::kH264);
  video.format = VideoInfo{};
  EXPECT_EQ(DescribeAudioInput(video).status().code(),
            absl::StatusCode::kInvalidArgument);
  StreamInfo silent = Audio(CodecId::kMp3);
  silent.format = AudioInfo{};
  EXPECT_EQ(DescribeAudioInput(silent).status().code(),
            absl::StatusCode::kInvalidArgument);
}

}
}
